// ============================================================================
// app_encoder_page.ipp — the media encoder as the operator meets it.
//
// Settings > Encoder, and the services behind it: the settings and presets
// kept on this computer, the trial that shows a clip before and after, the
// test of what this computer plays, watch folders, what happened to each job,
// and a cue changing to its new file and back.
//
// What a job becomes is decided in core/media_encode.hpp and run by
// core/media_encode_run.cpp; the queue itself is in app_media_convert.ipp.
//
// Part of class App — included inside the class body by app_media_convert.ipp.
// Do NOT compile it separately.
// ============================================================================

  // ── What is kept on this computer ────────────────────────────────────────
  //
  // Not in the show: how you like files made goes with the desk. One line a
  // thing, in the state folder. A preset made by a newer Deckboy still reads
  // (deckboy::encode::fromText skips what it does not know).
  struct EncoderPresetRow {
    std::string name;
    deckboy::encode::Settings settings;
  };
  struct EncoderWatch {
    std::string folder;
    deckboy::encode::Settings settings;
    std::unique_ptr<deckboy::core::WatchFolder> watch;
    std::future<std::vector<std::string>> seeding;   // what was converted before, being listed
  };
  // One finished or failed job, until CLEAR.
  struct EncoderDone {
    std::string label, sourceFile, sourcePath, dest;
    int deckIndex = -1;
    bool inShow = false, ok = false;
    std::string line;   // in the operator's language, made once
    std::string reason; // the English one, for STATUS ENCODER
    deckboy::encode::Settings settings;
    double plays = 0.0; // how many times faster than real time the copy decodes here; 0 when not timed
    // The cues it is for, and where they stand.
    std::vector<std::string> cueIds;
    enum class Use { None, Waiting, Switched, Original } use = Use::None;
  };
  struct PlayTest {
    double seconds = 0.0;
    double speed = 0.0;
    bool done = false, toast = false;
    std::string name, file;
  };

  std::vector<EncoderPresetRow> encoderPresets_;
  std::vector<EncoderWatch> encoderWatches_;
  std::vector<EncoderDone> encoderDone_;                                  // newest first
  std::vector<std::string> encoderFiles_;                                 // added to convert, not in the show
  std::map<std::string, deckboy::encode::Settings> encoderOwnSettings_;   // a clip's own, by its file
  // What a trial found, by the clip and its settings.
  struct EncoderMeasured {
    std::uint64_t bytes = 0;
    double seconds = 0.0;
    std::optional<deckboy::encode::Settings> settledOn;   // what plays smoothly here, when that was timed
    double plays = 0.0;
  };
  std::map<std::string, EncoderMeasured> encoderMeasured_;
  // Whether a deck plays, for the workers: a timing beside a show means nothing.
  std::shared_ptr<std::atomic<bool>> encoderDeskPlays_ = std::make_shared<std::atomic<bool>>(false);
  std::shared_ptr<std::atomic<bool>> encoderDeskReads_ = std::make_shared<std::atomic<bool>>(false);
  Uint64 encoderReadsSince_ = 0;
  std::map<std::string, double> encoderPace_;   // seconds of work for a megapixel, by format: what jobs took
  std::map<std::string, PlayTest> playTests_;
  std::future<double> playTestRun_;
  std::string playTestPath_;
  std::shared_ptr<std::atomic<bool>> playTestCancel_;

  static fs::path encoderSettingsFile() { return Paths::stateDir() / "encoder-settings.deckboy"; }

  void loadEncoderSettings() {
    std::ifstream in(encoderSettingsFile(), std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      const std::vector<std::string> f = splitTabbed(line);
      if (f.size() >= 2 && f[0] == "settings") {
        encoderSettings_ = deckboy::encode::fromText(unescapeField(f[1]));
      } else if (f.size() >= 3 && f[0] == "preset") {
        encoderPresets_.push_back({unescapeField(f[1]), deckboy::encode::fromText(unescapeField(f[2]))});
      } else if (f.size() >= 3 && f[0] == "watch") {
        addEncoderWatch(unescapeField(f[1]), deckboy::encode::fromText(unescapeField(f[2])));
      }
    }
  }

  static std::vector<std::string> splitTabbed(const std::string& line) {
    std::vector<std::string> out {""};
    for (const char c : line) {
      if (c == '\t') out.emplace_back();
      else out.back() += c;
    }
    return out;
  }

  void saveEncoderSettings() {
    std::error_code ec;
    fs::create_directories(encoderSettingsFile().parent_path(), ec);
    fs::path temp = encoderSettingsFile();
    temp += ".tmp";
    {
      std::ofstream out(temp, std::ios::binary | std::ios::trunc);
      out << "# Deckboy's encoder on this computer: the settings, your presets, the watched folders.\n";
      out << "settings\t" << escapeField(deckboy::encode::toText(encoderSettings_)) << '\n';
      for (const auto& p : encoderPresets_) {
        out << "preset\t" << escapeField(p.name) << '\t' << escapeField(deckboy::encode::toText(p.settings)) << '\n';
      }
      for (const auto& w : encoderWatches_) {
        out << "watch\t" << escapeField(w.folder) << '\t' << escapeField(deckboy::encode::toText(w.settings)) << '\n';
      }
      out.close();
      if (!out) {
        triggerToast("the encoder's settings could not be saved", ToastKind::Warning, kToastReadableMs);
        return;
      }
    }
    renameProjectWithRetry(temp, encoderSettingsFile(), false);
  }

  // The settings a clip will be made with: its own when it has them.
  const deckboy::encode::Settings& encoderSettingsFor(const std::string& file) const {
    const auto own = encoderOwnSettings_.find(file);
    return own != encoderOwnSettings_.end() ? own->second : encoderSettings_;
  }

  static std::string encoderMeasureKey(const std::string& file, const deckboy::encode::Settings& settings) {
    deckboy::encode::Settings s = settings;
    s.outputDir.clear();
    s.after = deckboy::encode::After::File;
    return file + "|" + deckboy::encode::toText(s);
  }

  static std::string sayPhrase(const deckboy::encode::Phrase& p) {
    if (p.values.empty()) return deckboy::core::i18n::translate(p.text);
    return deckboy::core::i18n::format(p.text, p.values);
  }

  static std::string encoderBytes(std::uint64_t bytes) {
    char buf[32];
    const double b = static_cast<double>(bytes);
    if (b >= 1e10) std::snprintf(buf, sizeof(buf), "%.0f GB", b / 1e9);
    else if (b >= 1e9) std::snprintf(buf, sizeof(buf), "%.1f GB", b / 1e9);
    else if (b >= 1e7) std::snprintf(buf, sizeof(buf), "%.0f MB", b / 1e6);
    else if (b >= 1e6) std::snprintf(buf, sizeof(buf), "%.1f MB", b / 1e6);
    else std::snprintf(buf, sizeof(buf), "%.0f KB", std::max(1.0, b / 1e3));
    return buf;
  }

  // 0:42, 12:05, 1:03:20. A length of work, so no tenths.
  static std::string encoderClock(double seconds) {
    const long long s = std::llround(std::max(0.0, seconds));
    char buf[32];
    if (s >= 3600) std::snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
    else std::snprintf(buf, sizeof(buf), "%lld:%02lld", s / 60, s % 60);
    return buf;
  }

  // What the rest of the world calls ffmpeg's names; anything else as it is.
  static std::string encoderCodecName(const std::string& codec) {
    static const std::map<std::string, std::string> kNames {
      {"hevc", "H.265"}, {"h264", "H.264"}, {"mpeg2video", "MPEG-2"}, {"mpeg1video", "MPEG-1"}, {"mpeg4", "MPEG-4"},
      {"prores", "ProRes"}, {"dnxhd", "DNxHR"}, {"av1", "AV1"}, {"vp9", "VP9"}, {"vp8", "VP8"}, {"hap", "HAP"},
      {"mjpeg", "MJPEG"}, {"qtrle", "Animation"}, {"ffv1", "FFV1"}, {"rawvideo", "RGB"}, {"gif", "GIF"}, {"wmv3", "WMV"},
    };
    const auto it = kNames.find(toLower(codec));
    return it != kNames.end() ? it->second : codec;
  }

  // 25, 29.97, 59.94
  static std::string encoderFps(double fps) {
    return fmtFloat(static_cast<float>(fps), std::abs(fps - std::round(fps)) < 0.005 ? 0 : 2);
  }

  // "3840x2160  H.265  25 fps  10-bit HDR"
  static std::string encoderFactsLine(int w, int h, const std::string& codec, double fps, int bits, bool hdr, bool alpha) {
    std::string t = std::to_string(w) + "x" + std::to_string(h);
    if (!codec.empty()) t += "  " + encoderCodecName(codec);
    if (fps > 0.0) t += "  " + encoderFps(fps) + " fps";
    if (bits > 8) t += "  " + std::to_string(bits) + "-bit";
    if (hdr) t += " HDR";
    if (alpha) t += "  alpha";
    return t;
  }

  // ── How long ──────────────────────────────────────────────────────────────

  // Seconds a job still needs; below 0 when nothing says. A running one goes
  // by what it has done, a waiting one by a trial of it, or by what the same
  // format has taken on this computer.
  double encoderSecondsLeft(std::size_t index) const {
    if (index >= conversionJobs_.size()) return -1.0;
    const auto& job = conversionJobs_[index];
    const double done = job.progress ? job.progress->load() : -1.0;
    if (job.state == ConversionState::Running && done > 0.02) {
      const double spent = static_cast<double>(SDL_GetTicks() - job.startedAt) / 1000.0;
      return spent * (1.0 - done) / done;
    }
    if (job.direction != 0 || job.upscale) return -1.0;
    const auto seen = encoderMeasured_.find(encoderMeasureKey(job.sourceFile, job.settings));
    if (seen != encoderMeasured_.end() && seen->second.seconds > 0.0) return seen->second.seconds;
    const auto pace = encoderPace_.find(job.settings.goal + "/" + job.settings.formatId);
    return pace != encoderPace_.end() && job.megapixels > 0.0 ? pace->second * job.megapixels : -1.0;
  }

  // The whole queue's; below 0 when any part of it is unknown.
  double encoderQueueSecondsLeft() const {
    double total = 0.0;
    for (std::size_t i = 0; i < conversionJobs_.size(); ++i) {
      if (conversionJobs_[i].held) continue;
      const double left = encoderSecondsLeft(i);
      if (left < 0.0) return -1.0;
      total += left;
    }
    return conversionJobs_.empty() ? -1.0 : total;
  }

  // ── When a job ends ───────────────────────────────────────────────────────

  Cue* cueById(const std::string& id, int* deckOut = nullptr, int* cueOut = nullptr) {
    for (std::size_t d = 0; d < project_.decks.size(); ++d) {
      for (std::size_t c = 0; c < project_.decks[d].cues.size(); ++c) {
        if (project_.decks[d].cues[c].id != id) continue;
        if (deckOut) *deckOut = static_cast<int>(d);
        if (cueOut) *cueOut = static_cast<int>(c);
        return &project_.decks[d].cues[c];
      }
    }
    return nullptr;
  }

  bool cueIsOnAir(int deckIndex, int cueIndex) {
    bool on = false;
    forEachEngineOnCue(deckIndex, cueIndex, [&on](MediaEngine& engine) {
      if (engine.state() != TransportState::Stopped) on = true;
    });
    return on;
  }

  // Point a cue at another file of the same clip. Its trim, look, sound and
  // everything else stay: only the media is read again.
  void setCueFile(int deckIndex, Cue& cue, const std::string& path) {
    cue.path = path;
    cue.width = 0;
    cue.height = 0;   // which is what asks for the probe's answer
    PendingProbe probe;
    probe.deckKey = project_.decks[deckIndex].runtimeKey;
    probe.path = path;
    probe.future = std::async(std::launch::async, [path]() { return probeCue(fs::path(path)); });
    probeFutures_.push_back(std::move(probe));
    previewCueKey_.clear();   // a Preview window holding this cue opens the new file
    markProjectDirty();
  }

  // The job at `index` has ended: what it made, or why it did not, goes on the
  // page, and the cues it was for take it.
  void finishConversion(std::size_t index) {
    using deckboy::encode::After;
    auto& job = conversionJobs_[index];
    const deckboy::encode::EncodeResult r = job.result ? *job.result : deckboy::encode::EncodeResult {};
    if (r.cancelled) return;
    EncoderDone done;
    done.label = job.label;
    done.sourceFile = job.sourceFile;
    done.sourcePath = job.sourcePath;
    done.deckIndex = job.deckIndex;
    done.inShow = job.inShow;
    done.settings = job.settings;
    done.ok = r.ok;
    done.dest = r.dest;
    if (!r.ok) {
      const std::string why = sayPhrase(r.reason.empty() ? deckboy::encode::phrase("ffmpeg stopped without saying why") : r.reason);
      done.reason = r.reason.english();
      done.line = r.thrownAway ? deckboy::core::i18n::format("The copy was thrown away: {1}", {why}) : why;
      triggerToastTranslated(deckboy::core::i18n::format("{1} was not converted: {2}", {job.label, why}), ToastKind::Warning,
                             kToastReadableMs);
      showLog("ENCODER", job.label + ": " + done.reason);
      encoderDone_.insert(encoderDone_.begin(), std::move(done));
      showEncoderResults();
      return;
    }
    const EncoderFormat* format = encoderFormatById(r.plan.formatId);
    done.line = deckboy::core::i18n::format("{1} by {2}, {3} to {4}, checked", {format ? format->label : r.plan.formatId,
                                            deckboy::encode::encoderName(r.encoder), encoderBytes(r.source.bytes), encoderBytes(r.bytes)});
    done.plays = r.plays;
    if (r.plays > 0.0) done.line += "; " + deckboy::core::i18n::format("plays at {1}x here", {fmtFloat(r.plays, 1)});
    if (job.megapixels > 0.0) encoderPace_[job.settings.goal + "/" + job.settings.formatId] = r.tookSeconds / job.megapixels;
    showLog("ENCODER", job.label + " -> " + r.dest + " (" + r.encoder + ")");
    if (!job.keepsOriginal) unreadablePaths_.erase(job.sourcePath);

    if (job.keepsOriginal) {
      // Datamosh: the prepared copy sits beside the original; the cue's own
      // toggle swaps between them.
      for (auto& deck : project_.decks) {
        for (auto& cue : deck.cues) {
          if (cue.path == job.sourcePath) cue.moshPath = r.dest;
        }
      }
      markProjectDirty();
    } else if (job.settings.after == After::Add) {
      addConvertedCue(done);
    } else if (job.settings.after == After::Switch && job.inShow && format && format->replaces) {
      for (const auto& deck : project_.decks) {
        for (const auto& cue : deck.cues) {
          if (cue.path == job.sourcePath && cue.kind == CueKind::Video) done.cueIds.push_back(cue.id);
        }
      }
      if (!done.cueIds.empty()) done.use = EncoderDone::Use::Waiting;
    }
    triggerToastTranslated(deckboy::core::i18n::format("{1} is ready and checked", {fs::path(r.dest).filename().string()}));
    encoderDone_.insert(encoderDone_.begin(), std::move(done));
    if (encoderDone_.size() > 200) encoderDone_.pop_back();
    showEncoderResults();
    serviceCueSwitches();
  }

  // The last job has ended and the page is open: it turns to what came of them.
  void showEncoderResults() {
    if (conversionJobs_.size() > 1 || encoderList_ != EncoderList::Queue || SDL_GetTicks() - encoderPageDrawnAt_ > 1000) return;
    encoderList_ = EncoderList::Done;
    encoderListChosen_ = true;
    encoderScroll_ = 0;
  }

  // A NEW CUE FOR THE COPY, right after the one it was made from and with all
  // of its settings; a file that was not in the show goes into the playlist
  // being looked at.
  void addConvertedCue(EncoderDone& done) {
    for (std::size_t d = 0; done.inShow && d < project_.decks.size(); ++d) {
      Deck& deck = project_.decks[d];
      for (std::size_t c = 0; c < deck.cues.size(); ++c) {
        if (deck.cues[c].path != done.sourcePath) continue;
        pushUndoSnapshot();
        Cue copy = deck.cues[c];
        copy.id.clear();   // normalizeProject gives it its own
        copy.name = deckboy::core::i18n::format("{1} (converted)", {done.label});
        copy.moshPath.clear();
        copy.directionPath.clear();
        copy.directionKey.clear();
        copy.originalPath.clear();
        const int at = static_cast<int>(c) + 1;
        deck.cues.insert(deck.cues.begin() + at, std::move(copy));
        remapDeckCueIndices(static_cast<int>(d), [at](int index) { return index >= at ? index + 1 : index; });
        normalizeProject(project_);
        setCueFile(static_cast<int>(d), project_.decks[d].cues[static_cast<std::size_t>(at)], done.dest);
        return;
      }
    }
    pushUndoSnapshot();
    importPaths({done.dest});
  }

  // CUES CHANGE FILE ONLY OFF AIR. A clip that finishes converting while it is
  // playing goes on playing; the cue changes the moment it leaves the air.
  void serviceCueSwitches() {
    bool snapshot = false;
    for (auto& done : encoderDone_) {
      if (done.use != EncoderDone::Use::Waiting) continue;
      bool waiting = false, any = false;
      for (const auto& id : done.cueIds) {
        int d = -1, c = -1;
        Cue* cue = cueById(id, &d, &c);
        if (!cue || cue->path != done.sourcePath) continue;   // deleted, or given another file meanwhile
        any = true;
        if (cueIsOnAir(d, c)) {
          waiting = true;
          continue;
        }
        if (!snapshot) {
          pushUndoSnapshot();
          snapshot = true;
          cue = cueById(id, &d, &c);
          if (!cue) continue;
        }
        if (cue->originalPath.empty()) cue->originalPath = cue->path;
        setCueFile(d, *cue, done.dest);
      }
      if (!waiting) done.use = any ? EncoderDone::Use::Switched : EncoderDone::Use::None;
    }
  }

  // THE WAY BACK, and forward again: `original` true gives the cue its first
  // file, false the converted one. On air it waits its turn like the switch.
  // Empty when it will be done, else why not. The file is asked for first, and
  // not by this thread: the switch follows on the tick after the answer, which
  // on a drive that is there is the next one (serviceWaysBack).
  std::string useOriginalFile(const std::string& cueId) {
    int d = -1, c = -1;
    Cue* cue = cueById(cueId, &d, &c);
    if (!cue || cue->originalPath.empty()) return "this cue plays its original file";
    if (cueIsOnAir(d, c)) return "the cue is on air: try again when it has stopped";
    switch (fileLook_.look(cue->originalPath, nowSeconds())) {
      case FileLook::Answer::Gone: return "the original file is not there any more";
      case FileLook::Answer::Silent: return "the drive stopped answering";
      case FileLook::Answer::Waiting:
        if (std::none_of(waysBack_.begin(), waysBack_.end(), [&](const std::string& id) { return id == cueId; })) waysBack_.push_back(cueId);
        return {};
      case FileLook::Answer::There: break;
    }
    pushUndoSnapshot();
    cue = cueById(cueId, &d, &c);
    const std::string original = cue->originalPath, copy = cue->path;
    cue->originalPath.clear();
    setCueFile(d, *cue, original);
    for (auto& done : encoderDone_) {
      if (done.dest == copy && std::find(done.cueIds.begin(), done.cueIds.end(), cueId) != done.cueIds.end()) {
        done.use = EncoderDone::Use::Original;
      }
    }
    triggerToast("back to the original file; the copy is kept");
    return {};
  }

  std::vector<std::string> waysBack_;   // cues whose first file has been asked for
  void serviceWaysBack() {
    const std::vector<std::string> waiting = std::exchange(waysBack_, {});
    for (const auto& id : waiting) {
      if (const std::string why = useOriginalFile(id); !why.empty()) triggerToast(why, ToastKind::Warning, kToastReadableMs);
    }
  }

  // One tap on a result's row: every cue it changed goes back, or forward.
  void flipEncoderResult(std::size_t index) {
    if (index >= encoderDone_.size()) return;
    if (encoderDone_[index].use == EncoderDone::Use::Switched) {
      const std::vector<std::string> ids = encoderDone_[index].cueIds;
      for (const auto& id : ids) {
        if (const std::string why = useOriginalFile(id); !why.empty()) triggerToast(why, ToastKind::Warning, kToastReadableMs);
      }
    } else if (encoderDone_[index].use == EncoderDone::Use::Original) {
      encoderDone_[index].use = EncoderDone::Use::Waiting;
      serviceCueSwitches();
    }
  }

  void retryEncoderResult(std::size_t index) {
    if (index >= encoderDone_.size()) return;
    const EncoderDone done = encoderDone_[index];
    encoderDone_.erase(encoderDone_.begin() + static_cast<std::ptrdiff_t>(index));
    queueConversion(done.sourceFile, done.inShow ? done.sourcePath : std::string(), done.deckIndex, done.label, 0.0, done.settings);
    pumpConversionQueue();
  }

  // ── Does it play here? ────────────────────────────────────────────────────
  //
  // A heavy-looking clip is decoded for three seconds, on this computer's own
  // video chip where it has one, and only one that comes out under twice real
  // time is called slow. One at a time, and never while something plays: the
  // show comes first, and a busy computer would answer wrongly.

  // NOTHING ON THIS PAGE ASKS A DRIVE ANYTHING ITSELF. A share that dropped out
  // does not answer "no", it does not answer, and the desk would stand still
  // with it (core/file_look.hpp). The same goes for the workers: they are let
  // go of, not waited for, when their clip's drive falls silent.
  using FileLook = deckboy::core::FileLook;
  FileLook fileLook_;

  // The cue's file as a full path, worked out from its name alone.
  // resolvedCueFilesystemPathString walks the folders on the drive.
  std::string encoderFileOf(const Cue& cue) const {
    const std::string raw = trim(cue.path);
    if (raw.empty() || pathLooksLikeUri(raw)) return raw;
    try {
      fs::path path(raw);
      if (path.is_relative() && currentProjectFile_.has_parent_path()) path = currentProjectFile_.parent_path() / path;
      return path.lexically_normal().string();
    } catch (const std::exception&) {   // a name that is not UTF-8
      return raw;
    }
  }

  // What a cue is converted FROM: its first file while that is still there. A
  // copy of a copy would lose a little more each time.
  std::string encoderSourceOf(const Cue& cue) {
    if (!cue.originalPath.empty() && fileLook_.look(cue.originalPath, nowSeconds()) != FileLook::Answer::Gone) return cue.originalPath;
    return encoderFileOf(cue);
  }

  void askPlayTest(const Cue& cue, bool toast) {
    if (cue.kind != CueKind::Video || cueLooksHeavy(cue).empty() || playTests_.count(cue.path)) return;
    PlayTest test;
    test.seconds = cue.duration;
    test.toast = toast;
    test.name = cue.name;
    test.file = encoderFileOf(cue);
    playTests_[cue.path] = std::move(test);
  }

  bool anythingPlaying() const {
    for (const auto& runtime : deckRuntimes_) {
      if (runtime.mediaEngine && runtime.mediaEngine->state() == TransportState::Playing) return true;
      for (const auto& lane : runtime.lanes) {
        if (lane.second.rt && lane.second.rt->mediaEngine &&
            lane.second.rt->mediaEngine->state() == TransportState::Playing) return true;
      }
    }
    return false;
  }

  // ONE MEASUREMENT AT A TIME: a play test, a trial or the queue. Two at once
  // each run at half speed, and a clip that plays well would be called heavy.
  bool encoderQueueRuns() const {
    return std::any_of(conversionJobs_.begin(), conversionJobs_.end(), [](const auto& job) { return job.state == ConversionState::Running; });
  }

  // New clips still being read, for their facts and their sound pictures. For a
  // minute at most: one on a drive that dropped out is read for ever.
  bool encoderDeskReads() {
    const bool reads = !probeFutures_.empty() || !probeQueue_.empty() || !waveformFutures_.empty();
    if (!reads) encoderReadsSince_ = 0;
    else if (encoderReadsSince_ == 0) encoderReadsSince_ = std::max<Uint64>(1, SDL_GetTicks());
    return reads && SDL_GetTicks() - encoderReadsSince_ < 60000;
  }

  void servicePlayTests() {
    if (playTestRun_.valid()) {
      if ((anythingPlaying() || encoderQueueRuns()) && playTestCancel_) playTestCancel_->store(true);
      if (const auto it = playTests_.find(playTestPath_);
          it != playTests_.end() && fileLook_.look(it->second.file, nowSeconds()) == FileLook::Answer::Silent) {
        playTestCancel_->store(true);
        playTestRun_ = {};   // let go of; it ends when the drive does answer
        return;
      }
      if (playTestRun_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
      const double speed = playTestRun_.get();
      const bool cancelled = playTestCancel_ && playTestCancel_->load();
      auto test = playTests_.find(playTestPath_);
      if (test != playTests_.end() && !cancelled) {
        test->second.done = true;
        test->second.speed = speed;
        if (test->second.toast && speed > 0.0 && speed < deckboy::encode::kSmoothSpeed) {
          triggerToastTranslated(deckboy::core::i18n::format("\"{1}\" may not play smoothly here: see Settings > Encoder",
                                                             {test->second.name}), ToastKind::Warning, kToastReadableMs);
        }
      }
      return;
    }
    if (playTests_.empty() || encoderDeskReads() || anythingPlaying() || encoderTrialRun_.valid() || encoderQueueRuns()) return;
    for (auto& [path, test] : playTests_) {
      if (test.done) continue;
      const FileLook::Answer there = fileLook_.look(test.file, nowSeconds());
      if (there == FileLook::Answer::Gone) test.done = true;
      if (there != FileLook::Answer::There) continue;
      playTestPath_ = path;
      playTestCancel_ = std::make_shared<std::atomic<bool>>(false);
      playTestRun_ = deckboy::core::runDetached([file = test.file, seconds = test.seconds, cancel = playTestCancel_]() {
        return deckboy::encode::playbackSpeed(file, seconds, cancel);
      });
      return;
    }
  }

  // ── Watch folders ─────────────────────────────────────────────────────────
  //
  // Anything that lands in the folder is converted into _converted inside it,
  // with the settings the folder was given. A file whose result is already
  // there is not made again when Deckboy starts.
  void addEncoderWatch(const std::string& folder, const deckboy::encode::Settings& settings) {
    if (folder.empty()) return;
    for (const auto& w : encoderWatches_) {
      if (w.folder == folder) return;
    }
    EncoderWatch row;
    row.folder = folder;
    row.settings = settings;
    row.watch = std::make_unique<deckboy::core::WatchFolder>([](const dbfs::path& p) {
      return p.filename().string().rfind(".", 0) != 0 && deckboy::core::media::isAcceptableMediaPath(p) &&
             !deckboy::core::media::isImagePath(p) && !deckboy::platform::isPdfDocumentPath(p);
    });
    row.watch->setFolder(folder);
    encoderWatches_.push_back(std::move(row));
  }

  // What the folder holds that was converted before this start.
  static std::vector<std::string> alreadyConverted(const std::string& folder, const std::string& outputDir) {
    std::error_code ec;
    std::set<std::string> made;
    for (fs::directory_iterator it(fs::path(outputDir), ec), end; !ec && it != end; it.increment(ec)) {
      made.insert(it->path().stem().string());
    }
    std::vector<std::string> already;
    for (fs::directory_iterator it(fs::path(folder), ec), end; !ec && it != end; it.increment(ec)) {
      if (made.count(it->path().stem().string())) already.push_back(it->path().string());
    }
    return already;
  }

  void serviceEncoderWatches() {
    const double now = nowSeconds();
    for (auto& row : encoderWatches_) {
      deckboy::encode::Settings settings = row.settings;
      if (settings.outputDir.empty()) settings.outputDir = (fs::path(row.folder) / "_converted").string();
      if (row.watch->needsSeed()) {
        if (!row.seeding.valid()) {
          row.seeding = deckboy::core::runDetached([folder = row.folder, out = settings.outputDir]() { return alreadyConverted(folder, out); });
        }
        if (row.seeding.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
        try {
          row.watch->seed(row.seeding.get());
        } catch (const std::exception&) {
          row.watch->seed({});
        }
      }
      for (const auto& file : row.watch->poll(now)) queueConversion(file, "", -1, "", 0.0, settings);
    }
    if (!encoderWatches_.empty()) pumpConversionQueue();
  }

  // ── The trial: before and after ───────────────────────────────────────────

  std::string encoderSubject_;        // the file the page is looking at
  std::string encoderSubjectPath_;    // how the show names it; empty when it is not in the show
  double encoderLookAt_ = 0.5;        // where in the clip
  bool encoderLookClose_ = false;     // its own pixels instead of the whole picture
  bool encoderCompare_ = false;       // one large picture, the copy over the original, instead of two
  double encoderSplit_ = 0.5;         // where the one ends and the other begins
  SDL_Point encoderStillBox_ {640, 360};   // the room a picture has on the page
  std::future<deckboy::encode::Trial> encoderTrialRun_;
  std::shared_ptr<std::atomic<bool>> encoderTrialCancel_;
  deckboy::encode::Trial encoderTrial_;      // not `done` while the rest of it is still being tried
  struct EncoderTrialNews { std::mutex mutex; bool fresh = false; deckboy::encode::Trial trial; };
  std::shared_ptr<EncoderTrialNews> encoderTrialNews_;
  bool encoderTrialLooks_ = false;           // this run only fetches the picture before: the queue is at work
  std::string encoderTrialKey_, encoderTrialRunningKey_, encoderTrialWantedKey_, encoderTrialFile_;
  Uint64 encoderTrialWantedAt_ = 0;
  Uint64 encoderPageDrawnAt_ = 0;
  SDL_Texture* encoderBeforeTex_ = nullptr;
  SDL_Texture* encoderAfterTex_ = nullptr;
  SDL_Point encoderBeforeSize_ {0, 0}, encoderAfterSize_ {0, 0};

  void showEncoderStill(SDL_Texture*& texture, SDL_Point& size, const deckboy::encode::Still& still) {
    if (texture) SDL_DestroyTexture(texture);
    texture = nullptr;
    size = {still.width, still.height};
    if (!still) return;
    texture = SDL_CreateTexture(controlRenderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, still.width, still.height);
    if (!texture) return;
    SDL_UpdateTexture(texture, nullptr, still.rgba.data(), still.width * 4);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
  }

  void takeEncoderTrial(deckboy::encode::Trial&& t) {
    encoderTrial_ = std::move(t);
    encoderTrialKey_ = encoderTrialRunningKey_;
    showEncoderStill(encoderBeforeTex_, encoderBeforeSize_, encoderTrial_.before);
    showEncoderStill(encoderAfterTex_, encoderAfterSize_, encoderTrial_.after);
  }

  void serviceEncoderTrial() {
    // What it has found so far: the picture before shows at once, and the one
    // after as soon as the first stretch is made.
    if (encoderTrialRun_.valid() && encoderTrialNews_ && !encoderTrialCancel_->load()) {
      std::lock_guard<std::mutex> lock(encoderTrialNews_->mutex);
      if (encoderTrialNews_->fresh) takeEncoderTrial(std::move(encoderTrialNews_->trial));
      encoderTrialNews_->fresh = false;
    }
    if (encoderTrialRun_.valid() && encoderTrialRun_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      deckboy::encode::Trial t = encoderTrialRun_.get();
      const bool cancelled = encoderTrialCancel_ && encoderTrialCancel_->load();
      if (t.done && !cancelled) {
        takeEncoderTrial(std::move(t));
        for (auto& [path, test] : playTests_) {   // the play test this clip was still waiting for
          if (test.done || test.file != encoderTrialFile_ || encoderTrial_.playsNow <= 0.0) continue;
          test.done = true;
          test.speed = encoderTrial_.playsNow;
        }
        if (encoderTrial_.bytes > 0) {
          const std::string measured = encoderTrialRunningKey_.substr(0, encoderTrialRunningKey_.rfind("|@"));
          EncoderMeasured found {encoderTrial_.bytes, encoderTrial_.encodeSeconds, std::nullopt, encoderTrial_.playsAfter};
          if (found.plays > 0.0) found.settledOn = encoderTrial_.settled;
          encoderMeasured_[measured] = std::move(found);
        }
      }
      encoderTrialRunningKey_.clear();
    }
    const Uint64 now = SDL_GetTicks();
    const bool looking = settingsOpen_ && settingsTab_ == 5 && now - encoderPageDrawnAt_ < 1000;
    std::string want;
    if (looking && !encoderSubject_.empty()) {
      char at[64];
      std::snprintf(at, sizeof(at), "|@%.3f", encoderLookAt_);
      if (encoderLookClose_) std::snprintf(at, sizeof(at), "|@%.3fc%dx%d", encoderLookAt_, encoderStillBox_.x, encoderStillBox_.y);
      want = encoderMeasureKey(encoderSubject_, encoderSettingsFor(encoderSubject_)) + at;
    }
    if (want != encoderTrialWantedKey_) {
      encoderTrialWantedKey_ = want;
      encoderTrialWantedAt_ = now;
    }
    if (encoderTrialRun_.valid()) {
      if (fileLook_.look(encoderTrialFile_, nowSeconds()) == FileLook::Answer::Silent) {
        encoderTrialCancel_->store(true);
        encoderTrialRun_ = {};   // let go of; it ends when the drive does answer
        encoderTrialRunningKey_.clear();
        return;
      }
      if ((want != encoderTrialRunningKey_ || (encoderQueueRuns() && !encoderTrialLooks_)) && encoderTrialCancel_) encoderTrialCancel_->store(true);
      return;
    }
    // Settled for a moment, not already shown, and nothing else at work. While
    // the queue is, only the picture before: a trial would slow it and be wrong.
    if (want.empty() || (want == encoderTrialKey_ && encoderTrial_.done) || now - encoderTrialWantedAt_ < 400 || playTestRun_.valid()) return;
    if (fileLook_.look(encoderSubject_, nowSeconds()) != FileLook::Answer::There) return;   // the page says which it is
    encoderTrialLooks_ = encoderQueueRuns();
    if (encoderTrialLooks_ && want == encoderTrialKey_) return;
    encoderTrialRunningKey_ = want;
    encoderTrialCancel_ = std::make_shared<std::atomic<bool>>(false);
    encoderTrialNews_ = std::make_shared<EncoderTrialNews>();
    deckboy::encode::TrialAsk ask;
    ask.source = encoderTrialFile_ = encoderSubject_;
    ask.settings = encoderSettingsFor(encoderSubject_);
    ask.stateDir = Paths::stateDir().string();
    ask.at = encoderLookAt_;
    ask.detail = encoderLookClose_;
    if (encoderLookClose_) {   // pixel for pixel, so exactly what there is room for
      ask.maxWidth = std::max(16, encoderStillBox_.x);
      ask.maxHeight = std::max(16, encoderStillBox_.y);
    }
    ask.onlyBefore = encoderTrialLooks_;
    ask.busy = encoderDeskPlays_;
    ask.crowded = encoderDeskReads_;
    for (const auto& [path, test] : playTests_) {
      if (test.done && test.file == encoderSubject_) ask.playsNow = test.speed;
    }
    encoderTrialRun_ = deckboy::core::runDetached([ask, cancel = encoderTrialCancel_, news = encoderTrialNews_]() {
      return deckboy::encode::tryEncode(ask, cancel, [&news](const deckboy::encode::Trial& soFar) {
        std::lock_guard<std::mutex> lock(news->mutex);
        news->trial = soFar;
        news->fresh = true;
      });
    });
  }

  // A running conversion whose clip or folder is on a drive that stopped
  // answering has failed, and the queue goes on without it. Its worker is let
  // go of: it clears up after itself when the drive comes back.
  void letGoOfSilentJobs() {
    const double now = nowSeconds();
    for (std::size_t i = 0; i < conversionJobs_.size(); ++i) {
      auto& job = conversionJobs_[i];
      if (job.state != ConversionState::Running || job.direction != 0 || job.upscale) continue;
      if (fileLook_.look(job.sourceFile, now) != FileLook::Answer::Silent &&
          fileLook_.look(conversionFolder(job.settings).string(), now) != FileLook::Answer::Silent) continue;
      if (job.cancel) job.cancel->store(true);
      failConversion(i, deckboy::encode::phrase("the drive stopped answering"));
    }
  }

  // Ends a job here and now. A result of its own, because a worker may still
  // hold the old one.
  void failConversion(std::size_t index, const deckboy::encode::Phrase& why) {
    auto& job = conversionJobs_[index];
    job.result = std::make_shared<deckboy::encode::EncodeResult>();
    job.result->reason = why;
    job.cancel = std::make_shared<std::atomic<bool>>(false);
    std::promise<bool> ended;
    ended.set_value(false);
    job.future = ended.get_future();
    job.state = ConversionState::Running;   // the update loop's poll takes it from here
  }

  // Once a tick, from the update loop.
  void serviceEncoder() {
    encoderDeskPlays_->store(anythingPlaying());
    encoderDeskReads_->store(encoderDeskReads());
    letGoOfSilentJobs();
    pumpConversionQueue();
    serviceWaysBack();
    serviceCueSwitches();
    servicePlayTests();
    serviceEncoderWatches();
    serviceEncoderTrial();
  }

  // At exit: a worker left alone would hold the desk open until its ffmpeg ended.
  void stopEncoderWorkers() {
    if (encoderTrialCancel_) encoderTrialCancel_->store(true);
    if (playTestCancel_) playTestCancel_->store(true);
    for (auto& job : conversionJobs_) {
      if (job.cancel) job.cancel->store(true);
    }
    // They end within moments, unless their drive is one that does not answer.
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    if (encoderTrialRun_.valid()) encoderTrialRun_.wait_until(until);
    if (playTestRun_.valid()) playTestRun_.wait_until(until);
    for (auto& job : conversionJobs_) {
      if (job.future.valid()) job.future.wait_until(until);
    }
    if (encoderBeforeTex_) SDL_DestroyTexture(encoderBeforeTex_);
    if (encoderAfterTex_) SDL_DestroyTexture(encoderAfterTex_);
    encoderBeforeTex_ = encoderAfterTex_ = nullptr;
  }

  // ── The page ──────────────────────────────────────────────────────────────

  // Everything pressable on the page: one block of ids, handed out in drawing
  // order, each with what it does (kSettingsActionEncoderHitBase).
  std::vector<std::function<void()>> encoderHits_;
  void encoderHit(const SDL_Rect& rect, const std::string& tip, std::function<void()> press) {
    if (static_cast<int>(encoderHits_.size()) >= kMaxEncoderHits) return;
    settingsBtns_.push_back({rect, kSettingsActionEncoderHitBase + static_cast<int>(encoderHits_.size()), tip});
    encoderHits_.push_back(std::move(press));
  }
  bool handleEncoderSettingsClick(const SettingsButton& sb) {
    if (!(sb.action >= kSettingsActionEncoderHitBase && sb.action < kSettingsActionEncoderHitBase + kMaxEncoderHits)) return false;
    const std::size_t i = static_cast<std::size_t>(sb.action - kSettingsActionEncoderHitBase);
    if (i < encoderHits_.size()) {
      const std::function<void()> press = encoderHits_[i];   // a copy: pressing may redraw the page
      press();
      playUiSound(UiSoundEffect::Toggle);
    }
    return true;
  }

  enum class EncoderList { Needs, All, Queue, Done };
  EncoderList encoderList_ = EncoderList::Needs;
  bool encoderListChosen_ = false;   // until somebody picks a list, the page picks
  int encoderScroll_ = 0, encoderScrollMax_ = 0;
  SDL_Rect encoderListRect_ {0, 0, 0, 0};

  struct EncoderClip {
    std::string file, path, name, facts, reason;
    std::string cueId;   // the first cue on it; an index would not outlive a deleted cue
    int deck = -1;
    double seconds = 0.0;
    double megapixels = 0.0;
    bool converted = false;   // the cue plays a copy already
  };

  // Every clip the page can convert: the show's video cues, a file once
  // however many cues use it, then the files added by hand.
  // Looked up twice a second and not at every frame: each clip asks the drive
  // where its file is, and a show can hold thousands.
  std::vector<EncoderClip> encoderClipsAll_, encoderClipsNeeding_;
  Uint64 encoderClipsAt_ = 0;
  void lookUpEncoderClips(bool fresh = false) {
    const Uint64 now = SDL_GetTicks();
    if (!fresh && encoderClipsAt_ != 0 && now - encoderClipsAt_ < 500) return;
    encoderClipsAt_ = std::max<Uint64>(1, now);
    encoderClipsAll_ = findEncoderClips();
    encoderClipsNeeding_.clear();
    for (const auto& clip : encoderClipsAll_) {
      if (!clip.reason.empty()) encoderClipsNeeding_.push_back(clip);
    }
  }
  std::vector<EncoderClip> findEncoderClips() {
    std::vector<EncoderClip> out;
    std::set<std::string> seen;
    for (std::size_t d = 0; d < project_.decks.size(); ++d) {
      for (std::size_t c = 0; c < project_.decks[d].cues.size(); ++c) {
        const Cue& cue = project_.decks[d].cues[c];
        if (cue.kind != CueKind::Video || cue.path.empty() || pathLooksLikeUri(cue.path) || seen.count(cue.path)) continue;
        const auto why = cueConvertReason(cue);
        seen.insert(cue.path);
        askPlayTest(cue, false);
        EncoderClip clip;
        clip.file = encoderSourceOf(cue);
        clip.path = cue.path;
        clip.name = cue.name;
        clip.deck = static_cast<int>(d);
        clip.cueId = cue.id;
        clip.seconds = cue.duration;
        clip.megapixels = cue.width * static_cast<double>(cue.height) * std::max(1.0, cue.fps) * cue.duration / 1e6;
        if (cue.width > 0) clip.facts = encoderFactsLine(cue.width, cue.height, cue.videoCodec, cue.fps, 8, false, cue.sourceHasAlpha);
        clip.reason = why.value_or(std::string());
        clip.converted = !cue.originalPath.empty();
        out.push_back(std::move(clip));
      }
    }
    for (const auto& file : encoderFiles_) {
      EncoderClip clip;
      clip.file = file;
      clip.name = fs::path(file).filename().string();
      clip.facts = deckboy::core::i18n::translate("not in the show");
      out.push_back(std::move(clip));
    }
    return out;
  }

  // Where a change of a setting goes: a clip that has its own keeps it to
  // itself, and everything else shares the desk's.
  void changeEncoder(const std::function<void(deckboy::encode::Settings&)>& change) {
    const auto own = encoderOwnSettings_.find(encoderSubject_);
    if (own != encoderOwnSettings_.end()) {
      change(own->second);
      return;
    }
    change(encoderSettings_);
    saveEncoderSettings();
  }

  void convertEncoderClip(const EncoderClip& clip) {
    if (!queueConversion(clip.file, clip.path, clip.deck, clip.name, clip.seconds, encoderSettingsFor(clip.file))) {
      triggerToast("that is in the queue already");
      return;
    }
    conversionJobs_.back().megapixels = clip.megapixels;
    encoderFiles_.erase(std::remove(encoderFiles_.begin(), encoderFiles_.end(), clip.file), encoderFiles_.end());
    encoderList_ = EncoderList::Queue;
    encoderScroll_ = 0;
    pumpConversionQueue();
  }

  void addEncoderFiles() {
    static const std::vector<SDL_DialogFileFilter> kFilters = {
      {"Media", "mp4;mov;m4v;mkv;avi;webm;mpg;mpeg;m2v;ts;m2ts;mxf;wmv;flv;ogv;gif;wav;mp3;aac;m4a;flac;ogg;aiff"},
      {"All files", "*"},
    };
    showOpenFileDialog(kFilters, /*allowMany=*/true, [this](std::vector<std::string> files) { takeEncoderFiles(files); });
  }
  void takeEncoderFiles(const std::vector<std::string>& files) {
    for (const auto& f : files) {
      if (!f.empty() && std::find(encoderFiles_.begin(), encoderFiles_.end(), f) == encoderFiles_.end()) encoderFiles_.push_back(f);
    }
    if (files.empty()) return;
    encoderList_ = EncoderList::All;
    encoderListChosen_ = true;
    encoderSubject_ = files.front();
    encoderSubjectPath_.clear();
  }

  // The words for a choice, the same on the button and in its list.
  std::string encoderQualityWord(const deckboy::encode::Settings& s, const std::string& formatId) const {
    using deckboy::encode::Rate;
    if (!formatId.empty() && !deckboy::encode::formatTakesRate(formatId)) return "set by the format";
    if (s.rate == Rate::Bitrate) return s.videoKbps >= 1000 ? fmtFloat(static_cast<float>(s.videoKbps) / 1000.0f, s.videoKbps % 1000 ? 1 : 0) + " Mbps"
                                                             : std::to_string(s.videoKbps) + " kbps";
    if (s.rate == Rate::Quality) return std::to_string(s.quality) + " / 100";
    return "Automatic";
  }

  void openEncoderQuality(const SDL_Rect& rect) {
    using deckboy::encode::Rate;
    const deckboy::encode::Settings& s = encoderSettingsFor(encoderSubject_);
    const std::string now = s.rate == Rate::Quality ? "q" + std::to_string(s.quality)
                          : s.rate == Rate::Bitrate ? "b" + std::to_string(s.videoKbps) : "auto";
    openDropdown("encoder.quality", rect,
                 {{"auto", "Automatic"}, {"q40", "40 / 100"}, {"q55", "55 / 100"}, {"q70", "70 / 100"}, {"q85", "85 / 100"},
                  {"q95", "95 / 100"}, {"b5000", "5 Mbps"}, {"b10000", "10 Mbps"}, {"b20000", "20 Mbps"}, {"b50000", "50 Mbps"},
                  {"type", "type a number..."}},
                 now, [this](const std::string& v) {
                   if (v == "type") {
                     openInlineTextEditor("encoder.quality", "Quality", "0 to 100, or a bitrate like 12 Mbps", "",
                                          [this](const std::string& raw) {
                                            const std::string t = toLower(trim(raw));
                                            const double n = deckboy::core::utils::finiteAtofD(t.c_str());
                                            if (t.find('m') != std::string::npos && n >= 0.1 && n <= 400.0) {
                                              changeEncoder([n](auto& e) { e.rate = Rate::Bitrate; e.videoKbps = static_cast<int>(n * 1000.0); });
                                            } else if (!t.empty() && t.find_first_not_of("0123456789") == std::string::npos && n <= 100.0) {
                                              changeEncoder([n](auto& e) { e.rate = Rate::Quality; e.quality = static_cast<int>(n); });
                                            } else {
                                              triggerToast("0 to 100, or a bitrate like 12 Mbps");
                                            }
                                          });
                     return;
                   }
                   changeEncoder([&v](auto& e) {
                     if (v == "auto") e.rate = Rate::Auto;
                     else if (v[0] == 'q') { e.rate = Rate::Quality; e.quality = std::atoi(v.c_str() + 1); }
                     else { e.rate = Rate::Bitrate; e.videoKbps = std::atoi(v.c_str() + 1); }
                   });
                 });
  }

  void openEncoderSize(const SDL_Rect& rect) {
    const deckboy::encode::Settings& s = encoderSettingsFor(encoderSubject_);
    const auto [ow, oh] = outputRenderSizeForOutput(project_.focusedOutputIndex);
    std::vector<std::pair<std::string, std::string>> options {{"source", "As it is"}};
    if (ow > 0 && oh > 0) {
      const std::string raster = std::to_string(ow) + "x" + std::to_string(oh);
      options.push_back({raster, deckboy::core::i18n::format("this output's: {1}", {raster})});
    }
    for (const char* z : {"3840x2160", "2560x1440", "1920x1080", "1280x720", "854x480"}) {
      if (options.size() < 2 || options[1].first != z) options.push_back({z, z});
    }
    options.push_back({"type", "type a size..."});
    openDropdown("encoder.size", rect, options, s.width > 0 ? std::to_string(s.width) + "x" + std::to_string(s.height) : "source",
                 [this](const std::string& v) {
                   auto take = [this](const std::string& size) {
                     bool ok = false;
                     changeEncoder([&](auto& e) { ok = deckboy::encode::setByName(e, "size", size); });
                     if (!ok) triggerToast("like 1920x1080");
                   };
                   if (v == "type") openInlineTextEditor("encoder.size", "Size", "like 1920x1080", "", [take](const std::string& raw) { take(toLower(trim(raw))); });
                   else take(v);
                 });
  }

  // The dropdowns that only pick a word: a setting's name, its choices.
  void openEncoderChoice(const char* name, const SDL_Rect& rect, const std::vector<std::pair<std::string, std::string>>& options,
                         const std::string& now) {
    openDropdown(std::string("encoder.") + name, rect, options, now, [this, name](const std::string& v) {
      changeEncoder([&](auto& e) { deckboy::encode::setByName(e, name, v); });
    });
  }

  void openEncoderFormat(const SDL_Rect& rect) {
    std::vector<std::pair<std::string, std::string>> options {{"auto", "The job picks"}};
    for (const EncoderFormat& f : encoderFormatCatalog()) {
      const std::string id = f.id;
      if (id == "h264_gpu" || id == "h265_gpu") continue;   // MADE BY says that now
      options.push_back({id, encoderFormatAvailable(f) ? std::string(f.label) : std::string(f.label) + "  n/a"});
    }
    const deckboy::encode::Settings& s = encoderSettingsFor(encoderSubject_);
    openDropdown("encoder.format", rect, options, s.formatId.empty() ? "auto" : s.formatId, [this](const std::string& v) {
      if (v != "auto") {
        const EncoderFormat* f = encoderFormatById(v);
        const std::string problem = encoderListProblem();
        if (!f || !problem.empty() || !encoderFormatAvailable(*f)) {
          triggerToast(!problem.empty() ? problem : std::string("this ffmpeg cannot make that format"), ToastKind::Warning, kToastReadableMs);
          return;
        }
      }
      changeEncoder([&](auto& e) {
        const std::string goal = e.goal;
        e.formatId = v == "auto" ? std::string() : v;
        if (v == "auto") { if (goal == "custom") e.goal = "play"; return; }
        const EncoderFormat* f = encoderFormatById(v);
        if (f && !f->replaces) e.after = deckboy::encode::After::File;
      });
    });
  }

  void openEncoderPresets(const SDL_Rect& rect) {
    std::vector<std::pair<std::string, std::string>> options;
    for (std::size_t i = 0; i < encoderPresets_.size(); ++i) options.push_back({"use" + std::to_string(i), encoderPresets_[i].name});
    options.push_back({"save", "save these settings..."});
    for (std::size_t i = 0; i < encoderPresets_.size(); ++i) {
      options.push_back({"del" + std::to_string(i), deckboy::core::i18n::format("delete {1}", {encoderPresets_[i].name})});
    }
    openDropdown("encoder.preset", rect, options, encoderPresetNow(), [this](const std::string& v) {
      if (v == "save") {
        openInlineTextEditor("encoder.preset", "Preset", "a name for these settings", "", [this](const std::string& raw) { saveEncoderPreset(trim(raw)); });
      } else if (v.rfind("use", 0) == 0) {
        const std::size_t i = static_cast<std::size_t>(std::atoi(v.c_str() + 3));
        if (i < encoderPresets_.size()) changeEncoder([&](auto& e) { e = encoderPresets_[i].settings; });
      } else if (v.rfind("del", 0) == 0) {
        const std::size_t i = static_cast<std::size_t>(std::atoi(v.c_str() + 3));
        if (i < encoderPresets_.size()) encoderPresets_.erase(encoderPresets_.begin() + static_cast<std::ptrdiff_t>(i));
        saveEncoderSettings();
      }
    });
  }
  std::string encoderPresetNow() const {
    const deckboy::encode::Settings& s = encoderSettingsFor(encoderSubject_);
    for (std::size_t i = 0; i < encoderPresets_.size(); ++i) {
      if (encoderPresets_[i].settings == s) return "use" + std::to_string(i);
    }
    return {};
  }
  // One you saved, by its name (ENCODEPRESET).
  bool useEncoderPresetNamed(const std::string& name) {
    for (const auto& p : encoderPresets_) {
      if (toLower(p.name) != toLower(name)) continue;
      encoderSettings_ = p.settings;
      saveEncoderSettings();
      return true;
    }
    return false;
  }
  bool saveEncoderPreset(const std::string& name) {
    if (name.empty()) return false;
    const deckboy::encode::Settings now = encoderSettingsFor(encoderSubject_);
    for (auto& p : encoderPresets_) {
      if (toLower(p.name) != toLower(name)) continue;
      p.settings = now;
      saveEncoderSettings();
      return true;
    }
    encoderPresets_.push_back({name, now});
    saveEncoderSettings();
    return true;
  }

  void openEncoderFolders(const SDL_Rect& rect) {
    std::vector<std::pair<std::string, std::string>> options {{"add", "watch a folder..."}};
    for (std::size_t i = 0; i < encoderWatches_.size(); ++i) {
      options.push_back({std::to_string(i), deckboy::core::i18n::format("stop watching {1}", {fs::path(encoderWatches_[i].folder).filename().string()})});
    }
    openDropdown("encoder.watch", rect, options, "", [this](const std::string& v) {
      if (v == "add") {
        showFolderDialog([this](std::vector<std::string> chosen) {
          if (!chosen.empty()) watchEncoderFolder(chosen.front());
        });
        return;
      }
      const std::size_t i = static_cast<std::size_t>(std::atoi(v.c_str()));
      if (i < encoderWatches_.size()) encoderWatches_.erase(encoderWatches_.begin() + static_cast<std::ptrdiff_t>(i));
      saveEncoderSettings();
    });
  }
  void watchEncoderFolder(const std::string& folder) {
    if (folder.empty()) return;
    deckboy::encode::Settings settings = encoderSettings_;
    if (settings.after == deckboy::encode::After::Switch) settings.after = deckboy::encode::After::File;   // no cue to change
    addEncoderWatch(folder, settings);
    saveEncoderSettings();
    triggerToast("What lands in the folder is converted by itself");
  }

  // The room where copies go.
  std::string encoderFreeSpace(const fs::path& folder) {
    const std::uint64_t free = fileLook_.room(folder.string(), nowSeconds());
    return free > 0 ? encoderBytes(free) : std::string("?");
  }

  // ── Drawing ──

  // A picture in its frame, whole and unstretched; squares show through where
  // the clip does.
  // One picture, fitted into `inside`, over the squares that mean see-through.
  void drawEncoderPicture(const SDL_Rect& inside, SDL_Texture* texture, SDL_Point size) {
    const double k = std::min(inside.w / static_cast<double>(size.x), inside.h / static_cast<double>(size.y));
    const int w = std::max(1, static_cast<int>(size.x * k)), h = std::max(1, static_cast<int>(size.y * k));
    const SDL_Rect at {inside.x + (inside.w - w) / 2, inside.y + (inside.h - h) / 2, w, h};
    const int square = uiScaled(8);
    if (encoderTrial_.source.alpha) {
      for (int y = 0; y < h; y += square) {
        for (int x = 0; x < w; x += square) {
          Primitives::fillRect(controlRenderer_, SDL_Rect {at.x + x, at.y + y, std::min(square, w - x), std::min(square, h - y)},
                               ((x / square + y / square) & 1) ? pal.mid : pal.dark);
        }
      }
    }
    const SDL_FRect to {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.w), static_cast<float>(at.h)};
    SDL_RenderTexture(controlRenderer_, texture, nullptr, &to);
  }

  void drawEncoderTag(int x, int y, const char* title, bool fromRight) {
    const int tagW = measuredTextWidth(fontSmall_, title) + uiScaled(12);
    const SDL_Rect tag {fromRight ? x - tagW : x, y, tagW, std::max(uiScaled(16), textLineHeight(fontSmall_)) + uiScaled(2)};
    Primitives::fillRect(controlRenderer_, tag, pal.dark);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, tag, title, paletteInkOnFill(pal.dark));
  }

  SDL_Rect encoderStillInside(const SDL_Rect& frame) const {
    return SDL_Rect {frame.x + uiScaled(3), frame.y + uiScaled(3), frame.w - uiScaled(6), frame.h - uiScaled(6)};
  }

  void drawEncoderStill(const SDL_Rect& frame, const char* title, SDL_Texture* texture, SDL_Point size, const std::string& instead) {
    drawUIPanel(frame, pal.deep, pal.deep, pal.mid);
    const SDL_Rect inside = encoderStillInside(frame);
    if (texture && size.x > 0 && size.y > 0) drawEncoderPicture(inside, texture, size);
    else if (!instead.empty()) drawCenteredTextSafe(controlRenderer_, fontSmall_, inside, instead, paletteInkOnFill(pal.deep));
    drawEncoderTag(inside.x, inside.y, title, false);
  }

  // The two in one place: the original left of the line, the copy right of it.
  // The line goes where the pointer goes.
  void drawEncoderCompare(const SDL_Rect& frame, SDL_Texture* before, SDL_Texture* after, const std::string& instead) {
    drawUIPanel(frame, pal.deep, pal.deep, pal.mid);
    const SDL_Rect inside = encoderStillInside(frame);
    if (pointInRect(mouseX_, mouseY_, inside)) encoderSplit_ = (mouseX_ - inside.x) / static_cast<double>(std::max(1, inside.w));
    const int line = inside.x + static_cast<int>(inside.w * std::clamp(encoderSplit_, 0.0, 1.0));
    SDL_Rect outer {};
    const bool clipped = SDL_RenderClipEnabled(controlRenderer_);
    if (clipped) SDL_GetRenderClipRect(controlRenderer_, &outer);
    const SDL_Rect left {inside.x, inside.y, line - inside.x, inside.h}, right {line, inside.y, inside.x + inside.w - line, inside.h};
    if (before && encoderBeforeSize_.x > 0 && left.w > 0) {
      SDL_SetRenderClipRect(controlRenderer_, &left);
      drawEncoderPicture(inside, before, encoderBeforeSize_);
    }
    if (after && encoderAfterSize_.x > 0 && right.w > 0) {
      SDL_SetRenderClipRect(controlRenderer_, &right);
      drawEncoderPicture(inside, after, encoderAfterSize_);
    }
    SDL_SetRenderClipRect(controlRenderer_, clipped ? &outer : nullptr);
    if (!before && left.w > uiScaled(40)) drawCenteredTextSafe(controlRenderer_, fontSmall_, left, instead, paletteInkOnFill(pal.deep));
    if (!after && right.w > uiScaled(40)) drawCenteredTextSafe(controlRenderer_, fontSmall_, right, instead, paletteInkOnFill(pal.deep));
    Primitives::fillRect(controlRenderer_, SDL_Rect {line - uiScaled(1), inside.y, uiScaled(2), inside.h}, pal.light);
    drawEncoderTag(inside.x, inside.y, "BEFORE", false);
    drawEncoderTag(inside.x + inside.w, inside.y, "AFTER", true);
  }

  // A small button that is as wide as its words; returns the x after it.
  int encoderButton(int x, int y, int h, const std::string& label, bool lit, const std::string& tip, std::function<void()> press) {
    const SDL_Rect r {x, y, measuredTextWidth(fontSmall_, label) + uiScaled(18), h};
    drawSettingsStateFill(r, lit);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, r, label, settingsStateInk(lit));
    encoderHit(r, tip, std::move(press));
    return r.x + r.w + uiScaled(6);
  }

  // Buttons side by side in `w`, each as wide as its words. A language whose
  // words need more room than there is gets every one narrower by the same
  // share (the words shrink to fit) and none past the end.
  struct EncoderRowButton {
    std::string label;
    bool lit = false;
    std::string tip;
    std::function<void(const SDL_Rect&)> press;   // empty: drawn, and does nothing
  };
  int drawEncoderButtons(int x, int y, int w, int h, const std::vector<EncoderRowButton>& buttons) {
    const int gap = uiScaled(6);
    std::vector<int> widths;
    int total = -gap;
    for (const auto& b : buttons) {
      widths.push_back(measuredTextWidth(fontSmall_, b.label) + uiScaled(18));
      total += widths.back() + gap;
    }
    const int gaps = gap * (static_cast<int>(buttons.size()) - 1);
    const double fit = total > w ? std::max(0.1, (w - gaps) / static_cast<double>(std::max(1, total - gaps))) : 1.0;
    for (std::size_t i = 0; i < buttons.size(); ++i) {
      const SDL_Rect r {x, y, static_cast<int>(widths[i] * fit), h};
      drawSettingsStateFill(r, buttons[i].lit);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, r, buttons[i].label, settingsStateInk(buttons[i].lit));
      if (buttons[i].press) encoderHit(r, buttons[i].tip, [press = buttons[i].press, r]() { press(r); });
      x += r.w + gap;
    }
    return x;
  }

  // A name too long for its room, by its two ends: the end is where a clip's
  // version and number are.
  std::string shortenedInTheMiddle(const std::string& name, int w) const {
    if (measuredTextWidth(fontSmall_, name) <= w) return name;
    std::vector<std::string> letters;
    for (const char c : name) {
      if (letters.empty() || (static_cast<unsigned char>(c) & 0xC0) != 0x80) letters.emplace_back();
      letters.back() += c;
    }
    std::string out = "...";
    for (std::size_t keep = letters.size() / 2; keep > 0; --keep) {
      out.clear();
      for (std::size_t i = 0; i < keep; ++i) out += letters[i];
      out += "...";
      for (std::size_t i = letters.size() - keep; i < letters.size(); ++i) out += letters[i];
      if (measuredTextWidth(fontSmall_, out) <= w) break;
    }
    return out;
  }

  // Words onto lines no wider than `w`. A word wider than that is cut where it
  // must be: Japanese, Chinese and Lao put no spaces between words.
  std::vector<std::string> encoderWrap(const std::string& text, int w) const {
    std::vector<std::string> lines {""};
    std::string word;
    auto take = [&](const std::string& piece, bool space) {
      std::string& last = lines.back();
      const std::string joined = last.empty() ? piece : last + (space ? " " : "") + piece;
      if (!last.empty() && measuredTextWidth(fontSmall_, joined) > w) lines.push_back(piece);
      else last = joined;
    };
    std::istringstream in(text);
    while (in >> word) {
      if (measuredTextWidth(fontSmall_, word) <= w) {
        take(word, true);
        continue;
      }
      bool first = true;
      for (std::size_t at = 0; at < word.size();) {
        std::size_t next = at + 1;
        while (next < word.size() && (static_cast<unsigned char>(word[next]) & 0xC0) == 0x80) ++next;
        take(word.substr(at, next - at), first);
        first = false;
        at = next;
      }
    }
    return lines;
  }

  // The settings under the pictures: five rows of two, and the row above them.
  int encoderSettingsHeight(int rowH, int gap) const { return 5 * (rowH + uiScaled(3)) + rowH + gap; }

  void drawEncoderPage(const SDL_Rect& content) {
    using namespace deckboy::encode;
    encoderPageDrawnAt_ = SDL_GetTicks();
    encoderHits_.clear();
    const int pad = uiScaled(8), gap = uiScaled(6);
    const int lineH = std::max(uiScaled(16), textLineHeight(fontSmall_));
    const int rowH = std::max(uiScaled(24), textLineHeight(fontSmall_) + uiScaled(9));
    const SDL_Color ink = pal.fg, soft = pal.fgSoft;

    lookUpEncoderClips();
    const std::vector<EncoderClip>& needing = encoderClipsNeeding_;
    if (!encoderListChosen_) {
      encoderList_ = !conversionJobs_.empty() ? EncoderList::Queue : !needing.empty() ? EncoderList::Needs : EncoderList::All;
    }
    const std::vector<EncoderClip>& clips = encoderList_ == EncoderList::Needs ? needing : encoderClipsAll_;
    // The clip being looked at: the one picked, else the selected cue, else the first.
    auto subjectOf = [&](const std::vector<EncoderClip>& from) -> const EncoderClip* {
      for (const auto& c : from) if (c.file == encoderSubject_) return &c;
      return nullptr;
    };
    const EncoderClip* subject = subjectOf(clips);
    if (!subject) {
      const std::vector<EncoderClip>& everything = encoderClipsAll_;
      subject = subjectOf(everything);
      if (!subject && !clips.empty()) subject = &clips.front();
      if (!subject && !everything.empty()) subject = &everything.front();
      if (const Cue* cue = selectedCuePtr(); cue && encoderSubject_.empty()) {
        for (const auto& c : needing.empty() ? everything : needing) if (c.path == cue->path) subject = &c;
      }
      encoderSubject_ = subject ? subject->file : std::string();
      encoderSubjectPath_ = subject ? subject->path : std::string();
    }
    const bool own = encoderOwnSettings_.count(encoderSubject_) > 0;
    const Settings s = encoderSettingsFor(encoderSubject_);

    const SDL_Rect card {content.x + uiScaled(12), content.y + uiScaled(10), content.w - uiScaled(24), content.h - uiScaled(20)};
    drawSettingsCard(card, "MEDIA ENCODER", "Pick what you need. Every copy is checked against the original before a cue uses it.");
    const int x = card.x + pad, w = card.w - pad * 2;
    int y = card.y + settingsHeaderHeight(fontBase_) + lineH + gap;
    const int bottom = card.y + card.h - pad;

    // ── 1. The job ──
    {
      const int n = static_cast<int>(goals().size());
      const int cardW = (w - gap * (n - 1)) / n;
      std::vector<std::vector<std::string>> lines;
      std::size_t most = 2;
      for (const Goal& g : goals()) {
        lines.push_back(encoderWrap(deckboy::core::i18n::translate(g.line), cardW - uiScaled(16)));
        most = std::max(most, std::min<std::size_t>(3, lines.back().size()));
      }
      const int cardH = lineH * (1 + static_cast<int>(most)) + uiScaled(14);
      int gx = x;
      std::size_t which = 0;
      for (const Goal& g : goals()) {
        const bool on = s.goal == g.id;
        const SDL_Rect r {gx, y, cardW, cardH};
        drawSettingsStateFill(r, on);
        const SDL_Color inkOn = settingsStateInk(on);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, SDL_Rect {r.x + uiScaled(4), r.y + uiScaled(5), r.w - uiScaled(8), lineH}, g.title, inkOn);
        int gy = r.y + uiScaled(6) + lineH;
        for (std::size_t i = 0; i < lines[which].size() && i < most; ++i, gy += lineH) {
          drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {r.x + uiScaled(8), gy, r.w - uiScaled(16), lineH}, lines[which][i], inkOn, false);
        }
        ++which;
        encoderHit(r, g.line, [this, id = std::string(g.id)]() { changeEncoder([&](auto& e) { e = settingsForGoal(id, e); }); });
        gx += cardW + gap;
      }
      y += cardH + gap + uiScaled(2);
    }

    // ── 2. The clips, on the left ──
    const int leftW = w * 37 / 100;
    const int rightX = x + leftW + pad, rightW = w - leftW - pad;
    const int actionH = rowH + uiScaled(2);
    const int actionY = bottom - actionH;
    {
      std::vector<EncoderRowButton> tabs;
      auto tab = [&](EncoderList list, const char* name, std::size_t count) {
        tabs.push_back({deckboy::core::i18n::translate(name) + "  " + std::to_string(count), encoderList_ == list, name, [this, list](const SDL_Rect&) {
          encoderList_ = list;
          encoderListChosen_ = true;
          encoderScroll_ = 0;
        }});
      };
      tab(EncoderList::Needs, "NEEDS IT", needing.size());
      tab(EncoderList::All, "ALL CLIPS", encoderClipsAll_.size());
      tab(EncoderList::Queue, "QUEUE", conversionJobs_.size());
      tab(EncoderList::Done, "DONE", encoderDone_.size());
      drawEncoderButtons(x, y, leftW, rowH, tabs);
    }
    int ly = y + rowH + gap;
    if (encoderList_ == EncoderList::Queue && !conversionJobs_.empty()) {
      const SDL_Rect busy {x, ly, leftW, std::max(uiScaled(134), lineH * 6)};
      drawEncoderBusyPanel(busy, animationNow_);
      ly += busy.h + gap;
    }
    const SDL_Rect list {x, ly, leftW, std::max(rowH, actionY - gap - ly)};
    drawUIPanel(list, pal.tile, pal.deep, pal.mid);
    encoderListRect_ = list;
    drawEncoderList(list, clips);

    // ── 3. Before and after, on the right ──
    int ry = y;
    const bool trialShown = !encoderTrialKey_.empty() && encoderTrialKey_ == encoderTrialWantedKey_;
    const bool working = encoderTrialRun_.valid();
    bool queueWorks = false;
    for (const auto& job : conversionJobs_) queueWorks = queueWorks || job.state == ConversionState::Running;
    {
      const int stillW = (rightW - gap) / 2;
      const int stillH = std::min(stillW * 9 / 16, uiScaled(250));
      const FileLook::Answer there = encoderSubject_.empty() ? FileLook::Answer::There : fileLook_.look(encoderSubject_, nowSeconds());
      const std::string wait = encoderSubject_.empty() ? std::string("pick a clip")
                             : there == FileLook::Answer::Silent ? "the drive stopped answering"
                             : there == FileLook::Answer::Gone ? "the clip is not there any more"
                             : queueWorks ? "waits for the queue" : "trying a few seconds of it...";
      const bool sameClip = encoderTrialKey_.rfind(encoderSubject_ + "|", 0) == 0;
      // One large picture takes the room above the settings, less the words
      // under it. On a small window it is as high as the two were: the line
      // across it still shows more than two pictures side by side.
      const int largeH = std::max(stillH, std::min(rightW * 9 / 16, actionY - gap - encoderSettingsHeight(rowH, gap) - ry - rowH - uiScaled(10) - 6 * (lineH + uiScaled(1))));
      const bool large = encoderCompare_;
      SDL_Texture* before = sameClip ? encoderBeforeTex_ : nullptr;
      SDL_Texture* after = trialShown ? encoderAfterTex_ : nullptr;
      const std::string noAfter = trialShown && !encoderTrial_.problem.empty() ? sayPhrase(encoderTrial_.problem) : wait;
      const SDL_Rect both {rightX, ry, rightW, large ? largeH : stillH};
      if (large) {
        drawEncoderCompare(both, before, after, noAfter);
      } else {
        drawEncoderStill(SDL_Rect {rightX, ry, stillW, stillH}, "BEFORE", before, encoderBeforeSize_, wait);
        drawEncoderStill(SDL_Rect {rightX + stillW + gap, ry, stillW, stillH}, "AFTER", after, encoderAfterSize_, noAfter);
      }
      const SDL_Rect room = encoderStillInside(large ? both : SDL_Rect {rightX, ry, stillW, stillH});
      encoderStillBox_ = {room.w, room.h};
      encoderHit(both, large ? "SIDE BY SIDE" : "COMPARE", [this]() { encoderCompare_ = !encoderCompare_; });
      ry += both.h + uiScaled(4);
      // Where in the clip, and how close.
      const std::string close = encoderLookClose_ ? "WHOLE PICTURE" : "CLOSE UP";
      const int closeW = measuredTextWidth(fontSmall_, close) + uiScaled(18);
      const std::string moment = subject && subject->seconds > 0.0 ? encoderClock(subject->seconds * encoderLookAt_) : std::string();
      const int momentW = moment.empty() ? 0 : measuredTextWidth(fontSmall_, "00:00:00") + uiScaled(8);
      if (momentW > 0) drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {rightX, ry, momentW, rowH - uiScaled(4)}, moment, ink, false);
      const std::string view = large ? "SIDE BY SIDE" : "COMPARE";
      const int viewW = measuredTextWidth(fontSmall_, view) + uiScaled(18) + gap;
      const SDL_Rect bar {rightX + momentW, ry, rightW - momentW - closeW - gap - viewW, rowH - uiScaled(4)};
      drawUIPanel(bar, pal.mid, pal.deep, pal.light);
      const int knobW = uiScaled(10);
      const SDL_Rect knob {bar.x + uiScaled(2) + static_cast<int>((bar.w - knobW - uiScaled(4)) * encoderLookAt_), bar.y + uiScaled(2), knobW,
                           bar.h - uiScaled(4)};
      Primitives::fillRect(controlRenderer_, knob, pal.deep);
      encoderHit(bar, "", [this, bar]() {
        encoderLookAt_ = std::clamp((mouseX_ - bar.x) / static_cast<double>(std::max(1, bar.w)), 0.0, 1.0);
      });
      encoderButton(bar.x + bar.w + gap, ry, bar.h, close, encoderLookClose_, "",
                    [this]() { encoderLookClose_ = !encoderLookClose_; });
      encoderButton(bar.x + bar.w + gap + closeW + gap, ry, bar.h, view, large, "", [this]() { encoderCompare_ = !encoderCompare_; });
      ry += rowH + uiScaled(2);
    }
    // Which clip, what it is, what it becomes, and what that costs.
    if (subject) {
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {rightX, ry, rightW, lineH}, shortenedInTheMiddle(subject->name, rightW - uiScaled(16)), ink, false);
      ry += lineH + uiScaled(1);
      const Trial& t = encoderTrial_;
      if (trialShown && t.source.known) {
        const Facts& f = t.source;
        const Plan& p = t.plan;
        const EncoderFormat* format = encoderFormatById(p.formatId);
        const std::string was = f.video ? encoderFactsLine(f.width, f.height, f.codec, f.fps, f.bits, f.hdr(), f.alpha) : f.sound.empty() ? "" : f.sound[0].codec;
        std::string becomes = format ? format->label : p.formatId;
        if (p.video) becomes = encoderFactsLine(p.width, p.height, format ? format->label : "", p.fps, p.bits, p.hdr, p.alpha);
        const int nameW = std::max(measuredTextWidth(fontSmall_, "BEFORE"), measuredTextWidth(fontSmall_, "AFTER")) + uiScaled(10);
        auto line = [&](const char* name, const std::string& text) {
          drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {rightX, ry, nameW, lineH}, name, soft);
          drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {rightX + nameW, ry, rightW - nameW, lineH},
                       ellipsizeToPixelWidth(fontSmall_, text, rightW - nameW), ink, false);
          ry += lineH + uiScaled(1);
        };
        line("BEFORE", was + "  " + encoderBytes(f.bytes));
        if (t.bytes > 0) {
          line("AFTER", becomes + "  " + deckboy::core::i18n::format("about {1}", {encoderBytes(t.bytes)}));
          line("", deckboy::core::i18n::format("about {1} to make, by {2}; {3} free on the drive",
                                               {encoderClock(t.encodeSeconds), encoderName(t.encoder), encoderFreeSpace(conversionFolder(s))}));
        }
        if (t.playsAfter > 0.0) {
          const std::string after = fmtFloat(t.playsAfter, 1);
          line("", t.playsNow > 0.0 ? deckboy::core::i18n::format("plays at {1}x now, {2}x after; 2x is smooth", {fmtFloat(t.playsNow, 1), after})
                                    : deckboy::core::i18n::format("plays at {1}x here", {after}));
        }
        std::vector<std::string> notes;
        for (const auto& note : p.notes) notes.push_back(sayPhrase(note));
        if (p.hdr && s.goal == "play" && (project_.hdrOutputs | project_.hdrAutoOutputs) == 0u) {
          notes.push_back(deckboy::core::i18n::translate("No output here is HDR: \"HDR to SDR\" makes an easier file"));
        }
        for (std::size_t i = 0; i < notes.size() && i < 4; ++i) {
          drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {rightX, ry, rightW, lineH},
                       ellipsizeToPixelWidth(fontSmall_, "! " + notes[i], rightW), ink, false);
          ry += lineH + uiScaled(1);
        }
      } else {
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {rightX, ry, rightW, lineH}, subject->facts, soft, false);
        ry += lineH;
      }
      (void) working;
    }

    // ── 4. The settings ──
    {
      // What a job that must play smoothly picks is known once a copy was timed.
      const bool picked = trialShown && (encoderTrial_.done || encoderTrial_.playsAfter > 0.0 || !mustPlayHere(s));
      const std::string formatId = picked && !encoderTrial_.plan.formatId.empty() ? encoderTrial_.plan.formatId : s.formatId;
      const EncoderFormat* format = encoderFormatById(formatId);
      const int cols = 2;
      const int cellW = (rightW - gap * (cols - 1)) / cols;
      struct Cell { const char* name; const char* owner; std::string value; bool changed; std::function<void(const SDL_Rect&)> open; };
      std::vector<Cell> cells;
      const std::string shownFormat = s.formatId.empty()
        ? deckboy::core::i18n::translate("The job picks") + (format ? std::string(": ") + format->label : std::string())
        : (format ? std::string(format->label) : s.formatId);
      cells.push_back({"Format", "encoder.format", shownFormat, !s.formatId.empty(), [this](const SDL_Rect& r) { openEncoderFormat(r); }});
      cells.push_back({"Quality", "encoder.quality", encoderQualityWord(s, formatId), s.rate != Rate::Auto, [this](const SDL_Rect& r) { openEncoderQuality(r); }});
      // A size the job had to pick shows as its pick, not as what was asked.
      std::string shownSize = s.width > 0 ? std::to_string(s.width) + "x" + std::to_string(s.height) : std::string("As it is");
      if (s.width <= 0 && trialShown && encoderTrial_.settled.width > 0) {
        shownSize = deckboy::core::i18n::translate("The job picks") + ": " + std::to_string(encoderTrial_.plan.width) + "x" + std::to_string(encoderTrial_.plan.height);
      }
      cells.push_back({"Size", "encoder.size", shownSize, s.width > 0,
                       [this](const SDL_Rect& r) { openEncoderSize(r); }});
      static const std::vector<std::pair<std::string, std::string>> kShapes {
        {"fit", "Whole picture, no bars"}, {"bars", "Whole picture, black bars"}, {"fill", "Fill it, cut the edges"}, {"stretch", "Stretch it"}};
      static const std::vector<std::pair<std::string, std::string>> kColours {
        {"auto", "Keep HDR and 10-bit"}, {"sdr", "HDR to SDR"}, {"8", "8-bit SDR"}, {"10", "Always 10-bit"}};
      static const std::vector<std::pair<std::string, std::string>> kAfter {
        {"switch", "The cue plays the copy"}, {"add", "A new cue after it"}, {"file", "Only make the file"}};
      auto wordOf = [](const std::vector<std::pair<std::string, std::string>>& from, const std::string& id) {
        for (const auto& [key, word] : from) if (key == id) return word;
        return id;
      };
      cells.push_back({"Shape", "encoder.shape", wordOf(kShapes, token(s.shape)), s.shape != Shape::Fit,
                       [this, now = std::string(token(s.shape))](const SDL_Rect& r) { openEncoderChoice("shape", r, kShapes, now); }});
      cells.push_back({"Frame rate", "encoder.fps", s.fps > 0.0 ? encoderFps(s.fps) : std::string("As it is"), s.fps > 0.0, [this, fps = s.fps](const SDL_Rect& r) {
        openEncoderChoice("fps", r, {{"source", "As it is"}, {"23.976", "23.98"}, {"24", "24"}, {"25", "25"}, {"29.97", "29.97"}, {"30", "30"},
                                     {"50", "50"}, {"59.94", "59.94"}, {"60", "60"}}, fps > 0.0 ? number(fps, 3) : "source");
      }});
      const std::string colour = s.depth == Depth::Ten ? "10" : s.depth == Depth::Eight ? "8" : s.colour == Colour::Sdr ? "sdr" : "auto";
      // Like the size: eight bits that the job settled on, not the setting it could not keep.
      const bool settledOnEight = colour == "auto" && trialShown && encoderTrial_.settled.depth == Depth::Eight;
      const std::string shownColour = settledOnEight ? deckboy::core::i18n::translate("The job picks") + ": " + deckboy::core::i18n::translate(wordOf(kColours, "8"))
                                                     : wordOf(kColours, colour);
      cells.push_back({"Color", "encoder.colour", shownColour, colour != "auto", [this, colour](const SDL_Rect& r) {
        openDropdown("encoder.colour", r, kColours, colour, [this](const std::string& v) {
          changeEncoder([&](auto& e) {
            e.colour = v == "sdr" || v == "8" ? Colour::Sdr : Colour::Auto;
            e.depth = v == "8" ? Depth::Eight : v == "10" ? Depth::Ten : Depth::Auto;
          });
        });
      }});
      const HardwareEncoderAnswer card4 = ffmpegHardwareEncoder(HardwareCodec::H264);
      const std::string cardName = trialShown && isCardEncoder(encoderTrial_.encoder) ? encoderName(encoderTrial_.encoder)
                                   : card4.name.empty() ? std::string() : encoderName(card4.name);
      const std::string cardWord = cardName.empty() ? deckboy::core::i18n::translate("Graphics card")
                                                    : deckboy::core::i18n::translate("Graphics card") + " (" + cardName + ")";
      cells.push_back({"Made by", "encoder.maker", s.maker == Maker::Card ? cardWord : s.maker == Maker::Cpu ? std::string("CPU") : std::string("Automatic"),
                       s.maker != Maker::Auto, [this, cardWord, now = std::string(token(s.maker))](const SDL_Rect& r) {
        openEncoderChoice("maker", r, {{"auto", "Automatic"}, {"card", cardWord}, {"cpu", "CPU"}}, now);
      }});
      cells.push_back({"Sound", "encoder.audio", s.audioKbps > 0 ? std::to_string(s.audioKbps) + " kbps" : std::string("Automatic"), s.audioKbps > 0,
                       [this, now = s.audioKbps](const SDL_Rect& r) {
        openEncoderChoice("audio", r, {{"0", "Automatic"}, {"96", "96 kbps"}, {"128", "128 kbps"}, {"192", "192 kbps"}, {"256", "256 kbps"},
                                       {"320", "320 kbps"}}, std::to_string(now));
      }});
      cells.push_back({"Then", "encoder.after", wordOf(kAfter, token(s.after)), false,
                       [this, now = std::string(token(s.after))](const SDL_Rect& r) { openEncoderChoice("after", r, kAfter, now); }});
      cells.push_back({"Save in", "encoder.dir", s.outputDir.empty() ? std::string("Beside the show") : fs::path(s.outputDir).filename().string(), !s.outputDir.empty(),
                       [this](const SDL_Rect& r) {
        openDropdown("encoder.dir", r, {{"show", "Beside the show"}, {"pick", "choose a folder..."}}, "", [this](const std::string& v) {
          if (v == "show") changeEncoder([](auto& e) { e.outputDir.clear(); });
          else showFolderDialog([this](std::vector<std::string> chosen) {
            if (!chosen.empty() && !chosen.front().empty()) changeEncoder([&](auto& e) { e.outputDir = chosen.front(); });
          });
        });
      }});
      const int blockH = encoderSettingsHeight(rowH, gap);
      int sy = std::max(ry + uiScaled(2), actionY - gap - blockH);
      // Whose settings these are, and the presets.
      int sx = rightX;
      const std::string whose = deckboy::core::i18n::translate("Settings for");
      const int whoseW = measuredTextWidth(fontSmall_, whose) + uiScaled(10);
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {sx, sy, whoseW, rowH}, whose, soft, false);
      sx += whoseW;
      sx = encoderButton(sx, sy, rowH, "EVERY CLIP", !own, "EVERY CLIP", [this]() { encoderOwnSettings_.erase(encoderSubject_); });
      if (!encoderSubject_.empty()) {
        sx = encoderButton(sx, sy, rowH, "ONLY THIS CLIP", own, "ONLY THIS CLIP", [this]() {
          if (!encoderOwnSettings_.count(encoderSubject_)) encoderOwnSettings_[encoderSubject_] = encoderSettings_;
        });
      }
      {
        std::string preset = deckboy::core::i18n::translate("PRESETS");
        if (const std::string now = encoderPresetNow(); !now.empty()) preset = encoderPresets_[static_cast<std::size_t>(std::atoi(now.c_str() + 3))].name;
        const SDL_Rect r {sx, sy, std::max(uiScaled(90), rightX + rightW - sx), rowH};
        drawUIDropdownValue(r, preset, "encoder.preset");
        encoderHit(r, "PRESETS", [this, r]() { openEncoderPresets(r); });
      }
      sy += rowH + gap;
      for (std::size_t i = 0; i < cells.size(); ++i) {
        const SDL_Rect cell {rightX + static_cast<int>(i % cols) * (cellW + gap), sy + static_cast<int>(i / cols) * (rowH + uiScaled(3)), cellW, rowH};
        if (cell.y + cell.h > actionY) break;
        const int nameW = std::min(cell.w * 2 / 5, uiScaled(92));
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {cell.x, cell.y, nameW, cell.h}, cells[i].name, cells[i].changed ? ink : soft);
        const SDL_Rect value {cell.x + nameW, cell.y, cell.w - nameW, cell.h};
        drawUIDropdownValue(value, cells[i].value, cells[i].owner);
        encoderHit(value, cells[i].name, [open = cells[i].open, value]() { open(value); });
      }
    }

    // ── 5. Go ──
    {
      int right = x + w;
      if (!conversionJobs_.empty()) {
        const std::string cancelAll = deckboy::core::i18n::translate("CANCEL ALL");
        const std::string pause = deckboy::core::i18n::translate(encoderQueuePaused_ ? "RESUME" : "PAUSE");
        const int need = measuredTextWidth(fontSmall_, cancelAll) + measuredTextWidth(fontSmall_, pause) + uiScaled(36) + gap;
        right -= need;
        drawEncoderButtons(right, actionY, need, actionH, {
          {pause, encoderQueuePaused_, "", [this](const SDL_Rect&) { toggleEncoderQueuePaused(); }},
          {cancelAll, false, "", [this](const SDL_Rect&) { cancelAllConversions(); }}});
        right -= gap;
      }
      const bool ready = subject && !encoderSubject_.empty();
      std::vector<EncoderRowButton> go;
      go.push_back({deckboy::core::i18n::translate("CONVERT THIS CLIP"), ready, "CONVERT THIS CLIP", nullptr});
      if (ready) go.back().press = [this, clip = *subject](const SDL_Rect&) { convertEncoderClip(clip); };
      if (!needing.empty()) {
        go.push_back({deckboy::core::i18n::format("CONVERT ALL THAT NEED IT ({1})", {std::to_string(needing.size())}), true, "", [this](const SDL_Rect&) {
          lookUpEncoderClips(/*fresh=*/true);
          for (const auto& clip : encoderClipsNeeding_) {
            if (queueConversion(clip.file, clip.path, clip.deck, clip.name, clip.seconds, encoderSettingsFor(clip.file))) {
              conversionJobs_.back().megapixels = clip.megapixels;
            }
          }
          encoderList_ = EncoderList::Queue;
          encoderScroll_ = 0;
          pumpConversionQueue();
        }});
      }
      go.push_back({deckboy::core::i18n::translate("ADD FILES..."), false, "ADD FILES...", [this](const SDL_Rect&) { addEncoderFiles(); }});
      go.push_back({deckboy::core::i18n::translate("WATCH A FOLDER") +
                      (encoderWatches_.empty() ? std::string() : " (" + std::to_string(encoderWatches_.size()) + ")"),
                    !encoderWatches_.empty(), "What lands in the folder is converted by itself", [this](const SDL_Rect& r) { openEncoderFolders(r); }});
      const int end = drawEncoderButtons(x, actionY, right - x, actionH, go);
      if (const double left = encoderQueueSecondsLeft(); left >= 0.0) {
        const std::string text = deckboy::core::i18n::format("{1} left", {encoderClock(left)});
        const int tw = measuredTextWidth(fontSmall_, text) + uiScaled(8);
        if (right - tw > end) drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {right - tw, actionY, tw, actionH}, text, ink, false);
      }
    }
  }

  // The signs on a row's buttons, drawn rather than typed: a font's own arrow
  // or pause mark is a different size in every language's face.
  enum class EncoderSign { Earlier, Hold, Release, Remove };
  void drawEncoderSign(const SDL_Rect& r, EncoderSign what, SDL_Color ink) {
    const int n = std::max(3, std::min(r.w, r.h) * 5 / 22);   // half its size
    const int cx = r.x + r.w / 2, cy = r.y + r.h / 2, thick = std::max(2, n / 2);
    auto block = [&](int x, int y, int w, int h) { Primitives::fillRect(controlRenderer_, SDL_Rect {x, y, w, h}, ink); };
    switch (what) {
      case EncoderSign::Hold:
        block(cx - n + 1, cy - n, thick, n * 2);
        block(cx + n - 1 - thick, cy - n, thick, n * 2);
        break;
      case EncoderSign::Release:
        for (int k = 0; k < n * 2; ++k) block(cx - n + k, cy - n + k / 2, 1, (n - k / 2) * 2);
        break;
      case EncoderSign::Earlier:
        for (int k = 0; k <= n; ++k) block(cx - k, cy - n + k, k * 2 + 1, 1);
        block(cx - thick / 2, cy, thick, n);
        break;
      case EncoderSign::Remove:
        for (int k = -n; k < n; ++k) {
          block(cx + k, cy + k, thick, 1);
          block(cx - k - 1, cy + k, thick, 1);
        }
        break;
    }
  }

  // The list's rows: two lines each, the name and what matters about it, with
  // that row's own buttons at the right.
  void drawEncoderList(const SDL_Rect& list, const std::vector<EncoderClip>& clips) {
    const int lineH = std::max(uiScaled(16), textLineHeight(fontSmall_));
    // What came of a job is told in full: its reason is the part that matters.
    const int says = encoderList_ == EncoderList::Done ? 2 : 1;
    const int rowH = lineH * (1 + says) + uiScaled(10);
    const int pad = uiScaled(6);
    const std::size_t count = encoderList_ == EncoderList::Queue ? conversionJobs_.size()
                            : encoderList_ == EncoderList::Done ? encoderDone_.size() : clips.size();
    encoderScrollMax_ = std::max(0, static_cast<int>(count) * rowH + uiScaled(4) - list.h);
    encoderScroll_ = std::clamp(encoderScroll_, 0, encoderScrollMax_);
    if (count == 0) {
      const char* nothing = encoderList_ == EncoderList::Needs ? "Every clip plays well here."
                          : encoderList_ == EncoderList::Queue ? "Nothing is waiting."
                          : encoderList_ == EncoderList::Done ? "Nothing has been made yet." : "No video clips yet: ADD FILES, or import some.";
      drawWrappedLines(fontSmall_, deckboy::core::i18n::translate(nothing), list.x + pad, list.y + pad, list.w - pad * 2, list.y + list.h, pal.fgSoft);
      return;
    }
    SDL_Rect before {};
    const bool clipped = SDL_RenderClipEnabled(controlRenderer_);
    if (clipped) SDL_GetRenderClipRect(controlRenderer_, &before);
    const SDL_Rect window {list.x + uiScaled(2), list.y + uiScaled(2), list.w - uiScaled(4), list.h - uiScaled(4)};
    SDL_SetRenderClipRect(controlRenderer_, &window);
    // A control half out of the window takes clicks only where it shows.
    auto hit = [&](SDL_Rect r, const std::string& tip, std::function<void()> press) {
      SDL_Rect seen {};
      if (SDL_GetRectIntersection(&r, &window, &seen)) encoderHit(seen, tip, std::move(press));
    };
    const int scrollW = encoderScrollMax_ > 0 ? uiScaled(10) : 0;
    for (std::size_t i = 0; i < count; ++i) {
      const SDL_Rect row {window.x, window.y + static_cast<int>(i) * rowH - encoderScroll_, window.w - scrollW, rowH - uiScaled(2)};
      if (row.y + row.h < window.y || row.y > window.y + window.h) continue;
      std::string name, line;
      bool picked = false;
      int right = row.x + row.w - pad;
      // Row buttons go in BEFORE the row itself: the first rect that holds the
      // pointer wins only for hover, and a press runs every match, so the row's
      // own rect stops where they begin.
      auto button = [&](const std::string& label, const std::string& tip, std::function<void()> press) {
        const int bw = std::max(uiScaled(22), measuredTextWidth(fontSmall_, label) + uiScaled(12));
        const SDL_Rect r {right - bw, row.y + (row.h - lineH - uiScaled(6)) / 2, bw, lineH + uiScaled(6)};
        drawSettingsStateFill(r, false);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, r, label, settingsStateInk(false));
        hit(r, tip, std::move(press));
        right = r.x - uiScaled(4);
      };
      auto sign = [&](EncoderSign what, const char* tip, std::function<void()> press) {
        const int side = lineH + uiScaled(6);
        const SDL_Rect r {right - side - uiScaled(4), row.y + (row.h - side) / 2, side + uiScaled(4), side};
        drawSettingsStateFill(r, false);
        drawEncoderSign(r, what, settingsStateInk(false));
        hit(r, tip, std::move(press));
        right = r.x - uiScaled(4);
      };
      if (encoderList_ == EncoderList::Queue) {
        const auto& job = conversionJobs_[i];
        const bool running = job.state == ConversionState::Running;
        picked = running;
        const double done = job.progress ? job.progress->load() : -1.0, left = encoderSecondsLeft(i);
        name = job.label;
        line = running ? (done >= 0.0 ? std::to_string(static_cast<int>(done * 100.0 + 0.5)) + "%" : deckboy::core::i18n::translate("starting"))
             : job.held ? deckboy::core::i18n::translate("held") : deckboy::core::i18n::translate("waiting");
        if (running && done >= 0.995) line = deckboy::core::i18n::translate("checking it against the original");
        else if (left >= 0.0 && !job.held) line += "   " + deckboy::core::i18n::format("{1} left", {encoderClock(left)});
        if (picked) drawUIPanel(row, pal.dark, pal.deep, pal.mid);
        sign(EncoderSign::Remove, "take it off the list", [this, i]() { cancelConversionAt(i); });
        sign(job.held ? EncoderSign::Release : EncoderSign::Hold, job.held ? "release this job" : "hold this job", [this, i]() { toggleConversionHold(i); });
        if (i > 0 && !running) sign(EncoderSign::Earlier, "move earlier in the queue", [this, i]() { moveConversionJob(i, -1); });
      } else if (encoderList_ == EncoderList::Done) {
        const EncoderDone& done = encoderDone_[i];
        name = (done.ok ? "" : "! ") + done.label;
        line = done.line;
        sign(EncoderSign::Remove, "take it off the list", [this, i]() { if (i < encoderDone_.size()) encoderDone_.erase(encoderDone_.begin() + static_cast<std::ptrdiff_t>(i)); });
        if (!done.ok) button("RETRY", "", [this, i]() { retryEncoderResult(i); });
        else if (done.use == EncoderDone::Use::Switched) button("USE ORIGINAL", "The cue goes back to its first file; the copy is kept", [this, i]() { flipEncoderResult(i); });
        else if (done.use == EncoderDone::Use::Original) button("USE COPY", "", [this, i]() { flipEncoderResult(i); });
        else if (done.use == EncoderDone::Use::Waiting) line = deckboy::core::i18n::translate("ready; the cue changes when it leaves the air");
      } else {
        const EncoderClip& clip = clips[i];
        picked = clip.file == encoderSubject_;
        name = clip.name;
        line = clip.facts;
        if (!clip.reason.empty()) line = deckboy::core::i18n::translate(clip.reason) + (line.empty() ? "" : "   " + line);
        else if (clip.converted) line = deckboy::core::i18n::translate("plays its copy") + "   " + line;
        if (*cueQueueStateLabel(clip.path.empty() ? clip.file : clip.path)) line = deckboy::core::i18n::translate("in the queue") + "   " + line;
        if (picked) drawUIPanel(row, pal.dark, pal.deep, pal.mid);
        if (clip.converted) {
          const std::string id = clip.cueId;
          button("USE ORIGINAL", "The cue goes back to its first file; the copy is kept", [this, id]() {
            if (const std::string why = useOriginalFile(id); !why.empty()) triggerToast(why, ToastKind::Warning, kToastReadableMs);
          });
        }
        hit(SDL_Rect {row.x, row.y, right - row.x, row.h}, "", [this, file = clip.file, path = clip.path]() {
          encoderSubject_ = file;
          encoderSubjectPath_ = path;
        });
      }
      const SDL_Color rowInk = picked ? paletteInkOnFill(pal.dark) : pal.fg;
      const int textW = right - row.x - pad;
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {row.x + pad, row.y + uiScaled(3), textW, lineH}, ellipsizeToPixelWidth(fontSmall_, name, textW), rowInk, false);
      std::vector<std::string> lines {line};
      if (says > 1) lines = encoderWrap(line, textW);
      if (lines.size() > static_cast<std::size_t>(says)) {
        for (std::size_t k = static_cast<std::size_t>(says); k < lines.size(); ++k) lines[says - 1] += " " + lines[k];
        lines.resize(says);
      }
      for (int k = 0; k < static_cast<int>(lines.size()); ++k) {
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {row.x + pad, row.y + uiScaled(4) + lineH * (k + 1), textW, lineH},
                     ellipsizeToPixelWidth(fontSmall_, lines[k], textW), picked ? rowInk : pal.fgSoft, false);
      }
    }
    SDL_SetRenderClipRect(controlRenderer_, clipped ? &before : nullptr);
    if (encoderScrollMax_ > 0) drawSettingsScrollHint(list, encoderScroll_, encoderScrollMax_);
  }

  // The mascot at work: what the encoder is chewing on, with a real bar.
  // Progress below 0 means ffmpeg has not said yet (it speaks about once a
  // second), so that reads as a pulse and not a misleading 0%.
  void drawEncoderBusyPanel(const SDL_Rect& area, Uint64 nowMs) {
    drawUIPanel(area, pal.dark, pal.deep, pal.mid);
    const int pad = uiScaled(6);
    const int lineH = std::max(uiScaled(16), textLineHeight(fontSmall_));
    const SDL_Color ink = paletteInkOnFill(pal.dark);
    const SDL_Rect face {area.x + pad, area.y + pad, std::min(uiScaled(156), area.w * 2 / 5), area.h - pad * 2};
    drawStartupMascot(face, nowMs, "");
    const int rx = face.x + face.w + uiScaled(8), rw = area.x + area.w - rx - pad;
    std::size_t at = 0;
    while (at < conversionJobs_.size() && conversionJobs_[at].state != ConversionState::Running) ++at;
    const bool running = at < conversionJobs_.size();
    if (!running) at = 0;
    const auto& job = conversionJobs_[at];
    const double pct = running && job.progress ? job.progress->load() : -1.0;
    int ry = area.y + pad;
    drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {rx, ry, rw, lineH}, ellipsizeToPixelWidth(fontSmall_, job.label, rw), ink, false);
    ry += lineH + uiScaled(4);
    const SDL_Rect bar {rx, ry, rw, uiScaled(10)};
    Primitives::fillRect(controlRenderer_, bar, pal.deep);
    if (pct >= 0.0) {
      Primitives::fillRect(controlRenderer_, SDL_Rect {bar.x, bar.y, static_cast<int>(bar.w * std::clamp(pct, 0.0, 1.0)), bar.h}, pal.light);
    } else if (running) {
      const int bw = std::max(uiScaled(24), bar.w / 6);
      const double u = std::fmod(static_cast<double>(nowMs) / 1400.0, 1.0);
      const int bx = bar.x + static_cast<int>((bar.w + bw) * u) - bw;
      const SDL_Rect fill {std::max(bar.x, bx), bar.y, std::min(bw, bar.x + bar.w - std::max(bar.x, bx)), bar.h};
      if (fill.w > 0) Primitives::fillRect(controlRenderer_, fill, pal.light);
    }
    ry += bar.h + uiScaled(5);
    drawWrappedLines(fontSmall_, encoderQueuePaused_ && !running ? deckboy::core::i18n::translate("encoder queue paused")
                                                                 : std::string(encoderWhimsyLine(nowMs)),
                     rx, ry, rw, area.y + area.h - uiScaled(2), ink);
  }
