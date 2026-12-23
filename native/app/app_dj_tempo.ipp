  // ── THE DJ DECKS: A TRACK'S TEMPO, AND SYNC ──────────────────────────────
  //
  // VJ mode already has the decks, the crossfader, tap tempo, Ableton Link
  // and quantised takes, and a cue's speed already keeps its pitch (atempo).
  // What a DJ needs on top is each track's tempo, and a way to make it play at
  // the desk's. So: a cue's tempo is found from its sound on a worker
  // (core/tempo_detect.hpp, from its first four minutes), kept with the cue
  // (Cue::detectedBpm and firstBeatSeconds), halved or doubled by hand where
  // the sound could not say which (87 or 174), and SYNC sets the cue's speed
  // so it plays at the VJ tempo, which tap, a typed BPM or Link set.
  //
  // Remote: TEMPO [STATUS] | DETECT | SET <bpm> | HALF | DOUBLE | SYNC, on the
  // focused playlist's selected cues.

  // BEAT-ALIGNED TAKES. A quantised take lands on a beat of the desk's clock;
  // a track with a known tempo then starts on the same beat of its own bar
  // (its first beat counted as beat 1), at or after its in point, rather than
  // at the in point itself. With SYNC its beats then fall on the desk's, and
  // on the other deck's if that is synced too. core::tempo::beatAlignedStart.
  bool beatTakeNow_ = false;     // jumpSelectedCue: this take is on a boundary
  double lastBeatStart_ = -1.0;  // where the last take started its track, past its in point; -1 not aligned

  double beatAlignedStartFor(const Cue& cue) const {
    if (!beatTakeNow_ || !cueHasTempo(cue) || cue.detectedBpm <= 0.0 || cueDirectionCopyFits(cue)) return -1.0;
    const double count = vjBeatCount();
    const double boundary = std::floor(count + 0.5);   // the beat it was taken on (or just before)
    const double beatSeconds = 60.0 / std::clamp(project_.vjTempoBpm, 20.0, 300.0);
    const double speed = cue.playbackSpeed > 0.0 ? cue.playbackSpeed : 1.0;
    const double late = std::max(0.0, count - boundary) * beatSeconds * speed;
    const double out = cue.outPointSeconds > 0.0 ? cue.outPointSeconds : cue.duration;
    return deckboy::core::tempo::beatAlignedStart(cue.firstBeatSeconds, cue.detectedBpm, cue.inPointSeconds, out,
                                                  deckboy::vjclock::beatInBar(boundary), late);
  }

  std::map<std::string, std::future<deckboy::core::tempo::Estimate>> tempoFutures_;
  std::set<std::string> tempoToastFor_;   // paths whose result the operator is waiting to hear

  static bool cueHasTempo(const Cue& cue) {
    return (cue.kind == CueKind::Video || cue.kind == CueKind::Audio) && !cue.path.empty();
  }

  // Four minutes of the file's sound, mono at 11025 Hz, through ffmpeg.
  static deckboy::core::tempo::Estimate analyseTempoFile(const std::string& path) {
    constexpr int kRate = 11025;
    std::vector<float> mono;
    ChildProcess ff;
    if (!spawnProcess(ff, {"ffmpeg", "-nostdin", "-v", "error", "-t", "240", "-i", path, "-vn", "-ac", "1",
                           "-ar", std::to_string(kRate), "-f", "f32le", "-"},
                      SpawnOptions::pipedStdout()) ||
        ff.readFd < 0) {
      return {};
    }
    std::vector<std::uint8_t> bytes;
    std::uint8_t buf[65536];
    for (;;) {
      const int n = readSome(ff.readFd, buf, sizeof(buf));
      if (n <= 0) break;
      bytes.insert(bytes.end(), buf, buf + n);
      if (bytes.size() > static_cast<std::size_t>(kRate) * 4u * 250u) break;
    }
    ff.finish(5000);
    mono.resize(bytes.size() / 4);
    if (!mono.empty()) std::memcpy(mono.data(), bytes.data(), mono.size() * sizeof(float));
    return deckboy::core::tempo::estimate(mono.data(), mono.size(), kRate);
  }

  bool tempoPending(const std::string& path) const { return tempoFutures_.count(path) > 0; }

  void startTempoDetection(const std::string& path, bool tell) {
    if (path.empty()) return;
    if (tell) tempoToastFor_.insert(path);
    if (tempoFutures_.count(path)) return;
    tempoFutures_[path] = std::async(std::launch::async, [path]() { return analyseTempoFile(path); });
  }

  // Each frame: a finished analysis goes onto every cue that plays that file.
  void serviceTempoDetection() {
    for (auto it = tempoFutures_.begin(); it != tempoFutures_.end();) {
      if (it->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        ++it;
        continue;
      }
      deckboy::core::tempo::Estimate e;
      try {
        e = it->second.get();
      } catch (...) {
        e = {};
      }
      const std::string path = it->first;
      it = tempoFutures_.erase(it);
      bool any = false;
      for (Deck& deck : project_.decks) {
        for (Cue& cue : deck.cues) {
          if (!cueHasTempo(cue) || cue.path != path) continue;
          cue.detectedBpm = e.bpm;
          cue.firstBeatSeconds = e.firstBeatSeconds;
          any = true;
        }
      }
      if (any) markProjectDirty();
      if (tempoToastFor_.erase(path)) {
        triggerToast(e.bpm > 0.0 ? deckboy::core::i18n::format("tempo: {1} BPM", {formatBpm(e.bpm)})
                                 : std::string("no steady beat found"));
      }
    }
  }

  static std::string formatBpm(double bpm) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", bpm);
    std::string s = text;
    // 120.00 reads as 120, 93.50 as 93.5.
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
  }

  // What the inspector's tempo row reads.
  std::string cueTempoText(const Cue& cue) const {
    if (cue.detectedBpm > 0.0) return deckboy::core::i18n::format("{1} BPM", {formatBpm(cue.detectedBpm)});
    return tempoPending(cue.path) ? std::string("finding...") : std::string("find");
  }

  void detectSelectedTempo() {
    bool any = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueHasTempo(cue)) return;
      startTempoDetection(cue.path, true);
      any = true;
    });
    if (!any) triggerToast("select a clip or a sound to find its tempo", ToastKind::Warning);
  }

  void setSelectedTempo(double bpm) {
    bool any = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueHasTempo(cue)) return;
      cue.detectedBpm = bpm;
      any = true;
    });
    if (any) markProjectDirty();
  }

  // HALF and DOUBLE: the sound alone cannot tell 87 from 174.
  void scaleSelectedTempo(double factor) {
    double sample = 0.0;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueHasTempo(cue) || cue.detectedBpm <= 0.0) return;
      cue.detectedBpm = std::clamp(cue.detectedBpm * factor, 20.0, 400.0);
      if (sample == 0.0) sample = cue.detectedBpm;
    });
    if (sample <= 0.0) {
      triggerToast("find its tempo first", ToastKind::Warning);
      return;
    }
    markProjectDirty();
    triggerToast(deckboy::core::i18n::format("tempo: {1} BPM", {formatBpm(sample)}));
  }

  // SYNC: the cue's speed set so it plays at the VJ tempo. Its pitch stays
  // (the speed is atempo, not tape). Folded by octaves, so an 87 track meets
  // a 174 desk at its own speed rather than twice it.
  void syncSelectedTempo() {
    const double target = project_.vjTempoBpm;
    double sample = 0.0;
    bool missing = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueHasTempo(cue)) return;
      if (cue.detectedBpm <= 0.0) {
        missing = true;
        return;
      }
      cue.playbackSpeed = std::clamp(deckboy::core::tempo::syncSpeed(cue.detectedBpm, target), 0.25, 4.0);
      if (sample == 0.0) sample = cue.playbackSpeed;
    });
    if (sample <= 0.0) {
      triggerToast(missing ? std::string("find its tempo first") : std::string("select a clip or a sound to find its tempo"),
                   ToastKind::Warning);
      return;
    }
    refreshFocusedLiveCueRuntimeIfSelected();
    markProjectDirty();
    char speed[32];
    std::snprintf(speed, sizeof speed, "%.3f", sample);
    triggerToast(deckboy::core::i18n::format("synced to {1} BPM: {2}x", {formatBpm(target), speed}));
  }

  void handleTempoCommand(const std::vector<std::string>& parts) {
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
    const Cue* cue = selectedCuePtr();
    if (!cue || !cueHasTempo(*cue)) {
      failRemoteCommand("TEMPO: select a video or sound cue first");
      return;
    }
    auto describe = [&](const Cue& c) {
      std::string out = c.detectedBpm > 0.0 ? "bpm=" + formatBpm(c.detectedBpm) : std::string("bpm=unknown");
      if (c.detectedBpm > 0.0) {
        char beat[32];
        std::snprintf(beat, sizeof beat, "%.3f", c.firstBeatSeconds);
        out += std::string(" first_beat=") + beat;
      }
      if (tempoPending(c.path)) out += " finding";
      char speed[32];
      std::snprintf(speed, sizeof speed, "%.4f", c.playbackSpeed);
      out += std::string(" speed=") + speed + " desk_bpm=" + formatBpm(project_.vjTempoBpm);
      if (lastBeatStart_ >= 0.0) {
        char start[48];
        std::snprintf(start, sizeof start, " beat_start=%.3f", lastBeatStart_);
        out += start;
      }
      return out;
    };
    if (sub == "STATUS") {
      remoteCommandDetail_ = describe(*cue);
      return;
    }
    if (sub == "DETECT") {
      detectSelectedTempo();
      remoteCommandDetail_ = "finding the tempo of " + cue->name;
      return;
    }
    if (sub == "SET") {
      const double bpm = parts.size() > 2 ? deckboy::core::utils::finiteAtofD(parts[2].c_str()) : 0.0;
      if (bpm < 20.0 || bpm > 400.0) {
        failRemoteCommand("TEMPO SET: a BPM from 20 to 400");
        return;
      }
      setSelectedTempo(bpm);
      remoteCommandDetail_ = describe(*selectedCuePtr());
      return;
    }
    if (sub == "HALF" || sub == "DOUBLE") {
      if (cue->detectedBpm <= 0.0) {
        failRemoteCommand("TEMPO " + sub + ": its tempo is not known yet (TEMPO DETECT)");
        return;
      }
      scaleSelectedTempo(sub == "HALF" ? 0.5 : 2.0);
      remoteCommandDetail_ = describe(*selectedCuePtr());
      return;
    }
    if (sub == "SYNC") {
      if (cue->detectedBpm <= 0.0) {
        failRemoteCommand("TEMPO SYNC: its tempo is not known yet (TEMPO DETECT)");
        return;
      }
      syncSelectedTempo();
      remoteCommandDetail_ = describe(*selectedCuePtr());
      return;
    }
    failRemoteCommand("TEMPO: STATUS | DETECT | SET <bpm> | HALF | DOUBLE | SYNC");
  }
