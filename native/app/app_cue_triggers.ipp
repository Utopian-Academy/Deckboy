// ============================================================================
// app_cue_triggers.ipp — what fires a cue other than GO.
//
// Hotkey, MIDI note, OSC address and time-of-day triggers and their editors;
// timecode chase, jam sync and freewheel; and the integration events (ATEM,
// NDI metadata, NMC sync, Art-Net) that can fire or move a cue.
//
// Part of class App — included inside the class body by app_cue_transport.ipp,
// at the place these functions used to stand. Do NOT compile it separately.
// ============================================================================

  // ── TRIGGERS ────────────────────────────────────────────────────────────
  //
  // A cue fired by a key, a MIDI note or an OSC address goes through the
  // same take every GO does, on its own deck, with focus borrowed and given
  // back -- the fireMasterCue pattern -- so a trigger can never be a second,
  // drifting way of starting a cue.
  void fireCueFromTrigger(int deckIndex, int cueIndex, const std::string& why) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size()) ||
        cueIndex < 0 || cueIndex >= static_cast<int>(project_.decks[deckIndex].cues.size())) {
      return;
    }
    if (!project_.decks[deckIndex].cues[cueIndex].armed) {
      return;   // a disarmed cue does nothing however it is reached
    }
    const int savedFocus = project_.focusedDeckIndex;
    project_.focusedDeckIndex = deckIndex;
    selectCueInDeck(deckIndex, cueIndex, false, false);
    takeSelected(true);
    project_.focusedDeckIndex = savedFocus;
    triggerToast(why + ": " + project_.decks[deckIndex].cues[cueIndex].name);
  }

  // Every cue the predicate claims, on every deck. Returns how many fired.
  template <typename Pred>
  int fireCuesWhere(Pred&& pred, const std::string& why) {
    std::vector<std::pair<int, int>> hits;
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const Deck& deck = project_.decks[d];
      for (int c = 0; c < static_cast<int>(deck.cues.size()); ++c) {
        if (pred(deck.cues[c])) {
          hits.emplace_back(d, c);
        }
      }
    }
    for (const auto& [d, c] : hits) {
      fireCueFromTrigger(d, c, why);
    }
    return static_cast<int>(hits.size());
  }

  // The keys a cue may claim: the ones the desk does not already use. F11 is
  // fullscreen; letters, digits, arrows and Space all drive the playlist.
  static std::string triggerKeyName(SDL_Keycode key) {
    if (key >= SDLK_F1 && key <= SDLK_F10) return "F" + std::to_string(key - SDLK_F1 + 1);
    if (key == SDLK_F12) return "F12";
    if (key >= SDLK_KP_1 && key <= SDLK_KP_9) return "NUM" + std::to_string(key - SDLK_KP_1 + 1);
    if (key == SDLK_KP_0) return "NUM0";
    return std::string();
  }

  void beginTriggerKeyLearn() {
    const Cue* cue = selectedCuePtr();
    if (!cue) {
      return;
    }
    if (!cue->triggerHotkey.empty() && triggerLearnKeyCueId_.empty()) {
      // A second press on a set hotkey clears it: learn and clear are one
      // control, so "how do I take the key off" has an answer on the row.
      Cue* mutableCue = selectedCueMutable();
      mutableCue->triggerHotkey.clear();
      markProjectDirty();
      triggerToast("hotkey cleared");
      return;
    }
    triggerLearnKeyCueId_ = cue->id;
    triggerToast("press F1-F10, F12 or a number-pad key for this cue (Esc cancels)",
                 ToastKind::Help, kToastReadableMs);
  }

  // From handleKeyDown, first thing. True when the key was a trigger's.
  bool handleTriggerKey(SDL_Keycode key, bool keyRepeat) {
    if (!triggerLearnKeyCueId_.empty()) {
      const std::string learning = triggerLearnKeyCueId_;
      if (key == SDLK_ESCAPE) {
        triggerLearnKeyCueId_.clear();
        triggerToast("hotkey: cancelled");
        return true;
      }
      const std::string name = triggerKeyName(key);
      if (name.empty()) {
        triggerToast("that key drives the desk - use F1-F10, F12 or the number pad");
        return true;
      }
      triggerLearnKeyCueId_.clear();
      for (Deck& deck : project_.decks) {
        for (Cue& cue : deck.cues) {
          if (cue.id == learning) {
            pushUndoSnapshot();
            takeShortcutKeyForCue(key);   // a shortcut on this key moves to the cue
            cue.triggerHotkey = name;
            markProjectDirty();
            triggerToast("hotkey " + name + ": " + cue.name);
            return true;
          }
        }
      }
      return true;
    }
    if (keyRepeat) {
      return false;
    }
    const std::string name = triggerKeyName(key);
    if (name.empty()) {
      return false;
    }
    return fireCuesWhere([&](const Cue& cue) { return cue.triggerHotkey == name; },
                         "key " + name) > 0;
  }

  // MIDI: a note any cue claims fires those cues; a note none claims keeps
  // the old meaning, "note N goes to cue N+1" on the focused deck.
  void handleMidiTriggerNote(int note) {
    if (!triggerLearnMidiCueId_.empty()) {
      const std::string learning = triggerLearnMidiCueId_;
      triggerLearnMidiCueId_.clear();
      for (Deck& deck : project_.decks) {
        for (Cue& cue : deck.cues) {
          if (cue.id == learning) {
            pushUndoSnapshot();
            cue.triggerMidiNote = std::clamp(note, 0, 127);
            markProjectDirty();
            triggerToast("MIDI note " + std::to_string(note) + ": " + cue.name);
            return;
          }
        }
      }
      return;
    }
    const int fired = fireCuesWhere(
      [&](const Cue& cue) { return cue.triggerMidiNote == note; },
      "MIDI " + std::to_string(note));
    if (fired == 0) {
      // The old rule: note N goes to cue N+1 -- when there is one. A miss is
      // told to the MIDI monitor, not in a toast: a keyboard sends plenty of
      // notes nobody meant for a cue.
      const std::string number = std::to_string(note + 1);
      if (!cueIndexByToken(focusedDeck(), number)) {
        remoteCommandError_ = "no cue claims note " + std::to_string(note) +
                              ", and there is no cue " + number;
        return;
      }
      handleRemoteCommand("GOTO " + number);
      remoteCommandDetail_ = "no cue claims note " + std::to_string(note) + ", so cue " + number;
    } else {
      // Said, so the MIDI monitor's row reads what the note did.
      remoteCommandDetail_ = "took " + std::to_string(fired) +
                             (fired == 1 ? " cue that claims note " : " cues that claim note ") +
                             std::to_string(note);
    }
  }

  // OSC: an address no built-in verb answers, matched against every cue's.
  // Case-insensitive and with or without the leading slash, because the
  // controller sending it was set up by a different person on a different day.
  static std::string normalizedOscAddress(std::string address) {
    address = toUpper(trim(address));
    if (!address.empty() && address[0] != '/') {
      address.insert(address.begin(), '/');
    }
    return address;
  }

  int handleOscTrigger(const std::string& address) {
    const std::string wanted = normalizedOscAddress(address);
    if (wanted.size() <= 1) {
      return 0;
    }
    return fireCuesWhere(
      [&](const Cue& cue) {
        return !cue.triggerOscAddress.empty() &&
               normalizedOscAddress(cue.triggerOscAddress) == wanted;
      },
      "OSC " + address);
  }

  static std::string formatTimeOfDay(double seconds) {
    const int whole = static_cast<int>(std::lround(std::max(0.0, seconds)));
    char out[16];
    std::snprintf(out, sizeof(out), "%02d:%02d:%02d", whole / 3600, (whole / 60) % 60, whole % 60);
    return out;
  }

  void editSelectedTriggerTime() {
    const Cue* cue = selectedCuePtr();
    if (!cue) return;
    openInlineTextEditor(
      "trigger.time", "Fire at a time of day",
      "HH:MM or HH:MM:SS on this computer's clock; empty for none",
      cue->scheduledStartSeconds >= 0.0 ? formatTimeOfDay(cue->scheduledStartSeconds) : "",
      [this](const std::string& value) {
        const std::string v = trim(value);
        pushUndoSnapshot();
        if (v.empty() || toUpper(v) == "OFF") {
          forEachFocusedSelectedCueMutable([&](Cue& each, int) {
            each.scheduledStartSeconds = -1.0;
            each.scheduledStartFired = false;
          });
          markProjectDirty();
          triggerToast("time trigger cleared");
          return;
        }
        int hh = 0, mm = 0, ss = 0;
        if (std::sscanf(v.c_str(), "%d:%d:%d", &hh, &mm, &ss) < 2 ||
            hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 59) {
          triggerToast("time: type it as HH:MM or HH:MM:SS");
          return;
        }
        const double at = hh * 3600.0 + mm * 60.0 + ss;
        forEachFocusedSelectedCueMutable([&](Cue& each, int) {
          each.scheduledStartSeconds = at;
          each.scheduledStartFired = false;
        });
        markProjectDirty();
        triggerToast("fires at " + formatTimeOfDay(at));
      });
  }

  void editSelectedTriggerTimecode() {
    const Cue* cue = selectedCuePtr();
    if (!cue) return;
    const double fps = focusedDeck().timecodeFps;
    openInlineTextEditor(
      "trigger.tc", "Fire at incoming timecode",
      "HH:MM:SS:FF of the timecode Deckboy is chasing; empty for none",
      cue->triggerTimecodeSeconds >= 0.0 ? formatTimecode(cue->triggerTimecodeSeconds, fps) : "",
      [this, fps](const std::string& value) {
        const std::string v = trim(value);
        if (v.empty() || toUpper(v) == "OFF") {
          pushUndoSnapshot();
          clearSelectedCueTimecodeTrigger();
          return;
        }
        auto seconds = parseTimecodeSeconds(v, fps);
        if (!seconds) {
          triggerToast("timecode: type it as HH:MM:SS:FF");
          return;
        }
        pushUndoSnapshot();
        setSelectedCueTimecodeTrigger(*seconds);
      });
  }

  void editSelectedTriggerMidi() {
    const Cue* cue = selectedCuePtr();
    if (!cue) return;
    openInlineTextEditor(
      "trigger.midi", "Fire on a MIDI note",
      "a note number 0-127, LEARN to take the next note played, or empty for none",
      cue->triggerMidiNote >= 0 ? std::to_string(cue->triggerMidiNote) : "",
      [this](const std::string& value) {
        const std::string v = toUpper(trim(value));
        const Cue* now = selectedCuePtr();
        if (!now) return;
        if (v == "LEARN") {
          triggerLearnMidiCueId_ = now->id;
          triggerToast("play the note that should fire this cue", ToastKind::Help, kToastReadableMs);
          return;
        }
        int note = -1;
        if (!v.empty() && v != "OFF") {
          char* end = nullptr;
          note = static_cast<int>(std::strtol(v.c_str(), &end, 10));
          if (end == v.c_str() || note < 0 || note > 127) {
            triggerToast("MIDI: a note number 0-127, or LEARN");
            return;
          }
        }
        pushUndoSnapshot();
        selectedCueMutable()->triggerMidiNote = note;
        markProjectDirty();
        triggerToast(note < 0 ? std::string("MIDI trigger cleared")
                              : "fires on MIDI note " + std::to_string(note));
      });
  }

  void editSelectedTriggerOsc() {
    const Cue* cue = selectedCuePtr();
    if (!cue) return;
    openInlineTextEditor(
      "trigger.osc", "Fire on an OSC address",
      "e.g. /stage/doors -- sent to Deckboy's OSC port; empty for none",
      cue->triggerOscAddress,
      [this](const std::string& value) {
        pushUndoSnapshot();
        std::string v = trim(value);
        if (!v.empty() && v[0] != '/') v.insert(v.begin(), '/');
        selectedCueMutable()->triggerOscAddress = v;
        markProjectDirty();
        triggerToast(v.empty() ? std::string("OSC trigger cleared") : "fires on OSC " + v);
      });
  }

  bool setSelectedCueTimecodeTrigger(double seconds) {
    double clamped = std::max(0.0, seconds);
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      cue.triggerTimecodeSeconds = clamped;
      changed = true;
    });
    if (!changed) {
      return false;
    }
    triggerToast("tc mark " + formatTimecode(clamped, focusedDeck().timecodeFps));
    markProjectDirty();
    return true;
  }

  void clearSelectedCueTimecodeTrigger() {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      cue.triggerTimecodeSeconds = -1.0;
      changed = true;
    });
    if (!changed) {
      return;
    }
    triggerToast("tc mark cleared");
    markProjectDirty();
  }

  void ensureTimecodeFollowerStateSize() {
    size_t deckCount = project_.decks.size();
    if (deckTimecodeLastExternalMs_.size() != deckCount) {
      deckTimecodeLastExternalMs_.resize(deckCount, 0);
    }
    if (deckTimecodeLastExternalSeconds_.size() != deckCount) {
      deckTimecodeLastExternalSeconds_.resize(deckCount, 0.0);
    }
    if (deckTimecodeHasExternal_.size() != deckCount) {
      deckTimecodeHasExternal_.resize(deckCount, false);
    }
  }

  void resetTimecodeFollowerState() {
    ensureTimecodeFollowerStateSize();
    std::fill(deckTimecodeLastExternalMs_.begin(), deckTimecodeLastExternalMs_.end(), 0);
    std::fill(deckTimecodeLastExternalSeconds_.begin(), deckTimecodeLastExternalSeconds_.end(), 0.0);
    std::fill(deckTimecodeHasExternal_.begin(), deckTimecodeHasExternal_.end(), false);
  }

  void setTimecodeFps(double fps) {
    Deck& deck = focusedDeckMutable();
    double next = std::clamp(fps, 1.0, 120.0);
    if (std::abs(deck.timecodeFps - next) < 0.001) {
      return;
    }
    deck.timecodeFps = next;
    triggerToast("tc fps " + std::to_string(static_cast<int>(std::round(deck.timecodeFps))));
    markProjectDirty();
  }

  void setTimecodeChaseEnabled(bool enabled) {
    Deck& deck = focusedDeckMutable();
    if (deck.timecodeChaseEnabled == enabled) {
      return;
    }
    deck.timecodeChaseEnabled = enabled;
    triggerToast(deck.timecodeChaseEnabled ? "tc chase on" : "tc chase off");
    markProjectDirty();
  }

  void setTimecodeRunEnabled(bool enabled) {
    Deck& deck = focusedDeckMutable();
    if (deck.timecodeRunEnabled == enabled) {
      return;
    }
    deck.timecodeRunEnabled = enabled;
    triggerToast(deck.timecodeRunEnabled ? "tc run on" : "tc run off");
    markProjectDirty();
  }

  void setTimecodeJamSyncEnabled(bool enabled) {
    Deck& deck = focusedDeckMutable();
    if (deck.timecodeJamSyncEnabled == enabled) {
      triggerToast(enabled ? "tc jam on" : "tc jam off");
      return;
    }
    deck.timecodeJamSyncEnabled = enabled;
    triggerToast(deck.timecodeJamSyncEnabled ? "tc jam on" : "tc jam off");
    markProjectDirty();
  }

  void setTimecodeFreewheelSeconds(double seconds) {
    Deck& deck = focusedDeckMutable();
    double next = std::clamp(std::isfinite(seconds) ? seconds : 1.0, 0.0, 10.0);
    if (std::abs(deck.timecodeFreewheelSeconds - next) < 0.001) {
      std::ostringstream label;
      label << std::fixed << std::setprecision(1) << next;
      triggerToast("tc freewheel " + label.str() + "s");
      return;
    }
    deck.timecodeFreewheelSeconds = next;
    std::ostringstream label;
    label << std::fixed << std::setprecision(1) << deck.timecodeFreewheelSeconds;
    triggerToast("tc freewheel " + label.str() + "s");
    markProjectDirty();
  }

  void setDeckTimecode(int deckIndex, double seconds, bool forceApply = false) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    ensureTimecodeFollowerStateSize();
    Deck& deck = project_.decks[deckIndex];
    double normalized = std::max(0.0, std::isfinite(seconds) ? seconds : 0.0);
    Uint64 now = SDL_GetTicks();
    bool hadExternal = deckTimecodeHasExternal_[deckIndex];
    Uint64 previousExternalMs = deckTimecodeLastExternalMs_[deckIndex];
    Uint64 freewheelMs = static_cast<Uint64>(
      std::llround(std::max(0.0, deck.timecodeFreewheelSeconds) * 1000.0));
    bool withinFreewheel = hadExternal && now >= previousExternalMs && (now - previousExternalMs) <= freewheelMs;
    bool suppressJam = !forceApply
      && !deck.timecodeJamSyncEnabled
      && deck.timecodeChaseEnabled
      && deck.timecodeRunEnabled
      && withinFreewheel;

    deckTimecodeHasExternal_[deckIndex] = true;
    deckTimecodeLastExternalMs_[deckIndex] = now;
    deckTimecodeLastExternalSeconds_[deckIndex] = normalized;
    if (suppressJam) {
      return;
    }

    if (normalized + 0.0001 < deck.timecodeCurrentSeconds) {
      timecodeTriggeredCueIds_.erase(deckIndex);
    }
    deck.timecodeLastSeconds = deck.timecodeCurrentSeconds;
    deck.timecodeCurrentSeconds = normalized;
    deck.timecodeDirty = true;
  }

  void ingestIntegrationTimecode(double seconds, double fpsHint) {
    if (project_.decks.empty()) {
      return;
    }
    double normalizedSeconds = std::max(0.0, std::isfinite(seconds) ? seconds : 0.0);
    double normalizedFps = std::isfinite(fpsHint) && fpsHint > 1.0 ? fpsHint : focusedDeck().timecodeFps;
    bool shouldSkip = std::fabs(normalizedSeconds - lastMtcIngestSeconds_) < 0.0005
                   && std::fabs(normalizedFps - lastMtcIngestFps_) < 0.01;
    if (shouldSkip) {
      return;
    }
    lastMtcIngestSeconds_ = normalizedSeconds;
    lastMtcIngestFps_ = normalizedFps;

    bool applied = false;
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      if (!project_.decks[deckIndex].timecodeChaseEnabled) {
        continue;
      }
      setDeckTimecode(deckIndex, normalizedSeconds, false);
      applied = true;
    }
    if (!applied) {
      setDeckTimecode(project_.focusedDeckIndex, normalizedSeconds, false);
    }
  }

  // Integration trigger commands are restricted to a safe subset to prevent
  // malicious NDI/ATEM/NMC sources from executing destructive operations.
  bool isIntegrationSafeCommand(const std::string& upperCmd) const {
    // Safe: transport and navigation commands only
    static const std::array<const char*, 20> kSafe {{
      "TAKE", "GO", "PLAY", "PAUSE", "STOP", "TOGGLE",
      "NEXT", "PREV", "PREVIOUS", "SKIP", "SKIPBACK",
      "RERACK", "LOOP", "FADE",
      "DECK", "SELECT", "GOTO", "FIND", "JUMP",
      "STATUS"
    }};
    // Extract the first word (the verb)
    std::string verb = upperCmd;
    auto sp = verb.find(' ');
    if (sp != std::string::npos) verb = verb.substr(0, sp);
    for (const char* safe : kSafe) {
      if (verb == safe) return true;
    }
    return false;
  }

  void handleAtemEventPayload(const std::string& payloadRaw) {
    if (!project_.atemTriggerEnabled) {
      return;
    }
    applyIntegrationEventPayload(payloadRaw);
  }

  // What a switcher's or a sender's event may do, for every integration that
  // fires one. Each caller checks its OWN switch first: an NDI trigger used to
  // come through handleAtemEventPayload and so did nothing unless the ATEM
  // trigger was on as well.
  void applyIntegrationEventPayload(const std::string& payloadRaw) {
    std::string payload = toUpper(trim(payloadRaw));
    if (payload.empty()) {
      return;
    }
    if (payload.rfind("DECKBOY ", 0) == 0) {
      std::string inner = payload.substr(8);
      if (!isIntegrationSafeCommand(inner)) return;  // block unsafe commands from integrations
      handleRemoteCommand(inner);
      return;
    }
    if (payload == "CUT" || payload == "AUTO" || payload == "TAKE") {
      handleRemoteCommand("TAKE");
      return;
    }
    if (payload == "BLACK" || payload == "FTB") {
      handleRemoteCommand("CLEAR");
      return;
    }
    if (payload == "PLAY" || payload == "PAUSE" || payload == "STOP"
        || payload == "NEXT" || payload == "PREV" || payload == "GO"
        || payload == "CLEAR" || payload == "PANIC") {
      handleRemoteCommand(payload);
      return;
    }
    if (payload.rfind("SCENE ", 0) == 0) {
      std::string token = trim(payload.substr(6));
      if (!token.empty()) {
        handleRemoteCommand("GROUP " + token + " FIRE");
      }
      return;
    }

    // Only forward integration-safe prefixed commands (no MASTER, VIDEO, PANIC, CLEAR)
    static const std::array<const char*, 5> kSafeIntegrationPrefixes {{
      "DECK ", "TAKE ", "GOTO ", "SELECT ", "FIND "
    }};
    for (const char* prefix : kSafeIntegrationPrefixes) {
      if (payload.rfind(prefix, 0) == 0) {
        handleRemoteCommand(payload);
        return;
      }
    }
  }

  void dispatchIntegrationTriggerCandidate(const std::string& candidateRaw) {
    std::string candidate = trim(candidateRaw);
    if (candidate.empty()) {
      return;
    }
    std::string upper = toUpper(candidate);
    if (upper.rfind("DECKBOY:", 0) == 0) {
      upper = trim(upper.substr(8));
    } else if (upper.rfind("CMD:", 0) == 0) {
      upper = trim(upper.substr(4));
    } else if (upper.rfind("COMMAND:", 0) == 0) {
      upper = trim(upper.substr(8));
    }
    if (upper.empty()) {
      return;
    }
    applyIntegrationEventPayload(upper);   // the NDI trigger's switch was checked by the caller
  }

  void handleNdiTriggerPayload(const std::string& payloadRaw) {
    if (!project_.ndiTriggerEnabled) {
      return;
    }
    std::string payload = trim(payloadRaw);
    if (payload.empty()) {
      return;
    }

    std::vector<std::string> candidates;
    auto pushCandidate = [&](const std::string& value) {
      std::string normalized = trim(value);
      if (normalized.empty()) {
        return;
      }
      if (std::find(candidates.begin(), candidates.end(), normalized) == candidates.end()) {
        candidates.push_back(normalized);
      }
    };

    // NDI metadata is XML. This parse was compiled out on Windows (an
    // #ifndef _WIN32 with no reason given; the helpers are portable), so a
    // Windows desk dropped every XML trigger without a word.
    if (payload.find('<') == std::string::npos) {
      pushCandidate(payload);
    } else {
      for (const char* attr : {"command", "cmd", "action", "event", "payload"}) {
        if (auto value = xmlAttributeValueCaseInsensitive(payload, attr)) {
          pushCandidate(*value);
        }
      }
      if (auto cue = xmlAttributeValueCaseInsensitive(payload, "cue")) {
        pushCandidate("GOTO " + *cue);
      }
      if (auto cue = xmlAttributeValueCaseInsensitive(payload, "goto")) {
        pushCandidate("GOTO " + *cue);
      }
      if (auto group = xmlAttributeValueCaseInsensitive(payload, "group")) {
        pushCandidate("GROUP " + *group + " FIRE");
      }
      for (const char* element : {"command", "cmd", "action", "event", "payload", "deckboy"}) {
        if (auto value = xmlElementTextCaseInsensitive(payload, element)) {
          pushCandidate(*value);
        }
      }
    }

    for (const auto& candidate : candidates) {
      dispatchIntegrationTriggerCandidate(candidate);
    }
  }

  void handleNmcSyncPayload(const std::string& payloadRaw) {
    if (!project_.nmcSyncEnabled) {
      return;
    }
    if (focusedDeck().timecodeChaseEnabled) {
      return;
    }

    auto packet = parseNmcSyncPacket(payloadRaw);
    if (!packet) {
      return;
    }

    auto ensureCueLoaded = [&]() -> bool {
      if (activeCuePtr()) {
        return true;
      }
      if (!selectedCuePtr()) {
        return false;
      }
      takeSelected(false, false, true);
      return activeCuePtr() != nullptr;
    };

    std::string command = toUpper(packet->command);
    if (command == "LOCATE") {
      if (!packet->seconds || !ensureCueLoaded()) {
        return;
      }
      if (MediaEngine* engine = focusedMediaEngine()) {
        engine->seek(*packet->seconds, false);
      }
      return;
    }
    if (command == "PLAY") {
      if (!ensureCueLoaded()) {
        return;
      }
      if (packet->seconds) {
        if (MediaEngine* engine = focusedMediaEngine()) {
          engine->seek(*packet->seconds, false);
        }
      }
      playTransport();
      return;
    }
    if (command == "PAUSE") {
      if (!ensureCueLoaded()) {
        return;
      }
      if (packet->seconds) {
        if (MediaEngine* engine = focusedMediaEngine()) {
          engine->seek(*packet->seconds, false);
        }
      }
      pauseTransport();
      return;
    }
    if (command == "STOP") {
      if (!ensureCueLoaded()) {
        stopTransport();
        return;
      }
      stopTransport(!packet->seconds);   // told where to stand: there, now, with no fade
      if (packet->seconds) {
        if (MediaEngine* engine = focusedMediaEngine()) {
          engine->seek(*packet->seconds, false);
        }
      }
      return;
    }
  }

  void handleArtNetEvent(int channel, int value) {
    if (!project_.dmxArtNetEnabled || artNetPixels_) {
      return;
    }
    switch (channel) {
      case 1: handleRemoteCommand("TAKE"); break;
      case 2: handleRemoteCommand("PLAY"); break;
      case 3: handleRemoteCommand("STOP"); break;
      case 4: handleRemoteCommand("GO"); break;
      case 5: handleRemoteCommand("NEXT"); break;
      case 6: handleRemoteCommand("PREV"); break;
      case 7: handleRemoteCommand("CLEAR"); break;
      case 8: handleRemoteCommand("PANIC"); break;
      case 9:
        if (value > 0) {
          handleRemoteCommand("TAKE " + std::to_string(std::clamp(value, 1, 255)));
        }
        break;
      case 10:
        if (value > 0) {
          handleRemoteCommand("GROUP " + std::to_string(std::clamp(value, 1, 255)) + " FIRE");
        }
        break;
      default:
        break;
    }
  }

  void processTimecodeTriggersForDeck(int deckIndex, double fromSeconds, double toSeconds) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    Deck& deck = project_.decks[deckIndex];
    if (deck.cues.empty()) {
      return;
    }

    auto& fired = timecodeTriggeredCueIds_[deckIndex];
    if (toSeconds + 0.0001 < fromSeconds) {
      fired.clear();
      return;
    }

    std::optional<int> bestIndex;
    double bestTc = 0.0;
    for (int cueIndex = 0; cueIndex < static_cast<int>(deck.cues.size()); ++cueIndex) {
      const Cue& cue = deck.cues[cueIndex];
      if (cue.triggerTimecodeSeconds < 0.0) {
        continue;
      }
      if (cue.triggerTimecodeSeconds <= toSeconds + 0.0001 && cue.triggerTimecodeSeconds > fromSeconds + 0.0001) {
        if (fired.find(cue.id) != fired.end()) {
          continue;
        }
        if (!bestIndex || cue.triggerTimecodeSeconds < bestTc) {
          bestIndex = cueIndex;
          bestTc = cue.triggerTimecodeSeconds;
        }
      }
    }

    if (!bestIndex) {
      return;
    }

    fired.insert(deck.cues[*bestIndex].id);
    selectOnlyCue(deck, *bestIndex);
    int previousFocus = project_.focusedDeckIndex;
    project_.focusedDeckIndex = deckIndex;
    takeSelected(true);
    project_.focusedDeckIndex = previousFocus;
  }

  void setFocusedDeckTimecode(double seconds, bool forceApply = false) {
    setDeckTimecode(project_.focusedDeckIndex, seconds, forceApply);
    triggerToast("tc " + formatTimecode(focusedDeck().timecodeCurrentSeconds, focusedDeck().timecodeFps));
  }

