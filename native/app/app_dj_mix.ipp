  // ── THE DJ DECKS: THE CROSSFADER ON SOUND, AND EACH DECK'S EQ ───────────
  //
  // VJ mode's crossfader mixed the picture only; both decks' sound stayed at
  // full. Project::vjSoundCurve now picks a law for the sound too (off, as
  // every show before it, smooth or cut: core/dj_mix.hpp). And each deck has
  // a three-band isolator, bass, mid and treble, each from KILL to +6 dB.
  //
  // Both reach the audio threads the way the master volume does: published
  // to each deck's engine every tick (deckSoundGain into setMasterGain, and
  // setDeckEq), so no way of changing them can be missed.
  //
  // Remote: VJ SOUND [OFF|SMOOTH|CUT], and DECKEQ [STATUS] | LOW|MID|HIGH
  // <dB>|KILL | FLAT on the focused playlist.

  deckboy::core::djmix::Curve vjSoundCurve() const {
    return deckboy::core::djmix::curveFromName(project_.vjSoundCurve);
  }

  // How loud the crossfader lets this deck's sound be: 1 outside VJ mode, for
  // a deck that is neither A nor B, or with the law off.
  double vjSoundGain(int deckIndex) const {
    if (!project_.vjModeEnabled || project_.decks.size() < 2) return 1.0;
    const int deckCount = static_cast<int>(project_.decks.size());
    const int deckA = std::clamp(project_.vjDeckA, 0, deckCount - 1);
    const int deckB = std::clamp(project_.vjDeckB, 0, deckCount - 1);
    if (deckA == deckB) return 1.0;
    const int side = deckIndex == deckA ? 0 : deckIndex == deckB ? 1 : -1;
    if (side < 0) return 1.0;
    // The fader the VJ bar shows and moves: the focused output's crossfader
    // (setVjMix), between deck A and deck B as the bar labels them.
    const double mix = project_.outputs.empty() ? project_.vjMixPosition : focusedOutput().crossfadeMix;
    return deckboy::core::djmix::crossfadeGain(vjSoundCurve(), std::clamp(mix, 0.0, 1.0), side);
  }

  // What a deck's engine is given as its master gain: the show's master
  // volume, held dark while a follower waits, times the crossfader.
  float deckSoundGain(int deckIndex) const {
    if (syncHoldsOutputsDark()) return 0.0f;
    return static_cast<float>(project_.masterVolume * vjSoundGain(deckIndex));
  }

  void publishDeckEq(MediaEngine& engine, int deckIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    const Deck& d = project_.decks[static_cast<std::size_t>(deckIndex)];
    engine.setDeckEq(static_cast<float>(d.eqLowDb), static_cast<float>(d.eqMidDb), static_cast<float>(d.eqHighDb));
  }

  void cycleVjSoundCurve() {
    using deckboy::core::djmix::Curve;
    const Curve next = vjSoundCurve() == Curve::Off ? Curve::Smooth
                     : vjSoundCurve() == Curve::Smooth ? Curve::Cut : Curve::Off;
    project_.vjSoundCurve = deckboy::core::djmix::curveName(next);
    markProjectDirty();
  }

  // The words the VJ bar's button shows.
  std::string vjSoundLabel() const {
    switch (vjSoundCurve()) {
      case deckboy::core::djmix::Curve::Smooth: return "SOUND: smooth";
      case deckboy::core::djmix::Curve::Cut: return "SOUND: cut";
      default: return "SOUND: off";
    }
  }

  // One band of the focused deck: 0 bass, 1 mid, 2 treble.
  double& deckEqBand(Deck& d, int band) {
    return band == 0 ? d.eqLowDb : band == 1 ? d.eqMidDb : d.eqHighDb;
  }

  static std::string deckEqText(double db) {
    if (db <= deckboy::core::djmix::kKillDb + 1e-9) return "KILL";
    if (db == 0.0) return "0 dB";
    char text[16];
    std::snprintf(text, sizeof text, "%+.0f dB", db);
    return text;
  }

  static const char* deckEqBandName(int band) {
    return band == 0 ? "bass" : band == 1 ? "mid" : "treble";
  }

  // - and +: 3 dB steps from -6 to +6. From KILL, + comes back to -6.
  void stepFocusedDeckEq(int band, int direction) {
    if (project_.decks.empty()) return;
    Deck& d = focusedDeckMutable();
    double& v = deckEqBand(d, band);
    const double kill = deckboy::core::djmix::kKillDb;
    if (v <= kill + 1e-9) {
      if (direction > 0) v = -6.0;
    } else {
      v = std::clamp(v + 3.0 * direction, -6.0, deckboy::core::djmix::kMaxDb);
    }
    markProjectDirty();
    triggerToast(std::string(deckEqBandName(band)) + ": " + deckEqText(v));
  }

  // KILL, and the same press again brings it back to 0 dB.
  void toggleFocusedDeckEqKill(int band) {
    if (project_.decks.empty()) return;
    Deck& d = focusedDeckMutable();
    double& v = deckEqBand(d, band);
    const double kill = deckboy::core::djmix::kKillDb;
    v = v <= kill + 1e-9 ? 0.0 : kill;
    markProjectDirty();
    triggerToast(std::string(deckEqBandName(band)) + ": " + deckEqText(v));
  }

  bool handleDjMixQuickAction(QuickAction action) {
    switch (action) {
      case QuickAction::VjCycleSound: cycleVjSoundCurve(); return true;
      case QuickAction::DeckEqLowDec: stepFocusedDeckEq(0, -1); return true;
      case QuickAction::DeckEqLowInc: stepFocusedDeckEq(0, 1); return true;
      case QuickAction::DeckEqLowKill: toggleFocusedDeckEqKill(0); return true;
      case QuickAction::DeckEqMidDec: stepFocusedDeckEq(1, -1); return true;
      case QuickAction::DeckEqMidInc: stepFocusedDeckEq(1, 1); return true;
      case QuickAction::DeckEqMidKill: toggleFocusedDeckEqKill(1); return true;
      case QuickAction::DeckEqHighDec: stepFocusedDeckEq(2, -1); return true;
      case QuickAction::DeckEqHighInc: stepFocusedDeckEq(2, 1); return true;
      case QuickAction::DeckEqHighKill: toggleFocusedDeckEqKill(2); return true;
      default: return false;
    }
  }

  // The three rows under a cue's PLAYBACK, for the deck that plays it.
  // Returns how many rows it drew.
  template <typename DrawRow>
  int drawDeckEqRows(int y, int step, DrawRow drawRow) {
    if (project_.decks.empty()) return 0;
    const Deck& d = focusedDeck();
    static const QuickAction kDec[3] = {QuickAction::DeckEqLowDec, QuickAction::DeckEqMidDec, QuickAction::DeckEqHighDec};
    static const QuickAction kInc[3] = {QuickAction::DeckEqLowInc, QuickAction::DeckEqMidInc, QuickAction::DeckEqHighInc};
    static const QuickAction kKill[3] = {QuickAction::DeckEqLowKill, QuickAction::DeckEqMidKill, QuickAction::DeckEqHighKill};
    static const char* kLabel[3] = {"deck bass", "deck mid", "deck treble"};
    const double values[3] = {d.eqLowDb, d.eqMidDb, d.eqHighDb};
    for (int b = 0; b < 3; ++b) {
      drawRow(y + step * b, kLabel[b], kDec[b], deckEqText(values[b]), kInc[b], kKill[b],
              values[b] <= deckboy::core::djmix::kKillDb + 1e-9);
    }
    return 3;
  }

  void handleDeckEqCommand(const std::vector<std::string>& parts) {
    if (project_.decks.empty()) {
      failRemoteCommand("DECKEQ: no playlist");
      return;
    }
    Deck& d = focusedDeckMutable();
    // The engine's own values too, so a check reads what the audio thread
    // obeys (published each tick, so a moment behind a change).
    auto status = [&]() {
      std::string text = "playlist=" + std::to_string(project_.focusedDeckIndex + 1) + " low=" +
                         deckEqText(d.eqLowDb) + " mid=" + deckEqText(d.eqMidDb) + " high=" + deckEqText(d.eqHighDb);
      if (MediaEngine* engine = mediaEngineForDeck(project_.focusedDeckIndex)) {
        char heard[96];
        std::snprintf(heard, sizeof heard, " engine=%.1f,%.1f,%.1f", engine->deckEqDb(0), engine->deckEqDb(1),
                      engine->deckEqDb(2));
        text += heard;
      }
      return text;
    };
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
    if (sub == "STATUS") {
      remoteCommandDetail_ = status();
      return;
    }
    if (sub == "FLAT") {
      d.eqLowDb = d.eqMidDb = d.eqHighDb = 0.0;
      markProjectDirty();
      remoteCommandDetail_ = status();
      return;
    }
    const int band = sub == "LOW" || sub == "BASS" ? 0 : sub == "MID" ? 1 : sub == "HIGH" || sub == "TREBLE" ? 2 : -1;
    if (band < 0 || parts.size() < 3) {
      failRemoteCommand("DECKEQ: STATUS | LOW|MID|HIGH <-6..6 dB>|KILL | FLAT");
      return;
    }
    const std::string value = toUpper(parts[2]);
    double db = 0.0;
    if (value == "KILL") {
      db = deckboy::core::djmix::kKillDb;
    } else {
      char* end = nullptr;
      db = deckboy::core::utils::finiteStrtod(parts[2].c_str(), &end);
      if (end == parts[2].c_str() || db < -6.0 || db > deckboy::core::djmix::kMaxDb) {
        failRemoteCommand("DECKEQ: a level from -6 to 6 dB, or KILL");
        return;
      }
    }
    deckEqBand(d, band) = db;
    markProjectDirty();
    remoteCommandDetail_ = status();
  }

  // ── STATUS, FOR A CONTROL SURFACE ──
  // What a button needs to light by: the crossfader and its sound, the tempo,
  // the music tracker's transport (header), and each playlist's EQ and record
  // (its DECK line). New keys only, at the end: a reader skips what it does
  // not know.
  std::string djStatusFields() const {
    char text[192];
    const char* music = "stopped";
    {
      auto& live = deckboy::music::Live::get();
      std::lock_guard<std::mutex> lock(live.mutex());
      if (live.engine().playing()) {
        music = live.engine().mode() == deckboy::music::Engine::Mode::Pattern ? "pattern" : "song";
      }
    }
    const double mix = project_.outputs.empty() ? project_.vjMixPosition : focusedOutput().crossfadeMix;
    std::snprintf(text, sizeof text, " vj=%s vj_mix=%.2f vj_a=%d vj_b=%d vj_sound=%s vj_bpm=%.2f music=%s", project_.vjModeEnabled ? "on" : "off",
                  std::clamp(static_cast<double>(mix), 0.0, 1.0), project_.vjDeckA + 1, project_.vjDeckB + 1,
                  project_.vjSoundCurve.c_str(), project_.vjTempoBpm, music);
    return text;
  }

  std::string djDeckStatusFields(int deckIndex) const {
    const Deck& d = project_.decks[static_cast<std::size_t>(deckIndex)];
    auto band = [](double db) -> std::string {
      if (db <= deckboy::core::djmix::kKillDb + 1e-9) return "kill";
      return std::to_string(static_cast<int>(std::lround(db)));
    };
    std::string text = " eq_low=" + band(d.eqLowDb) + " eq_mid=" + band(d.eqMidDb) + " eq_high=" + band(d.eqHighDb) + " turntable=";
    const auto it = turntables_.find(d.runtimeKey);
    text += !d.turntable ? "off" : it != turntables_.end() && it->second && it->second->held ? "held" : "on";
    text += " needle=";
    bool needle = false;
    for (int side = 0; side < 2; ++side) {
      needle = needle || (controlRecordDeck(side) == deckIndex && controlRecords_[static_cast<std::size_t>(side)].follow);
    }
    text += needle ? "on" : "off";
    // A track's tempo, once it is found: the cue on air, or the selected one.
    const Cue* cue = activeCuePtr(deckIndex);
    if (!cue) cue = selectedCuePtr(deckIndex);
    char bpm[32] = "";
    if (cue && cue->detectedBpm > 0.0) std::snprintf(bpm, sizeof bpm, "%.2f", cue->detectedBpm);
    text += std::string(" cue_bpm=") + bpm;
    // Where it stands in the room (app_object_audio.ipp), or off.
    text += " room=" + (cue && cue->audioObject.on ? roomPointLabel(cue->audioObject.x, cue->audioObject.y) : std::string("off"));
    return text;
  }

  // VJ SOUND [OFF|SMOOTH|CUT]: the crossfader's law for sound.
  bool handleVjSoundCommand(const std::vector<std::string>& parts) {
    if (parts.size() < 2 || toUpper(parts[1]) != "SOUND") return false;
    if (parts.size() >= 3) {
      const std::string want = toUpper(parts[2]);
      if (want != "OFF" && want != "SMOOTH" && want != "CUT") {
        failRemoteCommand("VJ SOUND: OFF, SMOOTH or CUT");
        return true;
      }
      project_.vjSoundCurve = deckboy::core::djmix::curveName(deckboy::core::djmix::curveFromName(want));
      markProjectDirty();
    }
    char gains[64];
    const int deckCount = static_cast<int>(project_.decks.size());
    const int a = deckCount > 0 ? std::clamp(project_.vjDeckA, 0, deckCount - 1) : 0;
    const int b = deckCount > 0 ? std::clamp(project_.vjDeckB, 0, deckCount - 1) : 0;
    std::snprintf(gains, sizeof gains, " a=%.3f b=%.3f", vjSoundGain(a), vjSoundGain(b));
    remoteCommandDetail_ = std::string("sound=") + project_.vjSoundCurve + gains;
    // And the master gain each deck's engine was last given (volume times
    // the crossfader), so a check reads what the audio thread obeys.
    for (int side = 0; side < 2; ++side) {
      if (MediaEngine* engine = mediaEngineForDeck(side == 0 ? a : b)) {
        char heard[48];
        std::snprintf(heard, sizeof heard, " engine_%c=%.3f", side == 0 ? 'a' : 'b', engine->masterGain());
        remoteCommandDetail_ += heard;
      }
    }
    return true;
  }
