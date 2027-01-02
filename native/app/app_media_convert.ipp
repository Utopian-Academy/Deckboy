// ============================================================================
// app_media_convert.ipp — the built-in media converter and its encoders.
//
// Which cues to offer conversion, a still of the current frame, HAP and
// datamosh preparation, the conversion queue and the steps that are not an
// ordinary conversion (direction copies, upscales). What an ordinary one
// becomes and how it is checked: core/media_encode.hpp. The page, presets and
// what happens when a job ends: app_encoder_page.ipp. The ASIO playback sink
// sits here too, where it has always stood.
//
// Part of class App — included inside the class body by app_cue_mgmt.ipp,
// at the place these functions used to stand. Do NOT compile it separately.
// ============================================================================

  // ── Built-in media converter ─────────────────────────────────────────────
  // A clip that MIGHT be too much for a computer: a codec that takes work, or
  // more than full HD. Whether it is too much for THIS one is measured
  // (servicePlayTests), not assumed: a machine with a video chip plays 4K
  // H.265 without noticing.
  static std::string cueLooksHeavy(const Cue& cue) {
    std::string c = toLower(cue.videoCodec);
    for (const char* heavy : {"hevc", "h265", "av1", "vp9", "prores", "dnxhd"}) {
      if (c.find(heavy) != std::string::npos) return "heavy codec (" + cue.videoCodec + ")";
    }
    if (cue.width > 1920 || cue.height > 1080) {
      return "large frame (" + std::to_string(cue.width) + "x" + std::to_string(cue.height) + ")";
    }
    return {};
  }

  // Reason a video cue should be offered conversion (unplayable, or slow
  // here), or nullopt if it's fine as-is. Until a heavy-looking clip has been
  // tried, its looks are the reason.
  std::optional<std::string> cueConvertReason(const Cue& cue) const {
    if (cue.kind != CueKind::Video) {
      return std::nullopt;  // only file-backed video is a transcode candidate
    }
    if (unreadablePaths_.count(cue.path)) {
      return std::string("unreadable");
    }
    const std::string looks = cueLooksHeavy(cue);
    if (looks.empty()) return std::nullopt;
    const auto test = playTests_.find(cue.path);
    if (test == playTests_.end() || !test->second.done || test->second.speed <= 0.0) {
      // A copy made here is taken at its word until it has been tried.
      return cue.originalPath.empty() ? std::optional<std::string>(looks) : std::nullopt;
    }
    if (test->second.speed >= deckboy::encode::kSmoothSpeed) return std::nullopt;
    return deckboy::core::i18n::format("decodes at {1}x here, and needs 2x", {fmtFloat(test->second.speed, 1)});
  }

  // Where converted media goes. An explicit destination wins. Without one the
  // output stays beside the show so it travels with it, falling back to
  // stateDir() when no show is open -- never inside a macOS bundle, which the
  // signature seals.
  fs::path conversionFolder(const deckboy::encode::Settings& settings) const {
    if (!settings.outputDir.empty()) return fs::path(settings.outputDir);
    fs::path base = (!currentProjectFile_.empty() && currentProjectFile_.has_parent_path())
      ? currentProjectFile_.parent_path()
      : Paths::stateDir();
    return base / "_converted";
  }
  fs::path convertedMediaDir() const { return conversionFolder(encoderSettings_); }

  // ── A STILL OF THIS FRAME ────────────────────────────────────────────────
  //
  // Right-click a video cue ("still of this frame") or send STILL: the frame
  // the cue is on becomes a PNG in Stills/ beside the show, and an image cue
  // of it goes in straight after the video. "The frame the cue is on" is where
  // its playlist has it when it is the cue on air, then where the preview has
  // it, and otherwise the frame a TAKE would open on.
  //
  // The frame is read from the FILE, by ffmpeg, not taken off the screen: the
  // shown frame can be an NV12 surface on the graphics card or one reduced to
  // the output's size, and a still is wanted at the file's own size, without
  // the cue's look. A reversed or bounced cue is read from the copy it plays,
  // at the position the engine has in that copy.
  struct StillSource {
    std::string file;
    double seconds = 0.0;
    bool fromPlayhead = false;
  };

  // A path as UTF-8 text (C++20's u8string() is char8_t).
  static std::string utf8OfPath(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
  }

  std::optional<StillSource> stillSourceFor(int deckIdx, int cueIdx, std::string& why) const {
    if (deckIdx < 0 || deckIdx >= static_cast<int>(project_.decks.size()) || cueIdx < 0 ||
        cueIdx >= static_cast<int>(project_.decks[deckIdx].cues.size())) {
      why = "no such cue";
      return std::nullopt;
    }
    const Deck& deck = project_.decks[deckIdx];
    const Cue& cue = deck.cues[cueIdx];
    if (cue.kind != CueKind::Video || pathLooksLikeUri(cue.path)) {
      why = "only a video file has frames to keep";
      return std::nullopt;
    }
    StillSource src;
    src.file = resolvedCueFilesystemPathString(cue, currentProjectFile_);
    std::error_code ec;
    if (src.file.empty() || !fs::exists(fs::u8path(src.file), ec)) {
      why = "the video file is not there";
      return std::nullopt;
    }
    const bool copyPlays = cueDirectionCopyFits(cue) && fs::exists(fs::u8path(cue.directionPath), ec);
    auto readsThisCue = [&cue](const MediaEngine* engine) {
      return engine && engine->activeCue() && engine->activeCue()->path == cue.path;
    };
    const MediaEngine* onAir = nullptr;
    if (deck.activeIndex == cueIdx && deckIdx < static_cast<int>(deckRuntimes_.size())) {
      onAir = deckRuntimes_[deckIdx].mediaEngine.get();
    }
    const MediaEngine* engine = readsThisCue(onAir) ? onAir
                              : readsThisCue(previewMediaEngine_.get()) ? previewMediaEngine_.get()
                              : nullptr;
    if (engine) {
      src.seconds = engine->position();
      src.fromPlayhead = true;
      if (copyPlays) src.file = cue.directionPath;
    } else if (cue.playDirection == 1) {
      // Reversed and not playing: a TAKE opens on the out point.
      const double end = cue.outPointSeconds > cue.inPointSeconds ? cue.outPointSeconds : cue.duration;
      src.seconds = std::max(0.0, end - 1.0 / std::max(1.0, cue.fps));
    } else {
      src.seconds = std::max(0.0, cue.inPointSeconds);
    }
    // ffmpeg's seek keeps the first frame AT OR AFTER the time it is given,
    // while the screen shows the frame at or BEFORE the playhead. So the time
    // goes down to the start of the frame it is in, less a quarter frame for
    // rounding.
    const double fps = cue.fps > 1.0 ? cue.fps : 30.0;
    const double frameStart = std::floor(src.seconds * fps + 1e-3) / fps;
    src.seconds = std::max(0.0, frameStart - 0.25 / fps);
    return src;
  }

  // Where the still goes: Stills/ beside the show (or under the state folder
  // before the show is saved), named after the video and the time, never over
  // a file that is already there.
  fs::path stillPathFor(const Cue& cue, double seconds) const {
    const fs::path base = (!currentProjectFile_.empty() && currentProjectFile_.has_parent_path())
      ? currentProjectFile_.parent_path()
      : Paths::stateDir();
    std::string stem = utf8OfPath(fs::u8path(cue.path).stem());
    for (char& c : stem) {
      if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
          c == '>' || c == '|') {
        c = '_';
      }
    }
    if (stem.empty()) stem = "still";
    const int totalCs = static_cast<int>(std::lround(seconds * 100.0));
    char stamp[32];
    std::snprintf(stamp, sizeof(stamp), "%02d.%02d.%02d", totalCs / 6000, (totalCs / 100) % 60, totalCs % 100);
    const fs::path dir = base / "Stills";
    fs::path out = dir / fs::u8path(stem + " " + stamp + ".png");
    std::error_code ec;
    for (int n = 2; fs::exists(out, ec) && n < 1000; ++n) {
      out = dir / fs::u8path(stem + " " + stamp + " (" + std::to_string(n) + ").png");
    }
    return out;
  }

  // Starts the still; the image cue goes in when ffmpeg has written it. False
  // (with the reason) when this cue has no frame to keep.
  bool makeStillOfCueFrame(int deckIdx, int cueIdx, std::string& why) {
    const auto src = stillSourceFor(deckIdx, cueIdx, why);
    if (!src) return false;
    const Cue& cue = project_.decks[deckIdx].cues[cueIdx];
    const fs::path out = stillPathFor(cue, src->seconds);
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    if (ec) {
      why = "can't make " + utf8OfPath(out.parent_path()) + " (" + ec.message() + ")";
      return false;
    }
    const std::string videoPath = cue.path;
    const std::string outStr = utf8OfPath(out);
    const StillSource from = *src;
    std::thread([this, from, outStr, videoPath, deckIdx]() {
      bool ok = false;
      try {
        char seconds[32];
        std::snprintf(seconds, sizeof(seconds), "%.6f", from.seconds);
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        ok = runFfmpegStep({"ffmpeg", "-y", "-ss", seconds, "-i", from.file, "-an", "-sn", "-dn",
                            "-frames:v", "1", "-update", "1", outStr},
                           cancel);
        std::error_code fsEc;
        ok = ok && fs::exists(fs::u8path(outStr), fsEc) && fs::file_size(fs::u8path(outStr), fsEc) > 0;
      } catch (...) {
        ok = false;
      }
      std::lock_guard<std::mutex> lock(sdlDialogMutex_);
      sdlDialogActions_.emplace_back([this, ok, outStr, videoPath, deckIdx]() {
        if (!ok) {
          triggerToast("couldn't keep that frame (ffmpeg wrote no picture)", ToastKind::Warning,
                       kToastReadableMs);
          return;
        }
        addStillCueAfter(deckIdx, videoPath, outStr);
      });
    }).detach();
    return true;
  }

  // The still's image cue, straight after the video it came from (found again
  // by path: the list may have changed while ffmpeg ran). Selected, so the
  // next thing done is to it.
  void addStillCueAfter(int deckIdx, const std::string& videoPath, const std::string& stillPath) {
    if (deckIdx < 0 || deckIdx >= static_cast<int>(project_.decks.size())) return;
    pushUndoSnapshot();
    const int focusWas = project_.focusedDeckIndex;
    project_.focusedDeckIndex = deckIdx;
    Deck& deck = project_.decks[deckIdx];
    const std::size_t before = deck.cues.size();
    importPaths({stillPath});
    project_.focusedDeckIndex = focusWas;
    if (deck.cues.size() != before + 1) return;   // importPaths has said why
    const int added = static_cast<int>(before);
    int video = -1;
    for (int i = 0; i < added; ++i) {
      if (deck.cues[i].path == videoPath) {
        video = i;
        break;
      }
    }
    int place = video >= 0 ? video + 1 : added;
    if (place < added) {
      Cue still = std::move(deck.cues[added]);
      deck.cues.erase(deck.cues.begin() + added);
      deck.cues.insert(deck.cues.begin() + place, std::move(still));
      remapDeckCueIndices(deckIdx, [place, added](int index) {
        return index == added ? place : (index >= place && index < added) ? index + 1 : index;
      });
    }
    selectOnlyCue(deck, place);
    onSelectionChanged();
    markProjectDirty();
    triggerToast("still kept: " + utf8OfPath(fs::u8path(stillPath).filename()));
  }

  bool isCueConverting(const std::string& path) const {
    for (const auto& job : conversionJobs_) {
      if (job.sourcePath == path) {
        return true;
      }
    }
    return false;
  }

  // Cancel one job. A running job is asked to stop (the worker kills ffmpeg
  // and removes the half-written file); a queued one is simply dropped, since
  // nothing has been started for it yet.
  // Move a QUEUED job earlier or later. A running job cannot be reordered --
  // it is already the one encoding -- so it acts as a floor.
  void moveConversionJob(std::size_t index, int delta) {
    if (index >= conversionJobs_.size()) {
      return;
    }
    const std::ptrdiff_t target = static_cast<std::ptrdiff_t>(index) + delta;
    if (target < 0 || target >= static_cast<std::ptrdiff_t>(conversionJobs_.size())) {
      return;
    }
    if (conversionJobs_[index].state == ConversionState::Running ||
        conversionJobs_[static_cast<std::size_t>(target)].state == ConversionState::Running) {
      triggerToast("cannot reorder a running job");
      return;
    }
    std::swap(conversionJobs_[index], conversionJobs_[static_cast<std::size_t>(target)]);
    playUiSound(UiSoundEffect::Navigate);
  }

  // Park or release a single job. A running job is cancelled back to Queued so
  // it can be resumed later; the partial output is removed by the worker.
  void toggleConversionHold(std::size_t index) {
    if (index >= conversionJobs_.size()) {
      return;
    }
    ConversionJob& job = conversionJobs_[index];
    if (job.state == ConversionState::Running) {
      if (job.cancel) job.cancel->store(true);
      job.held = true;
      triggerToast("holding " + job.label + " (restarts from the top)");
      return;
    }
    job.held = !job.held;
    triggerToast(job.held ? ("held " + job.label) : ("released " + job.label));
    playUiSound(UiSoundEffect::Toggle);
    pumpConversionQueue();
  }

  void cancelConversionAt(std::size_t index) {
    if (index >= conversionJobs_.size()) {
      return;
    }
    ConversionJob& job = conversionJobs_[index];
    if (job.state == ConversionState::Running) {
      if (job.cancel) job.cancel->store(true);
      triggerToast("cancelling " + job.label);
      return;   // the update poll retires it once the worker returns
    }
    triggerToast("removed " + job.label);
    conversionJobs_.erase(conversionJobs_.begin() + static_cast<std::ptrdiff_t>(index));
  }

  void cancelAllConversions() {
    int running = 0;
    for (auto& job : conversionJobs_) {
      if (job.state == ConversionState::Running) {
        if (job.cancel) job.cancel->store(true);
        ++running;
      }
    }
    // Drop everything not yet started; running jobs retire themselves.
    conversionJobs_.erase(
      std::remove_if(conversionJobs_.begin(), conversionJobs_.end(),
                     [](const ConversionJob& j) {
                       return j.state != ConversionState::Running;
                     }),
      conversionJobs_.end());
    triggerToast(running > 0 ? "encoder: cancelling, queue cleared"
                             : "encoder: queue cleared");
    playUiSound(UiSoundEffect::Clear);
  }

  void toggleEncoderQueuePaused() {
    encoderQueuePaused_ = !encoderQueuePaused_;
    triggerToast(encoderQueuePaused_ ? "encoder queue paused"
                                     : "encoder queue running");
    playUiSound(UiSoundEffect::Toggle);
    pumpConversionQueue();
  }

  // Which encoders this ffmpeg actually has: asked on a worker at launch and
  // never waited for (ffmpegEncoderList in subprocess.hpp). Until the answer
  // is in, and when there is none, no format counts as available: the Encoder
  // tab and ENCODEFORMAT say which of the two it is (encoderListProblem).
  std::shared_ptr<const FfmpegEncoderList> availableEncoders() {
    return ffmpegEncoderList();
  }

  // Empty when the encoder list is in; otherwise what to tell the operator.
  // Whole sentences, so each is translated as a line of its own.
  std::string encoderListProblem() {
    static_assert(kToolQuestionTimeoutMs == 15000, "the sentence below names the limit");
    const auto list = availableEncoders();
    if (list->state == FfmpegEncoderList::State::Ready) return std::string();
    if (list->state == FfmpegEncoderList::State::Checking) {
      return "still asking ffmpeg which formats it can make";
    }
    switch (list->why) {
      case FfmpegEncoderList::Why::NotStarted:
        return "ffmpeg could not be started; asking again shortly";
      case FfmpegEncoderList::Why::NoAnswer:
        return "ffmpeg did not answer within 15 s; asking again shortly";
      default:
        return "ffmpeg could not list its encoders; asking again shortly";
    }
  }

  // A format is usable when every encoder it names is present. An empty name
  // means "no stream of that kind" (audio-only, or GIF/PNG which carry none).
  bool encoderFormatAvailable(const EncoderFormat& fmt) {
    const auto list = availableEncoders();
    if (list->state != FfmpegEncoderList::State::Ready) return false;
    auto ok = [&](const char* name) {
      return !name || !*name || list->names.count(name) > 0;
    };
    return ok(fmt.encoder) && ok(fmt.audioEncoder);
  }

  // The format matrix lives with the decisions (core/media_encode.hpp).
  static const std::vector<EncoderFormat>& encoderFormatCatalog() { return deckboy::encode::formats(); }

  // Format id for a per-cue look. Clamps, because the value is serialized and
  // an older or newer show file may carry something outside the range.
  static const char* moshFormatIdForLook(int look) {
    switch (look) {
      case kDatamoshLookSubtle:  return "datamosh";
      case kDatamoshLookExtreme: return "datamosh_extreme";
      case kDatamoshLookMpeg2: return "datamosh_mpeg2";
      default:                   return "datamosh_classic";
    }
  }

  // Does this ffmpeg have the HAP encoder? Probed, not assumed -- suggesting a
  // conversion the machine cannot perform is worse than staying quiet.
  bool encoderHasHapSupport() {
    for (const EncoderFormat& fmt : encoderFormatCatalog()) {
      if (std::string(fmt.id) == "hap") return encoderFormatAvailable(fmt);
    }
    return false;
  }

  // Queue every listed cue for HAP conversion, with settings of its own: the
  // page's are not touched. The original stays on the drive, and each cue has
  // its way back to it (useOriginalFile).
  void convertCuesToHap(const std::vector<std::pair<int, int>>& targets) {
    deckboy::encode::Settings settings;
    settings.goal = "custom";
    settings.formatId = "hap";
    settings.outputDir = encoderSettings_.outputDir;
    int queued = 0;
    for (const auto& [deckIndex, cueIndex] : targets) {
      convertCueMedia(deckIndex, cueIndex, &settings);
      ++queued;
    }
    triggerToast("queued " + std::to_string(queued) + " HAP conversion(s)");
    showLog("HAP CONVERT", std::to_string(queued) + " cue(s) queued");
  }

  // ---- ASIO playback -------------------------------------------------------
  // Arming replaces the SDL sink on every deck. Disarming restores it. Both
  // are safe mid-show: MediaEngine takes its audio lock, so a swap cannot race
  // a write already in flight.
  bool asioArmed() const { return asioOutput_ && asioOutput_->running(); }

  // A sink for ONE engine, with a source of its own in the ASIO mix (see
  // AsioOutput::openSource). Every deck used to share one sink, and so one
  // ring: two decks playing at once interleaved their audio. The sink's
  // functions hold the source; when the engine lets go of its sink, the
  // source leaves the mix. Empty when ASIO is not armed.
  MediaEngine::ExternalAudioSink makeAsioSink() {
    MediaEngine::ExternalAudioSink sink;
    if (!asioArmed()) return sink;
    std::shared_ptr<deckboy::platform::audio::AsioOutput::Source> source = asioOutput_->openSource();
    if (!source) return sink;
    deckboy::platform::audio::AsioOutput* raw = asioOutput_.get();
    sink.channels = raw->channels();
    sink.write = [raw, source](const std::int16_t* data, std::size_t frames) {
      return raw->write(*source, data, frames);
    };
    sink.queued = [raw, source]() { return raw->queuedFrames(*source); };
    sink.clear = [raw, source]() { raw->clear(*source); };
    sink.pause = [raw, source](bool paused) { raw->setPaused(*source, paused); };
    sink.ratio = [raw, source](double ratio) { raw->setRatio(*source, ratio); };
    return sink;
  }

  void disarmAsioOutput(const char* reason = nullptr) {
    if (!asioOutput_) return;
    for (auto& runtime : deckRuntimes_) {
      // An outgoing tail holds a sink too; it ends with the device.
      finishOutgoingTail(runtime);
      if (runtime.mediaEngine) {
        runtime.mediaEngine->setExternalAudioSink(MediaEngine::ExternalAudioSink{});
      }
    }
    asioOutput_->close();
    asioOutput_.reset();
    if (reason) {
      triggerToast(std::string("ASIO off: ") + reason);
      showLog("ASIO STOP", reason);
    }
  }

  bool armAsioOutput(const std::string& driverName, int channels) {
    disarmAsioOutput();
    if (driverName.empty()) return false;
    auto out = std::make_unique<deckboy::platform::audio::AsioOutput>();
    std::string err;
    if (!out->open(driverName, std::max(2, channels), static_cast<double>(kAudioRate), err)) {
      failRemoteCommand("ASIO: " + err);
      showLog("ASIO FAIL", driverName + ": " + err);
      return false;
    }
    // A driver clocked to external word clock will refuse 48k, and an
    // interface running the rest of a rig at 44.1 or 96 is a normal setup
    // rather than an error. AsioOutput converts between the rates, so this
    // reports the situation instead of refusing to open.
    asioOutput_ = std::move(out);

    // A source per deck, summed by the driver callback -- not one shared ring.
    for (auto& runtime : deckRuntimes_) {
      if (runtime.mediaEngine) runtime.mediaEngine->setExternalAudioSink(makeAsioSink());
    }
    const int latMs = static_cast<int>(asioOutput_->outputLatencySeconds() * 1000.0);
    triggerToast("ASIO: " + driverName + "  " +
                 std::to_string(asioOutput_->channels()) + "ch  " +
                 std::to_string(asioOutput_->bufferFrames()) + " frames  " +
                 std::to_string(latMs) + "ms");
    // Logged because it is the number that decides A/V sync: video slaves to
    // the audio clock, so swapping SDL for ASIO shifts lip sync by the
    // DIFFERENCE in output latency. An operator chasing a sync problem needs
    // this written down, not guessed at.
    showLog("ASIO START", driverName + "  latency=" + std::to_string(latMs) + "ms" +
            (asioOutput_->resampling()
               ? "  resampled to " + std::to_string(static_cast<int>(asioOutput_->sampleRate())) + "Hz"
               : ""));
    if (asioOutput_->resampling()) {
      // Worth saying: conversion costs a little quality and adds a little
      // latency, and an operator who chose the device rate deliberately should
      // know Deckboy is not fighting them about it.
      triggerToast("ASIO running at " +
                   std::to_string(static_cast<int>(asioOutput_->sampleRate())) +
                   " Hz - audio resampled");
    }
    return true;
  }

  // Surfaced so the operator learns about glitching from the app rather than
  // from the room.
  std::uint64_t asioUnderruns() const {
    return asioOutput_ ? asioOutput_->underruns() : 0;
  }

  static const char* moshLookLabelFor(int look) {
    switch (look) {
      case kDatamoshLookSubtle:  return "SUBTLE";
      case kDatamoshLookExtreme: return "EXTREME";
      case kDatamoshLookMpeg2: return "MPEG-2";
      default:                   return "CLASSIC";
    }
  }

  // The datamosh recipe the ENCODER TAB will use for a manual convert. Cue
  // datamosh does not read this -- it reads the cue's own look, so that a show
  // reopened tomorrow moshes exactly as it did today.
  const char* activeMoshFormatId() const {
    return moshClassicLook_ ? "datamosh_classic" : "datamosh";
  }

  const char* moshLookLabel() const {
    return moshClassicLook_ ? "CLASSIC" : "SUBTLE";
  }

  void toggleMoshLook() {
    moshClassicLook_ = !moshClassicLook_;
    // If datamosh is the active format, follow the toggle immediately so the
    // next queued job uses the flavour actually shown.
    if (encoderSettings_.formatId == "datamosh" || encoderSettings_.formatId == "datamosh_classic") {
      encoderSettings_.formatId = activeMoshFormatId();
    }
    triggerToast(moshClassicLook_ ? "datamosh: classic, full effect (MPEG-4)"
                                  : "datamosh: subtle, self-heals (H.264)");
    playUiSound(UiSoundEffect::Toggle);
  }

  const EncoderFormat* encoderFormatById(const std::string& id) {
    for (const EncoderFormat& f : encoderFormatCatalog()) {
      if (id == f.id) return &f;
    }
    return nullptr;
  }

  bool setEncoderFormat(const std::string& id) {
    const EncoderFormat* f = encoderFormatById(id);
    if (!f) {
      return false;
    }
    if (const std::string problem = encoderListProblem(); !problem.empty()) {
      triggerToast(problem);
      playUiSound(UiSoundEffect::Error);
      return false;
    }
    if (!encoderFormatAvailable(*f)) {
      // Say why rather than letting the encode fail later with nothing useful.
      triggerToast(std::string("format unavailable in this ffmpeg: ") + f->label);
      playUiSound(UiSoundEffect::Error);
      return false;
    }
    nameEncoderFormat(f->id);
    triggerToast(std::string("format: ") + f->label);
    playUiSound(UiSoundEffect::Toggle);
    return true;
  }

  // The desk's settings with one format named. What the format cannot do as a
  // cue (a GIF, a sound file, a folder of pictures) stays a file; the rest go
  // back to standing in for the clip.
  void nameEncoderFormat(const std::string& id) {
    using deckboy::encode::After;
    const EncoderFormat* f = encoderFormatById(id);
    if (!f) return;
    encoderSettings_.goal = "custom";
    encoderSettings_.formatId = f->id;
    if (!f->replaces) encoderSettings_.after = After::File;
    else if (encoderSettings_.after == After::File) encoderSettings_.after = After::Switch;
    saveEncoderSettings();
  }

  // ENCODEPRESET's four, kept for the buttons already built on them. Each is
  // a format named and, for MATCH, the CPU asked for.
  bool setEncoderPreset(const std::string& preset) {
    using deckboy::encode::Maker;
    const char* format = preset == "delivery" || preset == "match" ? "h264" : preset == "proxy" ? "proxy"
                       : preset == "datamosh" ? activeMoshFormatId() : nullptr;
    if (!format) return false;
    nameEncoderFormat(format);
    encoderSettings_.maker = preset == "match" ? Maker::Cpu : Maker::Auto;
    saveEncoderSettings();
    triggerToast(std::string("encode preset: ") + toUpper(preset));
    playUiSound(UiSoundEffect::Toggle);
    return true;
  }

  // "" when this cue has no job, otherwise whether it is actually encoding or
  // still waiting behind the concurrency cap. The list used to call every job
  // "[converting...]", which was a lie for 30 of 31 of them.
  const char* cueQueueStateLabel(const std::string& path) const {
    for (const auto& job : conversionJobs_) {
      if (job.sourcePath != path) continue;
      return job.state == ConversionState::Running ? "   [converting...]" : "   [queued]";
    }
    return "";
  }

  // Queue a datamosh prep for one cue WITHOUT touching the settings on the
  // Encoder page. The recipe comes from the CUE: this copy is for this clip's
  // look and must survive a save and a reload.
  void queueDatamoshPrepForCue(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    const Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) return;
    deckboy::encode::Settings settings;
    settings.goal = "custom";
    settings.formatId = moshFormatIdForLook(deck.cues[cueIndex].datamoshLook);
    settings.outputDir = encoderSettings_.outputDir;
    convertCueMedia(deckIndex, cueIndex, &settings);
  }

  // DIRECTION: queue the reversed or bounced copy this cue needs, for the
  // direction and trim it has now. The copy goes beside converted media and
  // the cue keeps its own file; the engine plays the copy once it fits.
  void queueDirectionCopyForCue(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) return;
    const Cue& cue = deck.cues[cueIndex];
    if (cue.playDirection == kCueForward || !cueDirectionApplies(cue)) return;
    const std::string key = cueDirectionKey(cue);
    for (const auto& job : conversionJobs_) {
      if (job.direction != 0 && job.sourcePath == cue.path && job.directionKey == key) return;   // already coming
    }
    std::error_code ec;
    const fs::path src(resolvedCueFilesystemPathString(cue, currentProjectFile_));
    const fs::path outDir = convertedMediaDir();
    fs::create_directories(outDir, ec);
    // The name says what it is and what it was made for, so two trims of one
    // file never overwrite each other.
    std::string tag = key;
    std::replace(tag.begin(), tag.end(), '|', '_');
    const fs::path dst = outDir / (src.stem().string() + (cue.playDirection == kCueBounce ? "_bounce_" : "_reverse_") +
                                   tag + ".mov");
    ConversionJob job;
    job.deckIndex = deckIndex;
    job.sourcePath = cue.path;
    job.destPath = dst.string();
    job.label = (cue.name.empty() ? src.filename().string() : cue.name) + " (" +
                deckboy::core::i18n::translate(cue.playDirection == kCueBounce ? "bounce" : "reverse") + ")";
    job.progress = std::make_shared<std::atomic<double>>(-1.0);
    job.cancel = std::make_shared<std::atomic<bool>>(false);
    job.sourceSeconds = cueDirectionOut(cue) - cueDirectionIn(cue);
    job.state = ConversionState::Queued;
    job.keepsOriginal = false;
    job.direction = cue.playDirection;
    job.directionKey = key;
    deckboy::core::DirectionBakeInput& in = job.directionInput;
    in.source = src.string();
    in.dest = dst.string();
    in.workDir = (outDir / (dst.stem().string() + ".pieces")).string();
    in.bounce = cue.playDirection == kCueBounce;
    in.in = cueDirectionIn(cue);
    in.out = cueDirectionOut(cue);
    in.fps = cue.fps;
    in.alpha = cue.sourceHasAlpha;
    in.audio = cue.hasAudio;
    conversionJobs_.push_back(std::move(job));
    pumpConversionQueue();
  }

  // AI UPSCALE: where Real-ESRGAN's realesrgan-ncnn-vulkan is. DECKBOY_UPSCALER
  // (the program or its folder), then an "upscaler" folder beside Deckboy, in
  // the project's tools/ and in the state folder. Its "models" folder sits
  // beside it, as the project's own release ships them. Nothing is fetched.
  static bool findUpscaler(std::string& tool, std::string& models) {
#ifdef _WIN32
    const char* exe = "realesrgan-ncnn-vulkan.exe";
#else
    const char* exe = "realesrgan-ncnn-vulkan";
#endif
    std::vector<fs::path> dirs;
    std::error_code ec;
    if (const char* env = std::getenv("DECKBOY_UPSCALER"); env && *env) {
      const fs::path p = fs::u8path(env);
      dirs.push_back(fs::is_regular_file(p, ec) ? p.parent_path() : p);
    }
    const fs::path exePath = Paths::executablePath();
    if (!exePath.empty()) dirs.push_back(exePath.parent_path() / "upscaler");
    dirs.push_back(Paths::projectRoot() / "tools" / "upscaler");
    dirs.push_back(Paths::stateDir() / "upscaler");
    for (const auto& d : dirs) {
      if (fs::is_regular_file(d / exe, ec) && fs::is_directory(d / "models", ec)) {
        tool = (d / exe).string();
        models = (d / "models").string();
        return true;
      }
    }
    return false;
  }

  // Queue a sharper, bigger copy of a video cue (scale 2-4, model "general" or
  // "animation"). Returns why not, or empty when it is queued.
  std::string queueUpscaleForCue(int deckIndex, int cueIndex, int scale, const std::string& model) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return "no such playlist";
    Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) return "no such cue";
    const Cue& cue = deck.cues[cueIndex];
    if (cue.kind != CueKind::Video || cue.path.empty()) return "select a video file cue first";
    for (const auto& job : conversionJobs_) {
      if (job.upscale && job.upscaleCueId == cue.id) return "an upscale of this cue is already coming";
    }
    deckboy::core::UpscaleInput in;
    if (!findUpscaler(in.tool, in.modelDir)) in.tool.clear();
    std::error_code ec;
    const fs::path src(resolvedCueFilesystemPathString(cue, currentProjectFile_));
    const fs::path outDir = convertedMediaDir();
    fs::create_directories(outDir, ec);
    const fs::path dst = outDir / (src.stem().string() + "_upscaled_" + model + "_x" + std::to_string(scale) + ".mp4");
    in.source = src.string();
    in.dest = dst.string();
    in.workDir = (outDir / (dst.stem().string() + ".frames")).string();
    in.model = model;
    in.scale = scale;
    in.width = cue.width;
    in.height = cue.height;
    in.fps = cue.fps;
    in.seconds = cue.duration;
    in.audio = cue.hasAudio;
    const auto plan = deckboy::core::planUpscale(in);
    if (!plan.problem.empty()) return plan.problem;
    // REFUSE A JOB THE DRIVE CANNOT HOLD: the frames are PNGs, and both
    // folders are full just before the join.
    const auto space = fs::space(outDir, ec);
    if (!ec && plan.diskBytes > 0 && space.available < plan.diskBytes + plan.diskBytes / 4) {
      return deckboy::core::i18n::format("the frames need about {1} GB free beside the show",
                                         {std::to_string(plan.diskBytes / 1000000000ull + 1)});
    }
    ConversionJob job;
    job.deckIndex = deckIndex;
    job.sourcePath = cue.path;
    job.destPath = dst.string();
    job.label = (cue.name.empty() ? src.filename().string() : cue.name) + " (" +
                deckboy::core::i18n::translate("upscale") + " x" + std::to_string(scale) + ")";
    job.progress = std::make_shared<std::atomic<double>>(-1.0);
    job.cancel = std::make_shared<std::atomic<bool>>(false);
    job.sourceSeconds = cue.duration;
    job.state = ConversionState::Queued;
    job.keepsOriginal = true;
    job.upscale = true;
    job.upscaleCueId = cue.id;
    job.upscaleInput = in;
    conversionJobs_.push_back(std::move(job));
    pumpConversionQueue();
    return {};
  }

  // ── THE UPSCALE ROW (a video cue's inspector) ──
  // "upscale  - make x2 general +": - and + step through the six choices,
  // the value makes the copy. While one is coming it says how far along; with
  // no upscaler on this machine it says so, and the click says what to get and
  // where to put it. The choice is the desk's, not the cue's: it is a job to
  // run, not a setting the show keeps.
  int upscaleChoice_ = 0;   // 0-2 general x2-x4, 3-5 animation x2-x4
  bool upscalerFound_ = false;
  Uint64 upscalerLookedAt_ = 0;
  bool upscalerHere() {
    const Uint64 now = SDL_GetTicks();
    if (upscalerLookedAt_ == 0 || now - upscalerLookedAt_ > 2000) {   // a few stats, not every frame
      std::string tool, models;
      upscalerFound_ = findUpscaler(tool, models);
      upscalerLookedAt_ = now;
    }
    return upscalerFound_;
  }
  int upscaleChoiceScale() const { return 2 + upscaleChoice_ % 3; }
  const char* upscaleChoiceModel() const { return upscaleChoice_ < 3 ? "general" : "animation"; }
  void stepUpscaleChoice(int delta) { upscaleChoice_ = (upscaleChoice_ + delta + 6) % 6; }
  std::string upscaleChoiceText() const {
    return deckboy::core::i18n::format("x{1} {2}", {std::to_string(upscaleChoiceScale()),
                                                    deckboy::core::i18n::translate(upscaleChoiceModel())});
  }
  std::string cueUpscaleStateText(const Cue& cue) {
    for (const auto& job : conversionJobs_) {
      if (!job.upscale || job.upscaleCueId != cue.id) continue;
      const double p = job.progress ? job.progress->load() : -1.0;
      if (job.state == ConversionState::Running && p >= 0.0) {
        return deckboy::core::i18n::format("making {1}%", {std::to_string(static_cast<int>(p * 100.0))});
      }
      return deckboy::core::i18n::translate("queued");
    }
    if (!upscalerHere()) return deckboy::core::i18n::translate("no upscaler");
    return deckboy::core::i18n::translate("make");
  }
  void makeSelectedUpscale() {
    if (!upscalerHere()) {
      const fs::path exePath = Paths::executablePath();
      const std::string where = exePath.empty() ? std::string("upscaler") : (exePath.parent_path() / "upscaler").string();
      triggerToastTranslated(deckboy::core::i18n::format(
                               "Upscaling needs Real-ESRGAN: from github.com/xinntao/Real-ESRGAN, Releases, take the "
                               "realesrgan-ncnn-vulkan zip for this computer and put the program and its models folder in {1}",
                               {where}),
                             ToastKind::Warning, 9000);
      upscalerLookedAt_ = 0;   // look again next time
      return;
    }
    const int d = project_.focusedDeckIndex;
    const int c = d >= 0 && d < static_cast<int>(project_.decks.size()) ? project_.decks[d].selectedIndex : -1;
    const std::string why = queueUpscaleForCue(d, c, upscaleChoiceScale(), upscaleChoiceModel());
    if (!why.empty()) {
      triggerToast(why, ToastKind::Warning, kToastReadableMs);
      return;
    }
    triggerToast(deckboy::core::i18n::translate("upscale queued: the copy arrives as a new cue after this one"));
  }

  // Count the PNGs in a folder: the upscaler's progress is how many it wrote.
  static long long countPngs(const fs::path& dir) {
    long long n = 0;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
      if (it->path().extension() == ".png") ++n;
    }
    return n;
  }

  // The three steps of core/upscale_job.hpp. Progress: extracting 0-10%, the
  // upscaler 10-90% by the frames it has written, the join the rest.
  static bool runUpscale(const deckboy::core::UpscaleInput& input,
                         const std::shared_ptr<std::atomic<double>>& progress,
                         const std::shared_ptr<std::atomic<bool>>& cancel) {
    const deckboy::core::UpscalePlan plan = deckboy::core::planUpscale(input);
    if (!plan.problem.empty() || plan.steps.size() != 3) return false;
    std::error_code ec;
    const fs::path work = fs::u8path(input.workDir);
    fs::remove_all(work, ec);
    fs::create_directories(fs::u8path(plan.inDir), ec);
    fs::create_directories(fs::u8path(plan.outDir), ec);
    const auto finish = [&](bool ok) {
      fs::remove_all(work, ec);
      if (!ok) fs::remove(fs::u8path(input.dest), ec);
      return ok;
    };
    progress->store(0.0);
    if (!runFfmpegStep(plan.steps[0], cancel)) return finish(false);
    const long long frames = countPngs(fs::u8path(plan.inDir));
    if (frames <= 0) return finish(false);
    progress->store(0.1);
    {
      // The upscaler reports a percentage per frame on stderr; the count of
      // frames written is the steadier measure, so its output is only drained.
      ChildProcess proc;
      if (!spawnPipeProcess(proc, plan.steps[1])) return finish(false);
      std::atomic<bool> done {false};
      std::thread drain([&] {
        std::array<char, 4096> chunk {};
        while (readSome(proc.readFd, chunk.data(), chunk.size()) > 0) {}
        done.store(true);
      });
      while (!done.load()) {
        if (cancel->load()) {
          proc.stop();
          drain.join();
          return finish(false);
        }
        const double made = static_cast<double>(countPngs(fs::u8path(plan.outDir))) / static_cast<double>(frames);
        progress->store(0.1 + 0.8 * std::clamp(made, 0.0, 1.0));
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
      }
      drain.join();
      if (!proc.finish(15000)) return finish(false);
      if (countPngs(fs::u8path(plan.outDir)) < frames) return finish(false);
    }
    // The frames it read are no longer needed: free the room before the join.
    fs::remove_all(fs::u8path(plan.inDir), ec);
    progress->store(0.9);
    if (!runFfmpegStep(plan.steps[2], cancel)) return finish(false);
    const bool ok = fs::exists(fs::u8path(input.dest), ec) && fs::file_size(fs::u8path(input.dest), ec) > 1024;
    if (ok) progress->store(1.0);
    return finish(ok);
  }

  bool directionCopyInFlight(const Cue& cue) const {
    const std::string key = cueDirectionKey(cue);
    for (const auto& job : conversionJobs_) {
      if (job.direction != 0 && job.sourcePath == cue.path && job.directionKey == key) return true;
    }
    return false;
  }

  // Is a prep already running or queued for this cue?
  bool datamoshPrepInFlight(const std::string& sourcePath) const {
    for (const auto& job : conversionJobs_) {
      if (job.sourcePath == sourcePath && job.keepsOriginal) {
        return true;
      }
    }
    return false;
  }

  // A conversion the same file and settings already have a place in the queue
  // for. The same clip twice with DIFFERENT settings is two jobs.
  bool conversionQueued(const std::string& file, const deckboy::encode::Settings& settings) const {
    for (const auto& job : conversionJobs_) {
      if (job.direction == 0 && !job.upscale && job.sourceFile == file && job.settings == settings) return true;
    }
    return false;
  }

  // Queue one file. `cuePath` is how the show's cues name it (empty for a file
  // that is not in the show). The settings are COPIED here: what the page says
  // later is for later jobs.
  bool queueConversion(const std::string& file, const std::string& cuePath, int deckIndex, const std::string& label,
                       double seconds, const deckboy::encode::Settings& settings) {
    if (file.empty() || conversionQueued(file, settings)) return false;
    ConversionJob job;
    job.deckIndex = deckIndex;
    job.sourcePath = cuePath.empty() ? file : cuePath;
    job.sourceFile = file;
    job.inShow = !cuePath.empty();
    job.settings = settings;
    job.label = label.empty() ? fs::path(file).filename().string() : label;
    job.progress = std::make_shared<std::atomic<double>>(-1.0);
    job.cancel = std::make_shared<std::atomic<bool>>(false);
    job.result = std::make_shared<deckboy::encode::EncodeResult>();
    job.sourceSeconds = std::max(0.0, seconds);
    job.keepsOriginal = deckboy::encode::formatIsMosh(settings.formatId);
    conversionJobs_.push_back(std::move(job));
    return true;
  }

  void convertCueMedia(int deckIndex, int cueIndex, const deckboy::encode::Settings* with = nullptr) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    const Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) return;
    const Cue& cue = deck.cues[cueIndex];
    if (cue.path.empty() || cue.kind != CueKind::Video || pathLooksLikeUri(cue.path)) return;
    const std::string file = encoderSourceOf(cue);
    if (!queueConversion(file, cue.path, deckIndex, cue.name, cue.duration, with ? *with : encoderSettingsFor(file))) return;
    triggerToast("queued " + fs::path(file).filename().string());
    playUiSound(UiSoundEffect::Import);
    pumpConversionQueue();
  }

  // Start queued jobs up to the concurrency cap. Called on enqueue and once per
  // update tick, so a finishing job immediately pulls the next one in.
  void pumpConversionQueue() {
    if (encoderQueuePaused_) {
      return;
    }
    int running = 0;
    for (const auto& job : conversionJobs_) {
      if (job.state == ConversionState::Running) ++running;
    }
    for (std::size_t i = 0; i < conversionJobs_.size(); ++i) {
      if (running >= std::max(1, encoderConcurrency_)) {
        break;
      }
      if (conversionJobs_[i].state != ConversionState::Queued ||
          conversionJobs_[i].held) {
        continue;
      }
      if (auto& job = conversionJobs_[i]; job.direction == 0 && !job.upscale) {
        // The clip first, and the folder: a drive that does not answer would
        // hold up everything behind this job.
        const FileLook::Answer clip = fileLook_.look(job.sourceFile, nowSeconds());
        const FileLook::Answer folder = fileLook_.look(conversionFolder(job.settings).string(), nowSeconds());
        if (clip == FileLook::Answer::Silent || folder == FileLook::Answer::Silent) {
          failConversion(i, deckboy::encode::phrase("the drive stopped answering"));
          ++running;
          continue;
        }
        if (clip == FileLook::Answer::Waiting || folder == FileLook::Answer::Waiting) continue;
      }
      startConversionJob(i);
      ++running;
    }
  }

  // Takes an index rather than a reference: ConversionJob is declared further
  // down the class body than this include, so it cannot name the type in a
  // parameter list (function bodies are fine - they are a complete-class
  // context, parameter types are not).
  void startConversionJob(std::size_t index) {
    auto& job = conversionJobs_[index];
    auto progress = job.progress;
    auto cancel = job.cancel;
    job.state = ConversionState::Running;
    job.startedAt = SDL_GetTicks();
    if (job.direction != 0) {
      job.future = std::async(std::launch::async, [input = job.directionInput, progress, cancel]() -> bool {
        return runDirectionBake(input, progress, cancel);
      });
      return;
    }
    if (job.upscale) {
      job.future = std::async(std::launch::async, [input = job.upscaleInput, progress, cancel]() -> bool {
        return runUpscale(input, progress, cancel);
      });
      return;
    }
    deckboy::encode::EncodeJob run;
    run.source = job.sourceFile;
    run.settings = job.settings;
    run.outputDir = conversionFolder(job.settings).string();
    run.stem = fs::path(job.sourceFile).stem().string() + (job.keepsOriginal ? "_mosh" : "");
    run.stateDir = Paths::stateDir().string();
    run.busy = encoderDeskPlays_;
    run.crowded = encoderDeskReads_;
    if (const auto seen = encoderMeasured_.find(encoderMeasureKey(job.sourceFile, job.settings)); seen != encoderMeasured_.end()) {
      run.measuredBytes = seen->second.bytes;
      run.settledOn = seen->second.settledOn;
      run.plays = seen->second.plays;
    }
    job.future = deckboy::core::runDetached([run, progress, cancel, result = job.result]() -> bool {
      *result = deckboy::encode::encodeMedia(run, progress, cancel);
      return result->ok;
    });
  }

  // The steps of core/direction_bake.hpp, one ffmpeg at a time, on the
  // encoder's worker. Progress is the share of the source's seconds done; a
  // cancel stops the running step. The pieces are deleted either way.
  // One ffmpeg, to its end. False when it could not start or was cancelled.
  static bool runFfmpegStep(std::vector<std::string> args, const std::shared_ptr<std::atomic<bool>>& cancel) {
    args.insert(args.begin() + 1, "-nostdin");
    args.insert(args.begin() + 2, "-loglevel");
    args.insert(args.begin() + 3, "error");
    ChildProcess proc;
    if (!spawnPipeProcess(proc, args)) return false;
    std::array<char, 4096> chunk {};
    while (true) {
      if (cancel->load()) { proc.stop(); return false; }
      if (readSome(proc.readFd, chunk.data(), chunk.size()) <= 0) break;
    }
    return proc.finish(15000);
  }

  // THE LOSSLESS COPY, for a file whose every frame stands alone: the
  // picture's packets in reverse order (engine/direction_remux), the sound
  // reversed, the two joined. NotIntra and Failed fall back to the encoded
  // copy; only a cancel stops there.
  static deckboy::engine::RemuxResult runLosslessDirection(const deckboy::core::DirectionBakeInput& input,
                                                           const std::shared_ptr<std::atomic<double>>& progress,
                                                           const std::shared_ptr<std::atomic<bool>>& cancel) {
    using deckboy::engine::RemuxResult;
    std::error_code ec;
    const std::string video = input.workDir + "/picture.mov";
    const std::string wav = input.workDir + "/sound.wav";
    std::string why;
    RemuxResult r = deckboy::engine::reverseIntraVideo(input.source, input.audio ? video : input.dest, input.in,
                                                       input.out, input.bounce, progress.get(), cancel.get(), &why);
    if (r == RemuxResult::Done && input.audio) {
      if (!runFfmpegStep(deckboy::core::planDirectionSound(input, wav), cancel) ||
          !runFfmpegStep(deckboy::core::planDirectionJoin(video, wav, input.dest), cancel) ||
          !fs::exists(fs::u8path(input.dest), ec)) {
        r = cancel->load() ? RemuxResult::Cancelled : RemuxResult::Failed;
      }
    }
    fs::remove(fs::u8path(video), ec);
    fs::remove(fs::u8path(wav), ec);
    if (r != RemuxResult::Done) {
      fs::remove(fs::u8path(input.dest), ec);
      if (r != RemuxResult::Cancelled) {
        std::fprintf(stderr, "direction: no lossless copy of %s (%s); encoding one\n", input.source.c_str(), why.c_str());
      }
    } else {
      std::fprintf(stderr, "direction: lossless copy of %s\n", input.source.c_str());
    }
    return r;
  }

  static bool runDirectionBake(const deckboy::core::DirectionBakeInput& input,
                               const std::shared_ptr<std::atomic<double>>& progress,
                               const std::shared_ptr<std::atomic<bool>>& cancel) {
    const deckboy::core::DirectionBakePlan plan = deckboy::core::planDirectionBake(input);
    if (!plan.problem.empty()) return false;
    std::error_code ec;
    fs::create_directories(fs::u8path(input.workDir), ec);
    switch (runLosslessDirection(input, progress, cancel)) {
      case deckboy::engine::RemuxResult::Done:
        fs::remove(fs::u8path(input.workDir), ec);
        progress->store(1.0);
        return true;
      case deckboy::engine::RemuxResult::Cancelled:
        fs::remove(fs::u8path(input.workDir), ec);
        return false;
      default:
        progress->store(0.0);
        break;   // the encoded copy, below
    }
    {
      std::ofstream list(fs::u8path(plan.listFile), std::ios::binary);
      list << plan.listText;
      if (!list) return false;
    }
    double total = 0.0;
    for (double s : plan.stepSeconds) total += s;
    double done = 0.0;
    bool ok = true;
    for (std::size_t i = 0; i < plan.steps.size() && ok; ++i) {
      // A failed piece shows as a missing copy after the join.
      if (!runFfmpegStep(plan.steps[i], cancel)) ok = false;
      done += plan.stepSeconds[i];
      if (total > 0.0) progress->store(std::clamp(done / total, 0.0, 0.99));
    }
    for (const auto& p : plan.pieces) fs::remove(fs::u8path(p), ec);
    fs::remove(fs::u8path(plan.listFile), ec);
    fs::remove(fs::u8path(input.workDir), ec);
    if (!ok || !fs::exists(fs::u8path(input.dest), ec) || fs::file_size(fs::u8path(input.dest), ec) < 1024) {
      fs::remove(fs::u8path(input.dest), ec);
      return false;
    }
    progress->store(1.0);
    return true;
  }

  // Convert every flagged cue across all decks (used by the Encoder tab).
  int convertAllFlaggedCues() {
    int started = 0;
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      Deck& deck = project_.decks[d];
      for (int c = 0; c < static_cast<int>(deck.cues.size()); ++c) {
        if (cueConvertReason(deck.cues[c]) && !isCueConverting(deck.cues[c].path)) {
          convertCueMedia(d, c);
          ++started;
        }
      }
    }
    if (started == 0) triggerToast("encoder: nothing to convert");
    return started;
  }

  void convertSelectedCueMedia() {
    Deck& deck = focusedDeckMutable();
    auto indices = selectedCueIndices(deck);
    int started = 0;
    for (int idx : indices) {
      if (idx >= 0 && idx < static_cast<int>(deck.cues.size()) &&
          deck.cues[idx].kind == CueKind::Video && !deck.cues[idx].path.empty() &&
          !isCueConverting(deck.cues[idx].path)) {
        convertCueMedia(project_.focusedDeckIndex, idx);
        ++started;
      }
    }
    if (started == 0) {
      triggerToast("convert: select a file cue");
    }
  }

