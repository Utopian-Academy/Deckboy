// ============================================================================
// app_media_convert.ipp — the built-in media converter and its encoders.
//
// Which cues to offer conversion, a still of the current frame, the encoder
// catalog and its settings, HAP and datamosh preparation, the conversion
// queue and its ffmpeg steps. The ASIO playback sink sits among the encoder
// controls, where it has always stood.
//
// Part of class App — included inside the class body by app_cue_mgmt.ipp,
// at the place these functions used to stand. Do NOT compile it separately.
// ============================================================================

  // ── Built-in media converter ─────────────────────────────────────────────
  // Reason a video cue should be offered conversion (unplayable or heavy), or
  // nullopt if it's fine as-is.
  std::optional<std::string> cueConvertReason(const Cue& cue) const {
    if (cue.kind != CueKind::Video) {
      return std::nullopt;  // only file-backed video is a transcode candidate
    }
    if (unreadablePaths_.count(cue.path)) {
      return std::string("unreadable");
    }
    std::string c = cue.videoCodec;
    std::transform(c.begin(), c.end(), c.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (c.find("hevc") != std::string::npos || c.find("h265") != std::string::npos ||
        c.find("av1") != std::string::npos || c.find("prores") != std::string::npos ||
        c.find("dnxhd") != std::string::npos) {
      return std::string("heavy codec (" + cue.videoCodec + ")");
    }
    if (cue.width > 1920 || cue.height > 1080) {
      return std::string("large frame (" + std::to_string(cue.width) + "x" +
                         std::to_string(cue.height) + ")");
    }
    return std::nullopt;
  }

  fs::path convertedMediaDir() const {
    // An explicit destination wins. Without one the output stays beside the
    // show so it travels with it, falling back to stateDir() when no show is
    // open -- never inside a macOS bundle, which the signature seals.
    if (!encoderOverrides_.outputDir.empty()) {
      return fs::path(encoderOverrides_.outputDir);
    }
    fs::path base = (!currentProjectFile_.empty() && currentProjectFile_.has_parent_path())
      ? currentProjectFile_.parent_path()
      : Paths::stateDir();
    return base / "_converted";
  }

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

  // Build the ffmpeg args for a catalog format. Quality and stream handling are
  // per-codec because there is no universal knob: x264/x265 take -crf, NVENC
  // takes -cq, ProRes and DNxHD take profiles, VP9/AV1 want -b:v 0 alongside
  // -crf, and the still/audio formats have to explicitly drop the stream they
  // do not carry or ffmpeg errors out.
  // Which rate-control knob a codec actually accepts. nullptr means the codec
  // is PROFILE-driven (ProRes, DNxHR, HAP, FFV1, QT RLE, PNG) and has no
  // continuous quality axis, so a quality/bitrate override cannot be honoured
  // and must be reported rather than silently dropped.
  static const char* rateFlagForFormat(const std::string& id) {
    if (id == "h264" || id == "h265" || id == "proxy" || id == "datamosh" ||
        id == "vp9" || id == "av1") return "-crf";
    if (id == "h264_gpu" || id == "h265_gpu") return "-cq";
    if (id == "mpeg4" || id == "mjpeg" || id == "datamosh_classic" ||
        id == "datamosh_extreme") return "-qscale:v";
    return nullptr;
  }

  // Map the operator's 0..100 intent onto the codec's own scale. Every one of
  // these is inverted (lower number = better) and they do not share a range,
  // which is exactly why the UI shows an intent rather than a raw number.
  static int mapQualityForFlag(const std::string& id, const char* flag, int q) {
    q = std::clamp(q, 0, 100);
    auto lerp = [q](int worst, int best) {
      return worst + (best - worst) * q / 100;
    };
    if (std::string(flag) == "-qscale:v") return lerp(31, 2);   // MPEG-4 / MJPEG
    if (id == "vp9" || id == "av1")       return lerp(50, 10);  // wider CRF scale
    return lerp(34, 10);                                        // x264/x265/NVENC
  }

  // Drop a flag and its value wherever it appears, so an override replaces the
  // format default instead of sitting next to it. Two rate knobs on one command
  // line is undefined at best and an ffmpeg error at worst.
  static void stripArg(std::vector<std::string>& a, const std::string& flag) {
    for (std::size_t i = 0; i + 1 < a.size();) {
      if (a[i] == flag) a.erase(a.begin() + i, a.begin() + i + 2);
      else ++i;
    }
  }

  static std::vector<std::string> encodeArgsForFormat(const EncoderFormat& fmt,
                                                      const std::string& src,
                                                      const std::string& dst,
                                                      const EncoderOverrides& ov) {
    std::vector<std::string> a {"ffmpeg", "-y", "-i", src};
    const std::string id = fmt.id;
    auto add = [&](std::initializer_list<const char*> more) {
      for (const char* s : more) a.push_back(s);
    };

    if (!fmt.encoder || !*fmt.encoder) {
      add({"-vn"});                       // audio-only target
    } else {
      a.push_back("-c:v");
      a.push_back(fmt.encoder);
      if (id == "h264" || id == "h265")            add({"-preset", "medium", "-crf", "18", "-pix_fmt", "yuv420p"});
      else if (id == "proxy")                      add({"-preset", "veryfast", "-crf", "26", "-vf", "scale=-2:720", "-pix_fmt", "yuv420p"});
      else if (id == "h264_gpu" || id == "h265_gpu") add({"-preset", "p4", "-cq", "21", "-pix_fmt", "yuv420p"});
      else if (id == "prores")                     add({"-profile:v", "3", "-pix_fmt", "yuv422p10le"});
      else if (id == "prores4444")                 add({"-profile:v", "4444", "-pix_fmt", "yuva444p10le"});
      else if (id == "dnxhr")                      add({"-profile:v", "dnxhr_hq", "-pix_fmt", "yuv422p"});
      else if (id == "qtrle")                      add({"-pix_fmt", "argb"});
      else if (id == "vp9")                        add({"-crf", "30", "-b:v", "0", "-pix_fmt", "yuv420p"});
      else if (id == "av1")                        add({"-crf", "30", "-b:v", "0", "-cpu-used", "6", "-pix_fmt", "yuv420p"});
      else if (id == "ffv1")                       add({"-level", "3", "-pix_fmt", "yuv422p"});
      else if (id == "mpeg4")                      add({"-qscale:v", "3", "-bf", "0", "-g", "120", "-pix_fmt", "yuv420p"});
      else if (id == "mjpeg")                      add({"-qscale:v", "3", "-pix_fmt", "yuvj420p"});
      else if (id == "gif")                        add({"-vf", "fps=12,scale=480:-1:flags=lanczos", "-loop", "0"});
      else if (id == "datamosh")
        // Regular keyframes stay in the FILE for seeking; the decoder drops
        // them at playback. -fps_mode cfr keeps this frame-for-frame swappable
        // with the original. The three moshable copies DEINTERLACE frames that
        // are flagged interlaced (yadif deint=interlaced leaves progressive
        // ones alone, one frame out per frame in): a smear dragged across two
        // fields combs.
        add({"-preset", "medium", "-crf", "18", "-bf", "0", "-sc_threshold", "0",
             "-refs", "1", "-g", "120", "-pix_fmt", "yuv420p", "-fps_mode", "cfr",
             "-vf", "yadif=deint=interlaced"});
      else if (id == "datamosh_classic")
        // MPEG-4 ASP has no deblocking to soften the blocks, which is the
        // whole point of this variant.
        add({"-qscale:v", "3", "-bf", "0", "-sc_threshold", "0", "-g", "120",
             "-pix_fmt", "yuv420p", "-fps_mode", "cfr", "-vf", "yadif=deint=interlaced"});
      else if (id == "datamosh_extreme")
        // Two knobs over CLASSIC, both of which the operator can SEE:
        //   -g 24    one keyframe per ~second instead of per five, so a fresh
        //            smear starts constantly rather than occasionally. This is
        //            the setting that makes the effect feel continuous; a long
        //            GOP is why the gentler recipes look like nothing is
        //            happening for seconds at a time.
        //   qscale 8 a coarse quantiser, so residuals are large and blocky and
        //            the drag reads as hard 16x16 chunks.
        // Do NOT push -g higher for "more" effect: the decoder keeps the first
        // keyframe and drops the rest, so a file with only one keyframe has
        // nothing to drop and does not mosh at all.
        add({"-qscale:v", "8", "-bf", "0", "-sc_threshold", "0", "-g", "24",
             "-pix_fmt", "yuv420p", "-fps_mode", "cfr", "-vf", "yadif=deint=interlaced"});
      else if (id == "hap")                        add({"-format", "hap", "-chunks", "4"});
      else if (id == "hap_alpha")                  add({"-format", "hap_alpha", "-chunks", "4"});
      else if (id == "hap_q")                      add({"-format", "hap_q", "-chunks", "4"});
      else if (id == "png_seq")                    add({"-pix_fmt", "rgba"});

      // ---- operator overrides --------------------------------------------
      // Applied AFTER the defaults so an untouched encoder produces byte-for-
      // byte the same command line it always did.
      if (const char* rateFlag = rateFlagForFormat(id)) {
        if (ov.rate == EncoderOverrides::Rate::Quality) {
          for (const char* f : {"-crf", "-cq", "-qscale:v", "-b:v"}) stripArg(a, f);
          a.push_back(rateFlag);
          a.push_back(std::to_string(mapQualityForFlag(id, rateFlag, ov.quality0to100)));
          // VP9/AV1 read -crf as a CAP unless the bitrate is explicitly zeroed,
          // so constant quality needs both.
          if (id == "vp9" || id == "av1") add({"-b:v", "0"});
        } else if (ov.rate == EncoderOverrides::Rate::Bitrate) {
          for (const char* f : {"-crf", "-cq", "-qscale:v", "-b:v"}) stripArg(a, f);
          a.push_back("-b:v");
          a.push_back(std::to_string(std::max(1, ov.videoBitrateKbps)) + "k");
        }
      }
      if (ov.fps > 0.0) {
        a.push_back("-r");
        a.push_back(fmtFloat(ov.fps, 3));
      }
      if (ov.width > 0 && ov.height > 0) {
        // Merge with any filter the format already set (proxy scales, gif builds
        // a palette) rather than replacing it -- a second -vf silently wins and
        // would drop the format's own filtering.
        std::string scale = "scale=" + std::to_string(ov.width) + ":" +
                            std::to_string(ov.height) + ":flags=lanczos";
        std::string existing;
        for (std::size_t i = 0; i + 1 < a.size(); ++i) {
          if (a[i] == "-vf") { existing = a[i + 1]; break; }
        }
        stripArg(a, "-vf");
        a.push_back("-vf");
        // Deinterlacing comes BEFORE any scaling: a scaler mixes the fields.
        const bool deinterlaceFirst = existing.rfind("yadif", 0) == 0;
        a.push_back(existing.empty() ? scale
                    : deinterlaceFirst ? (existing + "," + scale) : (scale + "," + existing));
      }
    }

    if (!fmt.audioEncoder || !*fmt.audioEncoder) {
      add({"-an"});                       // GIF / image sequence carry no audio
    } else {
      a.push_back("-c:a");
      a.push_back(fmt.audioEncoder);
      const std::string ac = fmt.audioEncoder;
      if (ac == "aac" || ac == "libmp3lame" || ac == "libopus") {
        const int kbps = ov.audioBitrateKbps > 0 ? ov.audioBitrateKbps : 192;
        a.push_back("-b:a");
        a.push_back(std::to_string(kbps) + "k");
      }
    }

    if (id == "png_seq") {
      // image2 needs a numbered pattern, not a single filename.
      fs::path stem = fs::path(dst).parent_path() / fs::path(dst).stem();
      a.push_back(stem.string() + "_%05d.png");
      return a;
    }
    if (std::string(fmt.container) == "mp4" || std::string(fmt.container) == "mov") {
      add({"-movflags", "+faststart"});
    }
    a.push_back(dst);
    return a;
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

  // The format matrix. Order is roughly "most likely to least".
  static const std::vector<EncoderFormat>& encoderFormatCatalog() {
    static const std::vector<EncoderFormat> kFormats {
      {"h264", "H.264 / MP4", "libx264", "aac", "mp4", "universal delivery", false},
      {"proxy", "Proxy 720p", "libx264", "aac", "mp4", "fast, for scrubbing", false},
      {"h265", "H.265 / MP4", "libx265", "aac", "mp4", "half the size, fussier playback", false},
      {"h264_gpu", "H.264 (NVENC)", "h264_nvenc", "aac", "mp4", "fast GPU encode", false},
      {"h265_gpu", "H.265 (NVENC)", "hevc_nvenc", "aac", "mp4", "fast GPU encode", false},
      {"prores", "ProRes 422 / MOV", "prores_ks", "pcm_s16le", "mov", "edit + interchange master", false},
      {"prores4444", "ProRes 4444 / MOV", "prores_ks", "pcm_s16le", "mov", "master WITH alpha", true},
      {"dnxhr", "DNxHR / MXF", "dnxhd", "pcm_s16le", "mxf", "Avid + broadcast delivery", false},
      {"qtrle", "QuickTime RLE / MOV", "qtrle", "pcm_s16le", "mov", "lossless alpha, big files", true},
      {"vp9", "VP9 / WebM", "libvpx-vp9", "libopus", "webm", "web delivery", false},
      {"av1", "AV1 / MKV", "libaom-av1", "libopus", "matroska", "smallest, slow to encode", false},
      {"ffv1", "FFV1 / MKV", "ffv1", "flac", "matroska", "lossless archival", false},
      // Three datamosh flavours, weakest to strongest. All are prepared for
      // I-frame dropping at decode; see kDatamoshLook* in types.hpp for why
      // they differ, which is measured rather than stylistic.
      {"datamosh", "Datamosh - subtle (H.264)", "libx264", "aac", "mp4", "gentler; self-heals fast", false},
      {"datamosh_classic", "Datamosh - classic (MPEG-4)", "mpeg4", "libmp3lame", "avi", "the full smeary effect", false},
      {"datamosh_extreme", "Datamosh - extreme (MPEG-4)", "mpeg4", "libmp3lame", "avi", "chunkiest, smears constantly", false},
      {"mpeg4", "MPEG-4 Part 2 / AVI", "mpeg4", "libmp3lame", "avi", "the classic datamosh look", false},
      {"mjpeg", "Motion JPEG / AVI", "mjpeg", "pcm_s16le", "avi", "every frame a keyframe", false},
      {"gif", "Animated GIF", "gif", "", "gif", "no audio, palette limited", false},
      {"png_seq", "PNG sequence", "png", "", "image2", "frames as stills, alpha", true},
      // HAP: GPU-native DXT/BC texture video, the live/VJ standard. ffmpeg
      // DECODES it in most builds but only ENCODES with --enable-libsnappy, so
      // these usually probe as unavailable - which is exactly why availability
      // is probed rather than assumed.
      // WARNING: playing HAP through the ordinary decode path decompresses DXT
      // to RGB on the CPU and is SLOWER than H.264, for much larger files. Do
      // not advertise HAP as fast until the GPU path in
      // docs/HAP_PLAYBACK_PLAN.md exists.
      {"hap", "HAP / MOV", "hap", "pcm_s16le", "mov", "GPU-native, many layers", false},
      {"hap_alpha", "HAP Alpha / MOV", "hap", "pcm_s16le", "mov", "GPU-native WITH alpha", true},
      {"hap_q", "HAP Q / MOV", "hap", "pcm_s16le", "mov", "GPU-native, higher quality", false},
      {"wav", "WAV (audio only)", "", "pcm_s24le", "wav", "audio stem, 24-bit", false},
      {"mp3", "MP3 (audio only)", "", "libmp3lame", "mp3", "audio stem, compressed", false},
    };
    return kFormats;
  }

  // Format id for a per-cue look. Clamps, because the value is serialized and
  // an older or newer show file may carry something outside the range.
  static const char* moshFormatIdForLook(int look) {
    switch (look) {
      case kDatamoshLookSubtle:  return "datamosh";
      case kDatamoshLookExtreme: return "datamosh_extreme";
      default:                   return "datamosh_classic";
    }
  }

  // ---- Encoder override controls -------------------------------------------
  // Does this ffmpeg have the HAP encoder? Probed, not assumed -- suggesting a
  // conversion the machine cannot perform is worse than staying quiet.
  bool encoderHasHapSupport() {
    for (const EncoderFormat& fmt : encoderFormatCatalog()) {
      if (std::string(fmt.id) == "hap") return encoderFormatAvailable(fmt);
    }
    return false;
  }

  // Queue every listed cue for HAP conversion. Uses the datamosh-style prep so
  // the ORIGINAL survives: a show mid-run must not lose its media because a
  // conversion was accepted, and HAP files are large enough that an operator
  // may well want to undo the decision.
  void convertCuesToHap(const std::vector<std::pair<int, int>>& targets) {
    const EncoderPreset savedPreset = encoderPreset_;
    const std::string savedFormat = encoderFormatId_;
    encoderFormatId_ = "hap";
    int queued = 0;
    for (const auto& [deckIndex, cueIndex] : targets) {
      convertCueMedia(deckIndex, cueIndex);
      ++queued;
    }
    encoderPreset_ = savedPreset;
    encoderFormatId_ = savedFormat;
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

  void cycleEncoderRateMode() {
    using Rate = EncoderOverrides::Rate;
    switch (encoderOverrides_.rate) {
      case Rate::Auto:    encoderOverrides_.rate = Rate::Quality; break;
      case Rate::Quality: encoderOverrides_.rate = Rate::Bitrate; break;
      default:            encoderOverrides_.rate = Rate::Auto;    break;
    }
    // Say plainly when the choice cannot reach the selected format, rather than
    // letting the operator set a number that will be discarded.
    const EncoderFormat& fmt = selectedEncoderFormat();
    if (encoderOverrides_.rate != Rate::Auto && !rateFlagForFormat(fmt.id)) {
      triggerToast(std::string(fmt.label) + " is profile-based - rate ignored");
    } else {
      triggerToast(std::string("encoder rate: ") + encoderRateModeLabel());
    }
    playUiSound(UiSoundEffect::Toggle);
  }

  void nudgeEncoderRate(int direction) {
    using Rate = EncoderOverrides::Rate;
    if (encoderOverrides_.rate == Rate::Quality) {
      encoderOverrides_.quality0to100 =
        std::clamp(encoderOverrides_.quality0to100 + direction * 5, 0, 100);
      triggerToast("quality " + std::to_string(encoderOverrides_.quality0to100));
    } else if (encoderOverrides_.rate == Rate::Bitrate) {
      // Step proportionally: 500k steps are meaningless at 50Mbps and far too
      // coarse at 1Mbps.
      const int step = encoderOverrides_.videoBitrateKbps >= 20000 ? 5000
                     : encoderOverrides_.videoBitrateKbps >= 5000  ? 1000
                                                                   : 250;
      encoderOverrides_.videoBitrateKbps =
        std::clamp(encoderOverrides_.videoBitrateKbps + direction * step, 250, 200000);
      triggerToast(std::to_string(encoderOverrides_.videoBitrateKbps) + "k");
    }
  }

  void cycleEncoderFps() {
    // 0 means "keep the source". The rest are the rates a show actually runs
    // at, including the film rates, so nobody has to type 23.976.
    static const double kRates[] = {0.0, 23.976, 24.0, 25.0, 29.97, 30.0, 50.0, 59.94, 60.0};
    const int n = static_cast<int>(sizeof(kRates) / sizeof(kRates[0]));
    int i = 0;
    for (; i < n; ++i) {
      if (std::abs(kRates[i] - encoderOverrides_.fps) < 0.001) break;
    }
    encoderOverrides_.fps = kRates[(i + 1) % n];
    triggerToast("encoder fps: " + encoderFpsLabel());
    playUiSound(UiSoundEffect::Toggle);
  }

  void cycleEncoderSize() {
    static const int kSizes[][2] = {
      {0, 0}, {3840, 2160}, {2560, 1440}, {1920, 1080}, {1280, 720}, {854, 480},
    };
    const int n = static_cast<int>(sizeof(kSizes) / sizeof(kSizes[0]));
    int i = 0;
    for (; i < n; ++i) {
      if (kSizes[i][0] == encoderOverrides_.width &&
          kSizes[i][1] == encoderOverrides_.height) break;
    }
    const int next = (i >= n ? 0 : (i + 1) % n);
    encoderOverrides_.width  = kSizes[next][0];
    encoderOverrides_.height = kSizes[next][1];
    triggerToast("encoder size: " + encoderSizeLabel());
    playUiSound(UiSoundEffect::Toggle);
  }

  void cycleEncoderAudioRate() {
    static const int kRates[] = {0, 96, 128, 192, 256, 320};
    const int n = static_cast<int>(sizeof(kRates) / sizeof(kRates[0]));
    int i = 0;
    for (; i < n; ++i) {
      if (kRates[i] == encoderOverrides_.audioBitrateKbps) break;
    }
    encoderOverrides_.audioBitrateKbps = kRates[(i >= n ? 0 : (i + 1) % n)];
    triggerToast("audio: " + encoderAudioRateLabel());
    playUiSound(UiSoundEffect::Toggle);
  }

  void pickEncoderOutputDir() {
    showFolderDialog([this](std::vector<std::string> chosen) {
      if (chosen.empty() || chosen.front().empty()) return;   // cancelled
      encoderOverrides_.outputDir = chosen.front();
      triggerToast("encoder destination set");
    });
  }

  // ---- Encoder override labels ---------------------------------------------
  // Each returns what is CURRENTLY in force, so a chip reading AUTO or SOURCE
  // is stating a fact rather than offering a choice.
  const char* encoderRateModeLabel() const {
    switch (encoderOverrides_.rate) {
      case EncoderOverrides::Rate::Quality: return "QUALITY";
      case EncoderOverrides::Rate::Bitrate: return "BITRATE";
      default:                              return "AUTO";
    }
  }

  std::string encoderFpsLabel() const {
    if (encoderOverrides_.fps <= 0.0) return "SOURCE";
    return fmtFloat(encoderOverrides_.fps, 3);
  }

  std::string encoderSizeLabel() const {
    if (encoderOverrides_.width <= 0 || encoderOverrides_.height <= 0) return "SOURCE";
    return std::to_string(encoderOverrides_.width) + "x" +
           std::to_string(encoderOverrides_.height);
  }

  std::string encoderAudioRateLabel() const {
    if (encoderOverrides_.audioBitrateKbps <= 0) return "DEFAULT";
    return std::to_string(encoderOverrides_.audioBitrateKbps) + "k";
  }

  static const char* moshLookLabelFor(int look) {
    switch (look) {
      case kDatamoshLookSubtle:  return "SUBTLE";
      case kDatamoshLookExtreme: return "EXTREME";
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
    if (encoderFormatId_ == "datamosh" || encoderFormatId_ == "datamosh_classic") {
      encoderFormatId_ = activeMoshFormatId();
    }
    triggerToast(moshClassicLook_ ? "datamosh: classic, full effect (MPEG-4)"
                                  : "datamosh: subtle, self-heals (H.264)");
    playUiSound(UiSoundEffect::Toggle);
  }

  // Attempts for a queued job. The datamosh preset resolves through the
  // SMOOTH/CHUNKY toggle rather than a fixed recipe, so the chip and the encode
  // can never disagree.
  // What the queue actually runs. Resolves the FORMAT, always -- there is no
  // second path that can quietly ignore it.
  std::vector<std::vector<std::string>> attemptsForJob(const std::string& formatId,
                                                       const std::string& src,
                                                       const std::string& dst) {
    const EncoderFormat* fmt = encoderFormatById(formatId);
    if (!fmt) {
      fmt = encoderFormatById("h264");
    }
    if (!fmt) {
      return {};
    }
    if (std::string(fmt->id) == "h264_gpu") {
      // The one format with a fallback: NVENC first for speed, libx264 if the
      // machine has no NVIDIA encoder.
      const EncoderFormat* cpu = encoderFormatById("h264");
      std::vector<std::vector<std::string>> attempts {
        encodeArgsForFormat(*fmt, src, dst, encoderOverrides_)};
      if (cpu) {
        attempts.push_back(encodeArgsForFormat(*cpu, src, dst, encoderOverrides_));
      }
      return attempts;
    }
    return { encodeArgsForFormat(*fmt, src, dst, encoderOverrides_) };
  }

  // Mastering codecs are enormous - ProRes 422 measured ~167 MB for 3 seconds,
  // QuickTime RLE ~424 MB. Queueing one across a big playlist fills a drive,
  // and the operator finds out when the disk dies mid-show rather than now.
  static bool formatIsMastering(const std::string& id) {
    return id == "prores" || id == "prores4444" || id == "dnxhr" ||
           id == "qtrle"  || id == "ffv1"       || id == "png_seq";
  }

  void warnIfBulkMasteringEncode(int queuedCount) {
    if (queuedCount < 5 || !formatIsMastering(encoderFormatId_)) {
      return;
    }
    triggerToast(std::to_string(queuedCount) + " cues to " +
                 selectedEncoderFormat().label + " - check free disk space");
    playUiSound(UiSoundEffect::Error);
  }

  const EncoderFormat* encoderFormatById(const std::string& id) {
    for (const EncoderFormat& f : encoderFormatCatalog()) {
      if (id == f.id) return &f;
    }
    return nullptr;
  }

  const EncoderFormat& selectedEncoderFormat() {
    if (const EncoderFormat* f = encoderFormatById(encoderFormatId_)) return *f;
    return encoderFormatCatalog().front();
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
    encoderFormatId_ = f->id;
    triggerToast(std::string("format: ") + f->label);
    playUiSound(UiSoundEffect::Toggle);
    return true;
  }

  // Presets are named entry points into the format matrix, not a parallel
  // system. Selecting one selects a format, so there is exactly ONE thing that
  // decides what the encoder runs. They used to be independent, which made the
  // whole format picker a dead control: ENCODEFORMAT set a value nothing read,
  // and every job silently encoded H.264 regardless.
  const char* formatIdForPreset(EncoderPreset preset) const {
    switch (preset) {
      case EncoderPreset::Proxy:            return "proxy";
      case EncoderPreset::MatchSource:      return "h264";
      case EncoderPreset::DatamoshFriendly: return activeMoshFormatId();
      case EncoderPreset::DeliveryH264:
      default:                              return "h264_gpu";
    }
  }

  void setEncoderPreset(EncoderPreset preset) {
    encoderPreset_ = preset;
    encoderFormatId_ = formatIdForPreset(preset);
    triggerToast(std::string("encode preset: ") + encoderPresetLabel(preset));
    playUiSound(UiSoundEffect::Toggle);
  }

  static const char* encoderPresetLabel(EncoderPreset preset) {
    switch (preset) {
      case EncoderPreset::Proxy:            return "PROXY 720p";
      case EncoderPreset::MatchSource:      return "MATCH SOURCE";
      case EncoderPreset::DatamoshFriendly: return "DATAMOSH";
      case EncoderPreset::DeliveryH264:
      default:                              return "DELIVERY H.264";
    }
  }

  static bool presetKeepsOriginal(EncoderPreset preset) {
    return preset == EncoderPreset::DatamoshFriendly;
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

  // Queue a datamosh prep for one cue WITHOUT disturbing the operator's
  // selected encoder format. The toggle drives this, so it must not silently
  // repoint the Encoder tab at DATAMOSH for the next manual convert.
  void queueDatamoshPrepForCue(int deckIndex, int cueIndex) {
    // The recipe comes from the CUE, not the Encoder tab's chip: this prep is
    // for this clip's look and must survive a save/reload.
    int look = kDatamoshLookClassic;
    if (deckIndex >= 0 && deckIndex < static_cast<int>(project_.decks.size())) {
      const Deck& deck = project_.decks[deckIndex];
      if (cueIndex >= 0 && cueIndex < static_cast<int>(deck.cues.size())) {
        look = deck.cues[cueIndex].datamoshLook;
      }
    }
    const EncoderPreset savedPreset = encoderPreset_;
    const std::string savedFormat = encoderFormatId_;
    encoderPreset_ = EncoderPreset::DatamoshFriendly;
    encoderFormatId_ = moshFormatIdForLook(look);
    convertCueMedia(deckIndex, cueIndex);
    encoderPreset_ = savedPreset;
    encoderFormatId_ = savedFormat;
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

  void convertCueMedia(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return;
    }
    Cue& cue = deck.cues[cueIndex];
    if (cue.path.empty() || cue.kind != CueKind::Video || isCueConverting(cue.path)) {
      return;
    }
    std::error_code ec;
    fs::path src(cue.path);
    fs::path outDir = convertedMediaDir();
    fs::create_directories(outDir, ec);
    // Extension comes from the SELECTED FORMAT, not a hardcoded ".mp4" -- HAP
    // and ProRes need .mov, VP9 .webm, FFV1 .mkv, and writing them all as .mp4
    // produced files ffmpeg would refuse or mislabel.
    const EncoderFormat& chosen = selectedEncoderFormat();
    std::string container = chosen.container;
    if (container == "matroska") container = "mkv";
    if (container == "image2")   container = "png";
    const std::string suffix = presetKeepsOriginal(encoderPreset_)
                                 ? ("_mosh." + container)
                                 : ("." + container);
    fs::path dst = outDir / (src.stem().string() + suffix);
    if (fs::exists(dst, ec) && fs::equivalent(dst, src, ec)) {
      dst = outDir / (src.stem().string() + "_conv.mp4");
    }
    std::string srcStr = src.string();
    std::string dstStr = dst.string();
    ConversionJob job;
    job.deckIndex = deckIndex;
    job.sourcePath = cue.path;
    job.destPath = dstStr;
    job.label = cue.name.empty() ? src.filename().string() : cue.name;
    job.progress = std::make_shared<std::atomic<double>>(-1.0);
    job.cancel = std::make_shared<std::atomic<bool>>(false);
    job.sourceSeconds = cue.duration > 0.0 ? cue.duration : 0.0;
    job.state = ConversionState::Queued;
    job.preset = encoderPreset_;
    job.keepsOriginal = presetKeepsOriginal(encoderPreset_);
    job.formatId = encoderFormatId_;
    conversionJobs_.push_back(std::move(job));
    triggerToast("queued " + src.filename().string());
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
      startConversionJob(i);
      ++running;
    }
  }

  static bool formatIsDatamosh(const std::string& id) {
    return id == "datamosh" || id == "datamosh_classic" || id == "datamosh_extreme";
  }

  // A MOSH NEEDS A KEYFRAME AT EVERY CUT. Playback withholds keyframes, so a
  // cut smears only where the moshable copy HAS one -- and the encoders' own
  // scene detection keeps one at some cuts and codes the rest as frames that
  // repair themselves: 6 of the 11 cuts on the Datamosh lesson's reel smeared,
  // the other 5 cut clean (James 2026-11-15: "the moshing in v2 is
  // inconsistent. this is meant to be a showcase"). So the cuts are found
  // first, and the encode puts a keyframe on each.
  //
  // A cut is a frame whose scene-change score (ffmpeg's select filter: how far
  // the picture is from the one before, 0 to 1) is over 0.20, at least 0.15 s
  // after the last. Measured on both lesson reels: every hard cut scored 0.21
  // to 0.87; the only other frames over 0.20 were a cut's second frame, which
  // the spacing drops. Run 160 px wide, so it costs about one decode.
  // Returns "t1,t2,..." in seconds for -force_key_frames; empty when there are
  // none, ffmpeg cannot run, or the job is cancelled.
  static std::string findHardCuts(const std::string& src, const std::shared_ptr<std::atomic<bool>>& cancel) {
    std::vector<std::string> args {"ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-i", src,
                                   "-an", "-sn", "-dn",
                                   "-vf", "scale=160:-2,select=gt(scene\\,0.20),metadata=print:file=-",
                                   "-f", "null", "-"};
    ChildProcess proc;
    if (!spawnPipeProcess(proc, args)) return {};
    std::string cuts, pending;
    std::array<char, 4096> chunk {};
    double last = -1.0;
    int count = 0;
    while (true) {
      if (cancel->load()) {
        proc.stop();
        return {};
      }
      const int n = readSome(proc.readFd, chunk.data(), chunk.size());
      if (n <= 0) break;
      pending.append(chunk.data(), static_cast<std::size_t>(n));
      std::size_t nl;
      while ((nl = pending.find('\n')) != std::string::npos) {
        const std::string line = pending.substr(0, nl);
        pending.erase(0, nl + 1);
        const std::size_t at = line.find("pts_time:");
        if (line.rfind("frame:", 0) != 0 || at == std::string::npos) continue;
        const double t = deckboy::core::utils::finiteAtofD(line.c_str() + at + 9);
        // Not the opening frame (a keyframe anyway), not a cut's second
        // frame, and a ceiling so the command line stays well inside 32 KB.
        if (t < 0.05 || (last >= 0.0 && t - last < 0.15) || count >= 2000) continue;
        // -force_key_frames keys the first frame AT OR AFTER the time, so the
        // time goes in a millisecond early: "%.3f" rounded 11.416667 up to
        // 11.417 and keyed the frame after the cut, which then did not smear.
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.4f", std::max(0.0, t - 0.001));
        if (!cuts.empty()) cuts += ',';
        cuts += buf;
        last = t;
        ++count;
      }
    }
    proc.stop();
    return cuts;
  }

  // Takes an index rather than a reference: ConversionJob is declared further
  // down the class body than this include, so it cannot name the type in a
  // parameter list (function bodies are fine - they are a complete-class
  // context, parameter types are not).
  void startConversionJob(std::size_t index) {
    auto& job = conversionJobs_[index];
    const std::string srcStr = job.sourcePath;
    const std::string dstStr = job.destPath;
    auto progress = job.progress;
    auto cancel = job.cancel;
    const double totalSeconds = job.sourceSeconds;
    if (job.direction != 0) {
      job.state = ConversionState::Running;
      job.future = std::async(std::launch::async, [input = job.directionInput, progress, cancel]() -> bool {
        return runDirectionBake(input, progress, cancel);
      });
      return;
    }
    if (job.upscale) {
      job.state = ConversionState::Running;
      job.future = std::async(std::launch::async, [input = job.upscaleInput, progress, cancel]() -> bool {
        return runUpscale(input, progress, cancel);
      });
      return;
    }
    const auto attempts = attemptsForJob(job.formatId, srcStr, dstStr);
    const bool moshCuts = formatIsDatamosh(job.formatId);
    job.state = ConversionState::Running;
    job.future = std::async(std::launch::async,
                            [srcStr, dstStr, progress, cancel, totalSeconds, attempts, moshCuts]() -> bool {
      auto produced = [&]() {
        std::error_code e;
        return fs::exists(dstStr, e) && fs::file_size(dstStr, e) > 1024;
      };
      // Run one encode, streaming ffmpeg's own progress report back into the
      // shared counter. `-progress pipe:1` emits key=value lines on stdout; the
      // one that matters is out_time_us, which divided by the probed duration
      // is the fraction encoded. Without a duration there is nothing to divide
      // by, so the job stays indeterminate and the UI spins instead.
      auto runEncode = [&](std::vector<std::string> args) {
        args.insert(args.begin() + 1, "-nostdin");
        args.insert(args.end() - 1, "-progress");
        args.insert(args.end() - 1, "pipe:1");
        ChildProcess proc;
        if (!spawnPipeProcess(proc, args)) {
          return;
        }
        std::string pending;
        std::array<char, 4096> chunk {};
        while (true) {
          if (cancel->load()) {
            proc.stop();
            std::error_code ce;
            fs::remove(dstStr, ce);  // a half-written file is not a usable cue
            return;
          }
          int n = readSome(proc.readFd, chunk.data(), chunk.size());
          if (n <= 0) {
            break;  // ffmpeg closed stdout — it has exited or is about to
          }
          pending.append(chunk.data(), static_cast<size_t>(n));
          size_t nl;
          while ((nl = pending.find('\n')) != std::string::npos) {
            std::string line = trim(pending.substr(0, nl));
            pending.erase(0, nl + 1);
            if (totalSeconds <= 0.0 || line.rfind("out_time_us=", 0) != 0) {
              continue;
            }
            double us = deckboy::core::utils::finiteAtofD(line.c_str() + 12);
            if (us >= 0.0) {
              progress->store(std::clamp((us / 1000000.0) / totalSeconds, 0.0, 1.0));
            }
          }
        }
        proc.stop();
      };

      // A datamosh copy gets a keyframe on every hard cut (findHardCuts). The
      // periodic ones stay, so a clip with no cuts still moshes.
      std::vector<std::vector<std::string>> runs = attempts;
      if (moshCuts) {
        progress->store(-1.0);
        const std::string cuts = findHardCuts(srcStr, cancel);
        if (cancel->load()) {
          return false;
        }
        if (!cuts.empty()) {
          for (auto& args : runs) {
            args.insert(args.end() - 1, "-force_key_frames");
            args.insert(args.end() - 1, cuts);
          }
        }
      }

      // Try each attempt for this preset in turn; keep the first that lands.
      for (std::size_t a = 0; a < runs.size(); ++a) {
        if (a > 0) {
          progress->store(-1.0);   // a fallback restarts from zero
        }
        runEncode(runs[a]);
        if (cancel->load()) {
          return false;
        }
        if (produced()) {
          progress->store(1.0);
          return true;
        }
      }
      return false;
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
    if (started == 0) {
      triggerToast("encoder: nothing to convert");
    } else {
      warnIfBulkMasteringEncode(started);
    }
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

