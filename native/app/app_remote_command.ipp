// ============================================================================
// app_remote_command.ipp — Remote command handler for OSC and Companion.
//
// Processes text-based remote commands received via OSC, Companion, or
// other network integrations. Commands follow a simple verb + args format:
//
//   Transport: TAKE, GO, PLAY, PAUSE, STOP, RERACK, CLEAR, SKIP, SKIPBACK
//   Navigation: NEXT, PREV, GOTO <index>, SELECT <index>, FIND <text>
//   Cue control: LOOP ON/OFF, VOLUME <0-100>, SPEED <factor>, AUDIOGAIN <dB>
//   Output: OUT ON/OFF, DIMMER <0-100>, BLACKOUT, FULLSCREEN ON/OFF, RECORD
//   Query: STATUS, STATUS JSON, STATUS CUES, HELP (answered on the socket by
//     maybeRespondToCompanionQuery, not here)
//
// Anything not matched here falls off the end of handleRemoteCommand, which
// clears remoteCommandRecognized_ so the caller gets an ERR rather than
// silence. Keep this list honest: it previously advertised SAVE/LOAD/RELOAD/
// FADE, none of which were ever implemented.
//
// Also handles OSC address-based routing (/deck/1/go, /cue/select, etc.)
// and Companion button feedback updates.
//
// Part of class App — included inside the class body in main.cpp.
// Do NOT compile this file separately.
// ============================================================================

  // Process a remote command string (from OSC, Companion, or other sources).
  // Splits the command into verb + arguments and dispatches to the handler.
  static const char* scaleModeToken(ScaleMode mode) {
    switch (mode) {
      case ScaleMode::Fit:      return "fit";
      case ScaleMode::Fill:     return "fill";
      case ScaleMode::Stretch:  return "stretch";
      case ScaleMode::Unscaled: return "unscaled";
    }
    return "fit";
  }

  // Validate the entire eligible selection before writing any cue. In
  // particular, a linked axis hitting its limit must not leave half an edit.
  template <typename Validate, typename Apply>
  void editRemoteGeometry(const std::string& detail, Validate validate, Apply apply) {
    int eligible = 0;
    int skipped = 0;
    std::string error;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int index) {
      if (!cueSupportsGeometry(&cue)) {
        ++skipped;
        return;
      }
      ++eligible;
      const std::string reason = validate(cue);
      if (error.empty() && !reason.empty()) {
        error = "cue " + std::to_string(index + 1) + ": " + reason;
      }
    });
    if (!error.empty() || eligible == 0) {
      failRemoteCommand(error.empty() ? "selection has no cue with geometry" : error);
      return;
    }
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (cueSupportsGeometry(&cue)) apply(cue);
    });
    markProjectDirty();
    remoteCommandDetail_ = detail + " (" + std::to_string(eligible) +
      (eligible == 1 ? " cue" : " cues") + ", " + std::to_string(skipped) + " skipped)";
    triggerToast(remoteCommandDetail_);
  }

  // Geometry accepts complete finite numbers only, never stod's numeric
  // prefix ("2oops"), NaN, infinity, or ignored extra arguments.
  bool remoteGeometryNumbers(const std::vector<std::string>& parts, std::size_t count,
                             std::vector<double>& values) {
    if (parts.size() != count + 1) {
      failRemoteCommand("expected " + std::to_string(count) + " numeric value(s)");
      return false;
    }
    for (std::size_t i = 1; i < parts.size(); ++i) {
      try {
        std::size_t used = 0;
        const double value = deckboy::core::utils::finiteStod(parts[i], &used);
        if (used != parts[i].size() || !std::isfinite(value)) {
          failRemoteCommand("expected finite numbers");
          return false;
        }
        values.push_back(value);
      } catch (...) {
        failRemoteCommand("expected finite numbers");
        return false;
      }
    }
    return true;
  }

  // One oscillator's property, set from a remote line: parts[whatAt] names
  // it and parts[whatAt + 1] is the value. Shared by FX LFO and GEOLFO so the
  // two verbs cannot grow different spellings of the same settings. Reports
  // its own failure; returns false when there was one.
  bool setLfoFromRemote(deckboy::effects::ParamLfo& lfo,
                        const std::vector<std::string>& parts, std::size_t whatAt,
                        const char* verb) {
    const std::string what = parts.size() > whatAt ? toUpper(parts[whatAt]) : std::string("ON");
    const std::string valueText = parts.size() > whatAt + 1 ? parts[whatAt + 1] : std::string();
    const double value = deckboy::core::utils::finiteAtofD(valueText.c_str());
    if (what == "ON")       { lfo.on = true; }
    else if (what == "OFF") { lfo.on = false; }
    else if (what == "SYNC") {
      lfo.beatSync = valueText.empty() || toUpper(valueText) == "ON" ||
                     valueText == "1";
    } else if (what == "SHAPE") {
      const std::string want = toLower(valueText);
      int found = -1;
      for (int s = 0; s < static_cast<int>(deckboy::effects::LfoShape::Count); ++s) {
        if (want == deckboy::effects::lfoShapeToken(
                      static_cast<deckboy::effects::LfoShape>(s))) {
          found = s;
          break;
        }
      }
      if (found < 0) {
        failRemoteCommand(std::string(verb) + " SHAPE: sine, triangle, saw, ramp, square, sample, "
                          "drawn, audio, motion, motion-x, motion-y, midi-note, midi-velocity, "
                          "midi-cc, aftertouch, audio-pitch, audio-low, audio-mid, audio-high, "
                          "wander, pulse, bounce, spring, heartbeat, breathe, stairs, rise, fall, "
                          "stutter, chaos, once or clock");
        return false;
      }
      lfo.shape = static_cast<deckboy::effects::LfoShape>(found);
    } else if (what == "AMOUNT") {
      // The setting five shapes have: a pulse's width, how springy, how many
      // stairs, how often a stutter cuts, which clock hand. 0-100.
      char* end = nullptr;
      const double v = deckboy::core::utils::finiteStrtod(valueText.c_str(), &end);
      if (valueText.empty() || end == valueText.c_str() || *end != '\0' || v < 0.0 || v > 100.0) {
        failRemoteCommand(std::string(verb) + " AMOUNT: 0-100");
        return false;
      }
      lfo.amount = static_cast<float>(v / 100.0);
    } else if (what == "ZONE") {
      // Which part of the camera's picture a Motion shape follows: 0 the
      // whole picture, 1-8 a zone.
      const int zone = std::atoi(valueText.c_str());
      if (valueText.empty() || valueText.find_first_not_of("0123456789") != std::string::npos ||
          zone < 0 || zone > deckboy::motion::kMaxZones) {
        failRemoteCommand(std::string(verb) + " ZONE: 0 (the whole picture) to 8");
        return false;
      }
      lfo.motionZone = zone;
    } else if (what == "CHANNEL") {
      // A MIDI shape's channel: 0 any, 1-16.
      const int ch = std::atoi(valueText.c_str());
      if (valueText.empty() || ch < 0 || ch > 16) {
        failRemoteCommand(std::string(verb) + " CHANNEL: 0 (any) to 16");
        return false;
      }
      lfo.midiChannel = ch;
    } else if (what == "CC") {
      const int cc = std::atoi(valueText.c_str());
      if (valueText.empty() || cc < 0 || cc > 127) {
        failRemoteCommand(std::string(verb) + " CC: 0 to 127");
        return false;
      }
      lfo.midiNumber = cc;
    } else if (what == "LISTEN") {
      // What an audio shape listens to.
      const std::string source = toUpper(valueText);
      if (source == "AUTO") {
        lfo.listen = 0;
      } else if (source == "PLAYLIST") {
        lfo.listen = 1;
      } else if (source == "INPUT") {
        lfo.listen = 2;
      } else {
        failRemoteCommand(std::string(verb) + " LISTEN: auto, playlist or input");
        return false;
      }
    } else if (what == "RATE") {
      if (value <= 0.0 || value > 40.0) {
        failRemoteCommand(std::string(verb) + " RATE: hertz, 0-40");
        return false;
      }
      lfo.rateHz = static_cast<float>(value);
    } else if (what == "DEPTH" || what == "PHASE") {
      if (value < 0.0 || value > 1.0) {
        failRemoteCommand(std::string(verb) + " " + what + ": 0-1");
        return false;
      }
      (what == "DEPTH" ? lfo.depth : lfo.phase) = static_cast<float>(value);
    } else if (what == "BEATS") {
      if (value < 0.25 || value > 64.0) {
        failRemoteCommand(std::string(verb) + " BEATS: 0.25-64");
        return false;
      }
      lfo.beats = static_cast<float>(value);
    } else {
      failRemoteCommand(std::string(verb) + ": on | off | shape <s> | rate <hz> | "
                        "depth <0-1> | phase <0-1> | sync <on|off> | beats <n> | "
                        "listen <auto|playlist|input>");
      return false;
    }
    return true;
  }

  // A COMMAND THAT GOES WRONG IS AN ERR, NEVER THE END OF THE SHOW. An
  // exception out of any verb (a path the system refuses, a number too big)
  // used to run to the top and end Deckboy, from one line sent by a remote.
  void handleRemoteCommand(const std::string& rawCommand) {
    try {
      dispatchRemoteCommand(rawCommand);
    } catch (const std::exception& e) {
      failRemoteCommand(std::string("that command failed: ") + e.what());
      showLog("CONTROL-FAILED", rawCommand.substr(0, 80) + ": " + std::string(e.what()).substr(0, 200));
    }
  }

  // A COMMAND THE SHOW BROUGHT WITH IT: a script cue's line, a dashboard
  // button, a MIDI row. The show may be somebody else's, so it runs like the
  // operator's own command except for the verbs that decide who may control
  // this computer (showVerbNeedsTheDesk). Those stay in the operator's hands.
  void handleShowCommand(const std::string& command) {
    struct Depth {
      int& depth;
      explicit Depth(int& d) : depth(d) { ++depth; }
      ~Depth() { --depth; }
    } fromShow(showCommandDepth_);
    handleRemoteCommand(command);
  }

  void dispatchRemoteCommand(const std::string& rawCommand) {
    // Cleared only by falling off the end of this function (see the note
    // there); processRemoteCommands reads it to answer the caller OK or ERR.
    // Set here rather than at the call site so a nested dispatch — "DECK 1 GO"
    // re-entering with "GO" — reports on the verb that actually ran.
    remoteCommandRecognized_ = true;
    remoteCommandError_.clear();
    // ONE GATE FOR EVERY LEVEL. Nested commands come back through here, so
    // checking here checks all of them, however they were wrapped.
    struct DispatchDepth {
      int& depth;
      explicit DispatchDepth(int& d) : depth(d) { ++depth; }
      ~DispatchDepth() { --depth; }
    } dispatchDepth(remoteDispatchDepth_);
    if (remoteDispatchDepth_ > kMaxRemoteDispatchDepth) {
      // A loop (a dashboard slot that reaches itself through DECK, say) is
      // an error the operator can read, never a crash in the middle of a show.
      failRemoteCommand("commands nested more than " + std::to_string(kMaxRemoteDispatchDepth) +
                        " deep: a dashboard slot or script that runs itself?");
      showLog("CONTROL-REFUSED", "dispatch depth limit: " + rawCommand.substr(0, 80));
      return;
    }
    if (remoteCallerIsNetwork_ && remoteVerbIsLocalOnly(rawCommand)) {
      failRemoteCommand("only accepted from this computer");
      const auto words = splitWhitespace(rawCommand);
      showLog("CONTROL-REFUSED", "local-only verb from another machine: " +
                                 (words.empty() ? std::string() : toUpper(words[0])));
      return;
    }
    if (showCommandDepth_ > 0 && showVerbNeedsTheDesk(rawCommand)) {
      failRemoteCommand("not from a show: change it in Settings");
      const auto words = splitWhitespace(rawCommand);
      showLog("CONTROL-REFUSED", "access command stored in the show: " + (words.empty() ? std::string() : toUpper(words[0])));
      return;
    }
    const bool operatorPeer = remoteCallerIsNetwork_ || remoteOperatorPeer_;
    if (deckboy::operator_lock::denied(networkOperatorLock_.load(), operatorPeer, rawCommand)) {
      // Reuse the fully translated local-only warning; the control protocol
      // keeps the precise lock reason without translating command replies.
      failRemoteCommand("only accepted from this computer");
      remoteCommandError_ = "network operator lock is on";
      return;
    }
    auto parts = splitWhitespace(rawCommand);
    if (parts.empty()) {
      return;
    }

    std::string command = toUpper(parts[0]);
    if (command == "COMPUTERS") {
      // Which other computers shows may look for files on. The question's own
      // answers, for a desk with nobody in front of it.
      auto& known = deckboy::computers::Known::get();
      const std::string action = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      const std::string name = parts.size() > 2 ? deckboy::computers::lower(parts[2]) : std::string();
      if (parts.size() == 3 && action == "ALLOW") allowComputers({name});
      else if (parts.size() == 3 && action == "REFUSE") refuseComputers({name});
      else if (parts.size() == 3 && action == "FORGET") {
        if (!known.forget(name)) { failRemoteCommand("COMPUTERS: " + name + " isn't on the list"); return; }
      } else if (parts.size() != 1) {
        failRemoteCommand("COMPUTERS: expected COMPUTERS, or ALLOW, REFUSE or FORGET and a computer's name");
        return;
      }
      const auto list = [](const std::vector<std::string>& names) {
        std::string text;
        for (const std::string& each : names) text += (text.empty() ? "" : ",") + each;
        return text.empty() ? std::string("none") : text;
      };
      const auto waiting = computersWaiting();
      std::vector<std::string> refused;
      for (const std::string& each : project_.heldComputers) {
        if (std::find(waiting.begin(), waiting.end(), each) == waiting.end()) refused.push_back(each);
      }
      remoteCommandDetail_ = "waiting=" + list(waiting) + " refused=" + list(refused) + " allowed=" + list(known.allowedNames());
      return;
    }
    if (command == "SHOWLOCK") {
      const auto action = parts.size() == 2 ? toUpper(parts[1]) : std::string();
      if (parts.size() == 1 || action == "STATUS") {
        remoteCommandDetail_ = networkOperatorLock_.load() ? "network operator lock ON" : "network operator lock OFF";
      } else if (operatorPeer) {
        failRemoteCommand("only accepted from this computer");
      } else if (action == "ON" || action == "OFF") {
        networkOperatorLock_.store(action == "ON");
        remoteCommandDetail_ = "network operator lock " + action;
        showLog("CONTROL", remoteCommandDetail_);
      } else {
        failRemoteCommand("SHOWLOCK ON|OFF|STATUS");
      }
      return;
    }
    if (command == "INCIDENT") {
      // Require the actual top-level local request, not merely "not marked
      // as network" (a queued hardware command or delayed macro isn't local
      // operator authorization for the recorder).
      if (!incidentDirectLocal_ || remoteDispatchDepth_ != 1) {
        failRemoteCommand("only accepted from this computer");
        remoteCommandError_ = "INCIDENT requires a direct loopback TCP connection";
        return;
      }
      const auto sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      if (sub == "READ" && parts.size() <= 4) {
        std::uint64_t after = 0, limit = 32;
        if ((parts.size() > 2 && !deckboy::incident::parseUnsigned(parts[2], after)) ||
            (parts.size() > 3 && !deckboy::incident::parseUnsigned(parts[3], limit)) ||
            limit == 0 || limit > deckboy::incident::Trail<>::kReadMax) {
          failRemoteCommand("INCIDENT READ [after-sequence] [1-64]");
          return;
        }
        const auto status = incidentStatus();
        std::ostringstream out;
        out << "oldest=" << status.oldest << " newest=" << status.newest
            << " overwritten=" << status.overwritten
            << " gap=" << (status.oldest && after < status.oldest - 1 ? "yes" : "no");
        const auto read = incidentTrail_ ? incidentTrail_->readAfter(after, static_cast<std::size_t>(limit),
          [&](const deckboy::incident::Event& event) {
            out << " | " << event.sequence << " +" << event.monotonicMs << "ms "
                << deckboy::incident::token(event.kind) << " " << event.a << "," << event.b << "," << event.c;
          }) : 0;
        out << " | count=" << read;
        remoteCommandDetail_ = out.str();
        return;
      }
      if (parts.size() > 2) {
        failRemoteCommand("INCIDENT ON|OFF|STATUS|MARK|CLEAR|READ [after] [limit]");
        return;
      }
      if (sub == "ON") {
        if (!incidentTrail_) incidentTrail_ = std::make_unique<deckboy::incident::Trail<>>();
        incidentTrail_->start(SDL_GetTicks());
      } else if (sub == "OFF") {
        if (incidentTrail_) incidentTrail_->freeze(SDL_GetTicks());
      } else if (sub == "MARK") {
        if (!incidentTrail_ || !incidentTrail_->enabled()) {
          failRemoteCommand("INCIDENT ON");
          remoteCommandError_ = "INCIDENT is off";
          return;
        }
        noteIncident(deckboy::incident::Kind::Mark);
      } else if (sub == "CLEAR") {
        if (incidentTrail_ && !incidentTrail_->clear()) {
          failRemoteCommand("INCIDENT OFF");
          remoteCommandError_ = "freeze INCIDENT before clearing";
          return;
        }
      } else if (sub != "STATUS") {
        failRemoteCommand("INCIDENT ON|OFF|STATUS|MARK|CLEAR|READ [after] [limit]");
        return;
      }
      const auto status = incidentStatus();
      remoteCommandDetail_ = std::string("enabled=") + (status.enabled ? "yes" : "no") +
          " retained=" + std::to_string(status.size) + "/" + std::to_string(status.capacity) +
          " overwritten=" + std::to_string(status.overwritten) + " oldest=" + std::to_string(status.oldest) +
          " newest=" + std::to_string(status.newest) + " RAM-only";
      return;
    }
    // The sync conductor's verbs (app_network.ipp, SYNC_DESIGN.md). Four
    // different verbs, one branch each; handleSyncCommand tells them apart.
    if (command == "FOLLOW") {
      handleSyncCommand(parts);
      return;
    }
    if (command == "UNFOLLOW") {
      handleSyncCommand(parts);
      return;
    }
    if (command == "TIME") {
      handleSyncCommand(parts);
      return;
    }
    if (command == "SYNC") {
      handleSyncCommand(parts);
      return;
    }
    // SURF DROP|CLEAR|BEACH|THINGS (app_cue_mgmt.ipp): what goes into the sea.
    if (command == "SURF") {
      handleSurfCommand(parts);
      return;
    }
    // RIPPLE DROP [n]: a ring (or n, up to 8) in every Mega Ripple on air --
    // for Companion, a MIDI map or a script cue to drop one on cue.
    if (command == "RIPPLE") {
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (sub != "DROP") {
        failRemoteCommand("RIPPLE DROP [1-8]");
        return;
      }
      int n = 1;
      if (parts.size() > 2) {
        // A count out of range is an error, never quietly clamped (CLAUDE.md, Remote Protocol).
        const std::string& t = parts[2];
        n = !t.empty() && t.find_first_not_of("0123456789") == std::string::npos && t.size() < 4 ? std::atoi(t.c_str()) : 0;
        if (n < 1 || n > 8) {
          failRemoteCommand("RIPPLE DROP: a count from 1 to 8, not \"" + t + "\"");
          return;
        }
      }
      deckboy::effects::detail::gMegaRippleDrops.fetch_add(static_cast<std::uint32_t>(n));
      remoteCommandDetail_ = std::to_string(n) + (n == 1 ? " drop" : " drops");
      return;
    }
    // A verb a private extra brought (see core/private_extras.hpp).
    if (const auto* extra = deckboy::extras::findCommand(command)) {
      if (command == "PLINTH" && !project_.plinthOpen) {
        remoteCommandRecognized_ = false;
        return;
      }
      std::string reply;
      if (extra->run(parts, reply)) {
        remoteCommandDetail_ = reply;
      } else {
        failRemoteCommand(command + ": " + reply);
      }
      return;
    }
    auto parseCueIndex = [&](size_t tokenIndex) -> std::optional<int> {
      if (tokenIndex >= parts.size()) {
        return std::nullopt;
      }
      try {
        int index = std::stoi(parts[tokenIndex]);
        if (index < 1 || index > static_cast<int>(focusedDeck().cues.size())) {
          return std::nullopt;
        }
        return index - 1;
      } catch (...) {
        return std::nullopt;
      }
    };
    auto parseNumber = [&](size_t tokenIndex, bool allowPercent = false) -> std::optional<double> {
      if (tokenIndex >= parts.size()) {
        return std::nullopt;
      }
      try {
        std::size_t consumed = 0;
        const double value = deckboy::core::utils::finiteStod(parts[tokenIndex], &consumed);
        const bool complete = consumed == parts[tokenIndex].size() ||
          (allowPercent && consumed + 1 == parts[tokenIndex].size() && parts[tokenIndex].back() == '%');
        if (complete && std::isfinite(value)) {
          return value;
        }
      } catch (...) {
      }
      failRemoteCommand(command + ": expected a finite number, got " + parts[tokenIndex]);
      return std::nullopt;
    };
    // As above, but what follows the number is let be ("50%", "30s"), because
    // the verbs that read with atof always took it. A word with no number in
    // it is refused: atof made it 0, so VJ MIX with a mistyped level threw the
    // fader to side A, and MATRIX SET silenced the screen's sound, with an OK.
    auto leadingNumber = [&](size_t tokenIndex) -> std::optional<double> {
      if (tokenIndex < parts.size()) {
        const char* text = parts[tokenIndex].c_str();
        char* end = nullptr;
        const double value = deckboy::core::utils::finiteStrtod(text, &end);
        if (end != text && *end != ':') return value;   // 1:30 is not 1
      }
      failRemoteCommand(command + ": expected a number, got " +
                        (tokenIndex < parts.size() ? parts[tokenIndex].substr(0, 60) : std::string("nothing")));
      return std::nullopt;
    };
    auto parseToggleWord = [&](size_t tokenIndex) -> std::optional<bool> {
      if (tokenIndex >= parts.size()) {
        return std::nullopt;
      }
      std::string value = toUpper(parts[tokenIndex]);
      if (value == "ON" || value == "1" || value == "TRUE") {
        return true;
      }
      if (value == "OFF" || value == "0" || value == "FALSE") {
        return false;
      }
      return std::nullopt;
    };
    // A WORD THAT IS NOT ON/OFF IS AN ERROR, not a toggle. A bare verb toggles;
    // "LOOP nonsense" toggled too and answered OK (audit, 2026-12-12), so a
    // typo in a script flipped the setting it meant to set.
    auto toggleWordIsBad = [&](size_t tokenIndex) -> bool {
      if (tokenIndex >= parts.size()) return false;
      const std::string value = toUpper(parts[tokenIndex]);
      if (value == "ON" || value == "1" || value == "TRUE" || value == "OFF" || value == "0" ||
          value == "FALSE" || value == "TOGGLE") {
        return false;
      }
      failRemoteCommand(command + ": '" + parts[tokenIndex] + "' is not ON, OFF or TOGGLE");
      return true;
    };

    // A TALLY EDGE, from whichever integration saw it. The watchers run on
    // their own threads and cannot touch the decks, so the edge comes through
    // here and lands on the main thread like every other command.
    // DEFAULTS [STATUS] | SAVE | FORGET: what NEW starts from (this show
    // without its cues). FORGET over the network needs no second press, and
    // RESET, its old name, still works. Neither touches the open show.
    // DESKSETTINGS [STATUS] | RESET: this computer's own settings (theme,
    // language, sounds, scale, network control...; isDeskSettingKey). RESET
    // over the network needs no second press, like DEFAULTS FORGET.
    // CUEGROUP [STATUS] | MAKE | UNGROUP | MODE SEQUENCE|MULTIOUT | FOLD | OPEN
    // (app_groups.ipp). GROUP is the saved-selection verb, hence the name.
    // CUEPICTURE [STATUS] | AUTO | FILE <path> | FRAME | ROWS [ON|OFF]
    // (app_thumbnails.ipp): the selected cue's row picture, the desk switch.
    // FLY (app_controllers.ipp): a stick moves the picture on air.
    if (command == "FLY") {
      handleFlyCommand(parts);
      return;
    }
    // CONTROLLERS (app_controllers.ipp): game controllers and their maps.
    if (command == "CONTROLLERS") {
      handleControllersCommand(parts);
      return;
    }
    if (command == "CUEPICTURE") {
      handleCuePictureCommand(parts);
      return;
    }
    if (command == "CUEGROUP") {
      handleCueGroupCommand(parts);
      return;
    }
    // CUEOUTPUT [ALL | <output number>]: which output the selected cue plays
    // on (one output per cue: app_lanes.ipp). Bare: say what it is.
    if (command == "CUEOUTPUT") {
      Cue* cue = selectedCueMutable();
      if (!cue) { failRemoteCommand("CUEOUTPUT: select a cue first"); return; }
      if (parts.size() > 1) {
        if (!cueCanTargetOneOutput(*cue)) {
          failRemoteCommand("CUEOUTPUT: this cue has no picture to send to one output");
          return;
        }
        const std::string want = toUpper(parts[1]);
        int target = -1;
        if (want != "ALL" && want != "PLAYLIST'S" && want != "PLAYLISTS" && want != "PLAYLIST") {
          const auto n = parseNumber(1);
          const int count = static_cast<int>(project_.outputs.size());
          if (!n || *n < 1 || *n > count || std::floor(*n) != *n) {
            failRemoteCommand(deckboy::core::i18n::format("CUEOUTPUT: PLAYLIST'S or an output from 1 to {1}",
                                                          {std::to_string(count)}));
            return;
          }
          target = static_cast<int>(*n) - 1;
        }
        cue->outputTarget = target;
        markProjectDirty();
      }
      remoteCommandDetail_ = "output " + cueOutputLabel(*cue);
      if (cueOutputUnseen(*cue, project_.focusedDeckIndex)) {
        remoteCommandDetail_ += " (it does not show this playlist, so this cue plays nowhere)";
      }
      return;
    }
    // SEPARATOR [ABOVE|BELOW] <text> and WAIT [BEFORE|AFTER] <seconds>: a
    // heading, or a wait that keeps the picture, beside the selected cue on
    // the focused playlist (below / after when not said).
    if (command == "SEPARATOR" || command == "WAIT") {
      const bool separatorCmd = command == "SEPARATOR";
      std::size_t first = 1;
      bool before = false;
      if (parts.size() > 1) {
        const std::string where = toUpper(parts[1]);
        if (where == "ABOVE" || where == "BEFORE") { before = true; first = 2; }
        else if (where == "BELOW" || where == "AFTER") { first = 2; }
      }
      const int deckIndex = std::clamp(project_.focusedDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1);
      const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
      const int at = deck.selectedIndex < 0 ? static_cast<int>(deck.cues.size())
                                            : deck.selectedIndex + (before ? 0 : 1);
      const std::string rest = parts.size() > first ? joinParts(parts, first) : std::string();
      if (separatorCmd) {
        addSeparatorCue(deckIndex, at, rest);
      } else {
        char* end = nullptr;
        const double seconds = deckboy::core::utils::finiteStrtod(trim(rest).c_str(), &end);
        if (trim(rest).empty() || !end || *end != '\0' || !(seconds > 0.0) || !std::isfinite(seconds)) {
          failRemoteCommand("WAIT: [BEFORE|AFTER] <seconds, more than 0>");
          return;
        }
        addWaitCue(deckIndex, at, seconds);
      }
      remoteCommandDetail_ = std::string(separatorCmd ? "separator" : "wait") + " at " + std::to_string(at + 1);
      return;
    }
    // TBAR [STATUS] | HOLD | RUN | CUT, and CUT on its own: a running
    // transition on the focused playlist (Pocket's verb, the desk's half).
    if (command == "TBAR" || command == "CUT") {
      const int deckIndex = std::clamp(project_.focusedDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1);
      const std::string sub = command == "CUT" ? std::string("CUT")
                            : parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      if (sub == "HOLD") {
        if (!holdRunningTransition(deckIndex)) { failRemoteCommand("TBAR HOLD: no transition is running"); return; }
      } else if (sub == "RUN") {
        if (!runHeldTransition(deckIndex)) { failRemoteCommand("TBAR RUN: no transition is held"); return; }
      } else if (sub == "CUT") {
        if (!cutRunningTransition(deckIndex)) { failRemoteCommand("CUT: no transition is running"); return; }
      } else if (sub != "STATUS") {
        failRemoteCommand("TBAR: STATUS | HOLD | RUN | CUT");
        return;
      }
      const MediaEngine* engine = transitionEngine(deckIndex);
      char line[128];
      std::snprintf(line, sizeof line, "held=%d progress=%.3f seconds=%.2f active=%d",
                    engine && engine->transitionHeld() ? 1 : 0, engine ? engine->outgoingProgress01() : 1.0,
                    engine ? engine->outgoingSeconds() : 0.0, transitionCanBeCut(deckIndex) ? 1 : 0);
      remoteCommandDetail_ = line;
      return;
    }
    // CREW [STATUS] | ON | OFF: the crew pages (/crew) on the phone's server.
    if (command == "CREW") {
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "STATUS";
      if (parts.size() > 2 || (sub != "STATUS" && sub != "ON" && sub != "OFF")) {
        failRemoteCommand("CREW: STATUS | ON | OFF");
        return;
      }
      if (sub != "STATUS" && !setCrewPagesEnabled(sub == "ON")) return;   // refused: the reason is sent
      remoteCommandDetail_ = crewPagesStatus();
      return;
    }
    // DESKNAME [<name> | CLEAR]: this desk's name on the network.
    if (command == "DESKNAME") {
      if (parts.size() > 1) {
        const std::string value = joinParts(parts, 1);
        setDeskName(toUpper(value) == "CLEAR" ? std::string() : value);
      }
      remoteCommandDetail_ = project_.deskName.empty() ? std::string("not set (Deckboy)") : project_.deskName;
      return;
    }
    if (command == "DESKSETTINGS") {
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      if (sub == "RESET") {
        resetDeskSettings(true);
        return;
      }
      if (sub != "STATUS") {
        failRemoteCommand("DESKSETTINGS: STATUS | RESET");
        return;
      }
      serviceDeskSettings();
      remoteCommandDetail_ = "theme=" + project_.theme + " language=" + project_.language +
                             " sounds=" + std::string(project_.uiSoundsEnabled ? "on" : "off") +
                             " file=" + deskSettingsFile().string();
      return;
    }
    if (command == "DEFAULTS") {
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      if (sub == "SAVE") {
        if (!saveShowDefaults()) failRemoteCommand("DEFAULTS: could not save");
        return;
      }
      if (sub == "FORGET" || sub == "RESET") {
        resetShowDefaults(true);
        return;
      }
      if (sub != "STATUS") {
        failRemoteCommand("DEFAULTS: STATUS | SAVE | FORGET");
        return;
      }
      remoteCommandDetail_ = haveShowDefaults() ? "my defaults, saved " + showDefaultsSavedLabel()
                                                : std::string("factory settings");
      return;
    }

    // NEWSHOW: what NEW on the desk does, with the same guard -- with
    // anything live or unsaved it must be sent twice within 2.5 s.
    if (command == "NEWSHOW") {
      if (!requestNewShow()) {
        failRemoteCommand("NEWSHOW: something is live or unsaved -- send NEWSHOW again within 2.5 s");
      }
      return;
    }

    if (command == "TALLYEVENT") {
      if (parts.size() > 1) {
        const std::string state = toUpper(parts[1]);
        const std::string source = parts.size() > 2 ? parts[2] : std::string("tally");
        if (state == "ON" || state == "OFF") {
          handleTallyTransition(state == "ON", source.c_str());
        } else {
          failRemoteCommand("TALLYEVENT wants ON or OFF");
        }
      } else {
        failRemoteCommand("TALLYEVENT wants ON or OFF");
      }
      return;
    }
    if (command == "ATEMEVENT") {
      if (parts.size() > 1) {
        handleAtemEventPayload(joinParts(parts, 1));
      }
      return;
    }
    if (command == "NDIEVENT") {
      if (parts.size() > 1) {
        handleNdiTriggerPayload(joinParts(parts, 1));
      }
      return;
    }
    if (command == "NMCEVENT") {
      if (parts.size() > 1) {
        handleNmcSyncPayload(joinParts(parts, 1));
      }
      return;
    }
    if (command == "ARTNETEVENT") {
      if (parts.size() > 2) {
        try {
          int channel = std::stoi(parts[1]);
          int value = std::stoi(parts[2]);
          handleArtNetEvent(channel, value);
        } catch (...) {
        }
      }
      return;
    }
    if (command == "MTCEXT" || command == "TIMECODEEXT") {
      if (!project_.mtcIngestEnabled) {
        return;
      }
      if (auto seconds = parseNumber(1); seconds) {
        double fpsHint = focusedDeck().timecodeFps;
        if (auto fps = parseNumber(2); fps) {
          fpsHint = *fps;
        }
        ingestIntegrationTimecode(*seconds, fpsHint);
      }
      return;
    }
    if (command == "LTCEXT" || command == "TIMECODELTC") {
      if (!project_.ltcIngestEnabled) {
        return;
      }
      if (auto seconds = parseNumber(1); seconds) {
        double fpsHint = focusedDeck().timecodeFps;
        if (auto fps = parseNumber(2); fps) {
          fpsHint = *fps;
        }
        ingestIntegrationTimecode(*seconds, fpsHint);
      }
      return;
    }

    if (command == "PING") {
      triggerToast("companion ping");
      return;
    }
    if (command == "DECK") {
      // Each of the three ways out used to be a bare return, which reads as
      // OK: `DECK 3 STATUS` with two decks answered "OK DECK" and then did not
      // run the STATUS at all.
      if (parts.size() < 2) {
        failRemoteCommand("DECK: expected a deck number");
        return;
      }
      int deckIndex = -1;
      try {
        deckIndex = std::stoi(parts[1]) - 1;
      } catch (...) {
        failRemoteCommand("DECK: '" + parts[1] + "' is not a deck number");
        return;
      }
      if (!setFocusedDeckIndex(deckIndex)) {
        failRemoteCommand("DECK: there is no deck " + parts[1] + " (" +
                          std::to_string(project_.decks.size()) + " open)");
        return;
      }
      if (parts.size() > 2) {
        handleRemoteCommand(joinParts(parts, 2));
      }
      return;
    }
    if (command == "DECKNEXT") {
      cycleFocusedDeck(1);
      return;
    }
    if (command == "DECKPREV" || command == "DECKPREVIOUS") {
      cycleFocusedDeck(-1);
      return;
    }
    if (command == "DECKADD" || command == "NEWDECK") {
      // AND THE MESSAGE ITSELF WAS FALSE. "single deck only" is not true: the
      // app carries up to kMaxDecks and VJ mode adds the second precisely so
      // there is something to mix. Only this verb cannot do it, so that is
      // what it now says -- a refusal that misdescribes the app sends the
      // caller looking for a limit that is not there, which is what happened.
      //
      // UNDERSTOOD BUT CANNOT ACT, which is failRemoteCommand's whole purpose:
      // the operator still gets the toast and the caller gets the reason. This
      // answered a plain OK, so over the socket a refusal was indistinguishable
      // from success -- somebody drove it, believed decks were being created,
      // and concluded STATUS was lying about decks=1.
      // It can now. This refused for as long as there was no general way to
      // create a deck; master cues made that a real limit rather than a
      // curiosity, because a master fires OTHER decks.
      if (addDeck()) {
        remoteCommandDetail_ = "decks: " + std::to_string(project_.decks.size());
      }
      return;
    }
    if (command == "CHECK" || command == "BROKEN") {
      if (command == "CHECK" && parts.size() == 2 && toUpper(parts[1]) == "DISPLAYS") {
        remoteCommandDetail_ = displayIdentityReport();
        return;
      }
      if (parts.size() == 2 && toUpper(parts[1]) == "PERFORMANCE") {
        remoteCommandDetail_ = performanceCheckStatus();
        return;
      }
      // CHECK        -> list everything wrong with the show
      // CHECK <n>    -> jump to the nth problem
      //
      // The validation TAKE already does, run across the whole show before
      // doors instead of one cue at a time during it.
      const std::vector<ShowProblem> problems = scanShowForProblems();
      if (problems.empty()) {
        remoteCommandDetail_ = "nothing broken";
        return;
      }
      if (parts.size() > 1 && toUpper(parts[1]) == "LIST") {
        openShowProblemList();     // what the CHECK button opens
        remoteCommandDetail_ = std::to_string(problems.size()) + " listed";
        return;
      }
      if (parts.size() > 1) {
        int which = 0;
        try {
          which = std::stoi(parts[1]) - 1;
        } catch (...) {
          failRemoteCommand("CHECK: expected a problem number");
          return;
        }
        if (which < 0 || which >= static_cast<int>(problems.size())) {
          failRemoteCommand("CHECK: there are " +
                            std::to_string(problems.size()) + " problems");
          return;
        }
        const ShowProblem& p = problems[which];
        revealShowProblem(p);
        remoteCommandDetail_ = showProblemPlace(p) + ": " + p.what;
        return;
      }
      std::ostringstream out;
      out << problems.size() << (problems.size() == 1 ? " problem" : " problems");
      int shown = 0;
      for (const auto& p : problems) {
        if (shown++ >= 12) {             // a socket reply, not a report
          out << " | ...";
          break;
        }
        out << " | " << (shown) << ") " << showProblemPlace(p) << ": " << p.what;
      }
      remoteCommandDetail_ = out.str();
      return;
    }
    if (command == "PREWAIT" || command == "POSTWAIT" || command == "CONTINUE") {
      // The sequencing spine, over the wire. These three fields have existed
      // in the show file since the spine landed and NOTHING could set them --
      // no inspector row, no verb. They persisted perfectly and did nothing.
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand(command + ": select a cue first");
        return;
      }
      if (command == "CONTINUE") {
        if (parts.size() < 2) {
          remoteCommandDetail_ = std::string("continue: ") +
                                 cueContinueModeToken(cue->continueMode);
          return;
        }
        const std::string mode = toUpper(parts[1]);
        if (mode == "OFF" || mode == "NONE" || mode == "DONOTCONTINUE") {
          cue->continueMode = CueContinueMode::DoNotContinue;
        } else if (mode == "AUTO" || mode == "AUTOCONTINUE" || mode == "CONTINUE") {
          cue->continueMode = CueContinueMode::AutoContinue;
        } else if (mode == "FOLLOW" || mode == "AUTOFOLLOW") {
          cue->continueMode = CueContinueMode::AutoFollow;
        } else {
          failRemoteCommand("CONTINUE: use OFF, AUTO (from the start) or FOLLOW (from the end)");
          return;
        }
        markProjectDirty();
        remoteCommandDetail_ = std::string("continue: ") +
                               cueContinueModeToken(cue->continueMode);
        return;
      }
      double& field = (command == "PREWAIT") ? cue->preWaitSeconds : cue->postWaitSeconds;
      if (parts.size() < 2) {
        remoteCommandDetail_ = toLower(command) + ": " + formatSeconds(field);
        return;
      }
      try {
        // Clamped at zero rather than trusted: a negative pre-wait would ask
        // for a cue to start before its own GO.
        field = std::max(0.0, deckboy::core::utils::finiteStod(parts[1]));
      } catch (...) {
        failRemoteCommand(command + ": expected seconds");
        return;
      }
      markProjectDirty();
      remoteCommandDetail_ = toLower(command) + ": " + formatSeconds(field);
      return;
    }
    if (command == "PENDING") {
      // What a deck is about to take, and in how long. Nothing could see this.
      std::ostringstream out;
      bool any = false;
      for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
        const double left = pendingTakeRemaining(d);
        if (left < 0.0) continue;
        any = true;
        out << (any && !out.str().empty() ? " | " : "")
            << "deck " << (d + 1) << " in " << formatSeconds(left);
      }
      remoteCommandDetail_ = any ? out.str() : "nothing pending";
      return;
    }
    // OUTPUTS: the named outputs (Settings > Audio, OUTPUTS).
    //   OUTPUTS                                   -> each one, where it is, and whether it can be reached
    //   OUTPUTS ADD <name> CH <n>|<n>-<n+1> [DEVICE <device>]   (no DEVICE: the system output)
    //   OUTPUTS SET <name> [CH ...] [DEVICE <device>]
    //   OUTPUTS RENAME <name> TO <new name> | OUTPUTS REMOVE <name> | OUTPUTS CLEAR
    if (command == "OUTPUTS") {
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      // <name> [CH <ch>] [DEVICE <rest>], with a name that may have spaces in it.
      const auto parseSpec = [&](std::string& name, std::optional<int>& first, std::optional<int>& width,
                                 std::optional<std::string>& device) -> std::string {
        std::size_t i = 2;
        std::vector<std::string> nameParts;
        for (; i < parts.size(); ++i) {
          const std::string word = toUpper(parts[i]);
          if (word == "CH" || word == "DEVICE") break;
          nameParts.push_back(parts[i]);
        }
        name = trim(joinParts(nameParts, 0));
        while (i < parts.size()) {
          const std::string word = toUpper(parts[i]);
          if (word == "CH" && i + 1 < parts.size()) {
            const std::string ch = parts[i + 1];
            const std::size_t dash = ch.find('-');
            const int a = std::atoi(ch.c_str());
            if (a < 1) return "CH is a channel (3) or a pair (1-2)";
            if (dash != std::string::npos) {
              if (std::atoi(ch.c_str() + dash + 1) != a + 1) return "a pair is two channels side by side (1-2)";
              width = 2;
            } else {
              width = 1;
            }
            first = a;
            i += 2;
          } else if (word == "DEVICE") {
            std::vector<std::string> rest(parts.begin() + static_cast<std::ptrdiff_t>(i) + 1, parts.end());
            device = trim(joinParts(rest, 0));
            i = parts.size();
          } else {
            return "expected CH or DEVICE, not " + parts[i];
          }
        }
        return {};
      };
      if (sub.empty() || sub == "LIST") {
        if (project_.namedAudioOutputs.empty()) {
          remoteCommandDetail_ = "no named outputs";
          return;
        }
        std::string out;
        for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
          const NamedOutputReach reach = namedOutputReach(named);
          if (!out.empty()) out += " | ";
          out += named.name + ": " + namedOutputDeviceLabel(named) + " " + namedOutputChannelsLabel(named) +
                 (reach.reachable ? std::string(", ok") : ", unpatched: " + reach.why);
        }
        remoteCommandDetail_ = out;
        return;
      }
      if (sub == "ADD") {
        std::string name;
        std::optional<int> first, width;
        std::optional<std::string> device;
        if (const std::string bad = parseSpec(name, first, width, device); !bad.empty()) {
          failRemoteCommand("OUTPUTS ADD: " + bad);
          return;
        }
        if (!first) {
          failRemoteCommand("OUTPUTS ADD: expected <name> CH <n> or CH <n>-<n+1>");
          return;
        }
        if (const std::string why = addNamedOutput(name, device.value_or(std::string()), *first, *width);
            !why.empty()) {
          failRemoteCommand("OUTPUTS ADD: " + why);
          return;
        }
        remoteCommandDetail_ = cleanAudioOutputName(name);
        return;
      }
      if (sub == "SET") {
        std::string name;
        std::optional<int> first, width;
        std::optional<std::string> device;
        if (const std::string bad = parseSpec(name, first, width, device); !bad.empty()) {
          failRemoteCommand("OUTPUTS SET: " + bad);
          return;
        }
        for (NamedAudioOutput& named : project_.namedAudioOutputs) {
          if (named.name != name) continue;
          if (first) { named.firstChannel = *first; named.width = *width; }
          if (device) named.deviceName = *device;
          markProjectDirty();
          remoteCommandDetail_ = named.name + ": " + namedOutputDeviceLabel(named) + " " +
                                 namedOutputChannelsLabel(named);
          return;
        }
        failRemoteCommand("OUTPUTS SET: no output called " + name);
        return;
      }
      if (sub == "RENAME") {
        std::vector<std::string> from, to;
        bool past = false;
        for (std::size_t i = 2; i < parts.size(); ++i) {
          if (!past && toUpper(parts[i]) == "TO") { past = true; continue; }
          (past ? to : from).push_back(parts[i]);
        }
        if (const std::string why = renameNamedOutput(trim(joinParts(from, 0)), joinParts(to, 0));
            !why.empty()) {
          failRemoteCommand("OUTPUTS RENAME: " + why);
          return;
        }
        remoteCommandDetail_ = cleanAudioOutputName(joinParts(to, 0));
        return;
      }
      if (sub == "REMOVE" && parts.size() > 2) {
        const std::string name = trim(joinParts(parts, 2));
        if (!namedAudioOutput(name)) {
          failRemoteCommand("OUTPUTS REMOVE: no output called " + name);
          return;
        }
        removeNamedOutput(name);
        remoteCommandDetail_ = name + " removed";
        return;
      }
      if (sub == "CLEAR") {
        while (!project_.namedAudioOutputs.empty()) {
          removeNamedOutput(project_.namedAudioOutputs.front().name);
        }
        remoteCommandDetail_ = "no named outputs";
        return;
      }
      failRemoteCommand("OUTPUTS: expected ADD, SET, RENAME, REMOVE or CLEAR");
      return;
    }
    // PATCH: each playlist into the named outputs.
    //   PATCH                          -> every playlist's crosspoints
    //   PATCH <deck> <output> <dB>|OFF -> one crosspoint (dB -48 to +6)
    //   PATCH <deck> CLEAR             -> out of the patch, back to its own device
    //   PATCH ROUTE <deck>             -> the gains its engine is using, per destination
    if (command == "PATCH") {
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (sub.empty() || sub == "LIST") {
        std::string out;
        for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
          const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
          if (!out.empty()) out += " | ";
          out += "deck " + std::to_string(d + 1) + ":";
          if (deck.audioPatch.empty()) {
            out += " not in the patch";
            continue;
          }
          for (const AudioPatchPoint& point : deck.audioPatch) {
            out += " " + point.output + " " + audioPatchLevelLabel(point.gainDb);
          }
        }
        remoteCommandDetail_ = out;
        return;
      }
      if (sub == "ROUTE") {
        const int d = parts.size() > 2 ? std::atoi(parts[2].c_str()) - 1 : project_.focusedDeckIndex;
        MediaEngine* engine = mediaEngineForDeck(d);
        DeckRuntime* runtime = runtimeForDeck(d);
        if (!engine || !runtime) {
          failRemoteCommand("PATCH ROUTE: no deck " + (parts.size() > 2 ? parts[2] : std::string()));
          return;
        }
        if (!engine->patchRoutingActive()) {
          remoteCommandDetail_ = "deck " + std::to_string(d + 1) + " is not in the patch";
          return;
        }
        // dest:channel=L,R gains for every crosspoint that is not silent.
        const DeckPatchPlan plan = deckPatchPlan(d);
        std::string out = runtime->patchSignature;
        for (int dest = 0; dest < MediaEngine::kMaxAudioDestinations; ++dest) {
          for (int ch = 0; ch < 8; ++ch) {
            const float l = engine->patchGain(dest, 0, ch);
            const float r = engine->patchGain(dest, 1, ch);
            if (l == 0.0f && r == 0.0f) continue;
            char cell[64];
            std::snprintf(cell, sizeof(cell), " %d:%d=%.3f,%.3f", dest, ch + 1,
                          static_cast<double>(l), static_cast<double>(r));
            out += cell;
          }
        }
        // Object audio: each speaker's delay, in samples, where it has one.
        for (int dest = 0; dest < MediaEngine::kMaxAudioDestinations; ++dest) {
          for (int ch = 0; ch < 8; ++ch) {
            const int delay = engine->speakerDelaySamples(dest, ch);
            if (delay > 0) out += " delay " + std::to_string(dest) + ":" + std::to_string(ch + 1) + "=" + std::to_string(delay);
          }
        }
        for (const auto& o : plan.routing.outputs) {
          if (o.dest < 0) out += " " + o.name + "=unreached";
        }
        remoteCommandDetail_ = out;
        return;
      }
      const int d = std::atoi(parts[1].c_str()) - 1;
      if (d < 0 || d >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("PATCH: expected a deck number 1-" + std::to_string(project_.decks.size()));
        return;
      }
      if (parts.size() == 3 && toUpper(parts[2]) == "CLEAR") {
        project_.decks[static_cast<std::size_t>(d)].audioPatch.clear();
        markProjectDirty();
        remoteCommandDetail_ = "deck " + std::to_string(d + 1) + " out of the patch";
        return;
      }
      if (parts.size() < 4) {
        failRemoteCommand("PATCH: expected <deck> <output> <dB> or OFF");
        return;
      }
      const std::string level = toUpper(parts.back());
      std::vector<std::string> nameParts(parts.begin() + 2, parts.end() - 1);
      const std::string name = trim(joinParts(nameParts, 0));
      if (!namedAudioOutput(name)) {
        failRemoteCommand("PATCH: no output called " + name + " (OUTPUTS lists them)");
        return;
      }
      if (level == "OFF") {
        setAudioPatchPoint(d, name, std::nullopt);
        remoteCommandDetail_ = "deck " + std::to_string(d + 1) + " " + name + " off";
        return;
      }
      char* end = nullptr;
      const double db = deckboy::core::utils::finiteStrtod(parts.back().c_str(), &end);
      if (end == parts.back().c_str() || *end != '\0' || db < kAudioPatchMinDb || db > kAudioPatchMaxDb) {
        failRemoteCommand("PATCH: a level is dB from -48 to +6, or OFF");
        return;
      }
      setAudioPatchPoint(d, name, static_cast<float>(db));
      remoteCommandDetail_ = "deck " + std::to_string(d + 1) + " " + name + " " +
                             audioPatchLevelLabel(static_cast<float>(db));
      return;
    }
    if (command == "OBJECT") {        // app_object_audio.ipp
      handleObjectCommand(parts);
      return;
    }
    if (command == "SPEAKER") {
      handleSpeakerCommand(parts);
      return;
    }
    if (command == "MATRIX") {
      // MATRIX                    -> report the selected cue's routing
      // MATRIX SET <src> <dest> <0-100>   src 1=L 2=R, dest is 1-based
      // MATRIX SEED               -> open it, routed exactly as it is now
      // MATRIX CLEAR              -> back to the stereo pair
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("MATRIX: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("MATRIX: select a cue first");
        return;
      }
      Cue& cue = deck.cues[deck.selectedIndex];
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();

      if (sub.empty()) {
        if (cue.audioMatrix.empty()) {
          remoteCommandDetail_ = "off - outs " +
            std::to_string(cue.audioChannelMode ? 1 : cue.audioOutputPair * 2 + 1) + "-" +
            std::to_string(cue.audioChannelMode ? cueAudioSourceCount(cue) : cue.audioOutputPair * 2 + 2);
          return;
        }
        std::ostringstream out;
        out << cue.audioMatrix.size() << " point(s)";
        for (const AudioCrosspoint& p : cue.audioMatrix) {
          out << " | " << (cue.audioChannelMode ? std::to_string(p.source + 1) : (p.source == 0 ? "L" : "R")) << "->";
          if (p.output.empty()) {
            out << (p.dest + 1);
          } else {
            const NamedAudioOutput* named = namedAudioOutput(p.output);
            out << p.output << (named && named->width >= 2 ? (p.dest == 0 ? " L" : " R") : "");
          }
          out << " " << static_cast<int>(std::lround(p.gain * 100.0f)) << "%";
        }
        remoteCommandDetail_ = out.str();
        return;
      }
      if (sub == "SEED" || sub == "ON") {
        seedCueMatrixFromPair();
        remoteCommandDetail_ = std::to_string(cue.audioMatrix.size()) + " point(s)";
        return;
      }
      if (sub == "CLEAR" || sub == "OFF") {
        clearCueMatrix();
        remoteCommandDetail_ = "off";
        return;
      }
      // MATRIX SET <src> <output name> [L|R] <0-100>: by name, on a playlist
      // in the patch. A destination that is not a number is a name.
      if (sub == "SET" && parts.size() >= 5 && !parts[3].empty() &&
          !std::isdigit(static_cast<unsigned char>(parts[3][0]))) {
        const int src = std::atoi(parts[2].c_str());
        if (src < 1 || src > cueAudioSourceCount(cue)) {
          failRemoteCommand("MATRIX SET: source channel is out of range");
          return;
        }
        std::vector<std::string> nameParts(parts.begin() + 3, parts.end() - 1);
        int channel = 0;
        if (nameParts.size() > 1) {
          const std::string side = toUpper(nameParts.back());
          if (side == "L" || side == "R") {
            channel = side == "R" ? 1 : 0;
            nameParts.pop_back();
          }
        }
        const std::string name = trim(joinParts(nameParts, 0));
        const NamedAudioOutput* named = namedAudioOutput(name);
        if (!named) {
          failRemoteCommand("MATRIX SET: no output called " + name + " (OUTPUTS lists them)");
          return;
        }
        if (channel >= named->width) {
          failRemoteCommand("MATRIX SET: " + name + " is one channel");
          return;
        }
        if (!deckInPatch(deck)) {
          failRemoteCommand("MATRIX SET: this playlist is not in the patch, so it cannot reach " + name);
          return;
        }
        const auto typedPct = leadingNumber(parts.size() - 1);
        if (!typedPct) return;
        const double pct = *typedPct;
        if (pct < 0.0 || pct > 100.0) {
          failRemoteCommand("MATRIX SET: level is a percent from 0 to 100");
          return;
        }
        setCueMatrixGain(cue, src - 1, channel, static_cast<float>(pct / 100.0), name);
        refreshLiveCueAudioMatrix();
        remoteCommandDetail_ = (cue.audioChannelMode ? std::to_string(src) : std::string(src == 1 ? "L" : "R")) + "->" + name +
                               (named->width >= 2 ? (channel == 0 ? " L " : " R ") : " ") +
                               std::to_string(static_cast<int>(std::lround(pct))) + "%";
        return;
      }
      if (sub == "SET" && parts.size() >= 5) {
        int src = 0;
        int dest = 0;
        double pct = 0.0;
        try {
          src = std::stoi(parts[2]);
          dest = std::stoi(parts[3]);
          pct = deckboy::core::utils::finiteStod(parts[4]);
        } catch (...) {
          failRemoteCommand("MATRIX SET: expected <source 1-24> <dest> <0-100>");
          return;
        }
        // ONE-BASED ON THE WIRE, both of them, because that is how an operator
        // counts a channel and how every desk labels one. Refused rather than
        // clamped, the same rule MASTERVOL had to learn.
        if (src < 1 || src > cueAudioSourceCount(cue)) {
          failRemoteCommand("MATRIX SET: source channel is out of range");
          return;
        }
        if (dest < 1 || dest > kMaxAudioOutputs) {
          failRemoteCommand("MATRIX SET: destination is 1-" + std::to_string(kMaxAudioOutputs));
          return;
        }
        if (pct < 0.0 || pct > 100.0) {
          failRemoteCommand("MATRIX SET: level is a percent from 0 to 100");
          return;
        }
        setCueMatrixGain(cue, src - 1, dest - 1, static_cast<float>(pct / 100.0));
        refreshLiveCueAudioMatrix();
        remoteCommandDetail_ = (cue.audioChannelMode ? std::to_string(src) : std::string(src == 1 ? "L" : "R")) + "->" +
                               std::to_string(dest) + " " +
                               std::to_string(static_cast<int>(std::lround(pct))) + "%";
        return;
      }
      failRemoteCommand("MATRIX: expected SET <src> <dest> <0-100>, SEED or CLEAR");
      return;
    }
    // MIDINOTE <n> and OSCTRIGGER <address> are the network threads handing a
    // note or an address to the main thread; TRIGGER sets a cue's own.
    if (command == "MIDINOTE" && parts.size() >= 2) {
      handleMidiTriggerNote(std::atoi(parts[1].c_str()));
      return;
    }
    // INPUTMONITOR: the MIDI and OSC monitor's rows (JSON), or OPEN / CLOSE /
    // CLEAR / PAUSE / RESUME. See app_input_monitor.ipp.
    // Not MONITOR: that verb is the audio monitor's (MONITOR DEVICE / DECK /
    // ROOM, further down), and this one sat in front of it.
    if (command == "INPUTMONITOR") {
      handleInputMonitorCommand(parts);
      return;
    }
    // MIDIIN NOTE <n> <velocity> | CC <controller> <value>: what a controller
    // would send, through the handlers the MIDI thread itself calls -- so a
    // machine with no MIDI port (every CI runner) can check them. This
    // computer only (remoteVerbIsLocalOnly).
    //   NOTE <n> <vel> | NOTEOFF <n> | CC <c> <v> | PITCH <0-16383> |
    //   PRESSURE <v> | KEYPRESSURE <n> <v> | PROGRAM <n> | OSC <address> [<number>]
    //   each optionally followed by CH <1-16> (channel 1 otherwise).
    if (command == "MIDIIN") {
      const std::string kind = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (kind == "SYSEX") {
        // Network adapters keep separate provenance from TCP/web. Even with
        // SHOWLOCK off, a remote adapter cannot impersonate the MIDI wire.
        if (operatorPeer) {
          failRemoteCommand("only accepted from this computer");
          return;
        }
        // The same local-only command carries ALSA's raw frame from its
        // input thread and lets CI exercise the real show-control handler.
        const auto data = parts.size() == 3
          ? deckboy::showcontrol::decodeSysExToken(parts[2])
          : std::nullopt;
        if (!data) {
          failRemoteCommand("MIDIIN SYSEX <hex>");
          return;
        }
        onMidiSysEx(*data);
        remoteCommandDetail_ = "SysEx received";
        return;
      }
      if (kind == "OSC") {
        if (parts.size() < 3) {
          failRemoteCommand("MIDIIN OSC: an address, and optionally a number");
          return;
        }
        OscMessage osc;
        osc.address = parts[2];
        if (parts.size() > 3) osc.args.push_back(static_cast<float>(deckboy::core::utils::finiteAtofD(parts[3].c_str())));
        queueOscForMidiMap(osc, false, "MIDIIN");
        remoteCommandDetail_ = "OSC " + parts[2];
        return;
      }
      std::vector<std::string> args(parts.begin() + std::min<std::size_t>(2, parts.size()), parts.end());
      int channel = 1;
      if (args.size() >= 2 && toUpper(args[args.size() - 2]) == "CH") {
        channel = std::clamp(std::atoi(args.back().c_str()), 1, 16);
        args.resize(args.size() - 2);
      }
      auto arg = [&](std::size_t i) { return i < args.size() ? std::atoi(args[i].c_str()) : 0; };
      int status = 0;
      std::size_t need = 0;
      if (kind == "NOTE") { status = 0x90; need = 2; }
      else if (kind == "NOTEOFF") { status = 0x80; need = 1; }
      else if (kind == "CC") { status = 0xB0; need = 2; }
      else if (kind == "PITCH") { status = 0xE0; need = 1; }
      else if (kind == "PRESSURE") { status = 0xD0; need = 1; }
      else if (kind == "KEYPRESSURE") { status = 0xA0; need = 2; }
      else if (kind == "PROGRAM") { status = 0xC0; need = 1; }
      if (status == 0 || args.size() < need) {
        failRemoteCommand("MIDIIN: NOTE <n> <vel>, NOTEOFF <n>, CC <c> <v>, PITCH <0-16383>, "
                          "PRESSURE <v>, KEYPRESSURE <n> <v>, PROGRAM <n> or OSC <address> [<n>], "
                          "then CH <1-16> if not channel 1");
        return;
      }
      const int first = status == 0xE0 ? std::clamp(arg(0), 0, 16383) : std::clamp(arg(0), 0, 127);
      const int second = std::clamp(arg(1), 0, 127);
      onMidiChannelMessage(status, channel, first, second);
      remoteCommandDetail_ = kind + " " + std::to_string(first) +
                             (need > 1 ? " " + std::to_string(second) : std::string()) +
                             " ch " + std::to_string(channel);
      return;
    }
    // MIDIMAP: the MIDI map's rows (app_midi_map.ipp).
    if (command == "MIDIMAP") {
      handleMidiMapCommand(rawCommand);
      return;
    }
    if (command == "OSCTRIGGER" && parts.size() >= 2) {
      // Quiet when nothing answers: a controller sends plenty an operator
      // never meant for a cue, and every one of those used to vanish silently.
      const int fired = handleOscTrigger(parts[1]);
      remoteCommandDetail_ = std::to_string(fired) + (fired == 1 ? " cue" : " cues");
      return;
    }
    // TRIGGER                       -> the selected cue's triggers
    // TRIGGER KEY F5|NUM3|OFF       -> its hotkey
    // TRIGGER MIDI <0-127>|OFF      -> its MIDI note
    // TRIGGER OSC /addr|OFF         -> its OSC address
    // TRIGGER AT HH:MM[:SS]|OFF     -> its time of day (the same as SCHEDULE)
    if (command == "TRIGGER") {
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("TRIGGER: select a cue");
        return;
      }
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      const std::string arg = parts.size() > 2 ? trim(joinParts(parts, 2)) : std::string();
      const bool off = toUpper(arg) == "OFF" || toUpper(arg) == "NONE";
      if (sub == "KEY" && !arg.empty()) {
        const std::string k = toUpper(arg);
        const bool ok = off || (k.size() >= 2 && k[0] == 'F' &&
                                ((std::atoi(k.c_str() + 1) >= 1 && std::atoi(k.c_str() + 1) <= 10) ||
                                 k == "F12")) ||
                        (k.size() == 4 && k.rfind("NUM", 0) == 0 && std::isdigit(static_cast<unsigned char>(k[3])));
        if (!ok) {
          failRemoteCommand("TRIGGER KEY: F1-F10, F12, NUM0-NUM9 or OFF");
          return;
        }
        if (!off) {
          // A shortcut on this key moves to the cue, as learning it does.
          const int n = std::atoi(k.c_str() + (k[0] == 'F' ? 1 : 3));
          takeShortcutKeyForCue(k[0] == 'F' ? (n == 12 ? SDLK_F12 : static_cast<SDL_Keycode>(SDLK_F1 + n - 1))
                                            : (n == 0 ? SDLK_KP_0 : static_cast<SDL_Keycode>(SDLK_KP_1 + n - 1)));
        }
        cue->triggerHotkey = off ? std::string() : k;
      } else if (sub == "MIDI" && !arg.empty()) {
        const int note = off ? -1 : std::atoi(arg.c_str());
        if (note < -1 || note > 127) {
          failRemoteCommand("TRIGGER MIDI: a note 0-127 or OFF");
          return;
        }
        cue->triggerMidiNote = note;
      } else if (sub == "OSC" && !arg.empty()) {
        std::string a = off ? std::string() : arg;
        if (!a.empty() && a[0] != '/') a.insert(a.begin(), '/');
        cue->triggerOscAddress = a;
      } else if (sub == "AT" && !arg.empty()) {
        if (off) {
          cue->scheduledStartSeconds = -1.0;
        } else {
          int hh = 0, mm = 0, ss = 0;
          if (std::sscanf(arg.c_str(), "%d:%d:%d", &hh, &mm, &ss) < 2 ||
              hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 59) {
            failRemoteCommand("TRIGGER AT: HH:MM[:SS] or OFF");
            return;
          }
          cue->scheduledStartSeconds = hh * 3600.0 + mm * 60.0 + ss;
        }
        cue->scheduledStartFired = false;
      } else if (!sub.empty()) {
        failRemoteCommand("TRIGGER: KEY, MIDI, OSC or AT");
        return;
      }
      if (!sub.empty()) {
        markProjectDirty();
      }
      std::ostringstream out;
      out << "key " << (cue->triggerHotkey.empty() ? "-" : cue->triggerHotkey)
          << " | midi " << (cue->triggerMidiNote < 0 ? std::string("-") : std::to_string(cue->triggerMidiNote))
          << " | osc " << (cue->triggerOscAddress.empty() ? "-" : cue->triggerOscAddress)
          << " | at " << (cue->scheduledStartSeconds < 0.0 ? std::string("-")
                                                         : formatTimeOfDay(cue->scheduledStartSeconds));
      remoteCommandDetail_ = out.str();
      return;
    }
    // DEVAMP [<deck>]: the looping cue on that deck (or the focused one) plays
    // out its pass and ends.
    if (command == "DEVAMP") {
      int deckIndex = project_.focusedDeckIndex;
      if (parts.size() > 1) {
        deckIndex = std::atoi(parts[1].c_str()) - 1;
      }
      bool deferred = false;
      std::uint64_t exitPass = 0;
      if (!devampDeck(deckIndex, &deferred, &exitPass)) {
        failRemoteCommand("DEVAMP: no active looping cue on that deck");
        return;
      }
      remoteCommandDetail_ = deferred ? "exit deferred to already reserved pass " + std::to_string(exitPass) : "ends after this pass";
      return;
    }
    // AUDIOTRACK [NEXT|<n>]: which of the selected cue's sound tracks plays.
    if (command == "AUDIOTRACK") {
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("AUDIOTRACK: no cue selected");
        return;
      }
      if (parts.size() > 1) {
        const std::string arg = toUpper(parts[1]);
        if (arg == "NEXT") cycleSelectedAudioTrack();
        else {
          const int mode = arg == "ALL" ? 1 : arg == "CHANNELS" ? 2 : 0;
          const int track = mode ? cue->audioTrack : std::atoi(arg.c_str()) - 1;
          if (!selectAudioTrackMode(track, mode)) {
            failRemoteCommand("AUDIOTRACK: unavailable track or channel mode"); return;
          }
        }
      }
      remoteCommandDetail_ = selectedAudioTrackLabel(*cue);
      return;
    }
    // MEDIAMTX                -> where it is and what it carries
    // MEDIAMTX HOST <host>     -> where it runs (empty: this computer)
    // MEDIAMTX ADD <name>      -> one of its streams as a stream cue
    // MEDIAMTX PUBLISH [name]  -> the focused output's programme to it
    // SCOREFEED ... -> the scoreboard's data, for {{fields}} in lower thirds (app_score_feed.ipp)
    if (command == "SCOREFEED") {
      handleScoreFeedCommand(parts);
      return;
    }
    // FACE ... -> Deckboy's little companion, your way (app_face.ipp)
    if (command == "FACE") {
      handleFaceCommand(parts);
      return;
    }
    if (command == "MEDIAMTX") {
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (sub == "HOST") {
        project_.mediamtxHost = parts.size() > 2 ? trim(parts[2]) : std::string();
        markProjectDirty();
        remoteCommandDetail_ = mediamtxHost();
        return;
      }
      if (sub == "ADD" && parts.size() > 2) {
        addMediamtxStreamCue(parts[2]);
        remoteCommandDetail_ = "added " + parts[2];
        return;
      }
      if (sub == "PUBLISH") {
        sendProgrammeToMediamtx(parts.size() > 2 ? parts[2] : std::string("deckboy"));
        remoteCommandDetail_ = "http://" + mediamtxHost() + ":8888/" + (parts.size() > 2 ? parts[2] : std::string("deckboy"));
        return;
      }
      std::string why;
      const auto streams = mediamtxStreams(&why);
      if (streams.empty()) {
        failRemoteCommand(why);
        return;
      }
      std::string list = mediamtxHost() + ":";
      for (const auto& [name, ready] : streams) list += " " + name + (ready ? "(live)" : "(waiting)");
      remoteCommandDetail_ = list;
      return;
    }
    // CAPTIONS GENERATE [model] | ON | OFF | STATUS: captions for the selected cue.
    if (command == "CAPTIONS") {
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      Cue* cue = selectedCueMutable();
      if (sub == "GENERATE" || sub == "MAKE") {
        generateCaptionsForSelected(parts.size() > 2 ? parts[2] : std::string());
        return;
      }
      // Live captions (app_live_captions.ipp): none of these need a cue.
      if (sub == "LIVE") {
        const std::string what = parts.size() > 2 ? toUpper(parts[2]) : std::string("STATUS");
        if (what == "ON" || what == "OFF") {
          remoteCommandDetail_.clear();
          setLiveCaptionsEnabled(what == "ON");
          if (!remoteCommandDetail_.empty()) return;
        } else if (what == "TEXT") {
          // What is on screen now: sure words, then "|", then the unsure tail.
          std::string sure, unsure;
          for (const auto& w : liveCaptioner_.recentWords(80)) {
            std::string& part = w.sure ? sure : unsure;
            part += (part.empty() ? "" : " ") + w.text;
          }
          remoteCommandDetail_ = sure + " | " + unsure;
          return;
        } else if (what != "STATUS") {
          failRemoteCommand("CAPTIONS LIVE: expected ON, OFF, STATUS or TEXT");
          return;
        }
        remoteCommandDetail_ = liveCaptionsStatusText() + " | " + liveCaptionsSourceLabel() +
          " | pass " + std::to_string(static_cast<int>(liveCaptioner_.status().passMs)) + " ms";
        return;
      }
      if (sub == "SOURCE") {
        const std::string kind = parts.size() > 2 ? toLower(parts[2]) : std::string();
        const int n = parts.size() > 3 ? std::atoi(parts[3].c_str()) : 0;
        if (kind == "input" && parts.size() == 3) {
          project_.liveCaptionsSource = "input";
        } else if ((kind == "deck" && n >= 1 && n <= static_cast<int>(project_.decks.size())) ||
                   (kind == "output" && n >= 1 && n <= static_cast<int>(project_.outputs.size()))) {
          project_.liveCaptionsSource = kind + " " + std::to_string(n);
        } else {
          failRemoteCommand("CAPTIONS SOURCE: expected INPUT, DECK <n> or OUTPUT <n>");
          return;
        }
        markProjectDirty();
        remoteCommandDetail_ = liveCaptionsSourceLabel();
        return;
      }
      if (sub == "SHOW") {
        // CAPTIONS SHOW <output> ON|OFF: which outputs carry the live captions.
        const int n = parts.size() > 2 ? std::atoi(parts[2].c_str()) : 0;
        const std::string onOff = parts.size() > 3 ? toUpper(parts[3]) : std::string();
        if (n < 1 || n > std::min(32, static_cast<int>(project_.outputs.size())) || (onOff != "ON" && onOff != "OFF")) {
          failRemoteCommand("CAPTIONS SHOW: expected <output> ON|OFF");
          return;
        }
        const std::uint32_t bit = 1u << (n - 1);
        project_.liveCaptionsOutputs = onOff == "ON" ? (project_.liveCaptionsOutputs | bit)
                                                     : (project_.liveCaptionsOutputs & ~bit);
        markProjectDirty();
        remoteCommandDetail_ = outputLabel(n - 1) + (onOff == "ON" ? " shows live captions" : " does not");
        return;
      }
      if (sub == "LINES" || sub == "SIZE") {
        const int n = parts.size() > 2 ? std::atoi(parts[2].c_str()) : 0;
        const bool lines = sub == "LINES";
        if (lines ? (n < 1 || n > 3) : (n < 50 || n > 200)) {
          failRemoteCommand(lines ? "CAPTIONS LINES: expected 1, 2 or 3" : "CAPTIONS SIZE: expected 50..200 (percent)");
          return;
        }
        (lines ? project_.liveCaptionsLines : project_.liveCaptionsSize) = n;
        markProjectDirty();
        remoteCommandDetail_ = std::to_string(n) + (lines ? " lines" : "%");
        return;
      }
      if (sub == "POSITION" || sub == "TRANSCRIPT") {
        const std::string v = parts.size() > 2 ? toUpper(parts[2]) : std::string();
        if (sub == "POSITION" ? (v != "TOP" && v != "BOTTOM") : (v != "ON" && v != "OFF")) {
          failRemoteCommand(sub == "POSITION" ? "CAPTIONS POSITION: expected TOP or BOTTOM"
                                              : "CAPTIONS TRANSCRIPT: expected ON or OFF");
          return;
        }
        if (sub == "POSITION") project_.liveCaptionsTop = v == "TOP";
        else project_.liveCaptionsTranscript = v == "ON";
        markProjectDirty();
        remoteCommandDetail_ = toLower(v);
        return;
      }
      if (!cue) {
        failRemoteCommand("CAPTIONS: select a cue");
        return;
      }
      if (sub == "ON" || sub == "OFF") {
        cue->subtitleEnabled = sub == "ON";
        markProjectDirty();
      }
      remoteCommandDetail_ = std::string(captionJobRunning() ? "working | " : "idle | ") +
        (cue->subtitlePath.empty() ? std::string("none") : fs::path(cue->subtitlePath).filename().string()) +
        (cue->subtitleEnabled ? " on" : " off");
      return;
    }
    // MEMOCUE <text>: a memo after the selected cue.
    if (command == "MEMOCUE" || command == "MEMO") {
      const std::string text = parts.size() > 1 ? trim(joinParts(parts, 1)) : std::string();
      if (text.empty()) {
        failRemoteCommand("MEMOCUE: expected the note");
        return;
      }
      pushUndoSnapshot();
      addMemoCue(text);
      remoteCommandDetail_ = "memo at " + std::to_string(focusedDeck().selectedIndex + 1);
      return;
    }
    if (command == "UNDO" || command == "REDO") {
      // The desk's ctrl+z / ctrl+y, so a surface can take back what it did --
      // a playlist removed by mistake above all.
      const bool isUndo = command == "UNDO";
      if (isUndo ? undoStack_.empty() : redoStack_.empty()) {
        failRemoteCommand(isUndo ? "nothing to undo" : "nothing to redo");
        return;
      }
      if (isUndo) {
        undo();
      } else {
        redo();
      }
      std::size_t cues = 0;
      for (const Deck& deck : project_.decks) {
        cues += deck.cues.size();
      }
      remoteCommandDetail_ = "decks: " + std::to_string(project_.decks.size()) +
                             " | cues: " + std::to_string(cues) +
                             " | tracker steps: " +
                             std::to_string(project_.trackerSteps.size());
      return;
    }
    if (command == "DECKREMOVE" || command == "DECKDEL") {
      // DECKREMOVE [<n>]  -- the focused playlist, or the one named.
      int victim = project_.focusedDeckIndex;
      if (parts.size() > 1) {
        auto parsed = parseDeckReferenceToken(parts[1]);
        if (!parsed) {
          failRemoteCommand("DECKREMOVE: no such playlist '" + parts[1] + "'");
          return;
        }
        victim = *parsed;
      }
      const std::string name = deckLabel(victim);
      if (!removeDeck(victim)) {
        return;   // removeDeck said why
      }
      remoteCommandDetail_ = "removed " + name + "; decks: " +
                             std::to_string(project_.decks.size());
      return;
    }
    // LIMITER [ON|OFF] [CEILING <dB>] [DEVICE <name>]: the output limiter on
    // the focused playlist's device, or on DEVICE (no name: the system
    // output). Bare LIMITER reports it, with how much it is taking off now.
    if (command == "LIMITER") {
      std::string device = deckLimiterDeviceName(project_.focusedDeckIndex);
      std::optional<bool> on;
      std::optional<double> ceiling;
      for (std::size_t i = 1; i < parts.size(); ++i) {
        const std::string word = toUpper(parts[i]);
        if (word == "ON" || word == "OFF") {
          on = word == "ON";
        } else if (word == "CEILING" && i + 1 < parts.size()) {
          char* end = nullptr;
          const double value = deckboy::core::utils::finiteStrtod(parts[++i].c_str(), &end);
          if (!end || *end != '\0' || value < -40.0 || value > 0.0) {
            failRemoteCommand("LIMITER CEILING: a level from -40 to 0 dBFS");
            return;
          }
          ceiling = value;
        } else if (word == "DEVICE") {
          device = i + 1 < parts.size() ? joinParts(parts, i + 1) : std::string();
          break;   // the rest of the line is the name
        } else {
          failRemoteCommand("LIMITER: expected ON, OFF, CEILING <dB> or DEVICE <name>");
          return;
        }
      }
      if (on || ceiling) setOutputLimiter(device, on, ceiling);
      const OutputLimiterSetting* setting = outputLimiterSetting(device);
      double reduction = 0.0;
      unsigned long long callbacks = 0, clamped = 0;
      if (const auto bus = outputLimiterBuses_.find(device); bus != outputLimiterBuses_.end() && bus->second) {
        reduction = bus->second->reductionDb.load(std::memory_order_relaxed);
        callbacks = bus->second->callbacks.load(std::memory_order_relaxed);
        clamped = bus->second->clamped.load(std::memory_order_relaxed);
      }
      int sharing = 0;   // playlists whose sound is on the shared, limited device
      for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
        const DeckRuntime* rt = runtimeForDeck(d);
        if (rt && rt->audioStream && deckboySharedDeviceOf(rt->audioStream) && deckLimiterDeviceName(d) == device) {
          ++sharing;
        }
      }
      char text[320];
      std::snprintf(text, sizeof(text), "device=%s on=%d ceiling=%.1f reduction=%.1f playlists=%d clamped=%llu callbacks=%llu",
                    device.empty() ? "(system output)" : device.c_str(), setting && setting->enabled ? 1 : 0,
                    setting ? setting->ceilingDb : -1.0, reduction, sharing, clamped, callbacks);
      remoteCommandDetail_ = text;
      return;
    }
    // OUTPUTFX [ADD <hpf|lpf|tilt|comp|width> | SET <n> <0-100> | REMOVE <n> |
    //          BYPASS ON|OFF | CLEAR] [DEVICE <name>]: the effects before the
    // limiter on the focused playlist's device, or on DEVICE. SET moves the
    // knob the card shows, in percent of its travel. Bare OUTPUTFX reports the
    // chain and the peak leaving the device.
    if (command == "OUTPUTFX") {
      std::string device = deckLimiterDeviceName(project_.focusedDeckIndex);
      std::vector<std::string> words;
      for (std::size_t i = 1; i < parts.size(); ++i) {
        if (toUpper(parts[i]) == "DEVICE") {
          device = i + 1 < parts.size() ? joinParts(parts, i + 1) : std::string();
          break;
        }
        words.push_back(parts[i]);
      }
      const std::string sub = words.empty() ? std::string() : toUpper(words[0]);
      auto number = [&](std::size_t at, double& out) {
        if (at >= words.size()) return false;
        char* end = nullptr;
        out = deckboy::core::utils::finiteStrtod(words[at].c_str(), &end);
        return end && *end == '\0';
      };
      if (sub == "ADD") {
        const auto kind = words.size() > 1 ? deckboy::audiofx::audioEffectKindFromToken(toLower(words[1]))
                                           : deckboy::audiofx::AudioEffectKind::None;
        if (std::find(kOutputEffectKinds.begin(), kOutputEffectKinds.end(), kind) == kOutputEffectKinds.end()) {
          failRemoteCommand("OUTPUTFX ADD: expected hpf, lpf, tilt, comp or width");
          return;
        }
        const OutputLimiterSetting* current = outputLimiterSetting(device);
        if (current && current->effects.size() >= kMaxOutputEffects) {
          failRemoteCommand("OUTPUTFX ADD: four effects at most on one device");
          return;
        }
        editOutputBus(device, [kind](OutputLimiterSetting& setting) {
          setting.effects.push_back(deckboy::audiofx::audioEffectDefaults(kind));
        });
      } else if (sub == "SET" || sub == "REMOVE") {
        double which = 0.0, percent = 0.0;
        const OutputLimiterSetting* current = outputLimiterSetting(device);
        const std::size_t count = current ? current->effects.size() : 0;
        if (!number(1, which) || which < 1.0 || which > static_cast<double>(count) ||
            (sub == "SET" && (!number(2, percent) || percent < 0.0 || percent > 100.0))) {
          failRemoteCommand(sub == "SET" ? "OUTPUTFX SET: expected an effect number and 0-100"
                                         : "OUTPUTFX REMOVE: expected an effect number");
          return;
        }
        const auto index = static_cast<std::size_t>(which) - 1;
        editOutputBus(device, [&](OutputLimiterSetting& setting) {
          if (sub == "REMOVE") {
            setting.effects.erase(setting.effects.begin() + static_cast<std::ptrdiff_t>(index));
          } else {
            setting.effects[index].paramA = static_cast<float>(percent / 100.0);
          }
        });
      } else if (sub == "BYPASS") {
        const std::string value = words.size() > 1 ? toUpper(words[1]) : std::string();
        if (value != "ON" && value != "OFF") {
          failRemoteCommand("OUTPUTFX BYPASS: expected ON or OFF");
          return;
        }
        editOutputBus(device, [&](OutputLimiterSetting& setting) { setting.bypassAll = value == "ON"; });
      } else if (sub == "CLEAR") {
        editOutputBus(device, [](OutputLimiterSetting& setting) { setting.effects.clear(); });
      } else if (!sub.empty()) {
        failRemoteCommand("OUTPUTFX: expected ADD, SET, REMOVE, BYPASS, CLEAR or DEVICE");
        return;
      }
      const OutputLimiterSetting* setting = outputLimiterSetting(device);
      std::string chain;
      if (setting) {
        for (const auto& fx : setting->effects) {
          if (!chain.empty()) chain += ",";
          chain += std::string(deckboy::audiofx::audioEffectToken(fx.kind)) + ":" + outputEffectReadout(fx);
        }
      }
      double out = -120.0;
      if (const auto bus = outputLimiterBuses_.find(device); bus != outputLimiterBuses_.end() && bus->second) {
        out = bus->second->outPeakDb.load(std::memory_order_relaxed);
      }
      int sharing = 0;
      for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
        const DeckRuntime* rt = runtimeForDeck(d);
        if (rt && rt->audioStream && deckboySharedDeviceOf(rt->audioStream) && deckLimiterDeviceName(d) == device) {
          ++sharing;
        }
      }
      char tail[160];
      std::snprintf(tail, sizeof(tail), " bypass=%d limiter=%d out=%.1f playlists=%d",
                    setting && setting->bypassAll ? 1 : 0, setting && setting->enabled ? 1 : 0, out, sharing);
      remoteCommandDetail_ = "device=" + (device.empty() ? std::string("(system output)") : device) +
                             " chain=" + (chain.empty() ? std::string("none") : chain) + tail;
      return;
    }
    if (command == "AUDIOALSO") {
      // AUDIOALSO                 -> where else this deck's sound goes
      // AUDIOALSO ADD <name>      -> send it there too
      // AUDIOALSO REMOVE <name>   -> stop
      // AUDIOALSO CLEAR           -> only the main device again
      //
      // The crosspoint MATRIX routes a cue across the channels of one device;
      // this is the other axis -- the same audio, to more devices at once.
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("AUDIOALSO: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (sub.empty()) {
        std::ostringstream out;
        out << "main: "
            << (deck.audioOutputDeviceName.empty() ? std::string("system default")
                                                   : deck.audioOutputDeviceName);
        if (deck.extraAudioDeviceNames.empty()) {
          out << " | and nowhere else";
        } else {
          for (const std::string& name : deck.extraAudioDeviceNames) {
            out << " | also: " << name;
            if (audioPlaybackDeviceIdForName(name) == 0) {
              out << " (NOT PRESENT)";
            }
          }
        }
        remoteCommandDetail_ = out.str();
        return;
      }
      if (sub == "CLEAR") {
        deck.extraAudioDeviceNames.clear();
        reopenDeckAudioOutput(deckIndex, deck.audioOutputDeviceName);
        markProjectDirty();
        remoteCommandDetail_ = "only the main device";
        return;
      }
      if ((sub == "ADD" || sub == "REMOVE") && parts.size() >= 3) {
        // The rest of the line, because device names have spaces in them.
        const std::string name = trim(joinParts(parts, 2));
        auto& list = deck.extraAudioDeviceNames;
        auto at = std::find(list.begin(), list.end(), name);
        if (sub == "ADD") {
          if (name == deck.audioOutputDeviceName) {
            failRemoteCommand("AUDIOALSO ADD: that is already this deck's main "
                              "device -- it would play twice");
            return;
          }
          if (at != list.end()) {
            failRemoteCommand("AUDIOALSO ADD: already sending to " + name);
            return;
          }
          if (list.size() >= 7) {
            failRemoteCommand("AUDIOALSO ADD: seven extra destinations is the limit");
            return;
          }
          list.push_back(name);
        } else {
          if (at == list.end()) {
            failRemoteCommand("AUDIOALSO REMOVE: not sending to " + name);
            return;
          }
          list.erase(at);
        }
        reopenDeckAudioOutput(deckIndex, deck.audioOutputDeviceName);
        markProjectDirty();
        // THE NAME IS KEPT EVEN WHEN THE DEVICE IS NOT THERE, which is the
        // same rule the primary device follows and for the same reason: a
        // rack powered on after the PC, a USB interface still enumerating.
        // The request belongs in the show; what opened belongs to this run.
        //
        // But it is SAID. Answering "1 extra destination" for a name that
        // reached nothing is the reply-contract fault this protocol keeps
        // having to relearn -- understood is not the same as done.
        std::string detail = std::to_string(list.size()) + " extra destination(s)";
        if (sub == "ADD" && audioPlaybackDeviceIdForName(name) == 0) {
          detail += "; " + name + " is NOT PRESENT right now - kept, and it "
                    "will be used when it appears";
        }
        remoteCommandDetail_ = detail;
        return;
      }
      failRemoteCommand("AUDIOALSO: expected ADD <name>, REMOVE <name> or CLEAR");
      return;
    }
    if (command == "MONITOR") {
      // MONITOR                      -> the device, the playlist, the room
      // MONITOR DEVICE [<name>]      -> listen here ("" turns the monitor off)
      // MONITOR DECK <n>|FOLLOW      -> which playlist you hear
      // MONITOR ROOM <n> ON|OFF      -> whether playlist n reaches its device
      //
      // Two separate things on purpose. Playing several videos at once put
      // every playlist onto the same default device with no way to hear one
      // by itself and no way to keep one out of the PA; the monitor answers
      // the first and ROOM answers the second.
      if (parts.size() == 1) {
        std::string detail = project_.monitorDeviceName.empty()
          ? std::string("no monitor device")
          : ("on " + project_.monitorDeviceName);
        // READ THE ENGINES, not the project. The project says what was asked
        // for; the engine gates are what the audio thread actually obeys, and
        // a report built from the intent would agree with itself even if
        // applyAudioMonitorSelection had never run. That is the difference
        // between a check that measures and one that restates its own input.
        std::string audible;
        std::string muted;
        for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
          const DeckRuntime* runtime = runtimeForDeck(d);
          if (!runtime || !runtime->mediaEngine) {
            continue;
          }
          if (!runtime->mediaEngine->monitorMuted()) {
            if (!audible.empty()) audible += ", ";
            audible += deckLabel(d);
          }
          if (runtime->mediaEngine->mainDeviceMuted()) {
            if (!muted.empty()) muted += ", ";
            muted += deckLabel(d);
          }
        }
        detail += "; hearing " + (audible.empty() ? std::string("nothing") : audible);
        detail += project_.monitorDeckIndex < 0 ? " (follows focus)" : " (pinned)";
        detail += "; out of the room: " + (muted.empty() ? std::string("none") : muted);
        // AND WHETHER THOSE DEVICES RUN. A gate that is open onto a device
        // that never started is silence that every line above calls sound.
        int monitorOpen = 0, monitorPaused = 0, extraOpen = 0, extraPaused = 0;
        for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
          const DeckRuntime* runtime = runtimeForDeck(d);
          if (!runtime) continue;
          if (runtime->monitorAudioStream) {
            ++monitorOpen;
            if (SDL_AudioDevicePaused(deckboyAudioStreamDevice(runtime->monitorAudioStream))) ++monitorPaused;
          }
          for (SDL_AudioStream* extra : runtime->extraAudioStreams) {
            if (!extra) continue;
            ++extraOpen;
            if (SDL_AudioDevicePaused(deckboyAudioStreamDevice(extra))) ++extraPaused;
          }
        }
        detail += "; monitor streams " + std::to_string(monitorOpen) + " (" + std::to_string(monitorPaused) +
                  " paused), extra sends " + std::to_string(extraOpen) + " (" + std::to_string(extraPaused) +
                  " paused)";
        remoteCommandDetail_ = detail;
        return;
      }
      const std::string sub = toUpper(parts[1]);
      if (sub == "DEVICE") {
        // An empty name is a real answer: it turns the monitor off.
        std::string wanted;
        for (std::size_t i = 2; i < parts.size(); ++i) {
          if (!wanted.empty()) wanted += " ";
          wanted += parts[i];
        }
        project_.monitorDeviceName = wanted;
        markProjectDirty();
        // The device really has to be opened, so this one DOES reopen -- it
        // is the only part of the monitor that touches hardware.
        for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
          reopenDeckAudioOutput(d, project_.decks[d].audioOutputDeviceName);
        }
        applyAudioMonitorSelection();
        remoteCommandDetail_ = wanted.empty() ? "monitor off" : ("monitor on " + wanted);
        return;
      }
      if (sub == "DECK" || sub == "PLAYLIST") {
        if (parts.size() < 3) {
          failRemoteCommand("MONITOR DECK: expected a playlist number or FOLLOW");
          return;
        }
        const std::string which = toUpper(parts[2]);
        if (which == "FOLLOW" || which == "FOCUS" || which == "AUTO") {
          project_.monitorDeckIndex = -1;
        } else {
          auto parsed = parseDeckReferenceToken(parts[2]);
          if (!parsed) {
            failRemoteCommand("MONITOR DECK: no such playlist '" + parts[2] + "'");
            return;
          }
          project_.monitorDeckIndex = *parsed;
        }
        markProjectDirty();
        applyAudioMonitorSelection();
        remoteCommandDetail_ = "hearing " + deckLabel(monitoredDeckIndex()) +
                               (project_.monitorDeckIndex < 0 ? " (follows focus)" : "");
        return;
      }
      if (sub == "ROOM" || sub == "PROGRAM" || sub == "PROGRAMME") {
        if (parts.size() < 4) {
          failRemoteCommand("MONITOR ROOM: expected a playlist and ON or OFF");
          return;
        }
        auto parsed = parseDeckReferenceToken(parts[2]);
        if (!parsed) {
          failRemoteCommand("MONITOR ROOM: no such playlist '" + parts[2] + "'");
          return;
        }
        const std::string state = toUpper(parts[3]);
        if (state != "ON" && state != "OFF") {
          failRemoteCommand("MONITOR ROOM: expected ON or OFF");
          return;
        }
        project_.decks[*parsed].audioToProgram = (state == "ON");
        markProjectDirty();
        applyAudioMonitorSelection();
        remoteCommandDetail_ = deckLabel(*parsed) +
          (state == "ON" ? " reaches the room" : " is out of the room");
        return;
      }
      failRemoteCommand("MONITOR: expected DEVICE, DECK or ROOM");
      return;
    }
    // NO XFADE ALIAS. XFADE has meant TRANSITION -- the cue transition
    // TIME -- for as long as that verb has existed, and this branch
    // sits earlier in the dispatcher, so claiming it would have taken
    // the name from every script already using it without a word.
    // audit_remote_help caught it; it is the second time this release
    // that a new verb reached for a name that was already spoken for.
    if (command == "CROSSFADE") {
      // CROSSFADE                      -> what the focused output is doing
      // CROSSFADE OFF                  -> no fade; the stack composites plain
      // CROSSFADE <0-100>              -> the position, arming it if needed
      // CROSSFADE <from> <to> [<0-100>]-> which two stack entries, 1 = base
      //
      // Stack positions are spoken 1-based, the way the routing menu and the
      // layer verb number them, and stored 0-based.
      //
      // THIS IS WHAT VJ MODE BECAME. It was a global that claimed the
      // programme output and knew about exactly two decks; an output can now
      // fade between any two entries of its own stack, and the blend comes
      // from the layer rather than from a second setting that could disagree
      // with it.
      if (project_.outputs.empty()) {
        failRemoteCommand("CROSSFADE: there are no outputs");
        return;
      }
      OutputTarget& out = focusedOutputMutable();
      const int stackSize = static_cast<int>(out.layerDecks.size()) + 1;
      if (parts.size() <= 1) {
        if (!out.crossfadeEnabled) {
          remoteCommandDetail_ = "off";
          return;
        }
        remoteCommandDetail_ =
          std::to_string(out.crossfadeFrom + 1) + " -> " +
          std::to_string(out.crossfadeTo + 1) + " at " +
          std::to_string(static_cast<int>(std::lround(out.crossfadeMix * 100.0))) + "%";
        return;
      }
      const std::string first = toUpper(parts[1]);
      if (first == "OFF" || first == "NONE") {
        out.crossfadeEnabled = false;
        markProjectDirty();
        remoteCommandDetail_ = "off";
        return;
      }
      // A CROSSFADER NEEDS SOMETHING TO FADE BETWEEN. An output with only a
      // base has one picture, and a fader on it would be a control that
      // cannot do anything.
      if (stackSize < 2) {
        failRemoteCommand("CROSSFADE: " + outputLabel(project_.focusedOutputIndex) +
                          " has only a base; assign a playlist as a layer first");
        return;
      }
      auto position = [&](std::size_t index) -> std::optional<double> {
        return parseNumber(static_cast<int>(index));
      };
      if (parts.size() == 2) {
        auto value = position(1);
        if (!value) {
          failRemoteCommand("CROSSFADE: expected OFF, a percent, or two stack "
                            "positions");
          return;
        }
        out.crossfadeMix = std::clamp(*value / 100.0, 0.0, 1.0);
        out.crossfadeEnabled = true;
        markProjectDirty();
        remoteCommandDetail_ =
          std::to_string(static_cast<int>(std::lround(out.crossfadeMix * 100.0))) + "%";
        return;
      }
      auto fromValue = position(1);
      auto toValue = position(2);
      if (!fromValue || !toValue) {
        failRemoteCommand("CROSSFADE: expected two stack positions (1 is the base)");
        return;
      }
      const int from = static_cast<int>(std::lround(*fromValue)) - 1;
      const int to = static_cast<int>(std::lround(*toValue)) - 1;
      if (from < 0 || from >= stackSize || to < 0 || to >= stackSize) {
        failRemoteCommand("CROSSFADE: this output has " + std::to_string(stackSize) +
                          " stack positions");
        return;
      }
      if (from == to) {
        failRemoteCommand("CROSSFADE: a fader needs two different positions");
        return;
      }
      out.crossfadeFrom = from;
      out.crossfadeTo = to;
      out.crossfadeEnabled = true;
      if (parts.size() > 3) {
        if (auto mix = position(3)) {
          out.crossfadeMix = std::clamp(*mix / 100.0, 0.0, 1.0);
        }
      }
      markProjectDirty();
      remoteCommandDetail_ =
        std::to_string(from + 1) + " -> " + std::to_string(to + 1) + " at " +
        std::to_string(static_cast<int>(std::lround(out.crossfadeMix * 100.0))) + "%";
      return;
    }
    if (command == "MULTIVIEW" || command == "MULTI") {
      // MULTIVIEW [ON|OFF|TOGGLE] -- the programme and every playlist in a
      // grid where the single monitor usually is.
      const std::string arg = parts.size() > 1 ? toUpper(parts[1]) : std::string("TOGGLE");
      // -- THE WINDOWS ------------------------------------------------
      //
      //   MULTIVIEW WINDOW                      what every window shows
      //   MULTIVIEW WINDOW <n> <source>         programme | deck<i> | output<i> | next | clock | empty
      //   MULTIVIEW LAYOUT [grid|big|bigtop|twotop]
      //   MULTIVIEW WINDOW <n> SAFE|METER|LABEL ON|OFF
      //   MULTIVIEW WINDOW ADD | MULTIVIEW WINDOW REMOVE <n>
      //   MULTIVIEW WINDOW RESET                back to one per playlist
      //
      // Windows are numbered from 1 the way the operator sees them.
      if (arg == "LAYOUT") {
        if (parts.size() < 3) {
          remoteCommandDetail_ = deckboy::multiview::layoutToken(project_.multiviewLayout);
          return;
        }
        deckboy::multiview::Layout layout;
        if (!deckboy::multiview::layoutFromToken(toLower(parts[2]), layout)) {
          failRemoteCommand("MULTIVIEW LAYOUT: expected GRID, BIG, BIGTOP or TWOTOP");
          return;
        }
        project_.multiviewLayout = layout;
        markProjectDirty();
        remoteCommandDetail_ = deckboy::multiview::layoutToken(layout);
        return;
      }
      if (arg == "WINDOW" || arg == "TILE") {
        if (parts.size() == 2) {
          const auto plan = multiviewTilePlan();
          std::string detail;
          for (std::size_t t = 0; t < plan.size(); ++t) {
            if (!detail.empty()) detail += "; ";
            // An output reads by its number, not its id.
            const int shownOutput = multiviewTileOutput(plan[t]);
            detail += std::to_string(t + 1) + "=" +
                      (plan[t].source.empty() ? std::string("empty")
                       : shownOutput >= 0 ? "output" + std::to_string(shownOutput + 1)
                                          : plan[t].source);
            if (plan[t].safeAreas) detail += "+safe";
            if (plan[t].vuMeter)   detail += "+meter";
            if (!plan[t].label)    detail += "-label";
          }
          remoteCommandDetail_ = detail.empty() ? "no windows" : detail;
          return;
        }
        const std::string sub = toUpper(parts[2]);
        if (project_.multiviewTiles.empty()) {
          project_.multiviewTiles = multiviewTilePlan();
        }
        if (sub == "RESET") {
          project_.multiviewTiles.clear();
          markProjectDirty();
          remoteCommandDetail_ = "back to one window per playlist";
          return;
        }
        if (sub == "ADD") {
          if (static_cast<int>(project_.multiviewTiles.size()) >= kMaxMultiviewTiles) {
            failRemoteCommand("MULTIVIEW WINDOW: already at the limit of " +
                              std::to_string(kMaxMultiviewTiles));
            return;
          }
          MultiviewTile fresh;
          fresh.source = "";
          project_.multiviewTiles.push_back(fresh);
          markProjectDirty();
          remoteCommandDetail_ = "windows: " +
                                 std::to_string(project_.multiviewTiles.size());
          return;
        }
        // Everything below names a window by number.
        const int which = std::atoi(parts[2].c_str()) - 1;
        if (sub == "REMOVE" || sub == "DEL") {
          const int victim = (parts.size() > 3) ? std::atoi(parts[3].c_str()) - 1 : -1;
          if (victim < 0 ||
              victim >= static_cast<int>(project_.multiviewTiles.size())) {
            failRemoteCommand("MULTIVIEW WINDOW REMOVE: expected a window number");
            return;
          }
          if (project_.multiviewTiles.size() <= 1) {
            failRemoteCommand("MULTIVIEW WINDOW: the last window stays");
            return;
          }
          project_.multiviewTiles.erase(project_.multiviewTiles.begin() + victim);
          markProjectDirty();
          remoteCommandDetail_ = "windows: " +
                                 std::to_string(project_.multiviewTiles.size());
          return;
        }
        if (which < 0 ||
            which >= static_cast<int>(project_.multiviewTiles.size())) {
          failRemoteCommand("MULTIVIEW WINDOW: there is no window " + parts[2]);
          return;
        }
        MultiviewTile& tile = project_.multiviewTiles[which];
        if (parts.size() < 4) {
          failRemoteCommand("MULTIVIEW WINDOW <n>: expected a source, or "
                            "SAFE/METER/LABEL ON|OFF");
          return;
        }
        const std::string what = toUpper(parts[3]);
        if (what == "SAFE" || what == "METER" || what == "LABEL") {
          if (parts.size() < 5) {
            failRemoteCommand("MULTIVIEW WINDOW " + parts[2] + " " + parts[3] +
                              ": expected ON or OFF");
            return;
          }
          const std::string state = toUpper(parts[4]);
          if (state != "ON" && state != "OFF") {
            failRemoteCommand("MULTIVIEW WINDOW: expected ON or OFF");
            return;
          }
          const bool on = state == "ON";
          if (what == "SAFE")       tile.safeAreas = on;
          else if (what == "METER") tile.vuMeter = on;
          else                      tile.label = on;
          markProjectDirty();
          remoteCommandDetail_ = "window " + parts[2] + " " + parts[3] + " " + state;
          return;
        }
        // A SOURCE. Validated rather than stored blind: a window pointed at a
        // playlist that does not exist draws "missing", which is honest but is
        // not something a caller should be able to ask for by accident.
        std::string source = parts[3];
        const std::string upper = toUpper(source);
        if (upper == "EMPTY" || upper == "NONE" || upper == "OFF") {
          source = "";
        } else if (upper == "PROGRAMME" || upper == "PROGRAM" || upper == "PGM") {
          source = "programme";
        } else if (upper == "NEXT" || upper == "PREVIEW" || upper == "PVW") {
          source = "next";
        } else if (upper == "CLOCK") {
          source = "clock";
        } else if (upper == "SCOPES" || upper == "SCOPE") {
          source = "scopes";
        } else if (upper.rfind("OUTPUT", 0) == 0) {
          const char* digits = source.c_str() + 6;
          while (*digits == ':' || *digits == ' ') ++digits;
          const int o = std::atoi(digits) - 1;   // the operator counts from 1
          if (o < 0 || o >= static_cast<int>(project_.outputs.size()) ||
              project_.outputs[static_cast<std::size_t>(o)].outputId.empty()) {
            failRemoteCommand("MULTIVIEW WINDOW: there is no output " + std::string(digits));
            return;
          }
          source = "output:" + project_.outputs[static_cast<std::size_t>(o)].outputId;
        } else if (upper.rfind("DECK", 0) == 0) {
          const char* digits = source.c_str() + 4;
          while (*digits == ':' || *digits == ' ') ++digits;
          const int d = std::atoi(digits) - 1;   // the operator counts from 1
          if (d < 0 || d >= static_cast<int>(project_.decks.size())) {
            failRemoteCommand("MULTIVIEW WINDOW: there is no playlist " +
                              std::string(digits));
            return;
          }
          source = "deck:" + std::to_string(d);
        } else {
          failRemoteCommand("MULTIVIEW WINDOW: expected PROGRAMME, DECK<n>, OUTPUT<n>, NEXT, CLOCK, SCOPES or EMPTY");
          return;
        }
        tile.source = source;
        markProjectDirty();
        remoteCommandDetail_ = "window " + parts[2] + " shows " +
                               (source.empty() ? std::string("nothing") : source);
        return;
      }
      if (arg == "ON")        project_.multiviewMode = 1;
      else if (arg == "OFF")  project_.multiviewMode = 0;
      else if (arg == "TOGGLE") project_.multiviewMode = project_.multiviewMode ? 0 : 1;
      else {
        failRemoteCommand("MULTIVIEW: expected ON, OFF or TOGGLE");
        return;
      }
      if (project_.multiviewMode == 0) {
        clearDeckPreviewTextures();
      }
      markProjectDirty();
      remoteCommandDetail_ = project_.multiviewMode ? "on" : "off";
      return;
    }
    if (command == "MIDIFILE") {
      // MIDIFILE            -> report the selected midi file cue
      // MIDIFILE PORT [name]-> which output it plays to ("" = first found;
      //                        SYNTH = Deckboy's own synth on air)
      //
      // There is no NEW: a midi file cue comes from a FILE, so it is made by
      // importing one. A verb that made an empty one would make a cue that
      // can never play anything.
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("MIDIFILE: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("MIDIFILE: select a cue first");
        return;
      }
      Cue& cue = deck.cues[deck.selectedIndex];
      if (cue.kind != CueKind::MidiFile) {
        failRemoteCommand("MIDIFILE: the selected cue is not a midi file cue");
        return;
      }
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (sub == "PORT") {
        cue.midiPortName = parts.size() >= 3 ? trim(joinParts(parts, 2)) : std::string();
        const std::string asked = toUpper(cue.midiPortName);
        if (asked == "SYNTH" || asked == "DECKBOY SYNTH") cue.midiPortName = kMidiPortDeckboySynth;
        markProjectDirty();
        remoteCommandDetail_ = midiPortLabel(cue.midiPortName);
        return;
      }
      if (sub.empty()) {
        // READ FROM THE PARSE, not from the cue record: the answer to "what
        // will this send" has to come from the file on disk, or a file that
        // has been replaced since import reports what it used to be.
        const auto* parsed =
          loadedMidiFile(resolvedCueFilesystemPathString(cue, currentProjectFile_));
        std::ostringstream out;
        if (!parsed || !parsed->ok) {
          out << "UNREADABLE: "
              << (parsed && !parsed->error.empty() ? parsed->error : "no such file");
        } else {
          out << "format " << parsed->format << " | " << parsed->trackCount
              << " track(s) | " << parsed->events.size() << " event(s) | "
              << formatSeconds(parsed->durationSeconds) << " | -> "
              << midiPortLabel(cue.midiPortName);
          if (midiPortIsDeckboySynth(cue.midiPortName)) {
            const MidiFileSynthState& synth = midiFileSynthForDeck(deckIndex);
            const MediaEngine* engine = liveSynthEngine();
            char chip[32] = "none live";
            if (liveSynthCue() && engine) {
              std::snprintf(chip, sizeof(chip), "%.1f Hz", engine->chipNoteNow());
            }
            out << " | played " << synth.played << " | holding " << synth.held.size()
                << " | synth " << chip;
          }
        }
        remoteCommandDetail_ = out.str();
        return;
      }
      failRemoteCommand("MIDIFILE: expected PORT, or no argument to report it");
      return;
    }
    if (command == "TEXTCUE") {
      // TEXTCUE NEW                 -> add a text cue to this deck
      // TEXTCUE BODY <words...>     -> what it says (\n makes a new line)
      // TEXTCUE ANIM none|fade|typewriter|scroll|crawl|pulse
      // TEXTCUE SIZE <1-100>        -> percent of the raster height
      // TEXTCUE SPEED <0.05-20>
      // TEXTCUE ALIGN left|centre|right
      // TEXTCUE CARD <0-255>        -> black behind the words
      // TEXTCUE                     -> report it
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("TEXTCUE: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();

      if (sub == "NEW") {
        addTextCue();
        remoteCommandDetail_ = "text cue " + std::to_string(deck.cues.size());
        return;
      }
      // A lower third already laid out, and OUT for whichever is on air --
      // neither needs a selection, which is what makes them work from a
      // Companion button in the middle of a show.
      if (sub == "LOWERNEW" || sub == "L3NEW") {
        addLowerThirdTextCue();
        remoteCommandDetail_ = "Lower Third " + std::to_string(deck.cues.size());
        return;
      }
      if (sub == "OUT") {
        const int sent = lowerThirdTakeOutAnywhere();
        if (sent == 0) {
          failRemoteCommand("TEXTCUE OUT: no Lower Third on air");
          return;
        }
        remoteCommandDetail_ = std::to_string(sent) + " leaving";
        return;
      }

      if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("TEXTCUE: select a cue first");
        return;
      }
      Cue& cue = deck.cues[deck.selectedIndex];
      if (cue.kind != CueKind::Text) {
        failRemoteCommand("TEXTCUE: the selected cue is not a text cue");
        return;
      }

      if (sub.empty()) {
        std::string first = cue.textBody;
        const std::size_t nl = first.find('\n');
        if (nl != std::string::npos) {
          first = first.substr(0, nl) + " ...";
        }
        char buf[160];
        std::snprintf(buf, sizeof(buf), "%s | %s | %.0f%% | %.2fx | %s | card %d",
                      first.empty() ? "(empty)" : first.c_str(),
                      cueTextAnimationLabel(cue.textAnimation),
                      cue.textSizePct, cue.textSpeed,
                      cue.textAlign == 0 ? "left" : (cue.textAlign == 2 ? "right" : "centre"),
                      cue.textBgAlpha);
        remoteCommandDetail_ = buf;
        return;
      }
      if (sub == "BODY" || sub == "TEXT") {
        // The rest of the line verbatim, with the same tiny escape set the
        // network cue uses -- a title card wants a second line more often than
        // it wants a backslash.
        cue.textBody = parts.size() >= 3
          ? expandNetworkEscapes(joinParts(parts, 2)) : std::string();
        markProjectDirty();
        remoteCommandDetail_ = cue.textBody.empty() ? "cleared" : cue.textBody;
        return;
      }
      if (sub == "ANIM" && parts.size() >= 3) {
        const std::string token = toLower(parts[2]);
        static const char* kKnown[] = {"none", "fade", "typewriter",
                                       "scroll", "crawl", "pulse", "wobble", "bounce"};
        bool known = false;
        for (const char* k : kKnown) {
          known = known || token == k;
        }
        if (!known) {
          failRemoteCommand("TEXTCUE ANIM: expected none, fade, typewriter, "
                            "scroll, crawl, pulse, wobble or bounce");
          return;
        }
        cue.textAnimation = cueTextAnimationFromToken(token);
        markProjectDirty();
        remoteCommandDetail_ = cueTextAnimationLabel(cue.textAnimation);
        return;
      }
      if (sub == "ALIGN" && parts.size() >= 3) {
        const std::string token = toLower(parts[2]);
        if (token == "left")        cue.textAlign = 0;
        else if (token == "centre" || token == "center") cue.textAlign = 1;
        else if (token == "right")  cue.textAlign = 2;
        else {
          failRemoteCommand("TEXTCUE ALIGN: expected left, centre or right");
          return;
        }
        markProjectDirty();
        remoteCommandDetail_ = token;
        return;
      }
      if ((sub == "SIZE" || sub == "SPEED" || sub == "CARD") && parts.size() >= 3) {
        auto parsed = parseNumber(2);
        if (!parsed) {
          failRemoteCommand("TEXTCUE " + sub + ": expected a number");
          return;
        }
        // Refused rather than clamped, the rule the whole protocol follows.
        if (sub == "SIZE") {
          if (*parsed < 1.0 || *parsed > 100.0) {
            failRemoteCommand("TEXTCUE SIZE: expected 1-100 (percent of the raster)");
            return;
          }
          cue.textSizePct = *parsed;
        } else if (sub == "SPEED") {
          if (*parsed < 0.05 || *parsed > 20.0) {
            failRemoteCommand("TEXTCUE SPEED: expected 0.05-20");
            return;
          }
          cue.textSpeed = *parsed;
        } else {
          if (*parsed < 0.0 || *parsed > 255.0) {
            failRemoteCommand("TEXTCUE CARD: expected 0-255");
            return;
          }
          cue.textBgAlpha = static_cast<int>(std::lround(*parsed));
        }
        markProjectDirty();
        remoteCommandDetail_ = parts[2];
        return;
      }
      // THE LOWER-THIRD LAYOUT.
      if (sub == "LOWER" || sub == "L3") {
        const std::string v = parts.size() > 2 ? toUpper(parts[2]) : std::string("ON");
        cue.lowerThird.on = v == "ON" || v == "1" || v == "TRUE";
        if (cue.lowerThird.on && cue.textBody.empty()) {
          cue.textBody = "Name Surname\nTitle or role";
        }
        markProjectDirty();
        remoteCommandDetail_ = cue.lowerThird.on ? "Lower Third" : "card";
        return;
      }
      if (sub == "TITLE" || sub == "SUB") {
        setTextBodyLine(cue.textBody, sub == "TITLE" ? 0 : 1,
                        parts.size() >= 3 ? joinParts(parts, 2) : std::string());
        markProjectDirty();
        remoteCommandDetail_ = textBodyLine(cue.textBody, sub == "TITLE" ? 0 : 1);
        return;
      }
      if (sub == "WIGGLE") {
        const std::string value = parts.size() == 3 ? toUpper(parts[2]) : "";
        if (value != "ON" && value != "OFF" && value != "TOGGLE") {
          failRemoteCommand("TEXTCUE WIGGLE: expected ON, OFF or TOGGLE");
          return;
        }
        cue.lowerThird.wiggle = value == "TOGGLE" ? !cue.lowerThird.wiggle : value == "ON";
        markProjectDirty();
        remoteCommandDetail_ = cue.lowerThird.wiggle ? "on" : "off";
        return;
      }
      if (sub == "LOOK" && parts.size() >= 3) {
        const std::string want = toLower(parts[2]);
        for (int i = 0; i < static_cast<int>(LowerThirdLook::Count); ++i) {
          if (want == lowerThirdLookLabel(static_cast<LowerThirdLook>(i))) {
            cue.lowerThird.look = static_cast<LowerThirdLook>(i);
            markProjectDirty();
            remoteCommandDetail_ = want;
            return;
          }
        }
        // From the enum, so the list in the error can never fall behind it.
        std::string looks;
        for (int i = 0; i < static_cast<int>(LowerThirdLook::Count); ++i) {
          looks += (i ? ", " : "") + std::string(lowerThirdLookLabel(static_cast<LowerThirdLook>(i)));
        }
        failRemoteCommand("TEXTCUE LOOK: one of " + looks);
        return;
      }
      // Its colours, by name from the fixed list, and its size -- the three
      // things the inspector could change and the network could not.
      if ((sub == "BAR" || sub == "ACCENT") && parts.size() >= 3) {
        const std::string want = toLower(parts[2]);
        for (int i = 0; i < kLowerThirdColourCount; ++i) {
          if (want == lowerThirdColourName(i)) {
            (sub == "BAR" ? cue.lowerThird.bar : cue.lowerThird.accent) = i;
            markProjectDirty();
            remoteCommandDetail_ = want;
            return;
          }
        }
        std::string names;
        for (int i = 0; i < kLowerThirdColourCount; ++i) {
          names += (i ? ", " : "") + std::string(lowerThirdColourName(i));
        }
        failRemoteCommand("TEXTCUE " + sub + ": one of " + names);
        return;
      }
      if (sub == "SCALE" && parts.size() >= 3) {
        auto parsed = parseNumber(2);
        if (!parsed || *parsed < 0.5 || *parsed > 2.0) {
          failRemoteCommand("TEXTCUE SCALE: expected 0.5-2");
          return;
        }
        cue.lowerThird.size = *parsed;
        markProjectDirty();
        remoteCommandDetail_ = parts[2];
        return;
      }
      if ((sub == "IN" || sub == "OUTMOVE") && parts.size() >= 3) {
        const std::string want = toLower(parts[2]);
        const LowerThirdMove move = lowerThirdMoveFromToken(want);
        if (move == LowerThirdMove::None && want != "cut") {
          failRemoteCommand("TEXTCUE " + sub + ": cut, fade, left, right, rise, "
                            "wipe, grow, typewriter or pop");
          return;
        }
        (sub == "IN" ? cue.lowerThird.moveIn : cue.lowerThird.moveOut) = move;
        markProjectDirty();
        remoteCommandDetail_ = lowerThirdMoveLabel(move);
        return;
      }
      failRemoteCommand("TEXTCUE: expected NEW, BODY, ANIM, SIZE, SPEED, ALIGN, "
                        "CARD, LOWERNEW, LOWER, TITLE, SUB, LOOK, BAR, ACCENT, SCALE, "
                        "WIGGLE, IN, OUTMOVE or OUT");
      return;
    }
    if (command == "VIDEODIP") {
      // VIDEODIP | VIDEODIP ON|OFF | VIDEODIP FADE <seconds>
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (sub == "ON" || sub == "OFF") {
        project_.videoDipEnabled = sub == "ON";
        markProjectDirty();
      } else if (sub == "FADE") {
        const auto typedFade = parts.size() > 2 ? leadingNumber(2) : std::optional<double>(-1.0);
        if (!typedFade) return;
        const double s = *typedFade;
        if (parts.size() < 3 || s < 0.0 || s > 30.0) {
          failRemoteCommand("VIDEODIP FADE: 0-30 seconds");
          return;
        }
        project_.videoDipFadeSeconds = s;
        markProjectDirty();
      } else if (!sub.empty()) {
        failRemoteCommand("VIDEODIP: expected ON, OFF or FADE <seconds>");
        return;
      }
      char text[96];
      std::snprintf(text, sizeof(text), "%s fade=%.1fs rolling=%d dipped=%d%%", project_.videoDipEnabled ? "on" : "off",
                    project_.videoDipFadeSeconds, videoRolling() ? 1 : 0,
                    static_cast<int>(std::lround(videoDipAmount_ * 100.0)));
      remoteCommandDetail_ = text;
      return;
    }
    if (command == "FIXTURE") {
      // FIXTURE LIST | FIXTURE ADD <name> <type> <universe> [<address>]
      // FIXTURE FIND <name> | FIXTURE REMOVE <name>
      // Types: dimmer rgb rgbw rgba drgb dcct.
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("LIST");
      auto nameFrom = [&](std::size_t from, std::size_t to) {
        std::string name;
        for (std::size_t i = from; i < to && i < parts.size(); ++i) name += (name.empty() ? "" : " ") + parts[i];
        return name;
      };
      auto isInt = [](const std::string& t) {
        return !t.empty() && std::all_of(t.begin(), t.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
      };
      if (sub == "LIST") {
        std::string out;
        for (std::size_t i = 0; i < project_.fixtures.size(); ++i) {
          const auto& f = project_.fixtures[i];
          out += (out.empty() ? "" : " | ") + f.name + " " + deckboy::fixtures::fixtureTypeToken(f.type) + " " +
                 std::to_string(f.universe) + "/" + std::to_string(f.address) +
                 (deckboy::fixtures::clashWith(project_.fixtures, i) >= 0 ? " CLASH" : "");
        }
        remoteCommandDetail_ = out.empty() ? std::string("no fixtures") : out;
        return;
      }
      if (sub == "ADD") {
        const std::size_t n = parts.size();
        deckboy::fixtures::FixtureType type {};
        if (n >= 6 && isInt(parts[n - 1]) && isInt(parts[n - 2]) &&
            deckboy::fixtures::fixtureTypeFromToken(toLower(parts[n - 3]), type)) {
          const std::string did = addFixture(nameFrom(2, n - 3), type, std::atoi(parts[n - 2].c_str()),
                                             std::atoi(parts[n - 1].c_str()));
          if (did.rfind("ERR ", 0) == 0) failRemoteCommand("FIXTURE ADD: " + did.substr(4));
          else remoteCommandDetail_ = did;
          return;
        }
        if (n >= 5 && isInt(parts[n - 1]) && deckboy::fixtures::fixtureTypeFromToken(toLower(parts[n - 2]), type)) {
          const std::string did = addFixture(nameFrom(2, n - 2), type, std::atoi(parts[n - 1].c_str()), 0);
          if (did.rfind("ERR ", 0) == 0) failRemoteCommand("FIXTURE ADD: " + did.substr(4));
          else remoteCommandDetail_ = did;
          return;
        }
        failRemoteCommand("FIXTURE ADD: expected <name> dimmer|rgb|rgbw|rgba|drgb|dcct <universe> [<address>]");
        return;
      }
      if (sub == "DIP") {
        // FIXTURE DIP <name> <%>|LEAVE
        if (parts.size() < 4) {
          failRemoteCommand("FIXTURE DIP: expected <name> <%>|LEAVE");
          return;
        }
        const std::string value = toUpper(parts.back());
        const std::string name = nameFrom(2, parts.size() - 1);
        auto it = std::find_if(project_.fixtures.begin(), project_.fixtures.end(),
                               [&](const deckboy::fixtures::Fixture& f) { return f.name == name; });
        if (it == project_.fixtures.end()) {
          failRemoteCommand("FIXTURE DIP: " + name + " is not in the patch");
          return;
        }
        if (value == "LEAVE") {
          it->videoDip = -1;
        } else if (isInt(value) && std::atoi(value.c_str()) <= 100) {
          it->videoDip = std::atoi(value.c_str());
        } else {
          failRemoteCommand("FIXTURE DIP: 0-100 (%) or LEAVE");
          return;
        }
        markProjectDirty();
        remoteCommandDetail_ = name + " " + videoDipLabel(it->videoDip);
        return;
      }
      if (sub == "FIND" || sub == "REMOVE") {
        const std::string name = nameFrom(2, parts.size());
        const deckboy::fixtures::Fixture* f = patchedFixture(name);
        if (!f) {
          failRemoteCommand("FIXTURE " + sub + ": " + name + " is not in the patch");
          return;
        }
        if (sub == "FIND") {
          remoteCommandDetail_ = findFixture(name);
        } else {
          removeFixture(static_cast<std::size_t>(f - project_.fixtures.data()));
        }
        return;
      }
      failRemoteCommand("FIXTURE: expected LIST, ADD, FIND or REMOVE");
      return;
    }
    if (command == "DMXCUE") {
      // DMXCUE NEW                 -> add a DMX cue to this deck
      // DMXCUE SET <spec>          -> "1=255, 10-14=64"
      // DMXCUE FADE <seconds> | UNIVERSE <n> | HOST <ipv4> | PORT <n>
      // DMXCUE PROTOCOL ARTNET|SACN
      // DMXCUE FIRE                -> send it now
      // DMXCUE BLACKOUT            -> every channel on every universe to 0
      // DMXCUE                     -> report it, and whether it can send
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("DMXCUE: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();

      if (sub == "BLACKOUT") {
        remoteCommandDetail_ = dmxBlackout();
        return;
      }
      if (sub == "LEVELS") {
        // DMXCUE LEVELS <universe> [<first>] [<count>] [SACN] -- what is going out.
        const int universe = parts.size() > 2 ? std::atoi(parts[2].c_str()) : 0;
        const int first = parts.size() > 3 ? std::clamp(std::atoi(parts[3].c_str()), 1, 512) : 1;
        const int count = parts.size() > 4 ? std::clamp(std::atoi(parts[4].c_str()), 1, 512) : 16;
        const bool sacnWanted = parts.size() > 5 && toUpper(parts[5]) == "SACN";
        DmxUniverse* u = findDmxUniverse(universe, sacnWanted);
        if (!u) {
          failRemoteCommand("DMXCUE LEVELS: nothing has been sent on that universe");
          return;
        }
        std::string out;
        for (int c = first; c < first + count && c <= 512; ++c) {
          out += (out.empty() ? "" : ",") + std::to_string(u->level[static_cast<std::size_t>(c - 1)]);
        }
        remoteCommandDetail_ = out;
        return;
      }
      if (sub == "NEW") {
        // The menu's own add (its colour, its undo step): this verb kept a copy
        // of it that had neither (2026-11-29).
        addDmxCue();
        remoteCommandDetail_ = "dmx cue " + std::to_string(focusedDeck().cues.size());
        return;
      }

      if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("DMXCUE: select a cue first");
        return;
      }
      Cue& cue = deck.cues[deck.selectedIndex];
      if (cue.kind != CueKind::Dmx) {
        failRemoteCommand("DMXCUE: the selected cue is not a dmx cue");
        return;
      }

      if (sub.empty()) {
        auto spec = deckboy::platform::parseDmxChannelSpec(cue.dmxChannels);
        std::ostringstream out;
        out << (cue.dmxChannels.empty() ? std::string("(no channels)") : cue.dmxChannels)
            << " -> " << (cue.dmxProtocol == "sacn" ? "sACN" : "Art-Net") << " universe " << cue.dmxUniverse
            << " " << cue.dmxHost << ":" << cue.dmxPort
            << (cue.dmxFadeSeconds > 0.0
                  ? (" over " + formatSeconds(cue.dmxFadeSeconds))
                  : std::string(" now"))
            << " | " << (cue.dmxFixtures.empty() ? std::string()
                           : std::to_string(cue.dmxFixtures.size()) + " fixture(s) ")
            << (spec && !spec->empty() ? (std::to_string(spec->size()) + " channel(s)")
                : cue.dmxFixtures.empty() ? std::string("NOTHING TO SEND") : std::string());
        remoteCommandDetail_ = out.str();
        return;
      }
      if (sub == "FIRE" || sub == "GO" || sub == "SEND") {
        remoteCommandDetail_ = fireDmxCue(deckIndex, deck.selectedIndex);
        return;
      }
      if (sub == "FIXTURE" || sub == "LFO") {
        // DMXCUE FIXTURE <name> <level%>|LEAVE [<colour>]
        // DMXCUE LFO <name> LEVEL|COLOUR ON|OFF [<rate Hz>] [<depth %>]
        std::vector<std::string> rest(parts.begin() + 2, parts.end());
        if (sub == "FIXTURE") {
          int colour = -1;
          bool colourGiven = false;
          if (rest.size() >= 3 && deckboy::fixtures::colourFromName(toLower(rest.back())) >= 0) {
            colour = deckboy::fixtures::colourFromName(toLower(rest.back()));
            colourGiven = true;
            rest.pop_back();
          }
          if (rest.size() < 2) {
            failRemoteCommand("DMXCUE FIXTURE: expected <name> <level%>|LEAVE [<colour>]");
            return;
          }
          const std::string levelText = toUpper(rest.back());
          rest.pop_back();
          std::string name;
          for (const auto& p : rest) name += (name.empty() ? "" : " ") + p;
          if (!patchedFixture(name)) {
            failRemoteCommand("DMXCUE FIXTURE: " + name + " is not in the patch");
            return;
          }
          auto it = std::find_if(cue.dmxFixtures.begin(), cue.dmxFixtures.end(),
                                 [&](const CueFixtureLevel& l) { return l.fixture == name; });
          if (levelText == "LEAVE") {
            if (it != cue.dmxFixtures.end()) cue.dmxFixtures.erase(it);
            markProjectDirty();
            remoteCommandDetail_ = name + " left";
            return;
          }
          char* end = nullptr;
          const double pct = deckboy::core::utils::finiteStrtod(levelText.c_str(), &end);
          if (end == levelText.c_str() || pct < 0.0 || pct > 100.0) {
            failRemoteCommand("DMXCUE FIXTURE: level is 0-100 (%) or LEAVE");
            return;
          }
          if (it == cue.dmxFixtures.end()) {
            CueFixtureLevel level;
            level.fixture = name;
            cue.dmxFixtures.push_back(level);
            it = cue.dmxFixtures.end() - 1;
          }
          it->intensity = static_cast<float>(pct / 100.0);
          if (colourGiven) it->colour = colour;
          markProjectDirty();
          remoteCommandDetail_ = name + " " + std::to_string(static_cast<int>(std::lround(pct))) + "% " +
                                 deckboy::fixtures::colourName(it->colour);
          return;
        }
        // LFO: find the LEVEL|COLOUR keyword; the name is before it.
        std::size_t key = rest.size();
        for (std::size_t i = 1; i < rest.size(); ++i) {
          const std::string k = toUpper(rest[i]);
          if (k == "LEVEL" || k == "COLOUR" || k == "COLOR") { key = i; break; }
        }
        if (key >= rest.size() || key + 1 >= rest.size()) {
          failRemoteCommand("DMXCUE LFO: expected <name> LEVEL|COLOUR ON|OFF [<rate Hz>] [<depth %>]");
          return;
        }
        std::string name;
        for (std::size_t i = 0; i < key; ++i) name += (name.empty() ? "" : " ") + rest[i];
        auto it = std::find_if(cue.dmxFixtures.begin(), cue.dmxFixtures.end(),
                               [&](const CueFixtureLevel& l) { return l.fixture == name; });
        if (it == cue.dmxFixtures.end()) {
          failRemoteCommand("DMXCUE LFO: " + name + " is not in this cue (DMXCUE FIXTURE first)");
          return;
        }
        deckboy::effects::ParamLfo& lfo = toUpper(rest[key]) == "LEVEL" ? it->intensityLfo : it->colourLfo;
        lfo.on = toUpper(rest[key + 1]) == "ON";
        if (key + 2 < rest.size()) lfo.rateHz = std::clamp(static_cast<float>(deckboy::core::utils::finiteAtofD(rest[key + 2].c_str())), 0.01f, 20.0f);
        if (key + 3 < rest.size()) lfo.depth = std::clamp(static_cast<float>(deckboy::core::utils::finiteAtofD(rest[key + 3].c_str()) / 100.0), 0.0f, 1.0f);
        markProjectDirty();
        remoteCommandDetail_ = name + " " + toLower(rest[key]) + " lfo " + (lfo.on ? "on" : "off");
        return;
      }
      if (sub == "SET" || sub == "CHANNELS") {
        const std::string text = parts.size() >= 3 ? trim(joinParts(parts, 2))
                                                   : std::string();
        // CHECKED WHEN TYPED, not at GO. A typo here is silent on the night.
        if (!text.empty() && !deckboy::platform::parseDmxChannelSpec(text)) {
          failRemoteCommand("DMXCUE SET: expected channel=level pairs, e.g. "
                            "1=255,10-14=64");
          return;
        }
        cue.dmxChannels = text;
        markProjectDirty();
        remoteCommandDetail_ = text.empty() ? "cleared" : text;
        return;
      }
      if (sub == "PROTOCOL" && parts.size() >= 3) {
        const std::string want = toUpper(parts[2]);
        if (want != "ARTNET" && want != "SACN") {
          failRemoteCommand("DMXCUE PROTOCOL: ARTNET or SACN");
          return;
        }
        cue.dmxProtocol = want == "SACN" ? "sacn" : "artnet";
        if (cue.dmxProtocol == "sacn" && cue.dmxUniverse < 1) cue.dmxUniverse = 1;
        markProjectDirty();
        remoteCommandDetail_ = cue.dmxProtocol;
        return;
      }
      if (sub == "HOST" && parts.size() >= 3) {
        const std::string host = trim(parts[2]);
        if (!deckboy::platform::isDmxIpv4Address(host)) {
          failRemoteCommand("DMXCUE HOST: " + host + " is not an IPv4 address");
          return;
        }
        cue.dmxHost = host;
        markProjectDirty();
        remoteCommandDetail_ = host;
        return;
      }
      if ((sub == "FADE" || sub == "UNIVERSE" || sub == "PORT") && parts.size() >= 3) {
        auto parsed = parseNumber(2);
        if (!parsed || *parsed < 0.0) {
          failRemoteCommand("DMXCUE " + sub + ": expected a number");
          return;
        }
        if (sub == "FADE") {
          cue.dmxFadeSeconds = *parsed;
          remoteCommandDetail_ = formatSeconds(cue.dmxFadeSeconds);
        } else if (sub == "UNIVERSE") {
          if (*parsed > 32767.0) {
            failRemoteCommand("DMXCUE UNIVERSE: expected 0-32767");
            return;
          }
          cue.dmxUniverse = static_cast<int>(std::lround(*parsed));
          remoteCommandDetail_ = std::to_string(cue.dmxUniverse);
        } else {
          if (*parsed < 1.0 || *parsed > 65535.0) {
            failRemoteCommand("DMXCUE PORT: expected 1-65535");
            return;
          }
          cue.dmxPort = static_cast<int>(std::lround(*parsed));
          remoteCommandDetail_ = std::to_string(cue.dmxPort);
        }
        markProjectDirty();
        return;
      }
      failRemoteCommand("DMXCUE: expected NEW, SET, FADE, UNIVERSE, HOST, PORT, "
                        "FIRE or BLACKOUT");
      return;
    }
    if (command == "SCRIPTCUE") {
      // SCRIPTCUE NEW           -> add a script cue to this deck
      // SCRIPTCUE ADD <line>    -> append a line
      // SCRIPTCUE CLEAR         -> empty it
      // SCRIPTCUE RUN           -> run it now
      // SCRIPTCUE               -> report how many lines, and the first one
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("SCRIPTCUE: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();

      if (sub == "NEW") {
        // The menu's own add (its colour, its undo step): this verb kept a copy
        // of it that had neither (2026-11-29).
        addScriptCue();
        remoteCommandDetail_ = "script cue " + std::to_string(focusedDeck().cues.size());
        return;
      }

      if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("SCRIPTCUE: select a cue first");
        return;
      }
      Cue& cue = deck.cues[deck.selectedIndex];
      if (cue.kind != CueKind::Script) {
        failRemoteCommand("SCRIPTCUE: the selected cue is not a script cue");
        return;
      }

      if (sub.empty()) {
        const int count = scriptLineCount(cue.scriptText);
        std::string first;
        std::istringstream lines(cue.scriptText);
        std::string line;
        while (std::getline(lines, line)) {
          const std::string trimmed = trim(line);
          if (!trimmed.empty() && trimmed.front() != '#') {
            first = trimmed;
            break;
          }
        }
        remoteCommandDetail_ = std::to_string(count) + " line" +
                               (count == 1 ? "" : "s") +
                               (first.empty() ? std::string() : (" | " + first));
        return;
      }
      if (sub == "RUN" || sub == "FIRE" || sub == "GO") {
        remoteCommandDetail_ = runScriptCue(deckIndex, deck.selectedIndex);
        return;
      }
      if (sub == "CLEAR") {
        cue.scriptText.clear();
        markProjectDirty();
        remoteCommandDetail_ = "cleared";
        return;
      }
      if (sub == "ADD" && parts.size() >= 3) {
        // The rest of the line verbatim: a protocol line has spaces in it and
        // is not this verb's business to interpret.
        const std::string added = joinParts(parts, 2);
        if (!cue.scriptText.empty() && cue.scriptText.back() != '\n') {
          cue.scriptText.push_back('\n');
        }
        cue.scriptText += added;
        markProjectDirty();
        remoteCommandDetail_ = std::to_string(scriptLineCount(cue.scriptText)) +
                               " line(s)";
        return;
      }
      failRemoteCommand("SCRIPTCUE: expected NEW, ADD, CLEAR or RUN");
      return;
    }
    if (command == "TCCUE" || command == "TIMECODECUE") {
      // TCCUE NEW              -> add a timecode cue to this deck
      // TCCUE ACTION start|stop|jam
      // TCCUE JAM <hh:mm:ss:ff|seconds>
      // TCCUE FIRE             -> do it now
      // TCCUE                  -> report it, and whether the generator is up
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("TCCUE: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();

      if (sub == "NEW") {
        // The menu's own add (its colour, its undo step): this verb kept a copy
        // of it that had neither (2026-11-29).
        addTimecodeCue();
        remoteCommandDetail_ = "timecode cue " + std::to_string(focusedDeck().cues.size());
        return;
      }

      if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("TCCUE: select a cue first");
        return;
      }
      Cue& cue = deck.cues[deck.selectedIndex];
      if (cue.kind != CueKind::Timecode) {
        failRemoteCommand("TCCUE: the selected cue is not a timecode cue");
        return;
      }

      if (sub.empty()) {
        std::ostringstream out;
        out << toUpper(cue.tcAction);
        if (toLower(trim(cue.tcAction)) == "jam") {
          out << " " << formatTimecode(cue.tcJamSeconds, deck.playlistTimebaseFps);
        }
        out << " | generator " << (project_.ltcOutputEnabled ? "on" : "off");
        remoteCommandDetail_ = out.str();
        return;
      }
      if (sub == "FIRE" || sub == "GO" || sub == "TAKE") {
        remoteCommandDetail_ = fireTimecodeCue(deckIndex, deck.selectedIndex);
        return;
      }
      if (sub == "ACTION" && parts.size() >= 3) {
        const std::string token = toLower(parts[2]);
        if (token != "start" && token != "stop" && token != "jam") {
          failRemoteCommand("TCCUE ACTION: expected start, stop or jam");
          return;
        }
        cue.tcAction = token;
        markProjectDirty();
        remoteCommandDetail_ = toUpper(token);
        return;
      }
      if (sub == "JAM" && parts.size() >= 3) {
        const std::string text = trim(parts[2]);
        double seconds = 0.0;
        if (text.find(':') != std::string::npos) {
          auto parsed = parseTimecodeSeconds(text, deck.playlistTimebaseFps);
          if (!parsed) {
            failRemoteCommand("TCCUE JAM: " + text + " is not a timecode");
            return;
          }
          seconds = *parsed;
        } else {
          auto parsed = parseNumber(2);
          if (!parsed || *parsed < 0.0) {
            failRemoteCommand("TCCUE JAM: expected a timecode or seconds");
            return;
          }
          seconds = *parsed;
        }
        cue.tcJamSeconds = seconds;
        markProjectDirty();
        remoteCommandDetail_ = formatTimecode(seconds, deck.playlistTimebaseFps);
        return;
      }
      failRemoteCommand("TCCUE: expected NEW, ACTION, JAM or FIRE");
      return;
    }
    if (command == "NETCUE") {
      // NETCUE NEW                 -> add a network cue to this deck
      // NETCUE PROTO osc|udp|tcp
      // NETCUE HOST <ipv4> | PORT <1-65535>
      // NETCUE ADDRESS </osc/path> | PAYLOAD <text...>
      // NETCUE SEND                -> send it now
      // NETCUE                     -> report where it sends and what
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("NETCUE: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();

      if (sub == "NEW") {
        // The menu's own add (its colour, its undo step): this verb kept a copy
        // of it that had neither (2026-11-29).
        addNetworkCue();
        remoteCommandDetail_ = "network cue " + std::to_string(focusedDeck().cues.size());
        return;
      }

      if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("NETCUE: select a cue first");
        return;
      }
      Cue& cue = deck.cues[deck.selectedIndex];
      if (cue.kind != CueKind::Network) {
        failRemoteCommand("NETCUE: the selected cue is not a network cue");
        return;
      }

      if (sub.empty()) {
        std::ostringstream out;
        out << toUpper(cue.netProtocol) << " -> " << cue.netHost << ":" << cue.netPort;
        if (toLower(trim(cue.netProtocol)) == "osc") {
          out << " " << cue.netAddress;
        }
        out << " | " << (cue.netPayload.empty() ? std::string("(empty)") : cue.netPayload);
        remoteCommandDetail_ = out.str();
        return;
      }
      if (sub == "SEND" || sub == "FIRE" || sub == "GO") {
        remoteCommandDetail_ = fireNetworkCue(deckIndex, deck.selectedIndex);
        return;
      }
      if (sub == "PROTO" || sub == "PROTOCOL") {
        if (parts.size() < 3) {
          failRemoteCommand("NETCUE PROTO: expected osc, udp or tcp");
          return;
        }
        const std::string token = toLower(parts[2]);
        // Checked, not trusted: an unknown protocol would otherwise fall
        // through to "send nothing" and look like a network fault.
        if (token != "osc" && token != "udp" && token != "tcp") {
          failRemoteCommand("NETCUE PROTO: expected osc, udp or tcp");
          return;
        }
        cue.netProtocol = token;
        markProjectDirty();
        remoteCommandDetail_ = toUpper(token);
        return;
      }
      if (sub == "HOST" && parts.size() >= 3) {
        const std::string host = trim(parts[2]);
        sockaddr_in probe {};
        // REFUSED HERE, not at GO. A name that needs DNS is not usable from a
        // cue at all, so saying so when it is typed is the only useful moment.
        if (inet_pton(AF_INET, host.c_str(), &probe.sin_addr) != 1) {
          failRemoteCommand("NETCUE HOST: " + host + " is not an IPv4 address");
          return;
        }
        cue.netHost = host;
        markProjectDirty();
        remoteCommandDetail_ = host;
        return;
      }
      if (sub == "PORT" && parts.size() >= 3) {
        auto parsed = parseNumber(2);
        if (!parsed || *parsed < 1.0 || *parsed > 65535.0) {
          failRemoteCommand("NETCUE PORT: expected 1-65535");
          return;
        }
        cue.netPort = static_cast<int>(std::lround(*parsed));
        markProjectDirty();
        remoteCommandDetail_ = std::to_string(cue.netPort);
        return;
      }
      if (sub == "ADDRESS" || sub == "ADDR" || sub == "PATH") {
        if (parts.size() < 3) {
          failRemoteCommand("NETCUE ADDRESS: expected an OSC path starting with /");
          return;
        }
        const std::string address = trim(parts[2]);
        if (address.empty() || address.front() != '/') {
          failRemoteCommand("NETCUE ADDRESS: an OSC address must start with /");
          return;
        }
        cue.netAddress = address;
        markProjectDirty();
        remoteCommandDetail_ = address;
        return;
      }
      if (sub == "PAYLOAD" || sub == "ARG" || sub == "TEXT") {
        // The rest of the line, untrimmed on the right: a trailing space or
        // newline is often the point of a line-based protocol.
        cue.netPayload = parts.size() >= 3 ? joinParts(parts, 2) : std::string();
        markProjectDirty();
        remoteCommandDetail_ = cue.netPayload.empty() ? "cleared" : cue.netPayload;
        return;
      }
      failRemoteCommand("NETCUE: expected NEW, PROTO, HOST, PORT, ADDRESS, "
                        "PAYLOAD or SEND");
      return;
    }
    if (command == "MIDICUE") {
      // MIDICUE NEW              -> add a MIDI cue to this deck
      // MIDICUE PORTS            -> what this machine can send to
      // MIDICUE PORT <name>      -> which one this cue uses ("" = first found)
      // MIDICUE KIND <token>     -> note-on|note-off|cc|program|msc-go|
      //                             msc-stop|msc-resume|raw
      // MIDICUE CH <1-16> | D1 <0-127> | D2 <0-127>
      // MIDICUE DEVICE <0-127> | CUENUM <n> | LIST <n> | RAW <hex>
      // MIDICUE SEND             -> send it now
      // MIDICUE                  -> report it, and the bytes it would send
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("MIDICUE: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();

      if (sub == "PORTS") {
        const auto ports = deckboy::platform::midi::MidiOutput::listDevices();
        if (ports.empty()) {
          remoteCommandDetail_ = "no MIDI output ports";
          return;
        }
        std::ostringstream out;
        for (std::size_t i = 0; i < ports.size(); ++i) {
          if (i) out << " | ";
          out << (i + 1) << ":" << ports[i].name;
        }
        remoteCommandDetail_ = out.str();
        return;
      }
      if (sub == "NEW") {
        // The menu's own add (its colour, its undo step): this verb kept a copy
        // of it that had neither (2026-11-29).
        addMidiCue();
        remoteCommandDetail_ = "midi cue " + std::to_string(focusedDeck().cues.size());
        return;
      }

      if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("MIDICUE: select a cue first");
        return;
      }
      Cue& cue = deck.cues[deck.selectedIndex];
      if (cue.kind != CueKind::Midi) {
        failRemoteCommand("MIDICUE: the selected cue is not a midi cue");
        return;
      }

      if (sub.empty()) {
        const auto message = midiMessageForCue(cue);
        const auto bytes = deckboy::platform::midi::encodeOutMessage(message);
        std::ostringstream out;
        out << deckboy::platform::midi::describeOutMessage(message)
            << " -> " << (cue.midiPortName.empty() ? std::string("first available")
                                                   : cue.midiPortName)
            << " | ";
        if (bytes.empty()) {
          out << "NOTHING TO SEND";
        } else {
          for (std::size_t i = 0; i < bytes.size(); ++i) {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%02X", bytes[i]);
            if (i) out << " ";
            out << buf;
          }
        }
        remoteCommandDetail_ = out.str();
        return;
      }
      if (sub == "SEND" || sub == "FIRE" || sub == "GO") {
        remoteCommandDetail_ = fireMidiCue(deckIndex, deck.selectedIndex);
        return;
      }
      if (sub == "KIND" && parts.size() >= 3) {
        const std::string token = toLower(parts[2]);
        static const char* kKnown[] = {"note-on", "note-off", "cc", "program",
                                       "msc-go", "msc-stop", "msc-resume", "raw"};
        bool known = false;
        for (const char* k : kKnown) {
          known = known || token == k;
        }
        // Checked against the list rather than trusted: an unknown token falls
        // back to note-on, and a cue labelled "house lights out" that sends a
        // note instead is the worst possible failure here.
        if (!known) {
          failRemoteCommand("MIDICUE KIND: expected note-on, note-off, cc, "
                            "program, msc-go, msc-stop, msc-resume or raw");
          return;
        }
        cue.midiMessage = token;
        markProjectDirty();
        remoteCommandDetail_ = deckboy::platform::midi::outMessageKindLabel(
          deckboy::platform::midi::outMessageKindFromToken(token));
        return;
      }
      if (sub == "PORT") {
        if (parts.size() < 3) {
          cue.midiPortName.clear();
          markProjectDirty();
          remoteCommandDetail_ = "first available";
          return;
        }
        // The rest of the line, because port names have spaces in them.
        std::string name = trim(joinParts(parts, 2));
        cue.midiPortName = name;
        markProjectDirty();
        remoteCommandDetail_ = name.empty() ? "first available" : name;
        return;
      }
      if (sub == "RAW") {
        cue.midiRawHex = parts.size() >= 3 ? trim(joinParts(parts, 2)) : std::string();
        markProjectDirty();
        remoteCommandDetail_ = cue.midiRawHex.empty() ? "cleared" : cue.midiRawHex;
        return;
      }
      if ((sub == "CUENUM" || sub == "CUE") && parts.size() >= 3) {
        cue.mscCue = trim(parts[2]);
        markProjectDirty();
        remoteCommandDetail_ = cue.mscCue;
        return;
      }
      if (sub == "LIST" && parts.size() >= 3) {
        cue.mscList = trim(parts[2]);
        markProjectDirty();
        remoteCommandDetail_ = cue.mscList;
        return;
      }
      if ((sub == "CH" || sub == "CHANNEL" || sub == "D1" || sub == "D2" ||
           sub == "DEVICE") && parts.size() >= 3) {
        auto parsed = parseNumber(2);
        if (!parsed) {
          failRemoteCommand("MIDICUE " + sub + ": expected a number");
          return;
        }
        const int v = static_cast<int>(std::lround(*parsed));
        // NOT CLAMPED SILENTLY. Out of range is refused with the range in the
        // message, the same rule MASTERVOL had to learn: a clamp is what makes
        // wrong units invisible.
        if (sub == "CH" || sub == "CHANNEL") {
          if (v < 1 || v > 16) {
            failRemoteCommand("MIDICUE CHANNEL: expected 1-16");
            return;
          }
          cue.midiChannel = v;
        } else if (v < 0 || v > 127) {
          failRemoteCommand("MIDICUE " + sub + ": expected 0-127");
          return;
        } else if (sub == "D1") {
          cue.midiData1 = v;
        } else if (sub == "D2") {
          cue.midiData2 = v;
        } else {
          cue.mscDevice = v;
        }
        markProjectDirty();
        remoteCommandDetail_ = std::to_string(v);
        return;
      }
      failRemoteCommand("MIDICUE: expected NEW, PORTS, PORT, KIND, CH, D1, D2, "
                        "DEVICE, CUENUM, LIST, RAW or SEND");
      return;
    }
    if (command == "PRELOAD") {
      // PRELOAD [<seconds>]  -> rack the selected cue paused at that position,
      //                         held off the outputs, decode warm
      // PRELOAD OFF|CLEAR    -> forget it
      // PRELOAD STATUS       -> what is racked, if anything
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (sub == "OFF" || sub == "CLEAR" || sub == "END") {
        if (preloadDeckIndex_ < 0) {
          remoteCommandDetail_ = "nothing preloaded";
          return;
        }
        clearPreload();
        remoteCommandDetail_ = "preload cleared";
        return;
      }
      if (sub == "STATUS") {
        if (preloadDeckIndex_ < 0 ||
            preloadDeckIndex_ >= static_cast<int>(project_.decks.size())) {
          remoteCommandDetail_ = "nothing preloaded";
          return;
        }
        const Deck& d = project_.decks[preloadDeckIndex_];
        remoteCommandDetail_ =
          "deck " + std::to_string(preloadDeckIndex_ + 1) + " cue " +
          std::to_string(preloadCueIndex_ + 1) +
          (preloadCueIndex_ >= 0 && preloadCueIndex_ < static_cast<int>(d.cues.size())
             ? (" " + d.cues[preloadCueIndex_].name) : std::string());
        return;
      }
      double at = 0.0;
      if (!sub.empty()) {
        auto parsed = parseNumber(1);
        if (!parsed || *parsed < 0.0) {
          failRemoteCommand("PRELOAD: expected a position in seconds, OFF or STATUS");
          return;
        }
        at = *parsed;
      }
      remoteCommandDetail_ = preloadSelected(at);
      return;
    }
    if (command == "AUDITION" || command == "PFL") {
      // AUDITION            -> audition the selected cue (PFL, as a sound desk
      //                        calls the same idea: pre-fade listen)
      // AUDITION OFF|END    -> put the deck back on its output
      // AUDITION STATUS     -> who, if anyone
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (sub == "OFF" || sub == "END" || sub == "STOP") {
        if (!anyDeckAuditioning()) {
          remoteCommandDetail_ = "nothing auditioning";
          return;
        }
        endAudition(false);
        remoteCommandDetail_ = "audition ended";
        return;
      }
      if (sub == "STATUS") {
        remoteCommandDetail_ = anyDeckAuditioning()
          ? ("deck " + std::to_string(auditionDeckIndex_ + 1) + " auditioning")
          : std::string("nothing auditioning");
        return;
      }
      if (!sub.empty()) {
        failRemoteCommand("AUDITION: expected OFF, END or STATUS");
        return;
      }
      remoteCommandDetail_ = auditionSelected();
      return;
    }
    if (command == "FADE" || command == "FADECUE") {
      // FADE NEW                -> add a fade cue to this deck
      // FADE WHAT opacity|volume|dimmer|brightness|contrast|saturation|hue|effect|audiofx
      // FADE EFFECT <n> / FADE KNOB amount|A-D -> a knob fade's effect and knob
      // FADE TO <0-100>         -> where the ramp ends
      // FADE OVER <seconds>
      // FADE CURVE linear|ease-in|ease-out|s-curve
      // FADE DECK <n>           -> which deck it acts on
      // FADE STOP on|off        -> stop that deck when the ramp lands
      // FADE FIRE               -> run it now
      // FADE                    -> report it, and what is currently fading
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("FADE: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();

      if (sub == "NEW") {
        // The menu's own add (its colour, its undo step): this verb kept a copy
        // of it that had neither (2026-11-29).
        addFadeCue();
        remoteCommandDetail_ = "fade cue " + std::to_string(focusedDeck().cues.size());
        return;
      }
      if (sub == "RUNNING" || sub == "ACTIVE") {
        remoteCommandDetail_ = fadeRunSummary();
        return;
      }
      if (sub == "CANCEL") {
        const std::size_t before = fadeRuns_.size();
        fadeRuns_.clear();
        remoteCommandDetail_ = "cancelled " + std::to_string(before) + " fade(s)";
        return;
      }

      if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("FADE: select a cue first");
        return;
      }
      Cue& cue = deck.cues[deck.selectedIndex];
      if (cue.kind != CueKind::Fade) {
        failRemoteCommand("FADE: the selected cue is not a fade");
        return;
      }

      if (sub.empty()) {
        char pct[16];
        if (cue.fadeWhat == CueFadeWhat::CueSpeed) {
          std::snprintf(pct, sizeof(pct), "%.2fx", fadeSpeedFromValue(cue.fadeToValue));
        } else {
          std::snprintf(pct, sizeof(pct), "%d%%",
                        static_cast<int>(std::lround(cue.fadeToValue * 100.0)));
        }
        std::ostringstream out;
        out << cueFadeWhatLabel(cue.fadeWhat) << " -> " << pct
            << " over " << formatSeconds(cue.fadeOverSeconds)
            << ", " << cueFadeCurveLabel(cue.fadeCurve);
        if (cue.fadeWhat != CueFadeWhat::MasterDimmer) {
          out << ", deck " << (cue.targetDeckIndex >= 0
                                 ? std::to_string(cue.targetDeckIndex + 1)
                                 : std::string("this one"));
        }
        if (cueFadeWhatIsKnob(cue.fadeWhat)) {
          out << ", effect " << cue.fadeEffectSlot << " knob " << cueFadeKnobName(cue.fadeEffectKnob);
        }
        if (cue.fadeStopWhenDone) {
          out << ", then stop";
        }
        if (cue.fadeRestoreAtEnd) {
          out << ", then restore";
        }
        out << " | " << fadeRunSummary();
        remoteCommandDetail_ = out.str();
        return;
      }
      if (sub == "FIRE" || sub == "GO" || sub == "TAKE") {
        bool refused = false;
        const std::string said = fireFadeCue(deckIndex, deck.selectedIndex, &refused);
        if (refused) {
          failRemoteCommand("FADE FIRE: " + said);
          return;
        }
        remoteCommandDetail_ = said;
        return;
      }
      if (sub == "WHAT" && parts.size() >= 3) {
        const std::string token = toLower(parts[2]);
        if (token != "opacity" && token != "volume" && token != "dimmer" &&
            token != "brightness" && token != "contrast" &&
            token != "saturation" && token != "hue" && token != "effect" && token != "audiofx" &&
            token != "speed") {
          failRemoteCommand("FADE WHAT: expected opacity, volume, dimmer, "
                            "brightness, contrast, saturation, hue, effect, audiofx or speed");
          return;
        }
        cue.fadeWhat = cueFadeWhatFromToken(token);
        markProjectDirty();
        remoteCommandDetail_ = cueFadeWhatLabel(cue.fadeWhat);
        return;
      }
      // FADE EFFECT <n> | FADE KNOB amount|A|B|C|D: which effect a knob fade
      // moves, by its place in the playing cue's stack, and which knob.
      if (sub == "EFFECT" && parts.size() >= 3) {
        const int slot = std::atoi(parts[2].c_str());
        const int most = cueFadeEffectSlotMax(cue.fadeWhat);
        if (slot < 1 || slot > most) {
          failRemoteCommand("FADE EFFECT: expected 1-" + std::to_string(most) + ", its place in the stack");
          return;
        }
        cue.fadeEffectSlot = slot;
        markProjectDirty();
        remoteCommandDetail_ = "effect " + std::to_string(slot);
        return;
      }
      if (sub == "KNOB" && parts.size() >= 3) {
        const std::string knob = toUpper(parts[2]);
        const int value = knob == "AMOUNT" ? 0 : knob == "A" ? 1 : knob == "B" ? 2
                        : knob == "C" ? 3 : knob == "D" ? 4 : -1;
        if (value < 0) {
          failRemoteCommand("FADE KNOB: expected amount, A, B, C or D");
          return;
        }
        cue.fadeEffectKnob = value;
        markProjectDirty();
        remoteCommandDetail_ = std::string("knob ") + cueFadeKnobName(value);
        return;
      }
      if (sub == "CURVE" && parts.size() >= 3) {
        const std::string token = toLower(parts[2]);
        if (token != "linear" && token != "ease-in" && token != "ease-out" &&
            token != "s-curve") {
          failRemoteCommand("FADE CURVE: expected linear, ease-in, ease-out or s-curve");
          return;
        }
        cue.fadeCurve = cueFadeCurveFromToken(token);
        markProjectDirty();
        remoteCommandDetail_ = cueFadeCurveLabel(cue.fadeCurve);
        return;
      }
      // SPEED is set as a speed: FADE TO 0.25 (or 0.25x), 0.25 to 4.
      if (sub == "TO" && parts.size() >= 3 && cue.fadeWhat == CueFadeWhat::CueSpeed) {
        std::string text = parts[2];
        if (!text.empty() && (text.back() == 'x' || text.back() == 'X')) text.pop_back();
        char* end = nullptr;
        const double speed = deckboy::core::utils::finiteStrtod(text.c_str(), &end);
        if (text.empty() || end == text.c_str() || *end != '\0' || speed < 0.25 || speed > 4.0) {
          failRemoteCommand("FADE TO: a speed from 0.25 to 4 (0.5 is half speed, an octave down)");
          return;
        }
        cue.fadeToValue = fadeValueFromSpeed(speed);
        markProjectDirty();
        char shown[16];
        std::snprintf(shown, sizeof(shown), "%.2fx", speed);
        remoteCommandDetail_ = shown;
        return;
      }
      if (sub == "TO" && parts.size() >= 3) {
        auto parsed = parseNumber(2);
        // Percent, and NOT clamped into range silently -- MASTERVOL taught that
        // lesson by quietly folding a percent into a multiplier for years while
        // nobody could see it.
        if (!parsed || *parsed < 0.0 || *parsed > 100.0) {
          failRemoteCommand("FADE TO: expected a percent from 0 to 100");
          return;
        }
        cue.fadeToValue = *parsed / 100.0;
        markProjectDirty();
        remoteCommandDetail_ = std::to_string(static_cast<int>(std::lround(*parsed))) + "%";
        return;
      }
      if (sub == "OVER" && parts.size() >= 3) {
        auto parsed = parseNumber(2);
        if (!parsed || *parsed < 0.0) {
          failRemoteCommand("FADE OVER: expected a duration in seconds");
          return;
        }
        cue.fadeOverSeconds = *parsed;
        markProjectDirty();
        remoteCommandDetail_ = formatSeconds(cue.fadeOverSeconds);
        return;
      }
      if (sub == "DECK" && parts.size() >= 3) {
        int target = 0;
        try {
          target = std::stoi(parts[2]) - 1;
        } catch (...) {
          failRemoteCommand("FADE DECK: expected a deck number");
          return;
        }
        if (target < 0 || target >= static_cast<int>(project_.decks.size())) {
          failRemoteCommand("FADE DECK: no deck " + parts[2]);
          return;
        }
        cue.targetDeckIndex = target;
        markProjectDirty();
        remoteCommandDetail_ = "deck " + parts[2];
        return;
      }
      if (sub == "STOP" && parts.size() >= 3) {
        auto state = parseToggleWord(2);
        if (!state) {
          failRemoteCommand("FADE STOP: expected on or off");
          return;
        }
        cue.fadeStopWhenDone = *state;
        markProjectDirty();
        remoteCommandDetail_ = cue.fadeStopWhenDone ? "stop when done" : "leave it running";
        return;
      }
      if (sub == "RESTORE" && parts.size() >= 3) {
        auto state = parseToggleWord(2);
        if (!state) {
          failRemoteCommand("FADE RESTORE: expected on or off");
          return;
        }
        cue.fadeRestoreAtEnd = *state;
        markProjectDirty();
        remoteCommandDetail_ = cue.fadeRestoreAtEnd ? "restore at end" : "stays where it lands";
        return;
      }
      failRemoteCommand("FADE: expected NEW, WHAT, TO, OVER, CURVE, DECK, STOP, "
                        "RESTORE, FIRE, RUNNING or CANCEL");
      return;
    }
    if (command == "TARGET" || command == "TARGETCUE") {
      // TARGET NEW                  -> add a target cue to this deck
      // TARGET CUE <deck> <cue>     -> point it at deck <deck>'s cue <cue>
      // TARGET VERB <verb>          -> start|stop|pause|resume|load|arm|disarm
      // TARGET FIRE                 -> do it now
      // TARGET                      -> report what it points at
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("TARGET: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();

      if (sub == "NEW") {
        // The menu's own add (its colour, its undo step): this verb kept a copy
        // of it that had neither (2026-11-29).
        addTargetCue();
        remoteCommandDetail_ = "target cue " + std::to_string(focusedDeck().cues.size());
        return;
      }

      if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("TARGET: select a cue first");
        return;
      }
      Cue& cue = deck.cues[deck.selectedIndex];
      if (cue.kind != CueKind::Target) {
        failRemoteCommand("TARGET: the selected cue is not a target");
        return;
      }

      if (sub.empty()) {
        int vd = -1;
        int vi = -1;
        std::ostringstream out;
        out << cueTargetVerbLabel(cue.targetVerb) << " -> ";
        if (!resolveTargetCue(cue, vd, vi)) {
          out << (cue.targetCueId.empty() ? "nothing" : "UNRESOLVED");
        } else {
          out << "deck " << (vd + 1) << " cue " << (vi + 1) << " "
              << project_.decks[vd].cues[vi].name;
        }
        remoteCommandDetail_ = out.str();
        return;
      }
      if (sub == "FIRE" || sub == "GO" || sub == "TAKE") {
        // The reply says what it DID, not merely that the verb was understood.
        // A Stop aimed at a cue that is no longer on air and a Stop that
        // stopped one are the same "OK TARGET" otherwise, which makes the
        // whole thing untestable and unloggable.
        remoteCommandDetail_ = fireTargetCue(deckIndex, deck.selectedIndex);
        return;
      }
      if (sub == "CLEAR") {
        cue.targetCueId.clear();
        cue.targetDeckIndex = -1;
        markProjectDirty();
        remoteCommandDetail_ = "target cleared";
        return;
      }
      if (sub == "VERB" && parts.size() >= 3) {
        const std::string token = toLower(parts[2]);
        // Checked against the token list rather than trusted: an unknown verb
        // would fall back to Start, and a cue labelled "stop the music" that
        // quietly starts it is the worst possible failure here.
        static const char* kVerbs[] = {"start", "stop", "pause", "resume",
                                       "load", "arm", "disarm", "surf"};
        bool known = false;
        for (const char* v : kVerbs) {
          known = known || token == v;
        }
        if (!known) {
          failRemoteCommand("TARGET VERB: expected start|stop|pause|resume|load|arm|disarm|surf");
          return;
        }
        cue.targetVerb = cueTargetVerbFromToken(token);
        markProjectDirty();
        remoteCommandDetail_ = cueTargetVerbLabel(cue.targetVerb);
        return;
      }
      if (sub == "CUE" && parts.size() >= 4) {
        int target = 0;
        int cueNumber = 0;
        try {
          target = std::stoi(parts[2]) - 1;
          cueNumber = std::stoi(parts[3]) - 1;
        } catch (...) {
          failRemoteCommand("TARGET CUE: expected a deck number and a cue number");
          return;
        }
        if (target < 0 || target >= static_cast<int>(project_.decks.size())) {
          failRemoteCommand("TARGET CUE: no deck " + parts[2]);
          return;
        }
        const Deck& targetDeck = project_.decks[target];
        if (cueNumber < 0 || cueNumber >= static_cast<int>(targetDeck.cues.size())) {
          failRemoteCommand("TARGET CUE: deck " + parts[2] + " has no cue " + parts[3]);
          return;
        }
        cue.targetCueId = targetDeck.cues[cueNumber].id;
        cue.targetDeckIndex = target;
        markProjectDirty();
        remoteCommandDetail_ = "-> deck " + parts[2] + " " + targetDeck.cues[cueNumber].name;
        return;
      }
      failRemoteCommand("TARGET: expected NEW, CUE, VERB, CLEAR or FIRE");
      return;
    }
    if (command == "ARM" || command == "DISARM") {
      // ARM / DISARM            -> the selected cue
      // ARM <n> / DISARM <n>    -> cue n of this deck
      // ARM ALL / DISARM ALL    -> every cue on this deck
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand(command + ": no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      const bool arm = command == "ARM";
      if (parts.size() > 1 && toUpper(parts[1]) == "ALL") {
        for (Cue& c : deck.cues) {
          c.armed = arm;
        }
        markProjectDirty();
        remoteCommandDetail_ = std::string(arm ? "armed " : "disarmed ") +
                               std::to_string(deck.cues.size()) + " cue(s)";
        return;
      }
      int index = deck.selectedIndex;
      if (parts.size() > 1) {
        try {
          index = std::stoi(parts[1]) - 1;
        } catch (...) {
          failRemoteCommand(command + ": expected a cue number or ALL");
          return;
        }
      }
      if (index < 0 || index >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand(command + ": no cue " +
                          (parts.size() > 1 ? parts[1] : std::string("selected")));
        return;
      }
      deck.cues[index].armed = arm;
      markProjectDirty();
      remoteCommandDetail_ = std::string(arm ? "armed: " : "disarmed: ") +
                             deck.cues[index].name;
      return;
    }
    // PHONE ON|OFF|STATUS | HAPTICS ON|OFF | PAIR [ANYWHERE] | PAIR LINK [<page>] | PAIR SPENT | FORGET
    // -- the phone and tablet controller. Local only (remoteVerbIsLocalOnly):
    // each of these widens or narrows what a phone may do.
    if (command == "PHONE") {
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      if (sub == "ON" || sub == "OFF") {
        if (!setWebRemoteEnabled(sub == "ON")) return;
      } else if (sub == "LEVEL") {
        failRemoteCommand("PHONE LEVEL: removed -- a paired phone or the passphrase can do everything; "
                          "BLACKOUT and RECORD are hold-to-fire on the phone");
        return;
      } else if (sub == "HAPTICS" && parts.size() > 2) {
        setPhoneHaptics(toUpper(parts[2]) == "ON");
      } else if (sub == "PAIR" && parts.size() > 2 && toUpper(parts[2]) == "LINK") {
        // PHONE PAIR LINK [<page>]: a fresh one-time code as an address, and
        // nothing shown: for something that shows its own code (a page of
        // the phone server's, e.g. x/<name>). PHONE PAIR SPENT: whether the
        // last code has been used or has run out.
        std::string page = parts.size() > 3 ? parts[3] : std::string();
        for (char ch : page) {
          if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '/' && ch != '.' && ch != '-' && ch != '_') {
            failRemoteCommand("PHONE PAIR LINK: a page path, letters, digits and / . - _");
            return;
          }
        }
        if (!project_.webRemoteEnabled || !webMonitorReady_) {
          failRemoteCommand("PHONE PAIR LINK: phone control is off");
          return;
        }
        const std::string base = webRemoteUrl();
        if (base.rfind("http://", 0) != 0) {
          failRemoteCommand("PHONE PAIR LINK: " + base);
          return;
        }
        remoteCommandDetail_ = base + (page.empty() ? std::string() : "/" + page) + "#pair=" + mintPhonePairToken();
        return;
      } else if (sub == "PAIR" && parts.size() > 2 && toUpper(parts[2]) == "SPENT") {
        remoteCommandDetail_ = phonePairTokenSpent() ? "spent" : "waiting";
        return;
      } else if (sub == "PAIR") {
        // Answers with the pairing address too: a local caller (Companion on
        // this computer, a script) can hand it on; the screen shows the QR.
        openPhonePairQr(parts.size() > 2 && toUpper(parts[2]) == "ANYWHERE");
        if (webMonitorQrOpen_ && webMonitorQrText_.find("#pair=") != std::string::npos) {
          remoteCommandDetail_ = webMonitorQrText_;
          return;
        }
      } else if (sub == "FORGET") {
        forgetPairedPhones();
      } else if (sub != "STATUS") {
        failRemoteCommand("PHONE: ON | OFF | STATUS | HAPTICS ON|OFF | PAIR [ANYWHERE] | FORGET");
        return;
      }
      remoteCommandDetail_ = std::string(project_.webRemoteEnabled ? "on " + webRemoteUrl() : std::string("off")) +
        (webRemoteTailnetUrl().empty() ? std::string() : " | anywhere " + webRemoteTailnetUrl()) + " | haptics " +
        (project_.webRemoteHaptics ? "on" : "off") + " | paired " + std::to_string(pairedPhoneCount());
      return;
    }
    // The tracker's music mode (app_music_tracker.ipp); TRACKER MODE is its switch.
    if (command == "MUSIC") {
      handleMusicRemoteCommand(parts);
      return;
    }
    if ((command == "TRACKER" || command == "SEQUENCE") && parts.size() > 1 && toUpper(parts[1]) == "MODE") {
      handleMusicRemoteCommand(parts);
      return;
    }
    if (command == "TRACKER" || command == "SEQUENCE") {
      // TRACKER GO|NEXT        -> fire the next step
      // TRACKER BACK|PREV      -> fire the step before
      // TRACKER PLAY | STOP    -> run the sequence on the steps' lengths / halt it
      // TRACKER STEP <n>       -> fire step n (1-based)
      // TRACKER LOOP [ON|OFF]  -> wrap from the last step to the first
      // TRACKER SET <step> <deck> <cue>|NONE|STOP|FADE <tenths>|VOLUME <%>|OPACITY <%>
      // TRACKER MUTE|SOLO <deck> [ON|OFF] -> a column fires nothing / only soloed fire
      // TRACKER JUMP <step> <row>|NONE   -> after this step, go to that row
      // TRACKER SECTION <step> <name>|NONE -> this step starts a section
      // TRACKER VIEW PATTERN|CLASSIC     -> which tracker the DASH shows
      // TRACKER CLICKER [ON|OFF] -> Page Down / Page Up step the tracker
      // TRACKER                -> where the sequence stands
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      const auto rows = masterTrackerRows();
      auto onOff = [&](bool current) {
        if (parts.size() < 3) return !current;
        const std::string v = toUpper(parts[2]);
        return v == "ON" || v == "1" || v == "TRUE";
      };
      // WHERE THE SEQUENCE STANDS, as one line. Shared with the transport
      // verbs below, because the answer a caller wants after GO or PLAY is the
      // same answer STATUS gives -- and without it the reply is a bare
      // "OK TRACKER" that says nothing about what happened.
      //
      // It matters most when the sequence stops on purpose. A step with no
      // length HOLDS: the tracker fires it and waits for the next GO, which is
      // what a manual step is for. On the desk a toast says so; over the wire
      // the caller used to get "OK TRACKER", see "stopped" on the next poll,
      // and have no way to tell that from a failure.
      auto trackerStatusLine = [&]() {
        const int head = trackerPlayheadRow();
        std::ostringstream out;
        out << masterTrackerRows().size() << " steps";
        if (head >= 0) out << " | step " << (head + 1);
        out << (trackerPlaying_ ? " | playing" : " | stopped");
        const double remaining = trackerRemainingSeconds();
        if (remaining >= 0.0) {
          out << " | next in " << std::fixed << std::setprecision(1)
              << remaining << "s";
        } else if (trackerWaitingForEnd_) {
          out << " | waiting for cues to end";
        } else if (!trackerPlaying_ && head >= 0) {
          out << " | holding, GO to continue";
        }
        out << (project_.trackerLoop ? " | loop" : "")
            << (project_.clickerDrivesTracker ? " | clicker" : "");
        return out.str();
      };
      if (sub.empty() || sub == "STATUS") {
        remoteCommandDetail_ = trackerStatusLine();
        return;
      }
      if (sub == "ADD" || sub == "NEW") {
        pushUndoSnapshot();
        addTrackerStep();
        remoteCommandDetail_ = trackerStatusLine();
        return;
      }
      if (rows.empty() && sub != "LOOP" && sub != "CLICKER") {
        failRemoteCommand("TRACKER: there are no steps (TRACKER ADD makes one)");
        return;
      }
      // Each of these answers with where the sequence ended up, so a Stream
      // Deck button driving the show flow can show it without a second call.
      if (sub == "GO" || sub == "NEXT") {
        trackerGo();
        remoteCommandDetail_ = trackerStatusLine();
        return;
      }
      if (sub == "BACK" || sub == "PREV" || sub == "PREVIOUS") {
        trackerBack();
        remoteCommandDetail_ = trackerStatusLine();
        return;
      }
      if (sub == "PLAY") {
        trackerPlay();
        remoteCommandDetail_ = trackerStatusLine();
        return;
      }
      if (sub == "STOP" || sub == "HALT") {
        trackerStop();
        remoteCommandDetail_ = trackerStatusLine();
        return;
      }
      if (sub == "STEP" && parts.size() >= 3) {
        const int step = std::atoi(parts[2].c_str());
        if (step < 1 || step > static_cast<int>(rows.size())) {
          failRemoteCommand("TRACKER STEP: no step " + parts[2] + " (1-" +
                            std::to_string(rows.size()) + ")");
          return;
        }
        fireTrackerRow(step - 1);
        remoteCommandDetail_ = trackerStatusLine();
        return;
      }
      // TRACKER SET <step> <deck> <cue|none>: one cell of the grid, the same
      // write the desk's cell dropdown makes. Cue is 1-based in that deck.
      if (sub == "SET" && parts.size() >= 5) {
        const int step = std::atoi(parts[2].c_str());
        const int deck = std::atoi(parts[3].c_str()) - 1;
        if (step < 1 || step > static_cast<int>(rows.size())) {
          failRemoteCommand("TRACKER SET: no step " + parts[2]);
          return;
        }
        if (deck < 0 || deck >= static_cast<int>(project_.decks.size())) {
          failRemoteCommand("TRACKER SET: no deck " + parts[3]);
          return;
        }
        const auto& actRow = rows[static_cast<std::size_t>(step - 1)];
        // The deck actions (the tracker's S / F / V / O).
        const std::string verb = toUpper(parts[4]);
        if (verb == "STOP" || verb == "FADE" || verb == "VOLUME" || verb == "OPACITY") {
          const char action = verb == "STOP" ? 'S' : verb == "FADE" ? 'F' : verb == "VOLUME" ? 'V' : 'O';
          const int value = parts.size() > 5 ? std::atoi(parts[5].c_str()) : (action == 'F' ? 20 : 100);
          if (!setMasterTrackerCellAction(actRow.first, actRow.second, deck, action, value)) {
            failRemoteCommand("TRACKER SET: a step cannot act on its own playlist");
            return;
          }
          remoteCommandDetail_ = "step " + parts[2] + " " + deckLabel(deck) + ": " +
                                 masterTrackerCellLabel(actRow.first, actRow.second, deck);
          return;
        }
        const bool none = verb == "NONE" || parts[4] == "-";
        const int cue = none ? -1 : std::atoi(parts[4].c_str()) - 1;
        if (!none && (cue < 0 ||
                      cue >= static_cast<int>(project_.decks[deck].cues.size()))) {
          failRemoteCommand("TRACKER SET: deck " + parts[3] + " has no cue " + parts[4]);
          return;
        }
        const auto& row = rows[static_cast<std::size_t>(step - 1)];
        if (!setMasterTrackerCell(row.first, row.second, deck, cue)) {
          failRemoteCommand("TRACKER SET: that cue cannot be fired by a step");
          return;
        }
        remoteCommandDetail_ = "step " + parts[2] + " " + deckLabel(deck) + ": " +
          (none ? std::string("nothing")
                : masterTrackerCellLabel(row.first, row.second, deck));
        return;
      }
      if ((sub == "MUTE" || sub == "SOLO") && parts.size() >= 3) {
        const int deck = std::atoi(parts[2].c_str()) - 1;
        if (deck < 0 || deck >= static_cast<int>(project_.decks.size()) || deck >= 32) {
          failRemoteCommand("TRACKER " + sub + ": no deck " + parts[2]);
          return;
        }
        std::uint32_t& bits = sub == "MUTE" ? project_.trackerMutedDecks : project_.trackerSoloDecks;
        const std::uint32_t bit = 1u << deck;
        const bool want = parts.size() >= 4 ? (toUpper(parts[3]) == "ON" || parts[3] == "1") : (bits & bit) == 0u;
        bits = want ? (bits | bit) : (bits & ~bit);
        markProjectDirty();
        remoteCommandDetail_ = deckLabel(deck) + (want ? (sub == "MUTE" ? " muted" : " solo") : (sub == "MUTE" ? " unmuted" : " unsoloed"));
        return;
      }
      if ((sub == "JUMP" || sub == "SECTION") && parts.size() >= 4) {
        const int step = std::atoi(parts[2].c_str());
        if (step < 1 || step > static_cast<int>(rows.size())) {
          failRemoteCommand("TRACKER " + sub + ": no step " + parts[2]);
          return;
        }
        Cue* master = masterTrackerCueMutable(rows[static_cast<std::size_t>(step - 1)].first,
                                              rows[static_cast<std::size_t>(step - 1)].second);
        if (!master) {
          failRemoteCommand("TRACKER " + sub + ": no step " + parts[2]);
          return;
        }
        const bool none = toUpper(parts[3]) == "NONE" || parts[3] == "-";
        if (sub == "JUMP") {
          const int to = none ? 0 : std::atoi(parts[3].c_str());
          if (!none && (to < 1 || to > static_cast<int>(rows.size()))) {
            failRemoteCommand("TRACKER JUMP: no step " + parts[3]);
            return;
          }
          const Cue* target = none ? nullptr
            : masterTrackerCue(rows[static_cast<std::size_t>(to - 1)].first,
                               rows[static_cast<std::size_t>(to - 1)].second);
          master->trackerJumpStepId = target ? target->id : std::string();
          remoteCommandDetail_ = "step " + parts[2] + (none ? " goes on to the next" : " jumps to step " + parts[3]);
        } else {
          master->trackerSection = none ? std::string() : joinParts(parts, 3);
          remoteCommandDetail_ = "step " + parts[2] + (none ? " starts no section" : " starts section " + master->trackerSection);
        }
        markProjectDirty();
        return;
      }
      if (sub == "VIEW") {
        const std::string v = parts.size() > 2 ? toUpper(parts[2]) : std::string();
        if (v != "PATTERN" && v != "CLASSIC") {
          failRemoteCommand("TRACKER VIEW: expected PATTERN or CLASSIC");
          return;
        }
        project_.trackerClassicView = v == "CLASSIC";
        markProjectDirty();
        remoteCommandDetail_ = project_.trackerClassicView ? "classic view" : "pattern view";
        return;
      }
      if (sub == "LOOP") {
        project_.trackerLoop = onOff(project_.trackerLoop);
        markProjectDirty();
        remoteCommandDetail_ = project_.trackerLoop ? "loop on" : "loop off";
        return;
      }
      if (sub == "CLICKER") {
        project_.clickerDrivesTracker = onOff(project_.clickerDrivesTracker);
        markProjectDirty();
        remoteCommandDetail_ = project_.clickerDrivesTracker ? "clicker on" : "clicker off";
        return;
      }
      failRemoteCommand("TRACKER: expected GO, BACK, PLAY, STOP, STEP <n>, ADD, SET <step> <deck> <cue|STOP|FADE|VOLUME|OPACITY>, "
                        "MUTE|SOLO <deck>, JUMP <step> <row>, SECTION <step> <name>, VIEW, LOOP or CLICKER");
      return;
    }
    if (command == "MASTER" || command == "MASTERCUE") {
      // MASTER NEW                     -> add a step to the tracker
      // MASTER DECK <n> <cue>          -> assign: deck n plays cue <cue>
      // MASTER BYPASS <n> ON|OFF       -> skip deck n when this step fires
      // MASTER CLEAR                   -> drop every assignment
      // MASTER FIRE [<name>]           -> take it now
      // MASTER                         -> report what it holds
      //
      // "This step" is the tracker's CURRENT step: the one last made or
      // fired, else the last one. It used to be the master cue selected in
      // the focused playlist, and master cues no longer live in playlists --
      // so MASTER NEW then MASTER DECK 2 5 still builds a step, in order.
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();

      if (sub == "NEW") {
        // THIS USED TO DUPLICATE addMasterCue()'s BODY INLINE, unconditionally
        // onto project_.focusedDeckIndex -- the exact two-definitions-of-one-
        // function trap this codebase keeps getting caught by (see CLAUDE.md,
        // "Two definitions of one function"). QuickAction::TrackerAddStep
        // (app_quick_action.ipp) already knows better: once a sequence
        // exists, "add a step" means extending THAT sequence, on whichever
        // deck it already lives on, not wherever focus happens to be sitting.
        // A Companion button or script sending MASTER NEW while focus was on
        // a different deck scattered the tracker across two decks instead of
        // adding to it -- reported as a stray master cue appearing in a deck
        // that was not the one holding the sequence. Same retarget, same
        // real function, now.
        // And now the same place the tracker's "+ step" puts one: the
        // tracker's own list, never a playlist.
        addTrackerStep();
        remoteCommandDetail_ = "master cue " + std::to_string(masterTrackerRows().size());
        return;
      }

      const auto rows = masterTrackerRows();
      int currentRow = -1;
      for (int r = 0; r < static_cast<int>(rows.size()); ++r) {
        const Cue* step = masterTrackerCue(rows[r].first, rows[r].second);
        if (step && step->id == trackerCurrentStepId_) {
          currentRow = r;
        }
      }
      if (currentRow < 0) {
        currentRow = static_cast<int>(rows.size()) - 1;
      }
      Cue* stepPtr = currentRow >= 0
        ? masterTrackerCueMutable(rows[currentRow].first, rows[currentRow].second) : nullptr;
      if (!stepPtr && !(sub == "FIRE" || sub == "GO" || sub == "TAKE")) {
        failRemoteCommand("MASTER: the tracker has no steps (MASTER NEW makes one)");
        return;
      }
      Cue dummy;
      Cue& cue = stepPtr ? *stepPtr : dummy;

      if (sub.empty()) {
        std::ostringstream out;
        out << cue.masterAssignments.size() << " assignment(s)";
        for (const auto& a : cue.masterAssignments) {
          const int idx = findCueIndexById(a.deckIndex, a.cueId);
          out << " | deck " << (a.deckIndex + 1) << " -> "
              << (idx < 0 ? std::string("UNRESOLVED")
                          : project_.decks[a.deckIndex].cues[idx].name)
              << (a.bypassed ? " (bypassed)" : "");
        }
        out << (masterCueIsLive(cue) ? " | LIVE" : "");
        remoteCommandDetail_ = out.str();
        return;
      }
      if (sub == "FIRE" || sub == "GO" || sub == "TAKE") {
        // WITH A NAME, it fires THAT master wherever it lives; without one,
        // the selected cue as before. A dashboard button has no selection --
        // it is pressed from across the room, from Companion, or from a
        // controller -- so a verb that can only fire "the current one" makes
        // every button on a dashboard of masters do the same thing.
        if (parts.size() >= 3) {
          const std::string wanted = trim(joinParts(parts, 2));
          for (int r = 0; r < static_cast<int>(rows.size()); ++r) {
            const Cue* candidate = masterTrackerCue(rows[r].first, rows[r].second);
            if (candidate && (candidate->id == wanted || candidate->name == wanted)) {
              const std::string name = candidate->name;
              fireTrackerRow(r);
              remoteCommandDetail_ = name;
              return;
            }
          }
          failRemoteCommand("MASTER FIRE: no step called '" + wanted + "'");
          return;
        }
        if (currentRow < 0) {
          failRemoteCommand("MASTER: the tracker has no steps (MASTER NEW makes one)");
          return;
        }
        fireTrackerRow(currentRow);
        return;
      }
      if (sub == "CLEAR") {
        cue.masterAssignments.clear();
        markProjectDirty();
        remoteCommandDetail_ = "master cleared";
        return;
      }
      if (sub == "DECK" && parts.size() >= 4) {
        int target = 0;
        int cueNumber = 0;
        try {
          target = std::stoi(parts[2]) - 1;
          cueNumber = std::stoi(parts[3]) - 1;
        } catch (...) {
          failRemoteCommand("MASTER DECK: expected a deck number and a cue number");
          return;
        }
        if (target < 0 || target >= static_cast<int>(project_.decks.size())) {
          failRemoteCommand("MASTER DECK: no deck " + parts[2]);
          return;
        }
        const Deck& targetDeck = project_.decks[target];
        if (cueNumber < 0 || cueNumber >= static_cast<int>(targetDeck.cues.size())) {
          failRemoteCommand("MASTER DECK: deck " + parts[2] + " has no cue " + parts[3]);
          return;
        }
        // Stored BY ID: an index would silently repoint at the neighbour the
        // moment somebody reorders or deletes a cue above it.
        const std::string id = targetDeck.cues[cueNumber].id;
        bool replaced = false;
        for (auto& a : cue.masterAssignments) {
          if (a.deckIndex == target) {
            a.cueId = id;
            replaced = true;
            break;
          }
        }
        if (!replaced) {
          MasterAssignment a;
          a.deckIndex = target;
          a.cueId = id;
          cue.masterAssignments.push_back(a);
        }
        markProjectDirty();
        remoteCommandDetail_ = "deck " + parts[2] + " -> " + targetDeck.cues[cueNumber].name;
        return;
      }
      if (sub == "BYPASS" && parts.size() >= 3) {
        int target = 0;
        try {
          target = std::stoi(parts[2]) - 1;
        } catch (...) {
          failRemoteCommand("MASTER BYPASS: expected a deck number");
          return;
        }
        const std::string state = parts.size() > 3 ? toUpper(parts[3]) : std::string("TOGGLE");
        for (auto& a : cue.masterAssignments) {
          if (a.deckIndex == target) {
            a.bypassed = (state == "ON") ? true
                       : (state == "OFF") ? false
                       : !a.bypassed;
            markProjectDirty();
            remoteCommandDetail_ = "deck " + parts[2] +
              (a.bypassed ? " bypassed" : " active");
            return;
          }
        }
        failRemoteCommand("MASTER BYPASS: deck " + parts[2] + " is not assigned");
        return;
      }
      failRemoteCommand("MASTER: use NEW | DECK <n> <cue> | BYPASS <n> [ON|OFF] | CLEAR | FIRE");
      return;
    }
    if (command == "STANDBY") {
      // STANDBY            -> report what is armed
      // STANDBY <n>        -> arm cue n (1-based, as the list numbers them)
      // STANDBY NEXT|PREV  -> step it
      // STANDBY CLEAR      -> disarm; GO falls back to the selection
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("STANDBY: no deck");
        return;
      }
      Deck& deck = project_.decks[deckIndex];
      const int current = standbyIndexFor(deckIndex);
      if (parts.size() < 2) {
        remoteCommandDetail_ = current < 0
          ? "standby: none"
          : ("standby: " + std::to_string(current + 1) + " " + deck.cues[current].name);
        return;
      }
      const std::string sub = toUpper(parts[1]);
      if (sub == "CLEAR" || sub == "NONE" || sub == "OFF") {
        setStandbyIndex(deckIndex, -1);
        return;
      }
      if (sub == "NEXT" || sub == "PREV" || sub == "PREVIOUS") {
        if (deck.cues.empty()) {
          failRemoteCommand("STANDBY: the deck is empty");
          return;
        }
        const int step = (sub == "NEXT") ? 1 : -1;
        const int base = (current < 0) ? (step > 0 ? -1 : static_cast<int>(deck.cues.size()))
                                       : current;
        setStandbyIndex(deckIndex,
                        std::clamp(base + step, 0, static_cast<int>(deck.cues.size()) - 1));
        return;
      }
      try {
        setStandbyIndex(deckIndex, std::stoi(parts[1]) - 1);
      } catch (...) {
        failRemoteCommand("STANDBY: expected a cue number, NEXT, PREV or CLEAR");
      }
      return;
    }
    // STOPALL / PAUSEALL / RESUMEALL: every deck, each the way its own
    // STOP / pause / play acts. Not the Esc escalation, which also clears
    // the outputs.
    // GOGUARD <ms>|OFF: the double-GO guard (Settings > System > SHOW FLOW).
    if (command == "GOGUARD") {
      if (parts.size() > 1) {
        const std::string v = toUpper(parts[1]);
        if (v == "OFF" || v == "0") {
          project_.goGuardMs = 0;
        } else {
          const auto ms = parseNumber(1);
          if (!ms || *ms < 50 || *ms > 2000) { failRemoteCommand("GOGUARD: OFF or 50-2000 (ms)"); return; }
          project_.goGuardMs = static_cast<int>(*ms);
        }
        markProjectDirty();
      }
      remoteCommandDetail_ = project_.goGuardMs <= 0 ? std::string("off") : std::to_string(project_.goGuardMs) + " ms";
      return;
    }
    if (command == "STOPALL" || command == "PAUSEALL" || command == "RESUMEALL") {
      const CueTargetVerb verb = command == "STOPALL" ? CueTargetVerb::StopAll
                               : command == "PAUSEALL" ? CueTargetVerb::PauseAll : CueTargetVerb::ResumeAll;
      const int acted = transportAllDecks(verb);
      remoteCommandDetail_ = std::to_string(acted) + (acted == 1 ? " deck" : " decks");
      triggerToast(std::string(cueTargetVerbLabel(verb)) + ": " + remoteCommandDetail_);
      return;
    }
    if (command == "GO") {
      goTransport();
      return;
    }
    if (command == "TOGGLE") {
      // PLAY/PAUSE, and only that. It shared GO's implementation, so a show
      // with a standby armed could not be paused from a controller either.
      toggleTransport();
      return;
    }
    if (command == "PLAY") {
      playTransport();
      return;
    }
    if (command == "PAUSE") {
      pauseTransport();
      return;
    }
    if (command == "STOP") {
      stopTransport();
      return;
    }
    if (command == "ENCODE" || command == "CONVERT") {
      // Queue the selected cue(s) for transcode. Deliberately NOT in the
      // integration-safe list: encoding is heavy work, not a transport verb.
      convertSelectedCueMedia();
      return;
    }
    if (command == "ENCODEALL") {
      convertAllFlaggedCues();
      return;
    }
    if (command == "ENCODEFORMAT") {
      if (parts.size() < 2) {
        // No argument: list what this ffmpeg can actually do -- or say why
        // there is no list yet, rather than an empty one.
        if (const std::string problem = encoderListProblem(); !problem.empty()) {
          failRemoteCommand(problem);
          return;
        }
        std::string names;
        for (const EncoderFormat& f : encoderFormatCatalog()) {
          if (!encoderFormatAvailable(f)) continue;
          if (!names.empty()) names += " ";
          names += f.id;
        }
        failRemoteCommand("format: " + names);
        return;
      }
      std::string id = parts[1];
      std::transform(id.begin(), id.end(), id.begin(),
                     [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      if (!setEncoderFormat(id)) {
        const std::string problem = encoderFormatById(id) ? encoderListProblem() : std::string();
        failRemoteCommand(!problem.empty() ? problem : "unknown or unavailable format: " + parts[1]);
      }
      return;
    }
    if (command == "MOSHLOOK") {
      if (parts.size() >= 2) {
        std::string v = toUpper(parts[1]);
        if (v == "CHUNKY" || v == "CLASSIC") moshClassicLook_ = true;
        else if (v == "SMOOTH" || v == "MODERN") moshClassicLook_ = false;
        else { failRemoteCommand("moshlook: smooth | chunky"); return; }
        if (encoderSettings_.formatId == "datamosh" || encoderSettings_.formatId == "datamosh_classic") {
          encoderSettings_.formatId = activeMoshFormatId();
          saveEncoderSettings();
        }
      } else {
        toggleMoshLook();
        return;
      }
      triggerToast(std::string("datamosh look: ") + moshLookLabel());
      return;
    }
    // Stage timer control. Deliberately separate from transport: these change
    // the CLOCK while the cue stays on air.
    // BACKDROP [transparent | #rrggbb | a colour name]: the selected cue's
    // backdrop, on any cue that has one (Text, Lower Third, image, timer).
    // No argument answers what it is.
    if (command == "BACKDROP") {
      Cue* cue = selectedCueMutable();
      int* field = cue ? cueBackdropField(*cue) : nullptr;
      if (!field) {
        failRemoteCommand("BACKDROP: select a text, Lower Third, image or timer cue first");
        return;
      }
      if (parts.size() < 2) {
        remoteCommandDetail_ = timerColorLabel(cueBackdropShown(*cue));
        return;
      }
      const std::string want = toLower(joinParts(parts, 1));
      if (want == "transparent" || want == "none" || want == "clear") {
        pushUndoSnapshot();
        *field = kTimerBackdropTransparent;
      } else if (const auto match = deckboy::colours::findColour(joinParts(parts, 1), colourLibraries_)) {
        pushUndoSnapshot();
        *field = static_cast<int>(match->rgb & 0xFFFFFF);
      } else {
        failRemoteCommand("BACKDROP: expected transparent, a hex or a colour name, got " + joinParts(parts, 1));
        return;
      }
      markProjectDirty();
      remoteCommandDetail_ = timerColorLabel(cueBackdropShown(*cue));
      return;
    }
    if (command == "TIMER") {
      std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "TOGGLE";
      if (sub == "START" || sub == "GO" || sub == "PAUSE" || sub == "TOGGLE") {
        timerToggleRun();
      } else if (sub == "RESET") {
        timerReset();
      } else if (sub == "FACE") {
        // 7seg / blocky / typeface. The geometric two never depend on what is
        // installed, which is why they stay the default for a stage screen;
        // typeface is for an event that has a font and expects to see it.
        Cue* cue = selectedCueMutable();
        if (!cue || cue->kind != CueKind::Timer) {
          failRemoteCommand("timer face: select a timer cue first");
          return;
        }
        if (parts.size() < 3) {
          remoteCommandDetail_ =
            cue->timer.face == TimerFace::Blocky ? "blocky"
            : cue->timer.face == TimerFace::Typeface ? "typeface" : "7seg";
          return;
        }
        const std::string want = toLower(parts[2]);
        if (want == "7seg" || want == "sevenseg" || want == "seven") {
          cue->timer.face = TimerFace::SevenSegment;
        } else if (want == "blocky" || want == "dot" || want == "matrix") {
          cue->timer.face = TimerFace::Blocky;
        } else if (want == "typeface" || want == "font" || want == "ttf") {
          cue->timer.face = TimerFace::Typeface;
        } else {
          failRemoteCommand("timer face: expected 7seg|blocky|typeface, got " +
                            parts[2]);
          return;
        }
        markProjectDirty();
        remoteCommandDetail_ = want;
      } else if (sub == "FONT") {
        Cue* cue = selectedCueMutable();
        if (!cue || cue->kind != CueKind::Timer) {
          failRemoteCommand("timer font: select a timer cue first");
          return;
        }
        // No argument clears it, which is how a clock goes back to the app's
        // own bundled face.
        cue->timer.fontPath = parts.size() < 3 ? std::string() : joinParts(parts, 2);
        if (!cue->timer.fontPath.empty()) {
          cue->timer.face = TimerFace::Typeface;   // picking one means using it
        }
        markProjectDirty();
        remoteCommandDetail_ = cue->timer.fontPath.empty()
                                 ? "the app's own face"
                                 : cue->timer.fontPath;
      } else if (sub == "BACKDROP" || sub == "BG" || sub == "BACKGROUND") {
        // TIMER BACKDROP transparent | default | #rrggbb. Transparent leaves
        // the clock alone on the frame, to be layered over another playlist.
        Cue* cue = selectedCueMutable();
        if (!cue || cue->kind != CueKind::Timer) {
          failRemoteCommand("timer backdrop: select a timer cue first");
          return;
        }
        if (parts.size() < 3) {
          remoteCommandDetail_ = timerColorLabel(cue->timer.colorBackground);
          return;
        }
        const std::string want = toLower(parts[2]);
        if (want == "transparent" || want == "none" || want == "clear") {
          cue->timer.colorBackground = kTimerBackdropTransparent;
        } else if (want == "default") {
          cue->timer.colorBackground = -1;
        } else if (auto c = tryParseColor(parts[2])) {
          cue->timer.colorBackground = (c->r << 16) | (c->g << 8) | c->b;
        } else {
          failRemoteCommand("timer backdrop: expected transparent | default | #rrggbb, got " +
                            parts[2]);
          return;
        }
        markProjectDirty();
        remoteCommandDetail_ = timerColorLabel(cue->timer.colorBackground);
      } else if (sub == "ADD" || sub == "PLUS") {
        const auto by = parts.size() > 2 ? leadingNumber(2) : std::optional<double>(60.0);
        if (!by) return;
        timerNudge(*by);
      } else if (sub == "SUB" || sub == "MINUS") {
        const auto by = parts.size() > 2 ? leadingNumber(2) : std::optional<double>(60.0);
        if (!by) return;
        timerNudge(-*by);
      } else if (sub == "SET") {
        if (parts.size() > 2) {
          const auto left = leadingNumber(2);
          if (!left) return;
          timerSetRemaining(*left);
        } else {
          failRemoteCommand("timer set: needs seconds remaining");
        }
      } else {
        failRemoteCommand("timer: start | pause | reset | add <s> | sub <s> | set <s> | "
                          "face <f> | font [path] | backdrop <transparent|default|#rrggbb>");
      }
      return;
    }
    if (command == "MARKER" || command == "MARK") {
      std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "ADD";
      if (sub == "ADD" || sub == "SET")        addMarkerAtPlayhead();
      else if (sub == "NEXT")                  jumpToMarker(1);
      else if (sub == "PREV" || sub == "PREVIOUS") jumpToMarker(-1);
      else if (sub == "CLEAR")                 clearMarkers();
      else failRemoteCommand("marker: add | next | prev | clear");
      return;
    }
    if (command == "SCHEDULE") {
      Cue* cue = selectedCueMutable();
      if (!cue) { failRemoteCommand("schedule: select a cue"); return; }
      if (parts.size() < 2) {
        failRemoteCommand("schedule: HH:MM[:SS] | off");
        return;
      }
      if (toUpper(parts[1]) == "OFF" || toUpper(parts[1]) == "NONE") {
        cue->scheduledStartSeconds = -1.0;
        cue->scheduledStartFired = false;
        triggerToast("schedule cleared");
        markProjectDirty();
        return;
      }
      int hh = 0, mm = 0, ss = 0;
      if (std::sscanf(parts[1].c_str(), "%d:%d:%d", &hh, &mm, &ss) < 2) {
        failRemoteCommand("schedule: HH:MM[:SS] | off");
        return;
      }
      cue->scheduledStartSeconds = hh * 3600.0 + mm * 60.0 + ss;
      cue->scheduledStartFired = false;
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", hh, mm, ss);
      triggerToast(std::string("scheduled for ") + buf);
      markProjectDirty();
      return;
    }
    if (command == "TIMERCUE" || command == "ADDTIMER") {
      int seconds = 300;
      if (auto v = parseNumber(1); v && *v > 0.0) {
        seconds = static_cast<int>(*v);
      }
      addTimerCue(seconds);
      return;
    }
    if (command == "DATAMOSH" || command == "MOSH") {
      toggleSelectedDatamosh();
      return;
    }
    // SYPHON LIST (or SPOUT LIST): the app feeds a Syphon/Spout source cue can
    // name right now -- Syphon servers on the Mac, Spout senders on Windows.
    // A name goes after SOURCE SYPHON, exactly as listed.
    if (command == "SYPHON" || command == "SPOUT") {
      const std::string v = parts.size() > 1 ? toUpper(parts[1]) : std::string("LIST");
      if (v != "LIST") {
        failRemoteCommand("LIST");
        return;
      }
      std::vector<std::string> feeds;
#if defined(DECKBOY_HAS_SYPHON_INPUT)
      feeds = deckboy::platform::video::SyphonInput::discoverServers();
#elif defined(DECKBOY_HAS_SPOUT)
      feeds = deckboy::platform::video::SpoutInput::discoverSenders();
#else
      failRemoteCommand("this build receives neither Syphon nor Spout");
      return;
#endif
      std::string list;
      for (const std::string& f : feeds) list += (list.empty() ? "" : "|") + f;
      remoteCommandDetail_ = "feeds=" + std::to_string(feeds.size()) + (list.empty() ? "" : " names=" + list);
      return;
    }
    // SCALING [SMOOTH|HARD|STATUS] on the selected cue (Cue::hardPixels).
    if (command == "SCALING") {
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("select a cue first");
        return;
      }
      const std::string v = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      if (v == "SMOOTH" || v == "HARD") {
        const bool hard = v == "HARD";
        if (cue->hardPixels != hard) {
          pushUndoSnapshot();
          cue->hardPixels = hard;
          markProjectDirty();
        }
      } else if (v != "STATUS") {
        failRemoteCommand("SMOOTH, HARD or STATUS");
        return;
      }
      remoteCommandDetail_ = std::string("scaling=") + (cue->hardPixels ? "hard" : "smooth");
      return;
    }
    // DIRECTION [FORWARD|REVERSE|BOUNCE|STATUS] on the selected cue.
    if (command == "DIRECTION") {
      Cue* cue = selectedCueMutable();
      if (!cue || !cueDirectionApplies(*cue)) {
        failRemoteCommand("select a video file cue first");
        return;
      }
      const std::string v = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      if (v != "STATUS") {
        const int want = v == "FORWARD" ? kCueForward : v == "REVERSE" ? kCueReverse : v == "BOUNCE" ? kCueBounce : -1;
        if (want < 0) {
          failRemoteCommand("FORWARD, REVERSE, BOUNCE or STATUS");
          return;
        }
        setSelectedDirection(want);
      }
      remoteCommandDetail_ = std::string("direction=") + cueDirectionLabel(cue->playDirection) +
                             " copy=" + (cue->playDirection == kCueForward ? "none"
                                         : directionCopyReady(*cue) ? "ready"
                                         : directionCopyInFlight(*cue) ? "making" : "missing") +
                             " seconds=" + std::to_string(cue->playDirection != kCueForward && directionCopyReady(*cue)
                                                            ? cue->directionSeconds : 0.0) +
                             " in=" + std::to_string(cueDirectionIn(*cue)) + " out=" + std::to_string(cueDirectionOut(*cue)) +
                             " fps=" + std::to_string(cue->fps) +
                             (directionCopyReady(*cue) ? " path=" + cue->directionPath : std::string());
      return;
    }
    // UPSCALE [2|3|4] [GENERAL|ANIMATION] | STATUS: a sharper, bigger copy of
    // the selected video cue, made by Real-ESRGAN in the encoder queue, that
    // arrives as a new cue after it (core/upscale_job.hpp).
    if (command == "UPSCALE") {
      const std::string v = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      if (v == "STATUS") {
        std::string tool, models;
        const bool have = findUpscaler(tool, models);
        int queued = 0;
        double progress = -1.0;
        for (const auto& job : conversionJobs_) {
          if (!job.upscale) continue;
          ++queued;
          if (job.state == ConversionState::Running && job.progress) progress = job.progress->load();
        }
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.3f", progress);
        remoteCommandDetail_ = std::string("upscaler=") + (have ? "found" : "missing") + " jobs=" + std::to_string(queued) +
                               " progress=" + buf + (have ? " path=" + tool : std::string());
        return;
      }
      const int scale = v == "2" ? 2 : v == "3" ? 3 : v == "4" ? 4 : 0;
      if (!scale) {
        failRemoteCommand("UPSCALE 2|3|4 [GENERAL|ANIMATION] or STATUS");
        return;
      }
      const std::string m = parts.size() > 2 ? toUpper(parts[2]) : std::string("GENERAL");
      if (m != "GENERAL" && m != "ANIMATION") {
        failRemoteCommand("UPSCALE: the model is GENERAL or ANIMATION");
        return;
      }
      const int d = project_.focusedDeckIndex;
      const int c = d >= 0 && d < static_cast<int>(project_.decks.size()) ? project_.decks[d].selectedIndex : -1;
      const std::string why = queueUpscaleForCue(d, c, scale, m == "GENERAL" ? "general" : "animation");
      if (!why.empty()) {
        failRemoteCommand("UPSCALE: " + why);
        return;
      }
      remoteCommandDetail_ = "queued x" + std::to_string(scale) + " " + toLower(m);
      return;
    }
    // LIVEUPSCALE [ON|OFF|STATUS|PROBE] on the selected cue: the graphics
    // card's own upscaler (Cue::liveUpscale). STATUS says what an output is
    // doing with it; PROBE asks the card again (after a driver setting).
    if (command == "LIVEUPSCALE") {
      Cue* cue = selectedCueMutable();
      if (!cue || !cueDirectionApplies(*cue)) {
        failRemoteCommand("select a video file cue first");
        return;
      }
      const std::string v = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      if (v == "ON" || v == "OFF") {
        setSelectedLiveUpscale(v == "ON");
      } else if (v != "STATUS" && v != "PROBE") {
        failRemoteCommand("ON, OFF, STATUS or PROBE");
        return;
      }
      const deckboy::gpu::LiveUpscaleReport report = liveUpscaleReport(v == "PROBE");
      const LiveUpscaleSeen seen = liveUpscaleSeenFor(*cue);
      static const char* kStates[] = {"none", "upscaling", "not_needed", "no_upscaler", "effects",
                                      "not_8bit_sdr", "not_on_card", "failed", "too_slow"};
      char numbers[160];
      std::snprintf(numbers, sizeof(numbers),
                    " factor=%.2f gpu_ms=%.2f frame_ms=%.2f difference=%.3f off_ms=%.2f on_ms=%.2f", seen.factor,
                    seen.gpuMs, seen.frameMs, report.difference, report.offMs, report.onMs);
      std::string adapter = report.adapter;
      std::replace(adapter.begin(), adapter.end(), ' ', '_');
      remoteCommandDetail_ = std::string("live_upscale=") + (cue->liveUpscale ? "on" : "off") +
                             " state=" + kStates[static_cast<int>(seen.state)] +
                             " engine=" + (report.engine == deckboy::gpu::LiveUpscaleEngine::Nvidia ? "nvidia"
                                           : report.engine == deckboy::gpu::LiveUpscaleEngine::Intel ? "intel"
                                                                                                      : "none") +
                             " works=" + (report.works ? "1" : "0") + numbers +
                             " adapter=" + (adapter.empty() ? std::string("none") : adapter);
      return;
    }
    if (command == "ENCODEPRESET") {
      if (parts.size() < 2) {
        failRemoteCommand("preset: delivery | proxy | match | datamosh");
        return;
      }
      std::string v = toUpper(parts[1]), name = parts[1];
      for (std::size_t i = 2; i < parts.size(); ++i) name += " " + parts[i];
      if (v == "DELIVERY" || v == "H264")   setEncoderPreset("delivery");
      else if (v == "PROXY")                setEncoderPreset("proxy");
      else if (v == "MATCH")                setEncoderPreset("match");
      else if (v == "DATAMOSH" || v == "MOSH") setEncoderPreset("datamosh");
      else if (!useEncoderPresetNamed(name)) {
        failRemoteCommand("preset: delivery | proxy | match | datamosh");
      }
      return;
    }
    // ENCODEGOAL play|alpha|scratch|editor|small|sound: the job, as on the
    // page's first row. ENCODESET <setting> <value>: one setting, by the names
    // the settings are saved under. Not the folder: a remote does not choose
    // where this computer writes. No argument answers what it is.
    if (command == "ENCODEGOAL") {
      const std::string id = parts.size() > 1 ? toLower(parts[1]) : std::string();
      if (id.empty()) { remoteCommandDetail_ = "goal=" + encoderSettings_.goal; return; }
      if (!deckboy::encode::goalById(id)) {
        failRemoteCommand("ENCODEGOAL play | alpha | scratch | editor | small | sound");
        return;
      }
      encoderSettings_ = deckboy::encode::settingsForGoal(id, encoderSettings_);
      saveEncoderSettings();
      return;
    }
    if (command == "ENCODESET") {
      if (parts.size() < 2) { remoteCommandDetail_ = deckboy::encode::toText(encoderSettings_); return; }
      const std::string name = toLower(parts[1]);
      if (parts.size() < 3 || name == "dir" || !deckboy::encode::setByName(encoderSettings_, name, parts[2])) {
        failRemoteCommand("ENCODESET format|rate|quality|kbps|audio|fps|size|shape|colour|depth|maker|after <value>");
        return;
      }
      saveEncoderSettings();
      return;
    }
    if (command == "ENCODEBACK") {
      // The selected cues go back to the files they had before the encoder.
      Deck& deck = focusedDeckMutable();
      std::vector<std::string> ids;
      for (const int i : selectedCueIndices(deck)) {
        if (i >= 0 && i < static_cast<int>(deck.cues.size())) ids.push_back(deck.cues[static_cast<std::size_t>(i)].id);
      }
      if (ids.empty()) failRemoteCommand("select a cue first");
      for (const auto& id : ids) {
        if (const std::string why = useOriginalFile(id); !why.empty()) failRemoteCommand("ENCODEBACK: " + why);
      }
      return;
    }
    if (command == "ENCODECANCEL") {
      cancelAllConversions();
      return;
    }
    if (command == "ENCODEPAUSE") {
      encoderQueuePaused_ = !encoderQueuePaused_;
      triggerToast(encoderQueuePaused_ ? "encoder queue paused" : "encoder queue running");
      pumpConversionQueue();
      return;
    }
    if (command == "RERACK") {
      // Documented in this file's header and whitelisted for integration
      // triggers since forever, but never actually implemented — a RERACK over
      // the wire did nothing at all. It is one of the four transport buttons.
      rerackTransport();
      return;
    }
    if (command == "JUMPMODE" || command == "JUMP_MODE") {
      if (parts.size() < 2) {
        triggerToast("jump mode: " + jumpModeLabelFromToken(project_.jumpMode));
        // The answer goes to the CALLER as well as the screen: a query
        // whose reply is a bare OK has not answered.
        remoteCommandDetail_ = "jump mode: " + jumpModeLabelFromToken(project_.jumpMode);
        return;
      }
      std::string value = toUpper(parts[1]);
      if (value == "TOGGLE") {
        toggleJumpMode();
      } else {
        setJumpModeToken(value);
      }
      return;
    }
    if (command == "JUMPTRANS" || command == "JUMPTRANSITION" || command == "JUMP_XFADE") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        setJumpTransitionEnabled(!project_.jumpTransitionEnabled);
      } else {
        setJumpTransitionEnabled(*state);
      }
      return;
    }
    if (command == "PANICPROFILE" || command == "PANIC_PROFILE") {
      if (parts.size() < 2) {
        triggerToast("panic profile: " + panicProfileLabelFromToken(project_.panicProfile));
        // The answer goes to the CALLER as well as the screen: a query
        // whose reply is a bare OK has not answered.
        remoteCommandDetail_ = "panic profile: " + panicProfileLabelFromToken(project_.panicProfile);
        return;
      }
      std::string value = toUpper(parts[1]);
      if (value == "NEXT") {
        cyclePanicProfile(1);
      } else if (value == "PREV" || value == "PREVIOUS") {
        cyclePanicProfile(-1);
      } else {
        project_.panicProfile = normalizePanicProfileToken(value);
        triggerToast("panic profile: " + panicProfileLabelFromToken(project_.panicProfile));
        playUiSound(UiSoundEffect::Toggle);
        markProjectDirty();
      }
      return;
    }
    if (command == "PANICFADE" || command == "PANIC_FADE") {
      if (parts.size() < 2) {
        std::ostringstream label;
        label << std::fixed << std::setprecision(1) << project_.panicFadeSeconds;
        triggerToast("panic fade " + label.str() + "s");
        // The answer goes to the CALLER as well as the screen: a query
        // whose reply is a bare OK has not answered.
        remoteCommandDetail_ = "panic fade " + label.str() + "s";
      } else if (auto value = parseNumber(1); value) {
        setPanicFadeSeconds(*value);
      }
      return;
    }
    if (command == "PANICAUTORESTORE" || command == "PANIC_RESTORE") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        setPanicAutoRestoreEnabled(!project_.panicAutoRestore);
      } else {
        setPanicAutoRestoreEnabled(*state);
      }
      return;
    }
    if (command == "PANIC") {
      if (parts.size() > 1) {
        triggerPanicProfile(parts[1]);
      } else {
        triggerPanicProfile();
      }
      return;
    }
    if (command == "OSCQUERY" || command == "OSC_QUERY") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        setOscQueryEnabled(!project_.oscQueryEnabled);
      } else {
        setOscQueryEnabled(*state);
      }
      return;
    }
    if (command == "OSCQUERYPORT" || command == "OSC_QUERY_PORT") {
      if (parts.size() < 2) {
        triggerToast("osc query port: " + std::to_string(project_.oscQueryPort));
        // The answer goes to the CALLER as well as the screen: a query
        // whose reply is a bare OK has not answered.
        remoteCommandDetail_ = "osc query port: " + std::to_string(project_.oscQueryPort);
      } else if (auto value = parseNumber(1); value) {
        setOscQueryPort(static_cast<int>(std::lround(*value)));
      }
      return;
    }
    if (command == "OSCFEEDBACK" || command == "OSC_FEEDBACK") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        setOscFeedbackMirrorEnabled(!project_.oscFeedbackMirrorEnabled);
      } else {
        setOscFeedbackMirrorEnabled(*state);
      }
      return;
    }
    if (command == "OSCFEEDBACKRATE" || command == "OSC_FEEDBACK_RATE") {
      if (parts.size() < 2) {
        triggerToast("osc feedback rate: " + std::to_string(project_.oscFeedbackRateMs) + " ms");
        // The answer goes to the CALLER as well as the screen: a query
        // whose reply is a bare OK has not answered.
        remoteCommandDetail_ = "osc feedback rate: " + std::to_string(project_.oscFeedbackRateMs) + " ms";
      } else if (auto value = parseNumber(1); value) {
        setOscFeedbackRateMs(static_cast<int>(std::lround(*value)));
      }
      return;
    }
    if (command == "ATEM" || command == "ATEMTRIGGER") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        setIntegrationAdapterEnabled("ATEM", !project_.atemTriggerEnabled);
      } else {
        setIntegrationAdapterEnabled("ATEM", *state);
      }
      return;
    }
    if (command == "NDITRIGGER" || command == "NDI_TRIGGER") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        setIntegrationAdapterEnabled("NDI", !project_.ndiTriggerEnabled);
      } else {
        setIntegrationAdapterEnabled("NDI", *state);
      }
      return;
    }
    if (command == "NMC" || command == "NMCSYNC" || command == "NMC_SYNC") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        setIntegrationAdapterEnabled("NMC", !project_.nmcSyncEnabled);
      } else {
        setIntegrationAdapterEnabled("NMC", *state);
      }
      return;
    }
    if (command == "MTC" || command == "MTCINGEST" || command == "MTC_INGEST") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        setIntegrationAdapterEnabled("MTC", !project_.mtcIngestEnabled);
      } else {
        setIntegrationAdapterEnabled("MTC", *state);
      }
      return;
    }
    // MIDI input had no remote command at all — it could only be toggled from
    // the Audio settings tab, so a Companion surface could not arm it.
    if (command == "MIDI" || command == "MIDIINPUT" || command == "MIDI_INPUT") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      bool want = state ? *state : !midiEnabled_;
      if (want) {
        midiEnabled_ = startMidiInput();
        if (!midiEnabled_) {
          // MIDI ON answered OK whether or not it turned anything on, which is
          // the failure this protocol is explicitly built to avoid: a surface
          // gets an acknowledgement and the operator believes the deck is
          // listening. The reason travels with it now -- the port named in the
          // show is missing, or there is no MIDI input on the machine at all.
          failRemoteCommand(midiDeviceName_().empty()
                              ? std::string("no midi input device")
                              : (midiDeviceName_() + " not found"));
          return;
        }
        triggerToast("midi: on");
      } else {
        stopMidiInput();
        midiEnabled_ = false;
        triggerToast("midi: off");
      }
      return;
    }
    if (command == "LTC" || command == "LTCINGEST" || command == "LTC_INGEST") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        setIntegrationAdapterEnabled("LTC", !project_.ltcIngestEnabled);
      } else {
        setIntegrationAdapterEnabled("LTC", *state);
      }
      return;
    }
    if (command == "ARTNET" || command == "DMXARTNET" || command == "DMX_ARTNET" || command == "DMX") {
      if (command == "ARTNET" && parts.size() > 1 && toUpper(parts[1]) == "PIXELS") {
        const std::string sub = parts.size() > 2 ? toUpper(parts[2]) : std::string("STATUS");
        if (sub == "STATUS" && parts.size() <= 3) {
          remoteCommandDetail_ = artNetPixelStatus();
          return;
        }
        if (operatorPeer) {
          failRemoteCommand("only accepted from this computer");
          return;
        }
        if (sub == "OFF" && parts.size() == 3) {
          disableArtNetPixelRoute();
          remoteCommandDetail_ = artNetPixelStatus();
          return;
        }
        if (sub != "SET" || parts.size() != 11) {
          failRemoteCommand("Invalid Art-Net pixel mapping");
          remoteCommandError_ = "ARTNET PIXELS SET <ip> <width> <height> <universe> <channel> RGB|GRB|RGBW LINEAR|SERPENTINE SYNC|UNSYNC";
          return;
        }
        if (project_.dmxArtNetEnabled) {
          failRemoteCommand(deckboy::core::i18n::translate("TURN OFF") + ": " +
                            deckboy::core::i18n::translate("Art-Net / DMX"));
          remoteCommandError_ = "Turn Art-Net triggers off first";
          return;
        }
        std::array<std::string,8> tokens;
        std::array<std::string_view,8> fields;
        for (std::size_t i=0; i<fields.size(); ++i) {
          tokens[i] = toUpper(parts[i+3]); fields[i] = tokens[i];
        }
        const auto config = deckboy::dmx::parsePixelRoute(fields);
        if (!config) {
          failRemoteCommand("Invalid Art-Net pixel mapping");
          return;
        }
        // Validate first. Bind failure stays explicitly pixel-only, with
        // the old picture cleared rather than surprise legacy triggers.
        artNetPixels_ = *config;
        if (!startArtNetBridgeListener()) {
          failRemoteCommand("source unavailable");
          remoteCommandError_ = "Art-Net pixel receiver unavailable";
          return;
        }
        remoteCommandDetail_ = artNetPixelStatus();
        return;
      }
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (artNetPixels_) {
        if (operatorPeer) {
          failRemoteCommand("only accepted from this computer");
          return;
        }
        if (state.value_or(!project_.dmxArtNetEnabled)) {
          failRemoteCommand(deckboy::core::i18n::translate("TURN OFF") + ": " +
                            deckboy::core::i18n::translate("Art-Net Pixels"));
          remoteCommandError_ = "Turn Art-Net pixels off first";
          return;
        }
      }
      if (!state) {
        setIntegrationAdapterEnabled("ARTNET", !project_.dmxArtNetEnabled);
      } else {
        setIntegrationAdapterEnabled("ARTNET", *state);
      }
      return;
    }
    if (command == "ARTNETPORT" || command == "DMXPORT" || command == "ART_NET_PORT") {
      if (artNetPixels_ && parts.size() > 1 && operatorPeer) {
        failRemoteCommand("only accepted from this computer");
        return;
      }
      if (parts.size() < 2) {
        triggerToast("artnet port: " + std::to_string(project_.artNetPort));
        // The answer goes to the CALLER as well as the screen: a query
        // whose reply is a bare OK has not answered.
        remoteCommandDetail_ = "artnet port: " + std::to_string(project_.artNetPort);
      } else if (auto value = parseNumber(1); value) {
        setArtNetPort(static_cast<int>(std::lround(*value)));
      }
      return;
    }
    if (command == "INTEGRATION" || command == "INTEGRATIONS") {
      if (parts.size() < 2 || toUpper(parts[1]) == "STATUS") {
        triggerToast("integrations: " + integrationBackendRouteSummary());
      } else {
        std::string mode = toUpper(parts[1]);
        if (mode == "ON") {
          setAllIntegrationAdaptersEnabled(true);
        } else if (mode == "OFF") {
          if (artNetPixels_ && operatorPeer) {
            failRemoteCommand("only accepted from this computer");
            return;
          }
          setAllIntegrationAdaptersEnabled(false);
        } else {
          triggerToast("integrations: " + integrationBackendRouteSummary());
        }
      }
      return;
    }
    // ── All-deck simultaneous commands ─────────────────────────────
    if (command == "ALLTAKE" || command == "SYNCTAKE") {
      takeAllDecks(true);
      return;
    }
    if (command == "ALLGO" || command == "SYNCGO") {
      goAllDecks();
      return;
    }
    if (command == "ALLPLAY") {
      for (int di = 0; di < static_cast<int>(project_.decks.size()); ++di) {
        if (auto* e = mediaEngineForDeck(di)) e->play();
      }
      triggerToast("all decks play");
      return;
    }
    if (command == "ALLPAUSE") {
      for (int di = 0; di < static_cast<int>(project_.decks.size()); ++di) {
        if (auto* e = mediaEngineForDeck(di)) e->pause();
      }
      triggerToast("all decks paused");
      return;
    }
    if (command == "ALLSTOP") {
      for (int di = 0; di < static_cast<int>(project_.decks.size()); ++di) {
        if (auto* e = mediaEngineForDeck(di)) e->stop();
      }
      triggerToast("all decks stopped");
      return;
    }
    // MASTER and MASTERCUE are implemented again, above -- master cues came
    // back 2026-09-21. The other three named the OLD scene-preset feature,
    // which is a different idea and stays gone.
    if (command == "GROUP" || command == "GROUPPRESET") {
      failRemoteCommand("group presets became master cues: use MASTER");
      return;
    }
    if (command == "PRESET") {
      // PRESET | PRESET LIST             -> what there is, and what each recalls
      // PRESET SAVE [name]               -> a new preset from what is on now
      // PRESET UPDATE <n|name|id>        -> capture again into it
      // PRESET RECALL <n|name|id>, or PRESET <n>
      // PRESET SCOPE <n|name|id> [ALL | ONLY <group...> | <group> ON|OFF ...]
      //   groups: cues position look effects levels routing master
      // PRESET RENAME <n|name|id> <name> | PRESET DELETE <n|name|id>
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("LIST");
      auto groupBit = [](const std::string& word) {
        const std::string w = toLower(word);
        for (int bit = 0; bit < kPresetScopeCount; ++bit) {
          if (w == presetScopeToken(bit)) return bit;
        }
        return -1;
      };
      if (sub == "LIST") {
        if (project_.presets.empty()) {
          remoteCommandDetail_ = "no presets (PRESET SAVE makes one)";
          return;
        }
        std::string out;
        for (std::size_t i = 0; i < project_.presets.size(); ++i) {
          if (i) out += " | ";
          out += std::to_string(i + 1) + " " + project_.presets[i].name + " [" +
                 presetScopeSummary(project_.presets[i].scope) + "]";
        }
        remoteCommandDetail_ = out;
        return;
      }
      if (sub == "SAVE" || sub == "NEW") {
        const ShowPreset& made = savePresetFromNow(parts.size() > 2 ? joinParts(parts, 2)
                                                                    : std::string());
        remoteCommandDetail_ = std::to_string(project_.presets.size()) + " " + made.name +
                               " (" + made.id + ")";
        return;
      }
      // Everything below names a preset. A bare number is a recall. RECALL,
      // UPDATE and DELETE take the rest of the line, so a name with spaces in
      // it works; SCOPE and RENAME have more to say after it, so there it is
      // one word -- a number or an id always is.
      const bool bareNumber = sub.find_first_not_of("0123456789") == std::string::npos;
      const bool restIsName = sub == "RECALL" || sub == "GO" || sub == "FIRE" ||
                              sub == "UPDATE" || sub == "CAPTURE" ||
                              sub == "DELETE" || sub == "REMOVE";
      const std::string key = bareNumber ? parts[1]
        : parts.size() <= 2 ? std::string()
        : restIsName ? joinParts(parts, 2) : parts[2];
      ShowPreset* preset = findPreset(key);
      if (!preset) {
        failRemoteCommand("PRESET: no preset '" + key + "'");
        return;
      }
      if (bareNumber || sub == "RECALL" || sub == "GO" || sub == "FIRE") {
        recallPreset(*preset);
        remoteCommandDetail_ = preset->name;
        return;
      }
      if (sub == "UPDATE" || sub == "CAPTURE") {
        capturePresetState(*preset);
        markProjectDirty();
        remoteCommandDetail_ = preset->name + " updated";
        return;
      }
      if (sub == "RENAME" && parts.size() > 3) {
        preset->name = joinParts(parts, 3);
        markProjectDirty();
        remoteCommandDetail_ = preset->name;
        return;
      }
      if (sub == "DELETE" || sub == "REMOVE") {
        const std::string name = preset->name;
        project_.presets.erase(project_.presets.begin() + (preset - project_.presets.data()));
        markProjectDirty();
        remoteCommandDetail_ = name + " deleted";
        return;
      }
      if (sub == "SCOPE") {
        std::size_t at = 3;
        if (parts.size() > at) {
          const std::string first = toUpper(parts[at]);
          if (first == "ALL") {
            preset->scope = kPresetScopeAll;
            ++at;
          } else if (first == "ONLY") {
            preset->scope = 0;
            for (++at; at < parts.size(); ++at) {
              const int bit = groupBit(parts[at]);
              if (bit < 0) {
                failRemoteCommand("PRESET SCOPE: no group '" + parts[at] + "'");
                return;
              }
              preset->scope |= (1u << bit);
            }
          }
          for (; at < parts.size(); at += 2) {
            const int bit = groupBit(parts[at]);
            if (bit < 0) {
              failRemoteCommand("PRESET SCOPE: no group '" + parts[at] + "' (cues, position, "
                                "look, effects, levels, routing, master)");
              return;
            }
            const std::string v = at + 1 < parts.size() ? toUpper(parts[at + 1]) : std::string("ON");
            if (v == "OFF" || v == "0") {
              preset->scope &= ~(1u << bit);
            } else {
              preset->scope |= (1u << bit);
            }
          }
          markProjectDirty();
        }
        remoteCommandDetail_ = preset->name + " recalls " + presetScopeSummary(preset->scope);
        return;
      }
      failRemoteCommand("PRESET: expected LIST, SAVE, RECALL, UPDATE, SCOPE, RENAME or DELETE");
      return;
    }
    if (command == "CLEAR") {
      clearOutput();
      return;
    }
    // THE DESK LAYOUT (app_layouts.ipp): LAYOUT alone says which; a name
    // switches; SHOW / EDIT is Operator's mode.
    if (command == "LAYOUT") {
      if (parts.size() < 2) {
        remoteCommandDetail_ = (project_.deskLayout.empty() ? std::string("classic") : project_.deskLayout) +
                               (operatorEditMode_ ? " edit" : " show");
        return;
      }
      const std::string want = toLower(parts[1]);
      if (want == "show" || want == "edit") {
        operatorEditMode_ = want == "edit";
        return;
      }
      // LAYOUT SPLIT <name> <share 0-1> | LAYOUT SPLIT RESET: this layout's dividers
      if (want == "split") {
        const std::string layout = project_.deskLayout.empty() ? std::string("classic") : project_.deskLayout;
        if (parts.size() >= 3 && toLower(parts[2]) == "reset") {
          for (auto it = project_.deskLayoutSplits.begin(); it != project_.deskLayoutSplits.end();) {
            it = it->first.rfind(layout + ".", 0) == 0 ? project_.deskLayoutSplits.erase(it) : std::next(it);
          }
          markProjectDirty();
          return;
        }
        double share = -1.0;
        if (parts.size() >= 4) {
          try { share = deckboy::core::utils::finiteStod(parts[3]); } catch (...) { share = -1.0; }
        }
        if (parts.size() < 4 || share <= 0.0 || share >= 1.0) {
          failRemoteCommand("LAYOUT SPLIT: expected a divider and a share between 0 and 1, or RESET");
          return;
        }
        project_.deskLayoutSplits[layout + "." + toLower(parts[2])] = share;
        markProjectDirty();
        return;
      }
      for (const auto& c : deskLayoutChoices()) {
        if (c.first == want) {
          project_.deskLayout = want;
          operatorEditMode_ = false;
          markProjectDirty();
          return;
        }
      }
      failRemoteCommand("no layout '" + parts[1] + "' (CLASSIC, OPERATOR, SHOWPIECE, RUNDOWN, PRO-PLAYER, CLIPGRID, CUESTACK, CONSOLE, COMPACT or THEATRE)");
      return;
    }
    if (command == "FULLSCREEN") {
      toggleOutputFullscreen();
      return;
    }
    if (command == "NEXT") {
      selectRelative(1, false);
      return;
    }
    if (command == "SKIP") {
      // Take the natural next cue immediately (goto/shuffle/loop aware) —
      // same as the >| transport button / "." key.
      skipToNextCue();
      return;
    }
    if (command == "SKIPBACK") {
      // Take the previous playable cue — <| button / "," key.
      skipToPrevCue();
      return;
    }
    // ── SPLITNOTES [<cue>] ────────────────────────────────────────────────
    //
    // Turn one cue into one cue per part of its notes. The other way to pace a
    // long note: the presenter view scrolls WITHIN a cue, this puts the parts
    // in the playlist where the rest of the show can address them.
    if (command == "SPLITNOTES") {
      const int deckIndex = project_.focusedDeckIndex;
      if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("splitnotes: no deck");
        return;
      }
      const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
      // 1-based over the wire, like every other cue index; no argument means
      // the selected cue.
      int cueIndex = deck.selectedIndex;
      if (parts.size() > 1) {
        const int asked = std::atoi(parts[1].c_str());
        if (asked < 1 || asked > static_cast<int>(deck.cues.size())) {
          failRemoteCommand("splitnotes: cue out of range 1-" +
                            std::to_string(deck.cues.size()) + ", got " + parts[1]);
          return;
        }
        cueIndex = asked - 1;
      }
      if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("splitnotes: no cue selected");
        return;
      }
      const std::size_t count = noteBuildParts(deck.cues[
        static_cast<std::size_t>(cueIndex)].notes).size();
      if (count < 2) {
        failRemoteCommand("splitnotes: that cue's notes have no parts "
                          "(separate them with a line of ---)");
        return;
      }
      if (!splitCueNotesIntoCues(deckIndex, cueIndex)) {
        failRemoteCommand("splitnotes: could not split that cue");
        return;
      }
      remoteCommandDetail_ = "split into " + std::to_string(count) + " cues";
      return;
    }
    // ── PROMPTER <setting> [value] ────────────────────────────────────────
    //
    // A prompter is DRIVEN, not configured and left: the operator rides the
    // pace against the reader all the way through a take. So every control a
    // hand controller would have is here, on the focused output.
    if (command == "PROMPTER") {
      if (project_.outputs.empty()) {
        failRemoteCommand("prompter: no outputs");
        return;
      }
      OutputTarget::PrompterOptions& opt = focusedOutputMutable().prompter;
      const int outputIndex = std::clamp(project_.focusedOutputIndex, 0,
                                         static_cast<int>(project_.outputs.size()) - 1);
      const std::string sub = parts.size() < 2 ? std::string("STATUS")
                                               : toUpper(parts[1]);
      auto report = [&]() {
        char buf[192];
        std::snprintf(buf, sizeof(buf),
                      "%s  %.0f lpm  size=%.2f  line=%.2f  mirror=%s%s  %s",
                      opt.running ? "RUNNING" : "paused", opt.linesPerMinute,
                      opt.fontScale, opt.readingLineFraction,
                      opt.mirrorHorizontal ? "h" : "-",
                      opt.mirrorVertical ? "v" : "-",
                      opt.script.empty() ? "following the live cue's notes"
                                         : "own script");
        remoteCommandDetail_ = buf;
      };
      if (sub == "STATUS") { report(); return; }
      if (sub == "RUN" || sub == "START" || sub == "GO") {
        opt.running = true; markProjectDirty(); report(); return;
      }
      if (sub == "STOP" || sub == "PAUSE" || sub == "HOLD") {
        opt.running = false; markProjectDirty(); report(); return;
      }
      if (sub == "TOGGLE") {
        opt.running = !opt.running; markProjectDirty(); report(); return;
      }
      if (sub == "TOP" || sub == "RESET" || sub == "REWIND") {
        prompterScroll_[outputIndex] = 0.0;
        remoteCommandDetail_ = "back to the top";
        return;
      }
      // SCROLL nudges by whole lines, which is what a jog wheel sends. The
      // sign is the direction, and going back is as important as going on:
      // readers lose their place.
      if (sub == "SCROLL" || sub == "JOG") {
        const auto typedLines = parts.size() < 3 ? std::optional<double>(1.0) : leadingNumber(2);
        if (!typedLines) return;
        const double lines = *typedLines;
        // In LINES, spent by the next frame. A line's height depends on the
        // font and the screen, which only the renderer knows -- storing a
        // guess in pixels here would make a jog mean different distances on
        // different outputs.
        prompterJog_[outputIndex] += lines;
        remoteCommandDetail_ = "jogged " + std::to_string(lines) + " lines";
        return;
      }
      if (sub == "SPEED" || sub == "PACE" || sub == "LPM") {
        if (parts.size() < 3) { report(); return; }
        const double want = deckboy::core::utils::finiteAtofD(parts[2].c_str());
        if (want < 10.0 || want > 600.0) {
          failRemoteCommand("prompter speed: expected 10-600 lines per minute, got " +
                            parts[2]);
          return;
        }
        opt.linesPerMinute = want; markProjectDirty(); report(); return;
      }
      if (sub == "SIZE" || sub == "SCALE") {
        if (parts.size() < 3) { report(); return; }
        const double want = deckboy::core::utils::finiteAtofD(parts[2].c_str());
        if (want < 0.5 || want > 8.0) {
          failRemoteCommand("prompter size: expected 0.5-8.0, got " + parts[2]);
          return;
        }
        opt.fontScale = want; markProjectDirty(); report(); return;
      }
      if (sub == "LINE" || sub == "READLINE") {
        if (parts.size() < 3) { report(); return; }
        const double want = deckboy::core::utils::finiteAtofD(parts[2].c_str());
        if (want < 0.05 || want > 0.95) {
          failRemoteCommand("prompter line: expected 0.05-0.95 down the screen, got " +
                            parts[2]);
          return;
        }
        opt.readingLineFraction = want; markProjectDirty(); report(); return;
      }
      if (sub == "MIRROR") {
        const std::string arg = parts.size() < 3 ? std::string("TOGGLE")
                                                 : toUpper(parts[2]);
        if (arg == "OFF" || arg == "NONE") {
          opt.mirrorHorizontal = opt.mirrorVertical = false;
        } else if (arg == "H" || arg == "HORIZONTAL" || arg == "ON") {
          opt.mirrorHorizontal = true; opt.mirrorVertical = false;
        } else if (arg == "V" || arg == "VERTICAL") {
          opt.mirrorHorizontal = false; opt.mirrorVertical = true;
        } else if (arg == "BOTH" || arg == "HV") {
          opt.mirrorHorizontal = opt.mirrorVertical = true;
        } else {
          opt.mirrorHorizontal = !opt.mirrorHorizontal;
        }
        markProjectDirty(); report(); return;
      }
      // SCRIPT with no argument clears it, which is how an output goes back to
      // following the live cue's notes.
      if (sub == "SCRIPT") {
        opt.script = parts.size() < 3 ? std::string() : joinParts(parts, 2);
        prompterScroll_[outputIndex] = 0.0;
        markProjectDirty();
        report();
        return;
      }
      failRemoteCommand("prompter: expected RUN|STOP|TOGGLE|TOP|SCROLL|SPEED|"
                        "SIZE|LINE|MIRROR|SCRIPT|STATUS, got " + parts[1]);
      return;
    }
    // ── PRESENTER <setting> [value] ───────────────────────────────────────
    //
    // Everything on the presenter screen, over the wire. It exists for the
    // same reason the settings page does -- the screen belongs to whoever is
    // reading it, and what they want changed they want changed NOW -- and it
    // exists as a command as well as a page because the person who needs it
    // adjusted is usually standing at the lectern rather than at the rack.
    //
    // Acts on the FOCUSED output, like every other output setting.
    if (command == "PRESENTER") {
      if (project_.outputs.empty()) {
        failRemoteCommand("presenter: no outputs");
        return;
      }
      OutputTarget& output = focusedOutputMutable();
      OutputTarget::PresenterOptions& opt = output.presenter;
      const std::string sub = parts.size() < 2 ? std::string("STATUS")
                                               : toUpper(parts[1]);
      auto scaleText = [&]() {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%.2f", opt.notesScale);
        return std::string(buf);
      };
      auto shareText = [&]() {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%.2f", opt.notesShare);
        return std::string(buf);
      };
      auto report = [&]() {
        remoteCommandDetail_ =
          opt.layout + "  prev=" + (opt.showPrevious ? "on" : "off") +
          " next=" + (opt.showNext ? "on" : "off") +
          " notes=" + (opt.showNotes ? "on" : "off") +
          " clock=" + (opt.showClock ? "on" : "off") +
          " timers=" + (opt.showTimers ? "on" : "off") +
          " live=" + (opt.showLive ? "on" : "off") +
          " share=" + shareText() +
          " builds=" + (opt.buildsConsumeAdvance ? "on" : "off") +
          " scale=" + scaleText() +
          " bg=" + opt.background + " ink=" + opt.ink + " accent=" + opt.accent +
          (opt.customLayout.empty() ? std::string()
                                    : ("  panels " + opt.customLayout));
      };
      if (sub == "STATUS") {
        report();
        return;
      }
      // A switch takes on|off|toggle, and no argument toggles -- the same
      // shape every other boolean in this protocol has.
      auto flag = [&](bool& value) {
        const std::string arg = parts.size() < 3 ? std::string("TOGGLE")
                                                 : toUpper(parts[2]);
        if (arg == "ON" || arg == "1" || arg == "YES") value = true;
        else if (arg == "OFF" || arg == "0" || arg == "NO") value = false;
        else value = !value;
        markProjectDirty();
        report();
      };
      if (sub == "LAYOUT") {
        if (parts.size() < 3) {
          remoteCommandDetail_ = opt.layout;
          return;
        }
        const std::string want = toLower(parts[2]);
        if (want != "wide" && want != "filmstrip" && want != "notes" &&
            want != "custom") {
          failRemoteCommand("presenter layout: expected "
                            "wide|filmstrip|notes|custom, got " + parts[2]);
          return;
        }
        // Switching TO custom with nothing arranged yet would give a blank
        // screen, so it starts from whatever preset was up -- which is also
        // how anybody sane would begin arranging one.
        if (want == "custom" && opt.customLayout.empty()) {
          opt.customLayout = formatPresenterLayout(presenterPresetFracs(opt.layout));
        }
        opt.layout = want;
        markProjectDirty();
        report();
        return;
      }
      // ── PRESENTER PANEL <live|prev|next|notes> <x> <y> <w> <h> ─────────
      //
      // Percentages of the area below the header and above the footer, which
      // is the same space the drag editor works in. Setting one switches the
      // layout to custom: you cannot half-arrange a preset, and silently
      // storing an arrangement nothing displays would be worse than saying so.
      if (sub == "PANEL") {
        if (parts.size() < 7) {
          failRemoteCommand("presenter panel: expected "
                            "<live|prev|next|notes> <x> <y> <w> <h> in percent");
          return;
        }
        const std::string which = toLower(parts[2]);
        if (which != "live" && which != "prev" && which != "previous" &&
            which != "next" && which != "notes") {
          failRemoteCommand("presenter panel: expected live|prev|next|notes, "
                            "got " + parts[2]);
          return;
        }
        double v[4] = {0, 0, 0, 0};
        for (int i = 0; i < 4; ++i) {
          try {
            v[i] = deckboy::core::utils::finiteStod(parts[static_cast<std::size_t>(3 + i)]);
          } catch (...) {
            failRemoteCommand("presenter panel: expected a number, got " +
                              parts[static_cast<std::size_t>(3 + i)]);
            return;
          }
        }
        if (v[0] < 0.0 || v[1] < 0.0 || v[2] <= 0.0 || v[3] <= 0.0 ||
            v[0] + v[2] > 100.5 || v[1] + v[3] > 100.5) {
          failRemoteCommand("presenter panel: the panel must fit on the screen "
                            "(x+w and y+h no more than 100)");
          return;
        }
        if (opt.customLayout.empty()) {
          opt.customLayout = formatPresenterLayout(presenterPresetFracs(opt.layout));
        }
        PresenterFracs f = parsePresenterLayout(opt.customLayout);
        const PresenterFrac placed {v[0] / 100.0, v[1] / 100.0, v[2] / 100.0,
                                    v[3] / 100.0};
        if (which == "live") f.live = placed;
        else if (which == "next") f.next = placed;
        else if (which == "notes") f.notes = placed;
        else f.previous = placed;
        opt.customLayout = formatPresenterLayout(f);
        opt.layout = "custom";
        markProjectDirty();
        remoteCommandDetail_ = "custom  " + opt.customLayout;
        return;
      }
      // Take the layout that is on screen now and make it editable, so
      // arranging one starts from something that already works.
      if (sub == "CAPTURE" || sub == "COPY") {
        opt.customLayout = formatPresenterLayout(presenterPresetFracs(opt.layout));
        opt.layout = "custom";
        markProjectDirty();
        remoteCommandDetail_ = "custom  " + opt.customLayout;
        return;
      }
      // Open the arranger on the control window. Here as well as on the
      // monitor button because an operator with a controller in their hands
      // should not have to find a button with a mouse.
      if (sub == "ARRANGE" || sub == "EDIT") {
        const std::string arg = parts.size() < 3 ? std::string("TOGGLE")
                                                 : toUpper(parts[2]);
        if (arg == "ON") presenterLayoutEditMode_ = true;
        else if (arg == "OFF") presenterLayoutEditMode_ = false;
        else presenterLayoutEditMode_ = !presenterLayoutEditMode_;
        if (presenterLayoutEditMode_) warpEditMode_ = false;
        remoteCommandDetail_ = presenterLayoutEditMode_ ? "arranging" : "closed";
        return;
      }
      if (sub == "LIVE" || sub == "PICTURE")   { flag(opt.showLive); return; }
      if (sub == "PREV" || sub == "PREVIOUS") { flag(opt.showPrevious); return; }
      if (sub == "NEXT")                      { flag(opt.showNext); return; }
      if (sub == "NOTES")                     { flag(opt.showNotes); return; }
      if (sub == "CLOCK")                     { flag(opt.showClock); return; }
      if (sub == "TIMERS")                    { flag(opt.showTimers); return; }
      if (sub == "BUILDS")  { flag(opt.buildsConsumeAdvance); return; }
      // How much of the screen the words get, as a scale on each layout's own
      // proportion. With every picture switched off they get all of it.
      if (sub == "SHARE" || sub == "NOTESHARE") {
        if (parts.size() < 3) {
          remoteCommandDetail_ = shareText();
          return;
        }
        double want = 0.0;
        try {
          want = deckboy::core::utils::finiteStod(parts[2]);
        } catch (...) {
          failRemoteCommand("presenter share: expected a number, got " + parts[2]);
          return;
        }
        if (want < 0.15 || want > 1.0) {
          failRemoteCommand("presenter share: expected 0.15-1.0, got " + parts[2]);
          return;
        }
        opt.notesShare = want;
        markProjectDirty();
        report();
        return;
      }
      if (sub == "SCALE" || sub == "NOTESCALE") {
        if (parts.size() < 3) {
          remoteCommandDetail_ = scaleText();
          return;
        }
        double want = 0.0;
        try {
          want = deckboy::core::utils::finiteStod(parts[2]);
        } catch (...) {
          failRemoteCommand("presenter scale: expected a number, got " + parts[2]);
          return;
        }
        // Not clamped silently: a scale outside this is either a typo or a
        // misunderstanding of the units, and both deserve an answer.
        if (want < 0.5 || want > 4.0) {
          failRemoteCommand("presenter scale: expected 0.5-4.0, got " + parts[2]);
          return;
        }
        opt.notesScale = want;
        markProjectDirty();
        report();
        return;
      }
      if (sub == "COLOUR" || sub == "COLOR") {
        if (parts.size() < 4) {
          failRemoteCommand("presenter colour: expected "
                            "BG|INK|ACCENT #rrggbb");
          return;
        }
        const std::string which = toUpper(parts[2]);
        if (!tryParseColor(parts[3])) {
          failRemoteCommand("presenter colour: expected #rrggbb, got " + parts[3]);
          return;
        }
        if (which == "BG" || which == "BACKGROUND") opt.background = parts[3];
        else if (which == "INK" || which == "TEXT") opt.ink = parts[3];
        else if (which == "ACCENT") opt.accent = parts[3];
        else {
          failRemoteCommand("presenter colour: expected BG|INK|ACCENT, got " +
                            parts[2]);
          return;
        }
        markProjectDirty();
        report();
        return;
      }
      if (sub == "RESET" || sub == "DEFAULTS") {
        opt = OutputTarget::PresenterOptions {};
        markProjectDirty();
        report();
        return;
      }
      failRemoteCommand("presenter: expected LAYOUT|PANEL|CAPTURE|ARRANGE|LIVE|PREV|"
                        "NEXT|NOTES|CLOCK|TIMERS|BUILDS|SHARE|SCALE|COLOUR|"
                        "RESET|STATUS, got " + parts[1]);
      return;
    }
    // ── NOTESTEP [NEXT|PREV|FIRST|<n>] ────────────────────────────────────
    //
    // Move through the live cue's note BUILDS without changing the cue, so a
    // show-control system can reveal a speaker's notes on the same cue it uses
    // for everything else. The clicker does this on its own when a presenter
    // view asks for it; this is the same step for anybody driving from outside.
    if (command == "NOTESTEP") {
      const int deckIndex = project_.focusedDeckIndex;
      const Cue* live = activeCuePtr(deckIndex);
      if (!live) {
        failRemoteCommand("notestep: nothing live on this deck");
        return;
      }
      const int total = static_cast<int>(noteBuildParts(live->notes).size());
      if (total <= 1) {
        failRemoteCommand("notestep: this cue's notes have no builds "
                          "(separate them with a line of ---)");
        return;
      }
      const std::string sub = parts.size() < 2 ? std::string("NEXT")
                                               : toUpper(parts[1]);
      // Read-only, so a caller can ask where the speaker is without moving
      // them. Every other verb here has a STATUS form and this one did not,
      // which made the state unobservable except by changing it.
      if (sub == "STATUS") {
        remoteCommandDetail_ =
          "build " + std::to_string(presenterNoteStepFor(deckIndex) + 1) +
          " of " + std::to_string(total) +
          (presenterNoteMoreBelow(deckIndex) ? ", more below" : ", fully shown");
        return;
      }
      if (sub == "NEXT") {
        presenterNoteStepAdvance(deckIndex, 1);
      } else if (sub == "PREV" || sub == "PREVIOUS" || sub == "BACK") {
        presenterNoteStepAdvance(deckIndex, -1);
      } else if (sub == "FIRST" || sub == "RESET" || sub == "TOP") {
        presenterNoteStepSet(deckIndex, 0);
      } else if (sub == "LAST" || sub == "END") {
        presenterNoteStepSet(deckIndex, total - 1);
      } else if (sub == "SCROLL") {
        // Rows, signed. For anybody who wants the notes to creep rather than
        // to step -- a foot pedal, a fader, a cue stack of its own.
        const int rows = (parts.size() < 3) ? 1 : std::atoi(parts[2].c_str());
        presenterNoteScrollBy(deckIndex, rows);
        remoteCommandDetail_ = "scrolled " + std::to_string(rows) + " rows";
        return;
      } else {
        // 1-based over the wire, like the cue indices.
        const int asked = std::atoi(sub.c_str());
        if (asked < 1 || asked > total) {
          failRemoteCommand("notestep: build out of range 1-" +
                            std::to_string(total) + ", got " + sub);
          return;
        }
        presenterNoteStepSet(deckIndex, asked - 1);
      }
      remoteCommandDetail_ = "build " +
        std::to_string(presenterNoteStepFor(deckIndex) + 1) + " of " +
        std::to_string(total);
      return;
    }
    // ── VJ <sub> ──────────────────────────────────────────────────────────
    // The mixer over the wire, so it can be driven from a controller and
    // tested from a script. A crossfader is a fader, and a fader is the one
    // control nobody wants to be reaching for with a mouse.
    if (command == "DECKEQ") {   // the focused playlist's isolator EQ (app_dj_mix.ipp)
      handleDeckEqCommand(parts);
      return;
    }
    if (command == "TURNTABLE") {   // a playlist's record, held and moved (app_turntable.ipp)
      handleTurntableCommand(parts);
      return;
    }
    if (command == "VJ") {
      if (handleVjSoundCommand(parts)) return;   // VJ SOUND: the crossfader on sound (app_dj_mix.ipp)
      const std::string sub = parts.size() < 2 ? std::string("STATUS") : toUpper(parts[1]);
      if (sub == "ON" || sub == "OFF") {
        setVjMode(sub == "ON");
        remoteCommandDetail_ = project_.vjModeEnabled ? "on" : "off";
        return;
      }
      // TOGGLE, because a button on a control surface has one action and two
      // meanings. Without it a Stream Deck key needs to know which state the
      // app is in before it can pick between ON and OFF, which is exactly the
      // thing the surface is there to save you.
      if (sub == "TOGGLE") {
        setVjMode(!project_.vjModeEnabled);
        remoteCommandDetail_ = project_.vjModeEnabled ? "on" : "off";
        return;
      }
      if (sub == "MIX" && parts.size() >= 3) {
        const auto mix = leadingNumber(2);
        if (!mix) return;
        setVjMix(*mix);
        return;
      }
      if (sub == "BLEND" && parts.size() >= 3) {
        // REFUSED rather than silently accepted. setVjBlend took any string,
        // and the renderer falls back to dissolve for a name it does not know
        // -- so a typo looked exactly like a mode that does nothing.
        const std::string want = toLower(parts[2]);
        if (!isVjBlendMode(want)) {
          std::string names;
          for (const auto& m : vjBlendModes()) {
            names += (names.empty() ? "" : " | ") + m;
          }
          failRemoteCommand("VJ BLEND: " + names);
          return;
        }
        setVjBlend(want);
        return;
      }
      if (sub == "BLEND") {
        // No argument cycles, matching every other mode control here.
        setVjBlend(vjBlendModeAfter(project_.vjBlendMode));
        remoteCommandDetail_ = project_.vjBlendMode;
        return;
      }
      if (sub == "TAP") {
        std::ostringstream bpm;
        bpm << std::fixed << std::setprecision(1) << tapVjTempo();
        remoteCommandDetail_ = bpm.str() + " bpm";
        return;
      }
      if (sub == "BPM" && parts.size() >= 3) {
        const auto bpm = leadingNumber(2);
        if (!bpm) return;
        setVjTempo(*bpm);
        return;
      }
      if (sub == "CLOCK") {
        // VJ CLOCK on|off|status -- follow an incoming MIDI clock instead of
        // the tapped tempo.
        const std::string arg = parts.size() >= 3 ? toUpper(parts[2]) : std::string("STATUS");
        if (arg == "ON" || arg == "OFF" || arg == "TOGGLE") {
          project_.midiClockSlave = (arg == "TOGGLE") ? !project_.midiClockSlave
                                                      : (arg == "ON");
          markProjectDirty();
          triggerToast(project_.midiClockSlave ? "tempo follows MIDI clock"
                                               : "tempo is tapped");
        }
        std::ostringstream state;
        state << (project_.midiClockSlave ? "slave" : "internal");
        if (midiClockBpm_ > 0.0) {
          state << " measured " << std::fixed << std::setprecision(1) << midiClockBpm_ << " bpm";
        }
        // Whether ticks are still arriving matters more than the last number:
        // a slaved deck on a dead cable would otherwise report a tempo it is
        // no longer being given.
        state << (midiClockAlive() ? " (receiving)" : " (no clock)");
        remoteCommandDetail_ = state.str();
        return;
      }
      if (sub == "QUANTISE" && parts.size() >= 3) {
        // BEAT, 1, 2 or 4 (bars), OFF -- and ON, which keeps the length.
        deckboy::vjclock::Quantise q {project_.vjQuantiseTakes, project_.vjQuantiseBeats};
        if (!deckboy::vjclock::parseQuantise(parts[2], q)) {
          failRemoteCommand("VJ QUANTISE: beat | 1 | 2 | 4 | off  (1, 2, 4 are bars)");
          return;
        }
        project_.vjQuantiseTakes = q.on;
        project_.vjQuantiseBeats = q.beats;
        markProjectDirty();
        remoteCommandDetail_ = vjQuantiseStatus();
        return;
      }
      if (sub == "LINK") {
        // VJ LINK on|off|status -- join the Ableton Link session.
        const std::string arg = parts.size() >= 3 ? toUpper(parts[2]) : std::string("STATUS");
        if (arg == "ON" || arg == "OFF" || arg == "TOGGLE") {
          if (!deckboy::LinkSession::available()) {
            failRemoteCommand("VJ LINK: this build has no Ableton Link");
            return;
          }
          setVjLink(arg == "TOGGLE" ? !project_.vjLinkEnabled : arg == "ON");
        } else if (arg != "STATUS") {
          failRemoteCommand("VJ LINK: on | off | status");
          return;
        }
        remoteCommandDetail_ = vjLinkStatus();
        return;
      }
      if (sub == "DECKS" && parts.size() >= 4) {
        const int deckCount = static_cast<int>(project_.decks.size());
        const auto a = leadingNumber(2), b = leadingNumber(3);
        if (!a || !b) return;
        project_.vjDeckA = static_cast<int>(std::clamp(*a - 1.0, 0.0, static_cast<double>(deckCount - 1)));
        project_.vjDeckB = static_cast<int>(std::clamp(*b - 1.0, 0.0, static_cast<double>(deckCount - 1)));
        markProjectDirty();
        return;
      }
      if (sub == "STATUS") {
        std::ostringstream state;
        state << (project_.vjModeEnabled ? "on" : "off")
              << " A=" << (project_.vjDeckA + 1) << " B=" << (project_.vjDeckB + 1)
              << " mix=" << std::fixed << std::setprecision(2) << project_.vjMixPosition
              << " " << project_.vjBlendMode
              << " " << std::setprecision(1) << project_.vjTempoBpm << "bpm"
              << " quantise " << vjQuantiseStatus()
              << " link " << vjLinkStatus();
        remoteCommandDetail_ = state.str();
        return;
      }
      failRemoteCommand("VJ: expected ON|OFF|TOGGLE|MIX <0-1>|BLEND <mode>|TAP|"
                        "BPM <n>|CLOCK <on|off>|QUANTISE <beat|1|2|4|off>|LINK <on|off|status>|"
                        "DECKS <a> <b>|STATUS");
      return;
    }

    // ASCII <GLYPHS <chars> | PHRASES <a|b|c> | HOLD <seconds>>
    //
    // Text mode could only ever say what the picture's brightness said. These
    // let an operator put their OWN marks and their own words in it, which is
    // the difference between a filter and an instrument.
    // The update checker, from a surface or a script.
    //
    // CHECK asks and reports. DOWNLOAD fetches the installer and verifies its
    // size. INSTALL runs what was downloaded and quits. They are three verbs
    // rather than one because the middle step is the one worth doing ahead of
    // time -- fetching 90MB over a venue connection while nothing is live, and
    // installing later, in the gap.
    if (command == "UPDATE") {
      const std::string sub = parts.size() < 2 ? std::string("STATUS") : toUpper(parts[1]);
      if (sub == "CHECK") {
        checkForUpdateAsync(/*quiet=*/false);
        return;
      }
      if (sub == "DOWNLOAD") {
        downloadAndInstallUpdate();
        return;
      }
      if (sub == "INSTALL") {
        if (const std::string why = requestUpdateInstall(); !why.empty()) {
          failRemoteCommand(why);
          return;
        }
        std::lock_guard<std::mutex> lock(updateMutex_);
        remoteCommandDetail_ = updateStatus_;
        return;
      }
      if (sub == "STATUS") {
        std::lock_guard<std::mutex> lock(updateMutex_);
        remoteCommandDetail_ = updateStatus_.empty()
          ? std::string("no check has run") : updateStatus_;
        // While INSTALL & RESTART runs: which step, and that its card is up.
        if (updateInstallStage_ != UpdateInstallStage::None) {
          static const char* const kStep[] = {"", "asked", "starting", "closing"};
          remoteCommandDetail_ += std::string(" - ") +
            kStep[static_cast<int>(updateInstallStage_)] + ", card drawn " +
            std::to_string(updateInstallCardFrames_) + " frames";
        }
        triggerToast("update: " + remoteCommandDetail_);
        return;
      }
      failRemoteCommand("UPDATE: expected check|download|install|status");
      return;
    }

    // Collapse or expand an inspector section.
    //
    // Added because the sections could only be folded by clicking, and folding
    // them is what an operator does to reach the effects -- which is where the
    // layout broke. A whole class of inspector fault had no way to be
    // reproduced except by hand.
    if (command == "SECTION") {
      if (parts.size() < 2) {
        failRemoteCommand("SECTION: expected playback|metadata|geometry|key|audio|effects|timer|tone|synth");
        return;
      }
      const std::string which = toUpper(parts[1]);
      std::optional<QuickAction> action;
      if (which == "PLAYBACK")      action = QuickAction::CueSectionPlaybackToggle;
      else if (which == "METADATA") action = QuickAction::CueSectionMetadataToggle;
      else if (which == "GEOMETRY") action = QuickAction::CueSectionGeometryToggle;
      else if (which == "KEY")      action = QuickAction::CueSectionKeyToggle;
      else if (which == "AUDIO")    action = QuickAction::CueSectionAudioToggle;
      else if (which == "EFFECTS")  action = QuickAction::CueSectionEffectsToggle;
      else if (which == "TIMER")    action = QuickAction::CueSectionTimerToggle;
      else if (which == "TONE")     action = QuickAction::CueSectionToneToggle;
      else if (which == "SYNTH" || which == "TEXT")
        action = QuickAction::CueSectionVideoSynthToggle;
      if (!action) {
        failRemoteCommand("SECTION: unknown section \"" + parts[1] + "\"");
        return;
      }
      dispatchQuickAction(*action);
      return;
    }

    if (command == "ASCII") {
      // ANY cue whose text mode is on screen -- a video synth cue, where the
      // grid is native, or anything carrying the TEXT MODE effect. This
      // demanded a video synth cue, which is the same assumption that made
      // every control in the inspector's TEXT MODE section inert on a clip.
      // ON has to reach a cue that has no text mode yet, so the on/off verbs
      // take any selected cue; everything else needs one that is showing.
      const std::string sub0 = parts.size() < 2 ? std::string("") : toUpper(parts[1]);
      const bool switching = (sub0 == "ON" || sub0 == "OFF" || sub0 == "TOGGLE");
      Cue* cue = switching ? selectedCueMutable() : selectedTextModeCueMutable();
      if (!cue) {
        failRemoteCommand(selectedCueMutable()
                            ? "ASCII: the selected cue has no text mode "
                              "(add the TEXT MODE effect, or select a video synth cue)"
                            : "ASCII: no cue selected");
        return;
      }
      const std::string sub = parts.size() < 2 ? std::string("") : toUpper(parts[1]);
      // Read the whole section back in one line.
      //
      // Every verb above SETS something and nothing reported, so the only way
      // to know what a cue was actually doing was to look at the screen --
      // which a surface cannot do, and which made every one of these verbs
      // untestable without a human watching. A control you cannot read back is
      // half a control.
      if (sub == "STATUS") {
        // THE EFFECTIVE VIEW, not the cue's raw fields. A cue carrying the
        // TEXT MODE effect takes its columns, glitch, character set and ink
        // from the effect's parameters, which overwrite the cue's own before
        // the renderer sees them -- so reading the cue reported a set and an
        // ink that were not the ones on screen. That gap is what made these
        // controls look dead in the first place; a readback that repeats it
        // would confirm the wrong answer instead of catching it.
        VideoSynthSettings vs = cue->videoSynth;
        const bool viaEffect = textModeEffectFor(*cue) != nullptr;
        if (const deckboy::effects::CueEffect* fx = textModeEffectFor(*cue)) {
          applyTextModeParams(*fx, vs);
        }
        std::string presetName = "none";
        for (const auto& p : glyphPresets()) {
          if (vs.asciiGlyphs == p.glyphs) { presetName = p.name; break; }
        }
        char line[512];
        std::snprintf(line, sizeof(line),
                      "on=%d via=%s ink=%s set=%s preset=%s custom=%d "
                      "cols=%d shuffle=%d chaos=%.2f wobble=%.2f wobblemode=%s font=%s",
                      viaEffect ? 1 : 0,
                      viaEffect ? "effect" : "cue", vsInkLabel(vs.asciiInk),
                      vsCharSetLabel(vs.asciiCharSet), presetName.c_str(),
                      vs.asciiGlyphs.empty() ? 0 : 1, vs.asciiCols, vs.asciiShuffle,
                      vs.asciiChaos, vs.asciiWobble,
                      vsWobbleModeLabel(vs.asciiWobbleMode),
                      vs.asciiFontPath.empty() ? "built-in" : "custom");
        remoteCommandDetail_ = line;
        return;
      }
      // Text mode itself had no verb at all, so the one mode an operator most
      // wants to flip mid-set could only be reached by clicking.
      if (sub == "ON" || sub == "OFF" || sub == "TOGGLE") {
        // Adds or removes the effect, which is the only switch now.
        const bool have = textModeEffectFor(*cue) != nullptr;
        const bool want = (sub == "TOGGLE") ? !have : (sub == "ON");
        if (want != have) {
          toggleTextModeEffect(*cue);
        }
        markProjectDirty();
        refreshAllLiveCueRuntimes();
        triggerToast(want ? "text mode on" : "text mode off");
        return;
      }
      // The cycles the inspector rows drive, so the same controls can be
      // reached from a surface -- and, just as usefully, TESTED. Every one of
      // these was dead on a clip and nothing could see it, because the only way
      // to fire them was to click.
      if (sub == "INK") {
        dispatchQuickAction(QuickAction::VsInkCycle);
        return;
      }
      if (sub == "SET" || sub == "CHARSET") {
        dispatchQuickAction(QuickAction::VsCharSetCycle);
        return;
      }
      if (sub == "SHUFFLE") {
        dispatchQuickAction(QuickAction::VsShuffleCycle);
        return;
      }
      if (sub == "WOBBLE") {
        auto value = parseNumber(2);
        if (!value) {
          failRemoteCommand("ASCII WOBBLE: expected 0..1");
          return;
        }
        cue->videoSynth.asciiWobble = std::clamp(*value, 0.0, 1.0);
        markProjectDirty();
        triggerToast("wobble " + fmtFloat(cue->videoSynth.asciiWobble, 2));
        return;
      }
      if (sub == "WOBBLEMODE") {
        if (parts.size() >= 3) {
          // ANY name that was not "flow" or "hue" silently meant drift, and
          // the command still answered OK -- so asking for a mode that does
          // not exist looked exactly like getting the one you asked for.
          //
          // The aliases are the words the modes are described BY: flow
          // follows luma and hue follows colour, so those are what somebody
          // reaches for. Refusing them to insist on the internal name would
          // be pedantry; accepting them silently as drift was worse.
          const std::string want = toLower(parts[2]);
          int mode = -1;
          if (want == "drift" || want == "none" || want == "off")      mode = 0;
          else if (want == "flow" || want == "luma" ||
                   want == "luminance")                                 mode = 1;
          else if (want == "hue" || want == "colour" || want == "color") mode = 2;
          if (mode < 0) {
            failRemoteCommand("ASCII WOBBLEMODE: drift | flow (follows luma) "
                              "| hue (follows colour); no argument cycles");
            return;
          }
          cue->videoSynth.asciiWobbleMode = mode;
        } else {
          cue->videoSynth.asciiWobbleMode = (cue->videoSynth.asciiWobbleMode + 1) % 3;
        }
        markProjectDirty();
        triggerToast(std::string("wobble: ") +
                     vsWobbleModeLabel(cue->videoSynth.asciiWobbleMode));
        return;
      }
      if (sub == "PRESET") {
        if (parts.size() < 3) {
          std::string names;
          for (const auto& preset : glyphPresets()) {
            if (!names.empty()) names += ", ";
            names += preset.name;
          }
          remoteCommandDetail_ = names;
          triggerToast("presets: " + names);
          return;
        }
        const std::string want = toLower(joinParts(parts, 2));
        for (const auto& preset : glyphPresets()) {
          if (toLower(preset.name) == want) {
            cue->videoSynth.asciiGlyphs = preset.glyphs;
            markProjectDirty();
            triggerToast(std::string("glyphs: ") + preset.name);
            return;
          }
        }
        failRemoteCommand("ASCII PRESET: no set called \"" + joinParts(parts, 2) + "\"");
        return;
      }
      if (sub == "FONT") {
        if (parts.size() < 3) {
          cue->videoSynth.asciiFontPath.clear();
          markProjectDirty();
          triggerToast("font: automatic");
          return;
        }
        cue->videoSynth.asciiFontPath = joinParts(parts, 2);
        markProjectDirty();
        triggerToast("font: " + cue->videoSynth.asciiFontPath);
        return;
      }
      if (sub == "CHAOS") {
        auto value = parseNumber(2);
        if (!value) {
          failRemoteCommand("ASCII CHAOS: expected 0..1");
          return;
        }
        cue->videoSynth.asciiChaos = std::clamp(*value, 0.0, 1.0);
        markProjectDirty();
        triggerToast("chaos " + fmtFloat(cue->videoSynth.asciiChaos, 2));
        return;
      }
      if (sub == "COLS" || sub == "COLUMNS") {
        auto value = parseNumber(2);
        if (!value) {
          failRemoteCommand("ASCII COLS: expected a column count");
          return;
        }
        const int want = std::clamp(static_cast<int>(std::lround(*value)), 20, 200);
        // Through the same adjuster the row uses, so the effect parameter is
        // written when there is one and the cue field when there is not.
        int guard = 0;
        while (guard++ < 40) {
          VideoSynthSettings shown = cue->videoSynth;
          if (const deckboy::effects::CueEffect* fx = textModeEffectFor(*cue)) {
            applyTextModeParams(*fx, shown);
          }
          if (shown.asciiCols == want) break;
          dispatchQuickAction(shown.asciiCols < want ? QuickAction::VsAsciiColsInc
                                                     : QuickAction::VsAsciiColsDec);
        }
        return;
      }
      if (sub == "GLYPHS" && parts.size() >= 3) {
        cue->videoSynth.asciiGlyphs = joinParts(parts, 2);
        markProjectDirty();
        triggerToast("glyphs: " + cue->videoSynth.asciiGlyphs);
        return;
      }
      if (sub == "GLYPHS") {   // no argument clears them
        cue->videoSynth.asciiGlyphs.clear();
        markProjectDirty();
        triggerToast("glyphs: the built-in set");
        return;
      }
      if (sub == "PHRASES" && parts.size() >= 3) {
        cue->videoSynth.asciiPhrases = joinParts(parts, 2);
        markProjectDirty();
        triggerToast("phrases set");
        return;
      }
      if (sub == "PHRASES") {
        cue->videoSynth.asciiPhrases.clear();
        markProjectDirty();
        triggerToast("phrases cleared");
        return;
      }
      // GLITCH up down mid reach drift -- the marks that climb out of the
      // characters. Five numbers because they are five independent things and
      // an operator reaching for this wants to push one of them.
      if (sub == "GLITCH" && parts.size() >= 4) {
        auto num = [&](std::size_t i, double fallback) {
          return parts.size() > i ? deckboy::core::utils::finiteAtofD(parts[i].c_str()) : fallback;
        };
        cue->videoSynth.asciiZalgoUp = std::clamp(num(2, 0.0), 0.0, 1.0);
        cue->videoSynth.asciiZalgoDown = std::clamp(num(3, 0.0), 0.0, 1.0);
        cue->videoSynth.asciiZalgoMid = std::clamp(num(4, 0.0), 0.0, 1.0);
        cue->videoSynth.asciiZalgoReach =
          std::clamp(static_cast<int>(num(5, 2.0)), 1, 6);
        cue->videoSynth.asciiZalgoDrift = std::clamp(num(6, 0.0), 0.0, 1.0);
        markProjectDirty();
        refreshAllLiveCueRuntimes();
        triggerToast("glitch text set");
        return;
      }
      if (sub == "HOLD" && parts.size() >= 3) {
        const auto typed = leadingNumber(2);
        if (!typed) return;
        const double v = *typed;
        if (v < 0.0 || v > 60.0) {
          failRemoteCommand("ASCII HOLD: seconds, 0-60 (0 mutes the phrases)");
          return;
        }
        cue->videoSynth.asciiPhraseHold = v;
        markProjectDirty();
        return;
      }
      failRemoteCommand(
        "ASCII: use ON|OFF|TOGGLE | STATUS | INK | SET | SHUFFLE | PRESET "
        "[name|next|prev] | FONT | GLYPHS [chars] | CHAOS <0-1> | "
        "WOBBLE <0-1> | WOBBLEMODE [drift|flow|hue] | COLS <n> | "
        "GLITCH <a> <b> <c> [d] | PHRASES <a|b|c> | HOLD <seconds>");
      return;
    }
    if (command == "SAMPLERATE" || command == "AUDIORATE") {
      if (parts.size() < 2) {
        const std::string report = std::to_string(project_.audioSampleRate) + " Hz";
        remoteCommandDetail_ = report;
        triggerToast("sample rate: " + report);
        return;
      }
      std::string why;
      if (!setAudioSampleRate(std::atoi(parts[1].c_str()), &why)) {
        failRemoteCommand(why);
      }
      return;
    }
    if (command == "BROWSE") {
      // BROWSE          -- open the media browser where it last looked
      // BROWSE <folder> -- open it there
      const std::string where = parts.size() > 1 ? joinParts(parts, 1)
                                                 : mediaBrowserStartFolder();
      std::error_code ec;
      if (!fs::is_directory(fs::path(trim(where)), ec)) {
        failRemoteCommand("not a folder: " + where);
        return;
      }
      openMediaBrowser(trim(where));
      return;
    }
    if (command == "AVJUMP") {
      // AVJUMP        -- how many times the playhead has jumped, per playlist
      // AVJUMP RESET  -- start counting again
      //
      // A jump is the playhead moving by something other than elapsed wall
      // time, with deliberate moves (take, seek, loop wrap, resume) excused.
      // It is what "the video freezes and then speeds up to catch up" IS.
      const bool reset = parts.size() > 1 && toUpper(parts[1]) == "RESET";
      std::string report;
      for (std::size_t d = 0; d < project_.decks.size(); ++d) {
        MediaEngine* engine = mediaEngineForDeck(static_cast<int>(d));
        if (!engine) continue;
        if (reset) {
          engine->resetAvJumps();
          engine->resetStalls();
          continue;
        }
        if (!report.empty()) report += " ";
        char buf[128];
        // STALLS FIRST. "The picture stopped" is what an operator reports;
        // the playhead jumping is the rarer and more technical of the two.
        std::snprintf(buf, sizeof(buf),
                      "deck%d stalls=%llu/worst%.3f/last%.3f "
                      "jumps=%llu/worst%.3f/last%.3f queuelow=%d",
                      static_cast<int>(d + 1),
                      static_cast<unsigned long long>(engine->stallCount()),
                      engine->stallWorstSeconds(), engine->stallLastSeconds(),
                      static_cast<unsigned long long>(engine->avJumpCount()),
                      engine->avJumpWorstSeconds(), engine->avJumpLastSeconds(),
                      engine->queueLowWater());
        report += buf;
      }
      if (reset) {
        triggerToast("av jumps: counting from zero");
        return;
      }
      remoteCommandDetail_ = report.empty() ? "no engines" : report;
      triggerToast(remoteCommandDetail_);
      return;
    }
    // WEBMONITOR [STATUS] | ON | OFF | SHARE ON|OFF | SOURCE PROGRAMME|<n> | QR [ON|OFF] | PORT <n> | PIN <pin>|OFF
    if (command == "WEBMONITOR") {
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      auto report = [&]() {
        remoteCommandDetail_ = !project_.webMonitorEnabled ? std::string("off")
          : webMonitorReady_ ? webMonitorUrl() + (project_.webMonitorPin.empty() ? "" : " (PIN)")
          : project_.webMonitorShareLan && project_.webMonitorPin.size() < 8
              ? "on, but network sharing requires an 8+ character passphrase"
          : project_.webMonitorShareLan && webMonitorLanAddress().empty()
              ? "on, but no active private Ethernet/Wi-Fi address"
              : "on, but port " + std::to_string(project_.webMonitorPort) + " is busy";
      };
      if (sub == "STATUS") {
        report();
        remoteCommandDetail_ += std::string("; phone control ") + (project_.webRemoteEnabled ? "on (see PHONE)" : "off");
      } else if (sub == "CONTROL" && parts.size() == 3 &&
                 (toUpper(parts[2]) == "ON" || toUpper(parts[2]) == "OFF")) {
        if (setWebRemoteEnabled(toUpper(parts[2]) == "ON")) {
          remoteCommandDetail_ = project_.webRemoteEnabled ? webRemoteUrl() : "phone control off";
        }
      } else if (sub == "ON" || sub == "OFF") {
        setWebMonitorEnabled(sub == "ON");
        report();
      } else if (sub == "HTTPS") {
        // Encryption for the monitor and phone control (app_web_https.ipp).
        handleWebHttpsCommand(parts);
      } else if (sub == "SHARE" && parts.size() > 2) {
        setWebMonitorShare(toUpper(parts[2]) == "ON");
        report();
      } else if (sub == "LATENCY" && parts.size() > 2) {
        const std::string mode = toUpper(parts[2]);
        if (mode != "LOW" && mode != "NORMAL" && mode != "SOUND") {
          failRemoteCommand("WEBMONITOR LATENCY: LOW (picture only) | NORMAL (with sound)");
          return;
        }
        setWebMonitorLowLatency(mode == "LOW");
        report();
      } else if (sub == "CLIENTS" && parts.size() > 2) {
        try {
          const int n = std::stoi(parts[2]);
          if (n < 1 || n > 64) throw std::out_of_range("clients");
          setWebMonitorMaxClients(n);
          report();
        } catch (...) {
          failRemoteCommand("WEBMONITOR CLIENTS: 1-64");
        }
      } else if (sub == "SOURCE" && parts.size() > 2) {
        // SOURCE PROGRAMME | SOURCE <output number>: what the monitor carries.
        if (!ensureWebMonitorProgrammeOutput()) {
          failRemoteCommand("WEBMONITOR SOURCE: could not create the web output");
          return;
        }
        const int webOut = findStreamOutputForProtocol("web");
        int source = -1;
        if (toUpper(parts[2]) == "PROGRAMME" || toUpper(parts[2]) == "PROGRAM") {
          source = primaryProgrammeOutputIndex(webOut);
        } else {
          try { source = std::stoi(parts[2]) - 1; } catch (...) { source = -2; }
        }
        if (source < 0 || source >= static_cast<int>(project_.outputs.size()) || source == webOut ||
            normalizeOutputType(project_.outputs[static_cast<std::size_t>(source)].outputType) == "stream") {
          failRemoteCommand("WEBMONITOR SOURCE: PROGRAMME or the number of an output that shows a picture");
          return;
        }
        const int previousFocus = project_.focusedOutputIndex;
        project_.focusedOutputIndex = webOut;
        setFocusedOutputMirrorSource(source);
        project_.focusedOutputIndex = previousFocus;
        webMonitorDirSyncedMs_ = 0;
        remoteCommandDetail_ = outputSourceLabel(source);
      } else if (sub == "QR") {
        // QR [ON] shows the phone-access code on the desk, QR OFF puts it away.
        if (parts.size() > 2 && toUpper(parts[2]) == "OFF") {
          webMonitorQrOpen_ = false;
        } else {
          openWebMonitorQr();
          if (!webMonitorQrOpen_) {
            failRemoteCommand("WEBMONITOR QR: needs the monitor on and shared on the network");
            return;
          }
        }
        report();
      } else if (sub == "SOUND" && parts.size() > 2) {
        if (toUpper(parts[2]) == "ON") {
          setWebMonitorEnabled(true); // compatibility with older controllers
          report();
        } else {
          failRemoteCommand("programme sound is always included; use WEBMONITOR OFF to stop the monitor");
        }
      } else if (sub == "PORT" && parts.size() > 2) {
        try {
          const int port = std::stoi(parts[2]);
          if (port < 1 || port > 65535) throw std::out_of_range("port");
          setWebMonitorPort(port);
          report();
        } catch (...) {
          failRemoteCommand("WEBMONITOR PORT: 1-65535");
        }
      } else if (sub == "PIN" && parts.size() > 2) {
        const std::string requestedPin = toUpper(parts[2]) == "OFF" ? std::string() : parts[2];
        if ((project_.webMonitorShareLan || project_.webRemoteEnabled) && requestedPin.size() < 8) {
          failRemoteCommand("WEBMONITOR PIN: network sharing and phone control require 8 or more characters");
        } else {
          setWebMonitorPin(requestedPin);
          report();
        }
      } else {
        failRemoteCommand("WEBMONITOR: STATUS | ON | OFF | CONTROL ON|OFF | SHARE ON|OFF | SOURCE PROGRAMME|<output> | QR [ON|OFF] | PORT <n> | PIN <pin>|OFF (sound is included)");
      }
      return;
    }
    if (command == "VMIX") {
      // VMIX                -- report
      // VMIX ON|OFF|TOGGLE  -- the surface
      // VMIX PORTS <http> <tcp>
      if (parts.size() < 2) {
        const std::string report =
          std::string(project_.vmixApiEnabled ? "on" : "off") +
          " http " + std::to_string(project_.vmixHttpPort) +
          " tcp " + std::to_string(project_.vmixTcpPort) +
          " inputs " + std::to_string(vmixInputs().size());
        remoteCommandDetail_ = report;
        triggerToast("vmix api: " + report);
        return;
      }
      const std::string sub = toUpper(parts[1]);
      if (sub == "ON")     { setVmixApiEnabled(true);  return; }
      if (sub == "OFF")    { setVmixApiEnabled(false); return; }
      if (sub == "TOGGLE") { setVmixApiEnabled(!project_.vmixApiEnabled); return; }
      if (sub == "PORTS") {
        if (parts.size() < 4) {
          failRemoteCommand("PORTS: expected an http port and a tcp port");
          return;
        }
        setVmixPorts(std::atoi(parts[2].c_str()), std::atoi(parts[3].c_str()));
        return;
      }
      failRemoteCommand("expected ON, OFF, TOGGLE or PORTS");
      return;
    }
    if (command == "WATCH") {
      // WATCH                  -- report every playlist that is watching
      // WATCH <deck> <path>    -- point that playlist at a folder
      // WATCH <deck> OFF       -- stop
      if (parts.size() < 2) {
        std::string report;
        for (std::size_t i = 0; i < project_.decks.size(); ++i) {
          if (project_.decks[i].watchFolder.empty()) continue;
          if (!report.empty()) report += "; ";
          report += std::to_string(i + 1) + " " + project_.decks[i].watchFolder;
        }
        // The counters matter as much as the paths: a folder nobody is
        // scanning and a folder being scanned that is empty look identical
        // from the playlist, and only one of them is a fault.
        report += (report.empty() ? std::string() : std::string("; ")) +
                  watchFolderCounters();
        remoteCommandDetail_ = report;
        triggerToast(report);
        return;
      }
      const int deckNumber = std::atoi(parts[1].c_str());
      if (deckNumber < 1 || deckNumber > static_cast<int>(project_.decks.size())) {
        failRemoteCommand("there is no playlist " + parts[1]);
        return;
      }
      Deck& deck = project_.decks[static_cast<std::size_t>(deckNumber - 1)];
      if (parts.size() < 3) {
        remoteCommandDetail_ =
          deck.watchFolder.empty() ? "off" : deck.watchFolder;
        triggerToast(deck.watchFolder.empty() ? "not watching" : deck.watchFolder);
        return;
      }
      const std::string rest = joinParts(parts, 2);
      if (toUpper(rest) == "OFF") {
        deck.watchFolder.clear();
        markProjectDirty();
        triggerToast(deck.name + ": no longer watching a folder");
        return;
      }
      std::error_code ec;
      fs::path folder = fs::absolute(trim(rest), ec);
      // REFUSED, not stored. A watch folder pointed at nothing looks exactly
      // like a watch folder that does not work, and the difference only shows
      // up as files failing to arrive.
      if (ec || !fs::is_directory(folder, ec)) {
        failRemoteCommand("not a folder: " + rest);
        return;
      }
      // The playlist's WatchFolder sees the new path on the next tick and
      // forgets what it took from the last one.
      deck.watchFolder = folder.string();
      markProjectDirty();
      triggerToast(deck.name + " is watching " + folder.filename().string());
      return;
    }
    if (command == "CODE") {
      // The code source, over the wire.
      //
      // SET is the useful half: an expression can come from a controller or a
      // script, which is how a code cue gets driven by something other than a
      // person typing. EDIT is the other half and is honestly mostly for
      // testing -- the editor covers the window and scripted clicks and keys do
      // not reach SDL3, so without this there is no way to open it and LOOK at
      // it, and this codebase has learned twice over what happens to UI nobody
      // has looked at.
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("CODE: no cue selected");
        return;
      }
      if (!cueIsCodeSource(*cue)) {
        failRemoteCommand("CODE: the selected cue is not a code source");
        return;
      }
      const std::string sub = parts.size() < 2 ? std::string("get") : toUpper(parts[1]);
      if (sub == "GET") {
        remoteCommandDetail_ = cue->codeExpression;
        triggerToast(cue->codeExpression.empty() ? "no expression"
                                                 : cue->codeExpression);
        return;
      }
      if (sub == "EDIT") {
        openCodeEditor();
        return;
      }
      if (sub == "SET" && parts.size() >= 3) {
        std::string expr = joinParts(parts, 2);
        // BACKSLASH-N BECOMES A NEWLINE. The protocol is line based, so a
        // command cannot contain a real one -- and a source is a sequence of
        // statements now, so without this a controller could only ever send
        // the one-line form. Nothing else is escaped: this is the single
        // character the transport cannot carry.
        std::string unescaped;
        unescaped.reserve(expr.size());
        for (std::size_t i = 0; i < expr.size(); ++i) {
          if (expr[i] == 0x5C && i + 1 < expr.size() && expr[i + 1] == 'n') {
            unescaped.push_back(0x0A);
            ++i;
          } else {
            unescaped.push_back(expr[i]);
          }
        }
        expr = unescaped;
        // Refused rather than accepted-and-broken: a cue whose expression does
        // not compile draws nothing, and finding that out on stage is worse
        // than being told here.
        const auto compiled = deckboy::code::compile(expr);
        if (!compiled.ok()) {
          failRemoteCommand("CODE SET: " + compiled.error);
          return;
        }
        cue->codeExpression = expr;
        markProjectDirty();
        triggerToast("expression set");
        return;
      }
      failRemoteCommand("CODE: use GET | SET <expression> | EDIT");
      return;
    }
    if (command == "PAD") {
      handlePadCommand(parts);
      return;
    }
    if (command == "FX") {
      // Effect stack over the wire. Added because the effect stack could only
      // be driven by clicking, which meant the RUNTIME path -- adding an effect
      // to a cue that is already playing -- could not be tested at all, and
      // that is exactly where it was reported broken.
      //
      // Saved chains by name: FX SAVE <name>, FX LOAD <name> [ADD], FX PRESETS.
      // Before the cue check, because listing them needs no cue. A socket
      // cannot answer "replace or keep both?", so SAVE writes over the
      // operator's own chain of that name and the reply says it did.
      {
        const std::string presetSub = parts.size() < 2 ? std::string() : toUpper(parts[1]);
        if (presetSub == "PRESETS") {
          readEffectPresets();
          std::string reply;
          for (const auto& p : effectPresets_) {
            if (!reply.empty()) reply += "; ";
            reply += p.name + (p.starter ? " (starter)" : "");
          }
          remoteCommandDetail_ = reply.empty() ? "none" : reply;
          return;
        }
        if (presetSub == "SAVE" || presetSub == "LOAD") {
          std::size_t end = parts.size();
          bool add = false;
          if (presetSub == "LOAD" && end > 3 && toUpper(parts[end - 1]) == "ADD") {
            add = true;
            --end;
          }
          std::string name;
          for (std::size_t i = 2; i < end; ++i) {
            if (!name.empty()) name += ' ';
            name += parts[i];
          }
          name = trim(name);
          if (name.empty()) {
            failRemoteCommand("FX " + presetSub + ": expected a name");
            return;
          }
          readEffectPresets();
          if (presetSub == "SAVE") {
            const bool existed = findUserEffectPreset(name) != nullptr;
            const Cue* sel = selectedCueMutable();
            if (!sel || sel->effects.empty()) {
              failRemoteCommand("FX SAVE: select a cue that has effects");
              return;
            }
            if (!saveEffectChainPreset(name, true)) {
              failRemoteCommand("FX SAVE: could not write the file");
              return;
            }
            remoteCommandDetail_ = (existed ? "replaced " : "saved ") + name;
            return;
          }
          const EffectChainPreset* hit = nullptr;
          for (const auto& p : effectPresets_) {     // the operator's own come first
            if (effectPresetKey(p.name) == effectPresetKey(name)) {
              hit = &p;
              break;
            }
          }
          if (!hit) {
            failRemoteCommand("FX LOAD: no saved chain called \"" + name + "\"");
            return;
          }
          const EffectChainPreset preset = *hit;
          if (!applyEffectChainPreset(preset, add)) {
            failRemoteCommand("FX LOAD: nothing loaded (select a cue)");
            return;
          }
          remoteCommandDetail_ = (add ? "added " : "loaded ") + preset.name;
          return;
        }
      }
      auto* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("FX: no cue selected");
        return;
      }
      const std::string sub = parts.size() < 2 ? std::string("list") : toUpper(parts[1]);
      if (sub == "LIST") {
        std::string reply;
        for (std::size_t k = 0; k < cue->effects.size(); ++k) {
          const auto& fx = cue->effects[k];
          if (!reply.empty()) reply += ", ";
          reply += std::to_string(k + 1) + ":" +
                   deckboy::effects::cueEffectToken(fx.kind) +
                   (fx.bypassed ? "(byp)" : "");
        }
        triggerToast(reply.empty() ? "no effects" : reply);
        showLog("FX LIST", reply);
        remoteCommandDetail_ = reply.empty() ? "no effects" : reply;
        return;
      }
      // FM1 settings are separate from the six old effect parameters.
      // FX MOSHOP <index> [REF|FRACTURE|SLIP|RACK <strength> <shape>]
      // No mode is inferred from a legacy choice or an existing knob.
      if (sub == "MOSHOP") {
        const std::string indexText = parts.size() > 2 ? parts[2] : std::string();
        char* end = nullptr;
        const long n = std::strtol(indexText.c_str(), &end, 10);
        if (end == indexText.c_str() || end != indexText.c_str() + indexText.size() ||
            n < 1 || static_cast<unsigned long>(n) > cue->effects.size()) {
          failRemoteCommand("FX MOSHOP: expected an effect number");
          return;
        }
        auto& fx = cue->effects[static_cast<std::size_t>(n - 1)];
        if (fx.kind != deckboy::effects::CueEffectKind::FlowMosh) {
          failRemoteCommand("FX MOSHOP: only Flow Mosh has a motion operator");
          return;
        }
        auto& op = fx.flowMoshOperator;
        if (parts.size() != 3) {
          if (parts.size() != 6) {
            failRemoteCommand("FX MOSHOP: REF|FRACTURE|SLIP|RACK strength shape (0-1)");
            return;
          }
          const std::string mode = toUpper(parts[3]);
          using M = deckboy::effects::FlowMoshOperatorMode;
          const M chosen = mode == "REF" ? M::Reference :
                           mode == "FRACTURE" ? M::ConfidenceFracture :
                           mode == "SLIP" ? M::ChromaticSlip :
                           mode == "RACK" ? M::Rack : static_cast<M>(-1);
          const auto fit = [](const std::string& text, float& out) {
            char* last = nullptr;
            const float v = deckboy::core::utils::finiteStrtof(text.c_str(), &last);
            if (last == text.c_str() || last != text.c_str() + text.size() || !std::isfinite(v) || v < 0 || v > 1)
              return false;
            out = v;
            return true;
          };
          float strength, shape;
          if (static_cast<int>(chosen) < 0 || !fit(parts[4], strength) || !fit(parts[5], shape)) {
            failRemoteCommand("FX MOSHOP: REF|FRACTURE|SLIP|RACK strength shape (0-1)");
            return;
          }
          pushUndoSnapshot();
          op.mode = chosen; op.strength = strength; op.shape = shape;
          markProjectDirty();
        }
        // This is saved control state, not a claim that the device supports it.
        const char* label = op.mode == deckboy::effects::FlowMoshOperatorMode::ConfidenceFracture ? "FRACTURE" :
                            op.mode == deckboy::effects::FlowMoshOperatorMode::ChromaticSlip ? "SLIP" :
                            op.mode == deckboy::effects::FlowMoshOperatorMode::Rack ? "RACK" : "REF";
        remoteCommandDetail_ = std::string("configured ") + label + " strength=" + std::to_string(op.strength) +
                               " shape=" + std::to_string(op.shape);
        return;
      }
      // FX MOSHRACK <index> [PRESET 1..30 | SET MR1,...].
      // Validate the whole record before changing the cue, as for MOSHLFO.
      if (sub == "MOSHRACK") {
        const std::string idx=parts.size()>2?parts[2]:std::string();
        char* end=nullptr;
        const long n=std::strtol(idx.c_str(),&end,10);
        if(end==idx.c_str() || end!=idx.c_str()+idx.size() || n<1 ||
           static_cast<unsigned long>(n)>cue->effects.size() ||
           cue->effects[static_cast<std::size_t>(n-1)].kind!=deckboy::effects::CueEffectKind::FlowMosh) {
          failRemoteCommand("FX MOSHRACK: expected a Flow Mosh effect number");return;
        }
        auto& op=cue->effects[static_cast<std::size_t>(n-1)].flowMoshOperator;
        if(parts.size()!=3) {
          if(parts.size()!=5) {failRemoteCommand("FX MOSHRACK: PRESET 1..30 | SET MR1,...");return;}
          const auto verb=toUpper(parts[3]); deckboy::moshrack::Settings next;
          if(verb=="PRESET") {
            char* last=nullptr; const long k=std::strtol(parts[4].c_str(),&last,10);
            if(last==parts[4].c_str() || last!=parts[4].c_str()+parts[4].size() ||
               k<1 || k>deckboy::moshrack::presetCount) {
              failRemoteCommand("FX MOSHRACK: preset must be 1..30");return;
            }
            next=deckboy::moshrack::preset(int(k-1));
          } else if(verb!="SET" || !deckboy::moshrack::parse(parts[4],next)) {
            failRemoteCommand("FX MOSHRACK: PRESET 1..30 | SET MR1,...");return;
          }
          pushUndoSnapshot();
          if(op.mode!=deckboy::effects::FlowMoshOperatorMode::Rack)op.strength=1.0f;
          op.mode=deckboy::effects::FlowMoshOperatorMode::Rack;op.rack=next;
          markProjectDirty();
        }
        remoteCommandDetail_="MOSHRACK "+deckboy::moshrack::serialize(op.rack);
        return;
      }
      // FX MOSHLFO <index> STRENGTH|SHAPE [ON|OFF|RATE ...]
      // Uses the ordinary oscillator setter, with strict argument validation
      // before mutation and an isolated settings copy for transactional updates.
      if (sub == "MOSHLFO") {
        const std::string indexText = parts.size() > 2 ? parts[2] : std::string();
        char* end = nullptr;
        const long n = std::strtol(indexText.c_str(), &end, 10);
        const std::string slot = parts.size() > 3 ? toUpper(parts[3]) : std::string();
        if (end == indexText.c_str() || end != indexText.c_str() + indexText.size() ||
            n < 1 || static_cast<unsigned long>(n) > cue->effects.size() ||
            (slot != "STRENGTH" && slot != "SHAPE")) {
          failRemoteCommand("FX MOSHLFO: expected effect number and STRENGTH or SHAPE");
          return;
        }
        auto& fx = cue->effects[static_cast<std::size_t>(n - 1)];
        if (fx.kind != deckboy::effects::CueEffectKind::FlowMosh) {
          failRemoteCommand("FX MOSHLFO: only Flow Mosh has a motion operator");
          return;
        }
        auto& op = fx.flowMoshOperator;
        auto& lfo = slot == "STRENGTH" ? op.strengthLfo : op.shapeLfo;
        if (parts.size() > 4) {
          const std::string what = toUpper(parts[4]);
          const bool noValue = what == "ON" || what == "OFF";
          const bool named = what == "SHAPE" || what == "LISTEN" || what == "SYNC";
          const bool integral = what == "ZONE" || what == "CHANNEL" || what == "CC";
          const bool number = integral || what == "RATE" || what == "DEPTH" ||
                              what == "PHASE" || what == "BEATS" || what == "AMOUNT";
          if ((!noValue && !named && !number) || parts.size() != (noValue ? 5u : 6u)) {
            failRemoteCommand("FX MOSHLFO: expected ON/OFF or one oscillator property and value");
            return;
          }
          if (what == "SYNC" && toUpper(parts[5]) != "ON" && toUpper(parts[5]) != "OFF") {
            failRemoteCommand("FX MOSHLFO SYNC: ON or OFF"); return;
          }
          if (number) {
            char* last = nullptr; const auto& t = parts[5]; const double v = deckboy::core::utils::finiteStrtod(t.c_str(), &last);
            if (last == t.c_str() || last != t.c_str() + t.size() || !std::isfinite(v) ||
                (integral && (t.size() > 3 || t.find_first_not_of("0123456789") != std::string::npos))) {
              failRemoteCommand("FX MOSHLFO: expected a finite number"); return;
            }
          }
          auto updated = lfo;
          if (!setLfoFromRemote(updated, parts, 4, "FX MOSHLFO")) return;
          pushUndoSnapshot();
          lfo = updated;
          markProjectDirty();
        }
        std::ostringstream info;
        deckboy::effects::writeParamLfo(info, lfo);
        remoteCommandDetail_ = info.str();
        return;
      }
      // FX GET <n>: one effect's knobs, in percent, as AUDIOFX reports its own.
      if (sub == "GET") {
        const int n = parts.size() > 2 ? std::atoi(parts[2].c_str()) : 0;
        if (n < 1 || n > static_cast<int>(cue->effects.size())) {
          failRemoteCommand("FX GET: expected an effect number, 1-" + std::to_string(cue->effects.size()));
          return;
        }
        const auto& fx = cue->effects[static_cast<std::size_t>(n - 1)];
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%d:%s amount=%d%% a=%d b=%d c=%d d=%d", n,
                      deckboy::effects::cueEffectToken(fx.kind),
                      static_cast<int>(std::lround(fx.amount * 100.0f)),
                      static_cast<int>(std::lround(fx.paramA * 100.0f)),
                      static_cast<int>(std::lround(fx.paramB * 100.0f)),
                      static_cast<int>(std::lround(fx.paramC * 100.0f)),
                      static_cast<int>(std::lround(fx.paramD * 100.0f)));
        remoteCommandDetail_ = buf;
        // The effect's own colour, on the effects that have one (FX COLOUR).
        if (deckboy::effects::cueEffectColourSlot(fx.kind) >= 0) {
          char hex[16];
          std::snprintf(hex, sizeof(hex), " colour=#%06x", static_cast<unsigned>(fx.colour & 0xFFFFFF));
          remoteCommandDetail_ += hex;
        }
        return;
      }
      // FX LFO <index> <slot> <on|off|shape> [value]
      //
      // The oscillators were reachable from the inspector and nowhere else, so
      // a controller could set a parameter but not hand it to an LFO. Slots are
      // 0-3 for the named parameters and 4 for the amount, matching the
      // inspector's own numbering.
      if (sub == "LFO") {
        if (parts.size() < 5) {
          failRemoteCommand("FX LFO wants <index> <slot> <on|off|shape> [value]");
          return;
        }
        const int index = std::atoi(parts[2].c_str()) - 1;
        // HELP says <A-E>, and this read the slot with atoi -- so "E" became
        // 0, the letter every caller following HELP would type landed on the
        // FIRST parameter instead of the amount, and it answered OK. Letters
        // and digits are both accepted now; anything else is refused.
        int slot = -1;
        {
          const std::string slotText = toUpper(parts[3]);
          // F and G are the fifth and sixth parameters' oscillators (lfo[5],
          // lfo[6]). CHANGES said FX LFO took A-G from the six-slot commit,
          // and it did not: found by the Companion module's own command,
          // 2026-11-13.
          if (slotText.size() == 1 && slotText[0] >= 'A' && slotText[0] <= 'G') {
            slot = slotText[0] - 'A';
          } else if (slotText.size() == 1 && slotText[0] >= '0' && slotText[0] <= '6') {
            slot = slotText[0] - '0';
          }
        }
        if (index < 0 || index >= static_cast<int>(cue->effects.size())) {
          failRemoteCommand("FX LFO: no effect " + parts[2]);
          return;
        }
        if (slot < 0) {
          failRemoteCommand("FX LFO: slot is A-D for the parameters, E for the amount, F and G for the fifth and sixth (or 0-6)");
          return;
        }
        if (slot >= 5 && !deckboy::effects::cueEffectParamLabelFor(cue->effects[static_cast<std::size_t>(index)], slot - 1)) {
          failRemoteCommand(std::string("FX LFO: ") + deckboy::effects::cueEffectToken(cue->effects[static_cast<std::size_t>(index)].kind) +
                            " has no " + (slot == 5 ? "fifth" : "sixth") + " parameter");
          return;
        }
        auto& lfo = cue->effects[static_cast<std::size_t>(index)].lfo[slot];
        const std::string what = toLower(parts[4]);
        if (what == "spin") {
          // FX LFO <index> <slot> SPIN [RIGHT|LEFT]: round and round, on an
          // angle only (a parameter with ends would jump back at the end).
          if (slot >= 4 || !deckboy::effects::cueEffectParamIsTurn(
                cue->effects[static_cast<std::size_t>(index)].kind, slot)) {
            failRemoteCommand("FX LFO SPIN: that parameter is not an angle");
            return;
          }
          const std::string way = parts.size() >= 6 ? toLower(parts[5]) : std::string("right");
          if (way != "right" && way != "left") {
            failRemoteCommand("FX LFO SPIN: RIGHT or LEFT");
            return;
          }
          spinLfo(lfo, way == "right");
          remoteCommandDetail_ = way == "right" ? "spinning right" : "spinning left";
        } else if (what == "on" || what == "off") {
          lfo.on = (what == "on");
        } else if (what == "shape" && parts.size() >= 6) {
          const std::string want = toLower(parts[5]);
          bool found = false;
          for (int sh = 0; sh < static_cast<int>(deckboy::effects::LfoShape::Count); ++sh) {
            const auto candidate = static_cast<deckboy::effects::LfoShape>(sh);
            if (want == deckboy::effects::lfoShapeToken(candidate)) {
              lfo.shape = candidate;
              lfo.on = true;   // asking for a shape means wanting it to run
              found = true;
              break;
            }
          }
          if (!found) {
            failRemoteCommand("FX LFO: unknown shape \"" + parts[5] + "\"");
            return;
          }
        } else if (what == "rate" && parts.size() >= 6) {
          lfo.rateHz = std::clamp(static_cast<float>(deckboy::core::utils::finiteAtofD(parts[5].c_str())),
                                  0.001f, 20.0f);
        } else if (what == "depth" && parts.size() >= 6) {
          lfo.depth = std::clamp(static_cast<float>(deckboy::core::utils::finiteAtofD(parts[5].c_str())),
                                 0.0f, 1.0f);
        } else if (what == "zone" && parts.size() >= 6) {
          const int zone = std::atoi(parts[5].c_str());
          if (parts[5].find_first_not_of("0123456789") != std::string::npos ||
              zone > deckboy::motion::kMaxZones) {
            failRemoteCommand("FX LFO ZONE: 0 (the whole picture) to 8");
            return;
          }
          lfo.motionZone = zone;
        } else if (what == "channel" && parts.size() >= 6) {
          lfo.midiChannel = std::clamp(std::atoi(parts[5].c_str()), 0, 16);
        } else if (what == "cc" && parts.size() >= 6) {
          lfo.midiNumber = std::clamp(std::atoi(parts[5].c_str()), 0, 127);
        } else if (!setLfoFromRemote(lfo, parts, 4, "FX LFO")) {
          // The rest -- phase, sync, beats, listen -- as GEOLFO spells them.
          // HELP and the Companion module offered phase, sync and beats here,
          // and this refused them until 2026-11-15.
          return;
        }
        markProjectDirty();
        triggerToast("lfo: " + std::string(deckboy::effects::lfoShapeToken(lfo.shape))
                     + (lfo.on ? " on" : " off"));
        return;
      }
      if (sub == "ADD" && parts.size() >= 3) {
        const auto kind = deckboy::effects::cueEffectFromToken(toLower(parts[2]));
        if (kind == deckboy::effects::CueEffectKind::None) {
          failRemoteCommand("FX ADD: unknown effect \"" + parts[2] + "\"");
          return;
        }
        // REFUSE BEFORE ADDING, over the wire.
        //
        // Datamosh is a decode behaviour, not a per-pixel effect, so it only
        // works on file-backed video. The inspector handles a refusal by
        // adding the entry and bypassing it -- deliberately, so the operator
        // can SEE what was refused instead of watching their click vanish.
        // That reasoning needs a visible row, and a socket reply has none: a
        // caller got "ERR datamosh: file-backed video cues only" and a stack
        // that had silently grown an entry anyway. A command that reports
        // failure must not have changed anything.
        if (kind == deckboy::effects::CueEffectKind::Datamosh &&
            (cue->kind != CueKind::Video || cue->path.empty())) {
          failRemoteCommand("FX ADD: datamosh needs a file-backed video cue");
          return;
        }
        const bool wasNeeded = cueNeedsCpuPixelPath(*cue);
        deckboy::effects::CueEffect fx;
        fx.kind = kind;
        fx.amount = parts.size() >= 4
          ? std::clamp(static_cast<float>(deckboy::core::utils::finiteAtofD(parts[3].c_str())), 0.0f, 1.0f) : 1.0f;
        deckboy::effects::applyCueEffectArrivalDefaults(fx);
        cue->effects.push_back(fx);
        markProjectDirty();
        syncDatamoshFromStack();
        refreshLiveCueIfPixelPathChanged(wasNeeded);
        triggerToastTranslated(deckboy::core::i18n::format("added {1}", {deckboy::core::i18n::translate(deckboy::effects::cueEffectLabel(kind))}));
        return;
      }
      // The same clipboard the inspector's buttons use, so a chain can be
      // moved from a controller or a script and not only by hand.
      if (sub == "COPY") {
        copySelectedEffectChain();
        return;
      }
      if (sub == "PASTE") {
        pasteSelectedEffectChain();
        return;
      }
      if (sub == "CLEAR") {
        const bool wasNeeded = cueNeedsCpuPixelPath(*cue);
        cue->effects.clear();
        markProjectDirty();
        syncDatamoshFromStack();
        pruneUnusedMotionDriver();   // an emptied stack cannot puppet anything
        refreshLiveCueIfPixelPathChanged(wasNeeded);
        return;
      }
      if (sub == "AMOUNT" && parts.size() >= 4) {
        const int idx = std::atoi(parts[2].c_str()) - 1;
        if (idx < 0 || idx >= static_cast<int>(cue->effects.size())) {
          failRemoteCommand("FX AMOUNT: no effect at that index");
          return;
        }
        const bool wasNeeded = cueNeedsCpuPixelPath(*cue);
        const auto amount = leadingNumber(3);
        if (!amount) return;
        cue->effects[idx].amount = std::clamp(static_cast<float>(*amount), 0.0f, 1.0f);
        markProjectDirty();
        refreshLiveCueIfPixelPathChanged(wasNeeded);
        return;
      }
      // PARAM <n> <A|B|C|D> <v> -- the shaping controls, over the wire.
      //
      // The same gap FX itself was added to close, one level down. Every effect
      // grew real parameters and the ONLY way to move one was to click it, so
      // the runtime path -- changing a parameter on a cue that is already
      // playing -- could not be driven by a controller, a script or a test. The
      // amount was reachable and the four things that decide what the effect
      // actually looks like were not.
      // FX CHOICE <n> <A|B> <name or number>: an effect's choice (Melt's
      // direction, Tape's speed and interference), by its name or its place.
      if (sub == "CHOICE" && parts.size() >= 5) {
        const int idx = std::atoi(parts[2].c_str()) - 1;
        if (idx < 0 || idx >= static_cast<int>(cue->effects.size())) {
          failRemoteCommand("FX CHOICE: no effect at that index");
          return;
        }
        const std::string which = toUpper(parts[3]);
        if (which != "A" && which != "B") {
          failRemoteCommand("FX CHOICE: choice must be A or B");
          return;
        }
        auto& fx = cue->effects[idx];
        const int w = which == "A" ? 0 : 1;
        const auto options = deckboy::effects::cueEffectChoiceOptions(fx.kind, w);
        if (options.empty()) {
          failRemoteCommand(std::string("FX CHOICE: ") + deckboy::effects::cueEffectToken(fx.kind) + " has no choice " + which);
          return;
        }
        int pickAt = -1;
        const std::string want = toLower(joinParts(parts, 4));
        for (int k = 0; k < static_cast<int>(options.size()); ++k) {
          if (toLower(options[static_cast<std::size_t>(k)]) == want) pickAt = k;
        }
        if (pickAt < 0 && !want.empty() && std::all_of(want.begin(), want.end(), ::isdigit)) pickAt = std::atoi(want.c_str());
        if (pickAt < 0 || pickAt >= static_cast<int>(options.size())) {
          std::string list;
          for (const char* o : options) list += (list.empty() ? "" : ", ") + std::string(o);
          failRemoteCommand("FX CHOICE: one of " + list);
          return;
        }
        pushUndoSnapshot();
        (w == 0 ? fx.choiceA : fx.choiceB) = pickAt;
        markProjectDirty();
        remoteCommandDetail_ = std::string(options[static_cast<std::size_t>(pickAt)]);
        return;
      }
      if (sub == "PARAM" && parts.size() >= 5) {
        const int idx = std::atoi(parts[2].c_str()) - 1;
        if (idx < 0 || idx >= static_cast<int>(cue->effects.size())) {
          failRemoteCommand("FX PARAM: no effect at that index");
          return;
        }
        const std::string slotName = toUpper(parts[3]);
        if (slotName.size() != 1 || slotName[0] < 'A' || slotName[0] > 'F') {
          failRemoteCommand("FX PARAM: slot must be A-F");
          return;
        }
        const int slot = slotName[0] - 'A';
        auto& fx = cue->effects[idx];
        // Refused rather than clamped, the same as MASTERVOL: a value out of
        // range is a caller bug, and silently clamping it is how MASTERVOL hid
        // a unit mismatch for years.
        const auto typedValue = leadingNumber(4);
        if (!typedValue) return;
        const double value = *typedValue;
        if (value < 0.0 || value > 1.0) {
          failRemoteCommand("FX PARAM: value is 0-1");
          return;
        }
        // Named here too, so a script gets told when it is setting a slot the
        // effect does not use rather than writing into nothing.
        if (!deckboy::effects::cueEffectParamLabelFor(fx, slot)) {
          failRemoteCommand(std::string("FX PARAM: ") +
                            deckboy::effects::cueEffectToken(fx.kind) +
                            " has no " + slotName + " parameter");
          return;
        }
        const bool wasNeeded = cueNeedsCpuPixelPath(*cue);
        float& target = deckboy::effects::cueEffectParam(fx, slot);
        target = static_cast<float>(value);
        markProjectDirty();
        refreshLiveCueIfPixelPathChanged(wasNeeded);
        // The SAME words the inspector shows. This echoed the raw 0-1 it had
        // just been handed, which tells the operator what they typed rather
        // than what it did: "glyph set 0.40" instead of "glyph set symbols".
        const std::string shown =
          inspEffectParamValueText(*cue, fx, slot, target);
        triggerToast(std::string(deckboy::effects::cueEffectParamLabelFor(fx, slot)) +
                     " " + shown);
        remoteCommandDetail_ =
          std::string(deckboy::effects::cueEffectParamLabelFor(fx, slot)) + " = " + shown;
        return;
      }
      // COLOUR <n> [A-D] <#rrggbb> -- what the inspector's colour chips set.
      //
      // Without a slot it is the effect's whole colour (a strobe's flash, an
      // edge line). With one it is a HUE slot, set to the colour's place on
      // the wheel, exactly as picking that colour in the picker does.
      if (sub == "COLOUR" && parts.size() >= 4) {
        const int idx = std::atoi(parts[2].c_str()) - 1;
        if (idx < 0 || idx >= static_cast<int>(cue->effects.size())) {
          failRemoteCommand("FX COLOUR: no effect at that index");
          return;
        }
        auto& fx = cue->effects[idx];
        const bool hasSlot = parts.size() >= 5;
        const auto rgb = tryParseColor(parts[hasSlot ? 4 : 3]);
        if (!rgb) {
          failRemoteCommand("FX COLOUR: expected #rrggbb, got " + parts[hasSlot ? 4 : 3]);
          return;
        }
        const std::uint32_t colour =
          (static_cast<std::uint32_t>(rgb->r) << 16) | (static_cast<std::uint32_t>(rgb->g) << 8) | rgb->b;
        const bool wasNeeded = cueNeedsCpuPixelPath(*cue);
        if (!hasSlot) {
          if (deckboy::effects::cueEffectColourSlot(fx.kind) < 0) {
            failRemoteCommand(std::string("FX COLOUR: ") + deckboy::effects::cueEffectToken(fx.kind) +
                              " has no colour of its own; give a hue slot (A-D)");
            return;
          }
          fx.colour = colour;
          remoteCommandDetail_ = "colour = " + colorToHex(SDL_Color {rgb->r, rgb->g, rgb->b, 255});
        } else {
          const std::string slotName = toUpper(parts[3]);
          const int slot = slotName.size() == 1 ? slotName[0] - 'A' : -1;
          if (slot < 0 || slot > 3 || !deckboy::effects::cueEffectParamIsHue(fx.kind, slot)) {
            failRemoteCommand(std::string("FX COLOUR: ") + deckboy::effects::cueEffectToken(fx.kind) +
                              " has no colour at " + parts[3]);
            return;
          }
          const double hue = deckboy::effects::colourHue01(colour);
          if (hue < 0.0) {
            failRemoteCommand("FX COLOUR: a grey has no hue");
            return;
          }
          float* slots[4] = {&fx.paramA, &fx.paramB, &fx.paramC, &fx.paramD};
          *slots[slot] = static_cast<float>(hue);
          remoteCommandDetail_ = std::string(deckboy::effects::cueEffectParamLabel(fx.kind, slot)) +
                                 " = " + std::to_string(static_cast<int>(std::lround(hue * 360.0))) + " deg";
        }
        markProjectDirty();
        refreshLiveCueIfPixelPathChanged(wasNeeded);
        return;
      }
      // LFO <n> <A-E> <on|off|shape|rate|depth|phase|beats|sync> [value]
      //
      // E is the effect's AMOUNT, which is the parameter people most often want
      // breathing, and which has no letter of its own anywhere else.
      if (sub == "LFO" && parts.size() >= 4) {
        const int idx = std::atoi(parts[2].c_str()) - 1;
        if (idx < 0 || idx >= static_cast<int>(cue->effects.size())) {
          failRemoteCommand("FX LFO: no effect at that index");
          return;
        }
        const std::string slotName = toUpper(parts[3]);
        // The LFO's own letter: A-D, E the amount, F and G the fifth and sixth
        // sliders (E stayed the amount so every script that used it still does).
        if (slotName.size() != 1 || slotName[0] < 'A' || slotName[0] > 'G') {
          failRemoteCommand("FX LFO: slot must be A-D, E for the amount, or F/G for the fifth and sixth sliders");
          return;
        }
        auto& lfo = cue->effects[idx].lfo[slotName[0] - 'A'];
        if (setLfoFromRemote(lfo, parts, 4, "FX LFO")) {
          markProjectDirty();
        }
        return;
      }
      failRemoteCommand("FX: use LIST | ADD <effect> [amount] | AMOUNT <n> <v> | "
                        "PARAM <n> <A-F> <0-1> | CHOICE <n> <A|B> <name> | LFO <n> <A-G> ... | "
                        "MOSHOP <n> ... | MOSHRACK <n> ... | MOSHLFO <n> ... | COPY | PASTE | CLEAR");
      return;
    }
    // STYLE: the selected picture's layer styles (core/layer_style.hpp).
    //   STYLE [STATUS] | CLEAR
    //   STYLE <style> ON|OFF        border shadow glow corners inner-shadow inner-glow bevel overlay gradient
    //   STYLE <style> <setting> <n> as the inspector shows it (sizes in % of the short side)
    //   STYLE COLOUR <which> #rrggbb  border shadow glow inner-glow overlay gradient-from gradient-to
    //   STYLE SHAPE AUTO|BOX|SHAPE    round the picture's box, or round what is in it
    if (command == "STYLE") {
      Cue* cue = selectedCueMutable();
      if (!cue || !deckboy::params::cueTakesLayerStyle(*cue)) {
        failRemoteCommand("STYLE: select a picture cue first");
        return;
      }
      using deckboy::style::StyleKind;
      using deckboy::style::StyleColour;
      const std::string first = parts.size() > 1 ? toLower(parts[1]) : std::string("status");
      if (first == "status") {
        const std::string text = deckboy::style::serialize(cue->layerStyle);
        remoteCommandDetail_ = text.empty() ? std::string("none") : text;
        return;
      }
      if (first == "clear") {
        cue->layerStyle = deckboy::style::LayerStyle {};
        markProjectDirty();
        remoteCommandDetail_ = "none";
        return;
      }
      // STYLE SHAPE AUTO|BOX|SHAPE: round the picture's box or what is in it.
      if (first == "shape") {
        const std::string how = parts.size() > 2 ? toLower(parts[2]) : std::string();
        const int shape = how == "auto" ? 0 : how == "box" ? 1 : how == "shape" ? 2 : -1;
        if (shape < 0) {
          failRemoteCommand("STYLE SHAPE: AUTO, BOX or SHAPE");
          return;
        }
        cue->layerStyle.shape = shape;
        markProjectDirty();
        remoteCommandDetail_ = std::string("shape ") + deckboy::style::styleShapeToken(shape);
        return;
      }
      if (first == "colour" || first == "color") {
        if (parts.size() < 4) {
          failRemoteCommand("STYLE COLOUR <which> #rrggbb");
          return;
        }
        const std::string which = toLower(parts[2]);
        std::string hex = parts[3];
        if (!hex.empty() && hex[0] == '#') hex.erase(0, 1);
        if (hex.size() != 6 || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
          failRemoteCommand("STYLE COLOUR: a colour is #rrggbb");
          return;
        }
        for (int c = 0; c < static_cast<int>(StyleColour::Count); ++c) {
          if (which == deckboy::style::styleColourToken(static_cast<StyleColour>(c))) {
            *deckboy::style::styleColourField(cue->layerStyle, static_cast<StyleColour>(c)) =
              static_cast<std::uint32_t>(std::strtoul(hex.c_str(), nullptr, 16));
            markProjectDirty();
            remoteCommandDetail_ = which + " #" + toLower(hex);
            return;
          }
        }
        failRemoteCommand("STYLE COLOUR: border, shadow, glow, inner-glow, overlay, gradient-from or gradient-to");
        return;
      }
      int kind = -1;
      for (int k = 0; k < static_cast<int>(StyleKind::Count); ++k) {
        if (first == deckboy::style::styleToken(static_cast<StyleKind>(k))) kind = k;
      }
      if (kind < 0) {
        failRemoteCommand("STYLE: border, shadow, glow, corners, inner-shadow, inner-glow, bevel, overlay, gradient, SHAPE, COLOUR, STATUS or CLEAR");
        return;
      }
      const auto sk = static_cast<StyleKind>(kind);
      const std::string what = parts.size() > 2 ? toLower(parts[2]) : std::string("on");
      if (what == "on" || what == "off") {
        *deckboy::style::styleSwitch(cue->layerStyle, sk) = what == "on";
        markProjectDirty();
        remoteCommandDetail_ = first + " " + what;
        return;
      }
      // A setting: the style's numbers, by the words the inspector uses.
      static const std::pair<const char*, NumericParam> kSettings[] = {
        {"border size", NumericParam::StyleBorderSize},
        {"shadow distance", NumericParam::StyleShadowDistance}, {"shadow angle", NumericParam::StyleShadowAngle},
        {"shadow softness", NumericParam::StyleShadowSoftness}, {"shadow darkness", NumericParam::StyleShadowOpacity},
        {"glow size", NumericParam::StyleGlowSize}, {"glow strength", NumericParam::StyleGlowOpacity},
        {"corners radius", NumericParam::StyleRadius},
        {"inner-shadow distance", NumericParam::StyleInnerDistance}, {"inner-shadow softness", NumericParam::StyleInnerSoftness},
        {"inner-shadow darkness", NumericParam::StyleInnerOpacity},
        {"inner-glow size", NumericParam::StyleInnerGlowSize}, {"inner-glow strength", NumericParam::StyleInnerGlowOpacity},
        {"bevel size", NumericParam::StyleBevelSize}, {"bevel strength", NumericParam::StyleBevelStrength},
        {"overlay strength", NumericParam::StyleOverlayOpacity},
        {"gradient angle", NumericParam::StyleGradientAngle}, {"gradient strength", NumericParam::StyleGradientOpacity},
      };
      const std::string key = first + " " + what;
      for (const auto& [name, id] : kSettings) {
        if (key != name) continue;
        char* end = nullptr;
        const std::string text = parts.size() > 3 ? parts[3] : std::string();
        const double v = deckboy::core::utils::finiteStrtod(text.c_str(), &end);
        const NumericParamSpec* spec = numericParamSpec(id);
        if (text.empty() || *end != '\0' || !spec || v < spec->lo || v > spec->hi) {
          failRemoteCommand("STYLE " + key + ": " + (spec ? spec->hint : "a number"));
          return;
        }
        deckboy::params::writeNumericParam(*cue, id, v);
        *deckboy::style::styleSwitch(cue->layerStyle, sk) = true;   // setting it means wanting it
        markProjectDirty();
        remoteCommandDetail_ = key + " " + text;
        return;
      }
      failRemoteCommand("STYLE " + first + ": ON, OFF, or one of its settings (STYLE STATUS shows them)");
      return;
    }
    // WIGGLE [ON|OFF|TOGGLE]: the selected picture's bob and tilt.
    if (command == "WIGGLE") {
      Cue* cue = selectedCueMutable();
      if (!cue || !cueSupportsGeometry(cue)) {
        failRemoteCommand("WIGGLE: select a picture cue first");
        return;
      }
      const std::string want = parts.size() > 1 ? toUpper(parts[1]) : std::string("TOGGLE");
      if (want != "ON" && want != "OFF" && want != "TOGGLE") {
        failRemoteCommand("WIGGLE: ON, OFF or TOGGLE");
        return;
      }
      cue->geometryWiggle = want == "TOGGLE" ? !cue->geometryWiggle : want == "ON";
      markProjectDirty();
      remoteCommandDetail_ = cue->geometryWiggle ? "wiggle on" : "wiggle off";
      return;
    }
    if (command == "GEOLFO") {
      // GEOLFO                              -> which geometry is moving
      // GEOLFO <param> <on|off|shape|rate|depth|phase|sync|beats> [value]
      // GEOLFO ROTATION SPIN [RIGHT|LEFT]
      //   params: X Y WIDTH HEIGHT ROTATION CROPLEFT CROPRIGHT CROPTOP CROPBOTTOM
      // On the selected cue, like every other geometry verb.
      static const std::pair<const char*, int> kParams[] = {
        {"X", kGeoLfoOffsetX}, {"Y", kGeoLfoOffsetY},
        {"WIDTH", kGeoLfoScaleX}, {"W", kGeoLfoScaleX}, {"SIZE", kGeoLfoScaleX},
        {"HEIGHT", kGeoLfoScaleY}, {"H", kGeoLfoScaleY},
        {"ROTATION", kGeoLfoRotation}, {"ROT", kGeoLfoRotation},
        {"CROPLEFT", kGeoLfoCropLeft}, {"CROPRIGHT", kGeoLfoCropRight},
        {"CROPTOP", kGeoLfoCropTop}, {"CROPBOTTOM", kGeoLfoCropBottom},
      };
      static const char* const kNames[kGeoLfoCount] = {
        "x", "y", "width", "height", "rotation",
        "cropleft", "cropright", "croptop", "cropbottom",
      };
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("GEOLFO: select a cue first");
        return;
      }
      if (parts.size() < 2) {
        std::string moving;
        for (int slot = 0; slot < kGeoLfoCount; ++slot) {
          const auto& lfo = cue->geometryLfo[static_cast<std::size_t>(slot)];
          if (lfo.on) {
            if (!moving.empty()) moving += " | ";
            moving += std::string(kNames[slot]) + " " +
                      deckboy::effects::lfoShapeToken(lfo.shape);
          }
        }
        remoteCommandDetail_ = moving.empty() ? std::string("nothing moving") : moving;
        return;
      }
      const std::string wanted = toUpper(parts[1]);
      int slot = -1;
      for (const auto& param : kParams) {
        if (wanted == param.first) {
          slot = param.second;
          break;
        }
      }
      if (slot < 0) {
        failRemoteCommand("GEOLFO: x, y, width, height, rotation, cropleft, "
                          "cropright, croptop or cropbottom");
        return;
      }
      if (parts.size() > 2 && toUpper(parts[2]) == "SPIN") {
        // GEOLFO ROTATION SPIN [RIGHT|LEFT]: a whole turn every cycle.
        const std::string way = parts.size() > 3 ? toUpper(parts[3]) : std::string("RIGHT");
        if (slot != kGeoLfoRotation || (way != "RIGHT" && way != "LEFT")) {
          failRemoteCommand(slot != kGeoLfoRotation ? "GEOLFO SPIN: only rotation spins"
                                                    : "GEOLFO SPIN: RIGHT or LEFT");
          return;
        }
        spinLfo(cue->geometryLfo[static_cast<std::size_t>(slot)], way == "RIGHT");
        markProjectDirty();
        remoteCommandDetail_ = way == "RIGHT" ? "rotation spinning right" : "rotation spinning left";
        return;
      }
      if (setLfoFromRemote(cue->geometryLfo[static_cast<std::size_t>(slot)], parts, 2,
                           "GEOLFO")) {
        markProjectDirty();
        remoteCommandDetail_ = std::string(kNames[slot]) +
          (cue->geometryLfo[static_cast<std::size_t>(slot)].on ? " moving" : " still");
      }
      return;
    }
    if (command == "PROPLAYER") {
      if (parts.size() < 3 || (toUpper(parts[1]) != "PREVIEW" && toUpper(parts[1]) != "PROGRAM")) {
        failRemoteCommand("PROPLAYER: expected PREVIEW or PROGRAM and an action"); return;
      }
      const bool preview = toUpper(parts[1]) == "PREVIEW";
      auto* engine = preview ? previewMediaEngine_.get() : focusedMediaEngine();
      const std::string verb = toUpper(parts[2]);
      if (verb == "CONTROLS") {
        std::ostringstream out;
        for (const auto& hit : layoutHits_) if (hit.kind == LayoutHitKind::Pro || hit.kind == LayoutHitKind::ProSlider)
          out << (hit.kind == LayoutHitKind::Pro ? "button=" : "slider=") << hit.a << "," << hit.b << ","
              << hit.rect.x << "," << hit.rect.y << "," << hit.rect.w << "," << hit.rect.h << " ";
        remoteCommandDetail_ = out.str(); return;
      }
      if (verb == "STATUS") {
        std::ostringstream out;
        out << std::setprecision(12) << "position=" << (engine ? engine->position() : 0.0)
            << " duration=" << (engine ? engine->duration() : 0.0)
            << " speed=" << (engine ? engine->playerSpeed() : 1.0)
            << " tape=" << (engine && engine->playerTapeMode())
            << " playing=" << (engine && engine->state() == TransportState::Playing)
            << " audio=" << (preview && proPreviewAudio_ != nullptr);
        if (engine && engine->activeCue()) out << " cue=" << engine->activeCue()->id
            << " in=" << engine->activeCue()->inPointSeconds
            << " out=" << engine->activeCue()->outPointSeconds
            << " fadein=" << engine->activeCue()->fadeInSeconds
            << " fadeout=" << engine->activeCue()->fadeOutSeconds;
        remoteCommandDetail_ = out.str(); return;
      }
      if (!engine || !engine->activeCue()) { failRemoteCommand("No cue selected"); return; }
      if (verb == "SPEED" && (parts.size() == 4 || parts.size() == 5)) {
        try {
          const std::string mode = parts.size() == 5 ? toUpper(parts[4]) : (engine->playerTapeMode() ? "TAPE" : "KEEP");
          std::size_t used = 0;
          const double speed = deckboy::core::utils::finiteStod(parts[3], &used);
          if ((mode != "TAPE" && mode != "KEEP") || used != parts[3].size() || !engine->setPlayerSpeed(speed, mode == "TAPE"))
            failRemoteCommand("Speed must be between 0.0001 and 10");
        } catch (...) { failRemoteCommand("Speed must be between 0.0001 and 10"); }
        return;
      }
      if (verb == "SEEK" && parts.size() == 4) {
        try {
          std::size_t used = 0; const double at = deckboy::core::utils::finiteStod(parts[3], &used);
          if (used != parts[3].size() || !std::isfinite(at) || at < 0 || at > engine->duration()) {
            failRemoteCommand("Enter a non-negative number of seconds"); return;
          }
          if (!preview && !proScrubArmed_) { failRemoteCommand("Program scrub is not enabled"); return; }
          engine->seek(at);
        } catch (...) { failRemoteCommand("Enter a non-negative number of seconds"); }
        return;
      }
      if (verb == "SCRUB" && !preview && parts.size() == 4 && (parts[3] == "ON" || parts[3] == "OFF")) {
        proScrubArmed_ = parts[3] == "ON"; return;
      }
      const int base = preview ? 30 : 20;
      if (verb == "PLAY") { engine->play(); return; }
      if (verb == "PAUSE") { engine->pause(); return; }
      if (verb == "START") { proAction(base, 0); return; }
      if (verb == "END") { proAction(base + 4, 0); return; }
      if (verb == "STEP") { proAction(base + 3, 0); return; }
      if (verb == "IN" && preview) { proSetTrim(false); return; }
      if (verb == "OUT" && preview) { proSetTrim(true); return; }
      failRemoteCommand("PROPLAYER: unknown action"); return;
    }
    if (command == "ENDALL") { allStop(); return; }
    if (command == "GOENDIN") {
      if (parts.size() != 2 || (parts[1] != "10" && parts[1] != "20" && parts[1] != "30")) {
        failRemoteCommand("GOENDIN: expected 10, 20 or 30");
      } else if (!proGoEndIn(deckboy::core::utils::finiteStod(parts[1]))) failRemoteCommand("This cue has no fixed end");
      return;
    }
    if (command == "GOEND" || command == "SKIPEND") {
      // Jump the playing cue to its last moment. The action existed and worked
      // and NOTHING could reach it -- no button, no key, no verb -- which an
      // audit of all 258 QuickActions turned up. A transport action nobody can
      // invoke is the same defect as a control that does nothing, facing the
      // other way.
      dispatchQuickAction(QuickAction::TransportSkipEnd);
      return;
    }
    if (command == "PREV" || command == "PREVIOUS") {
      selectRelative(-1, false);
      return;
    }
    if (command == "SELECT") {
      auto index = parseCueIndex(1);
      if (!index && parts.size() > 1) {
        index = cueIndexByToken(focusedDeck(), joinParts(parts, 1));
      }
      // A cue that is not there is an error, not a quiet no-op: the caller
      // usually TAKEs next, and an OK here sends whatever WAS selected to air.
      if (!index && parts.size() > 1) {
        failRemoteCommand(noSuchCueReason("SELECT", joinParts(parts, 1)));
        return;
      }
      if (index) {
        Deck& deck = focusedDeckMutable();
        // SELECT means THIS CUE ALONE. It used to skip a cue that was already
        // the main selection, so a group made by an insert survived it and
        // the next LOOP or DELETE acted on both cues.
        if (deck.selectedIndex != *index || !cueIndexSelected(deck, *index) ||
            deck.selectedIndices.size() > 1) {
          selectCueInDeck(project_.focusedDeckIndex, *index, false, false);
          triggerToast("cue " + std::to_string(*index + 1) + " armed");
        }
      }
      return;
    }
    if (command == "FIND" || command == "CUEFIND") {
      if (parts.size() < 2) {
        if (!lastCueFindToken_.empty()) {
          findCueToken(lastCueFindToken_, 1, false);
        } else {
          triggerToast("find: token required");
        }
      } else {
        findCueToken(joinParts(parts, 1), 1, false);
      }
      return;
    }
    if (command == "FINDNEXT" || command == "CUEFINDNEXT") {
      if (lastCueFindToken_.empty()) {
        triggerToast("find: run FIND first");
      } else {
        findCueToken(lastCueFindToken_, 1, false);
      }
      return;
    }
    if (command == "FINDPREV" || command == "FINDPREVIOUS" || command == "CUEFINDPREV") {
      if (lastCueFindToken_.empty()) {
        triggerToast("find: run FIND first");
      } else {
        findCueToken(lastCueFindToken_, -1, false);
      }
      return;
    }
    if (command == "FINDTAKE" || command == "CUEFINDTAKE") {
      if (parts.size() < 2) {
        if (!lastCueFindToken_.empty()) {
          if (!findCueToken(lastCueFindToken_, 1, true)) failRemoteCommand("find: none");
        } else {
          failRemoteCommand("find: token required");
        }
      } else {
        if (!findCueToken(joinParts(parts, 1), 1, true)) failRemoteCommand("find: none");
      }
      return;
    }
    if (command == "FINDCLEAR" || command == "FINDRESET" || command == "CUEFINDCLEAR") {
      clearCueFindState();
      triggerToast("find cleared");
      return;
    }
    if (command == "FINDSTATUS" || command == "CUEFINDSTATUS") {
      if (lastCueFindToken_.empty() || lastCueFindMatches_.empty()) {
        triggerToast("find: none");
      } else {
        int cursor = std::clamp(lastCueFindCursor_, 0, static_cast<int>(lastCueFindMatches_.size()) - 1);
        triggerToast("find \"" + lastCueFindToken_ + "\" "
          + std::to_string(cursor + 1) + "/" + std::to_string(lastCueFindMatches_.size()));
      }
      return;
    }
    if (command == "RENUMBER" || command == "CUEAUTOID" || command == "AUTOID") {
      if (parts.size() > 1 && toUpper(parts[1]) == "CLEAR") {
        clearFocusedDeckCueNumbers();
        return;
      }
      std::string prefix;
      int startAt = 1;
      if (parts.size() > 1) {
        prefix = parts[1];
      }
      if (parts.size() > 2) {
        try {
          startAt = std::stoi(parts[2]);
        } catch (...) {
        }
      }
      renumberFocusedDeckCueNumbers(prefix, startAt);
      return;
    }
    if (command == "SELECTID" || command == "CUEID") {
      selectCueById(joinParts(parts, 1));
      return;
    }
    if (command == "TAKE") {
      // TAKE, TAKE <cue>, TAKE <cue> AUTO. A bare "TAKE AUTO" has always meant
      // a plain take of the selected cue, and still does.
      const bool namesCue = parts.size() > 1 && !(parts.size() == 2 && toUpper(parts[1]) == "AUTO");
      auto index = parseCueIndex(1);
      if (!index && namesCue) {
        index = cueIndexByToken(focusedDeck(), joinParts(parts, 1));
      }
      // NAMED A CUE THAT IS NOT THERE: refuse, take nothing. This used to fall
      // through and take whatever was selected -- TAKE 99 on a ten-cue deck, a
      // typo, an Art-Net channel past the end of the list all put the wrong
      // cue on air and answered OK.
      if (!index && namesCue) {
        failRemoteCommand(noSuchCueReason("TAKE", parts[1]));
        return;
      }
      if (index) {
        selectCueInDeck(project_.focusedDeckIndex, *index, false, false);
      }
      // A controller's TAKE keeps its meaning: the selection stays on the cue
      // it took, so the commands after it (FX, AUDIOFX, ...) act on that cue.
      // TAKE selects next is the desk operator's TAKE (and MSC GO).
      if (parts.size() > 2 && toUpper(parts[2]) == "AUTO") {
        takeSelected(true);
      } else {
        jumpSelectedCue();
      }
      return;
    }
    if (command == "TAKEID") {
      if (selectCueById(joinParts(parts, 1))) {
        jumpSelectedCue();
      }
      return;
    }
    // Notes from a MIDI keyboard, routed here rather than acted on in the
    // MIDI thread: everything that touches a cue or an engine has to happen on
    // the main thread, and the remote queue is the existing road for that.
    if (command == "SYNTHNOTEON" || command == "SYNTHNOTEOFF") {
      if (parts.size() < 2) {
        failRemoteCommand(command + ": needs a note number");
        return;
      }
      int note = 60;
      int velocity = 100;
      try {
        note = std::stoi(parts[1]);
        if (parts.size() > 2) velocity = std::stoi(parts[2]);
      } catch (...) {
        failRemoteCommand(command + ": note must be a number");
        return;
      }
      // EVERY SYNTH ON AIR PLAYS: the sound synth (or a hosted instrument)
      // and any video synth, so one keyboard plays the sound and the picture.
      int videoSynths = 0;
      for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
        const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
        if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) continue;
        if (deck.cues[static_cast<std::size_t>(deck.activeIndex)].kind != CueKind::VideoSynth) continue;
        if (MediaEngine* vsEngine = mediaEngineForDeck(d)) {
          if (command == "SYNTHNOTEON") vsEngine->videoSynthKeyOn(note, velocity);
          else vsEngine->videoSynthKeyOff(note);
          ++videoSynths;
        }
      }
      Cue* cue = liveSynthCue();
      if (!cue) {
        if (videoSynths > 0) {
          remoteCommandDetail_ = std::to_string(videoSynths) +
                                 (videoSynths == 1 ? " video synth" : " video synths");
          return;
        }
        // Said out loud rather than silently dropped: an operator playing keys
        // with no synth on air needs to know it is the routing, not the
        // keyboard.
        failRemoteCommand("no synth cue is live");
        return;
      }
      MediaEngine* engine = liveSynthEngine();
      if (!engine) {
        failRemoteCommand("synth cue has no engine");
        return;
      }
      const double hz = synthNoteToHz(note, cue->tone.synth.tuning,
                                      cue->tone.synth.referenceHz);
      if (command == "SYNTHNOTEON") {
        engine->synthNoteOn(hz, velocity);
      } else {
        engine->synthNoteOff(hz);
      }
      return;
    }

    if (command == "GOTO") {
      std::string token = joinParts(parts, 1);
      if (token.empty()) {
        return;
      }
      Deck& deck = focusedDeckMutable();
      auto index = cueIndexByToken(deck, token);
      if (!index) {
        return;
      }
      selectCueInDeck(project_.focusedDeckIndex, *index, false, false);
      jumpSelectedCue();
      return;
    }
    if (command == "VOLUME") {
      auto value = parseNumber(1);
      if (value) {
        MediaEngine* engine = focusedMediaEngine();
        if (!engine) {
          return;
        }
        double normalized = *value > 1.0 ? *value / 100.0 : *value;
        engine->setVolume(static_cast<float>(std::clamp(normalized, 0.0, 1.0)));
        triggerToast("speaker " + std::to_string(static_cast<int>(std::round(engine->volume() * 100.0f))) + "%");
      }
      return;
    }
    if (command == "SEEK" || command == "SEEKPOS") {
      auto value = parseNumber(1);
      if (value) {
        MediaEngine* engine = focusedMediaEngine();
        if (!engine) {
          return;
        }
        // A SIGNED NUMBER MOVES FROM HERE. "SEEK +10" is ten seconds on and
        // "SEEK -5" five back, as on Pocket and as Companion's
        // "Relative" seek sends it; a bare number is a time from the start.
        // Until 0.99.437 both read as a time, so Companion's "+10 s" button
        // jumped the playing cue to 0:10. SEEKPOS is always a time.
        const char sign = parts[1].empty() ? '\0' : parts[1][0];
        if (command == "SEEK" && (sign == '+' || sign == '-')) {
          *value = std::max(0.0, engine->position() + *value);
        }
        // Logged for the same reason TAKE is: so a render-side drop on
        // another deck's layer (see noteLayerVisibility in
        // app_render_output.ipp) can be lined up against what caused it.
        showLog("SEEK", "deck " + std::to_string(project_.focusedDeckIndex + 1) +
                        " -> " + formatSeconds(*value));
        engine->seek(*value);
        triggerToast("jump to " + formatSeconds(*value));
      }
      return;
    }
    // IN and OUT answered OK whether or not they moved anything -- no number
    // parsed, nothing selected, or a cue kind that cannot be trimmed all looked
    // like success to a surface. Say which.
    if (command == "IN" || command == "TRIMIN") {
      auto value = parseNumber(1);
      if (!value) {
        failRemoteCommand("expected a number of seconds");
      } else if (!setSelectedTrimIn(*value)) {
        failRemoteCommand("no trimmable cue selected");
      }
      return;
    }
    if (command == "OUT" || command == "TRIMOUT") {
      auto value = parseNumber(1);
      if (!value) {
        failRemoteCommand("expected a number of seconds");
      } else if (!setSelectedTrimOut(*value)) {
        failRemoteCommand("no trimmable cue selected");
      }
      return;
    }
    if (command == "TRIM") {
      if (parts.size() < 2) {
        return;
      }
      std::string value = toUpper(parts[1]);
      if (value == "CLEAR" || value == "RESET") {
        clearSelectedTrim();
      } else if (value == "IN") {
        auto number = parseNumber(2);
        if (number) {
          setSelectedTrimIn(*number);
        }
      } else if (value == "OUT") {
        auto number = parseNumber(2);
        if (number) {
          setSelectedTrimOut(*number);
        }
      }
      return;
    }
    // What the selected AUDIO cue draws while it plays.
    //
    // Named modes, not an index: a surface button that sends "3" would follow
    // the enum if a mode were ever inserted, and silently start selecting a
    // different picture on every show that used it.
    // MESH <on|off|toggle|height|tilt|yaw|spin|grid> [value]
    //
    // The one cue property that changes HOW the picture is drawn rather than
    // what is in it: the quad becomes a displaced grid. Named sub-verbs, not
    // an index, for the same reason AUDIOVIS uses names.
    // CLICK <x> <y> -- a development verb, not part of the operator surface.
    //
    // Drives the real mouse-down chain at a window coordinate. Synthetic
    // OS clicks cannot be relied on here: SetForegroundWindow fails
    // silently unless the calling process holds foreground rights, so a
    // scripted click can produce a run where nothing happened and no error
    // either -- indistinguishable from a real bug, and it cost several
    // rounds of chasing one that was not there. This enters at
    // handleMouseDown, so everything that decides WHICH control was hit is
    // exercised, which is the layer those bugs live in.
    // DEV VERBS for sweeping controls without a mouse (scripted input does not
    // reach SDL3). OUTSNAP <file.bmp> [output]: the next frame that output
    // presents, as presented. QUICKLIST: the inspector controls drawn this
    // frame, "action param tip" a line. QUICK <action> [param]: press one.
    // OUTPROBE <output> <x> <y>: one pixel of the output's compositor, read
    // back as floats (x, y as fractions of the raster). What an HDR output
    // holds cannot be judged from an 8-bit snapshot or a screenshot; this is
    // how tools/check_hdr_output.py measures it.
    if (command == "OUTPROBE") {
      if (parts.size() != 4) {
        failRemoteCommand("OUTPROBE: expected <output> <x 0-1> <y 0-1>");
        return;
      }
      const int which = std::atoi(parts[1].c_str()) - 1;
      OutputRuntime* rt = runtimeForOutput(which);
      if (!rt || !rt->outputRenderer || !rt->compositorTexture) {
        failRemoteCommand("OUTPROBE: that output has no compositor (is it on?)");
        return;
      }
      const double fx = std::clamp(deckboy::core::utils::finiteAtofD(parts[2].c_str()), 0.0, 1.0);
      const double fy = std::clamp(deckboy::core::utils::finiteAtofD(parts[3].c_str()), 0.0, 1.0);
      const SDL_Rect px {static_cast<int>(fx * (rt->compositorWidth - 1)),
                         static_cast<int>(fy * (rt->compositorHeight - 1)), 1, 1};
      SDL_Texture* previous = SDL_GetRenderTarget(rt->outputRenderer);
      SDL_SetRenderTarget(rt->outputRenderer, rt->compositorTexture);
      SDL_Surface* got = SDL_RenderReadPixels(rt->outputRenderer, &px);
      SDL_SetRenderTarget(rt->outputRenderer, previous);
      if (!got) {
        failRemoteCommand(std::string("OUTPROBE: ") + SDL_GetError());
        return;
      }
      float r = 0, g = 0, b = 0, a = 0;
      SDL_ReadSurfacePixelFloat(got, 0, 0, &r, &g, &b, &a);
      char text[200];
      std::snprintf(text, sizeof(text), "%s %s r=%.4f g=%.4f b=%.4f", rt->hdr ? "hdr" : "sdr",
                    SDL_GetPixelFormatName(got->format), r, g, b);
      SDL_DestroySurface(got);
      remoteCommandDetail_ = text;
      return;
    }
    if (command == "OUTSNAP") {
      if (parts.size() < 2) {
        failRemoteCommand("OUTSNAP: expected a .bmp path");
        return;
      }
      outputSnapPath_ = joinParts(parts, 1);
      outputSnapIndex_ = std::max(0, project_.focusedOutputIndex);
      if (parts.size() >= 3 && std::isdigit(static_cast<unsigned char>(parts.back()[0])) &&
          parts.back().find('.') == std::string::npos) {
        outputSnapIndex_ = std::max(0, std::atoi(parts.back().c_str()) - 1);
        outputSnapPath_ = joinParts(std::vector<std::string>(parts.begin(), parts.end() - 1), 1);
      }
      remoteCommandDetail_ = "next frame of output " + std::to_string(outputSnapIndex_ + 1);
      return;
    }
    // DROPTEST <listfile> [x y]: a drop of every path in the file (one per
    // line), delivered as the OS delivers one -- BEGIN, a FILE event each,
    // COMPLETE -- into SDL's own queue, so it takes exactly the path a mouse
    // drop does. Scripted drags do not reach SDL3; this is how a test drops
    // two thousand files. Bare DROPTEST reports where an import has got to.
    if (command == "DROPTEST") {
      int cueTotal = 0;
      for (const Deck& d : project_.decks) cueTotal += static_cast<int>(d.cues.size());
      if (parts.size() < 2) {
        remoteCommandDetail_ = "cues=" + std::to_string(cueTotal) +
                               " pending=" + std::to_string(importPendingCount()) +
                               " probes=" + std::to_string(probesOutstanding()) +
                               " toasts=" + std::to_string(toastsRaised_);
        return;
      }
      std::ifstream list(fs::u8path(parts[1]));
      if (!list) {
        failRemoteCommand("DROPTEST: cannot read " + parts[1]);
        return;
      }
      // SDL does not copy a pushed event's string; these must outlive the
      // queue, so they live for the session. A test aid, not an operator path.
      static std::deque<std::string> held;
      const SDL_WindowID window = SDL_GetWindowID(controlWindow_);
      const float x = parts.size() >= 4 ? static_cast<float>(deckboy::core::utils::finiteAtofD(parts[2].c_str())) : 0.0f;
      const float y = parts.size() >= 4 ? static_cast<float>(deckboy::core::utils::finiteAtofD(parts[3].c_str())) : 0.0f;
      auto push = [&](SDL_EventType type, const char* data) {
        SDL_Event e {};
        e.type = type;
        e.drop.windowID = window;
        e.drop.x = x;
        e.drop.y = y;
        e.drop.data = data;
        SDL_PushEvent(&e);
      };
      push(SDL_EVENT_DROP_BEGIN, nullptr);
      push(SDL_EVENT_DROP_POSITION, nullptr);
      int pushed = 0;
      for (std::string line; std::getline(list, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        held.push_back(line);
        push(SDL_EVENT_DROP_FILE, held.back().c_str());
        ++pushed;
      }
      push(SDL_EVENT_DROP_COMPLETE, nullptr);
      remoteCommandDetail_ = "dropped " + std::to_string(pushed) + " (cues before " +
                             std::to_string(cueTotal) + ")";
      return;
    }
    // UISNAP <bmp>: the CONTROL window as drawn, for a test to look at -- the
    // way OUTSNAP is the output. Unlike --ui-dump it keeps the app running.
    if (command == "UISNAP") {
      if (parts.size() < 2) {
        failRemoteCommand("UISNAP: expected a .bmp path");
        return;
      }
      uiDumpPath_ = joinParts(parts, 1);
      uiDumpFramesLeft_ = 2;
      uiDumpThenQuit_ = false;
      remoteCommandDetail_ = "next frame of the control window";
      return;
    }
    // UIASSETS: how much of the desk's own artwork decoded -- the icons that
    // came up blank on a Mac whose bundled ffmpeg could not run.
    if (command == "UIASSETS") {
      remoteCommandDetail_ = "loaded=" + std::to_string(uiAssetsLoaded_) +
                             " failed=" + std::to_string(uiAssetsFailed_);
      return;
    }
    if (command == "QUICKLIST") {
      std::ostringstream out;
      for (const QuickButton& b : quickButtons_) {
        out << static_cast<int>(b.action) << ' ' << b.param << ' ' << b.tip << '\n';
      }
      remoteCommandDetail_ = out.str();
      return;
    }
    if (command == "QUICK" && parts.size() >= 2) {
      const int action = std::atoi(parts[1].c_str());
      const int param = parts.size() >= 3 ? std::atoi(parts[2].c_str()) : -1;
#if defined(DECKBOY_EXPERIMENTAL_REGION_MASK_UI)
      if (action == static_cast<int>(QuickAction::VisualRegionArmToggle) ||
          action == static_cast<int>(QuickAction::VisualRegionPresetCycle)) {
        failRemoteCommand("QUICK: visual tracker requires local inspector control");
        return;
      }
#endif
      dispatchQuickAction(static_cast<QuickAction>(action), param);
      remoteCommandDetail_ = "pressed " + parts[1];
      return;
    }
    // KEY <name> [OUTPUT <n>]: a key pressed and let go, put on the event
    // queue so it takes the real path, on the desk or on output n's window.
    // A test input like CLICK, from this computer only.
    // MASK: the show's mask library and where each one cuts (app_masks.ipp).
    if (command == "SCREENS") {
      handleScreensCommand(parts);
      return;
    }
    if (command == "SLICE" || command == "SLICES") {
      handleSliceCommand(parts);
      return;
    }
    if (command == "DRAW") {
      handleDrawCommand(parts);
      return;
    }
    if (command == "RENDER") {
      handleRenderCommand(parts);
      return;
    }
    if (command == "MOTION") {
      handleMotionCommand(parts);
      return;
    }
    if (command == "SPOKEN") {
      handleSpokenCommand(parts);
      return;
    }
    if (command == "MASK") {
      handleMaskCommand(parts);
      return;
    }
    if (command == "KEY") {
      if (parts.size() < 2) {
        failRemoteCommand("KEY: expected a key name, e.g. KEY Escape [OUTPUT 1] or KEY Shift+Right");
        return;
      }
      // Shift+ / Ctrl+ / Alt+ in front of the name hold that modifier.
      std::string keyName = parts[1];
      Uint16 keyMod = 0;
      for (bool more = true; more;) {
        more = false;
        for (const auto& [prefix, bit] : {std::pair<const char*, Uint16> {"SHIFT+", SDL_KMOD_LSHIFT},
                                          {"CTRL+", SDL_KMOD_LCTRL}, {"ALT+", SDL_KMOD_LALT}}) {
          const std::size_t n = std::strlen(prefix);
          if (keyName.size() > n && toUpper(keyName.substr(0, n)) == prefix) {
            keyMod |= bit;
            keyName.erase(0, n);
            more = true;
          }
        }
      }
      const SDL_Keycode key = SDL_GetKeyFromName(keyName.c_str());
      if (key == SDLK_UNKNOWN) {
        failRemoteCommand("KEY: no key called " + parts[1]);
        return;
      }
      SDL_WindowID window = controlWindow_ ? SDL_GetWindowID(controlWindow_) : 0;
      if (parts.size() >= 4 && toUpper(parts[2]) == "OUTPUT") {
        const int index = std::atoi(parts[3].c_str()) - 1;
        const OutputRuntime* runtime = runtimeForOutput(index);
        if (!runtime || !runtime->outputWindow) {
          failRemoteCommand("KEY: output " + parts[3] + " has no window");
          return;
        }
        window = SDL_GetWindowID(runtime->outputWindow);
      }
      for (const bool down : {true, false}) {
        SDL_Event event {};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.windowID = window;
        event.key.key = key;
        event.key.mod = keyMod;
        event.key.scancode = SDL_GetScancodeFromKey(key, nullptr);
        event.key.down = down;
        SDL_PushEvent(&event);
      }
      remoteCommandDetail_ = "key " + parts[1];
      return;
    }
    // TYPE <text>: characters into the open inline editor, as the keyboard's
    // text input would deliver them. A test input like KEY, from this computer
    // only, and it has to say so when no editor is open to receive them.
    if (command == "TYPE") {
      if (parts.size() < 2) {
        failRemoteCommand("TYPE: expected some text");
        return;
      }
      if (!inlineEditor_.open) {
        failRemoteCommand("TYPE: no editor is open");
        return;
      }
      handleInlineTextEditorTextInput(joinParts(parts, 1).c_str());
      remoteCommandDetail_ = "typed";
      return;
    }
    // TESTTHROW: the next frame throws an exception nothing catches, so a check
    // can see deckboy-crash.log name it. From this computer only.
    if (command == "TESTTHROW") {
      testThrowPending_ = true;
      remoteCommandDetail_ = "the next frame throws";
      return;
    }
    // TESTAUDIOSTALL <ms>: the next write to a sound device waits that long,
    // once, so the device runs dry (tools/check_sound_gaps.py). This computer only.
    if (command == "TESTAUDIOSTALL") {
      const int ms = parts.size() > 1 ? std::atoi(parts[1].c_str()) : 0;
      if (ms < 1 || ms > 5000) {
        failRemoteCommand("TESTAUDIOSTALL: expected 1-5000 ms");
        return;
      }
      MediaEngine::testStallNextAudioWrite(ms);
      remoteCommandDetail_ = "the next sound write waits " + std::to_string(ms) + " ms";
      return;
    }
    // WHEEL <x> <y> <notches> | WHEEL RUNDOWN <notches>: the mouse wheel at a
    // point (up is positive), as a test aid like CLICK; RUNDOWN aims at the
    // Rundown layout's list and says how far it has moved from the live cue.
    if (command == "WHEEL") {
      try {
        if (parts.size() == 3 && toUpper(parts[1]) == "PRO") {
          if (!deskLayoutIs("pro-player") || proTableRect_.w <= 0) {
            failRemoteCommand("Pro Player is not on screen"); return;
          }
          mouseX_ = proTableRect_.x + proTableRect_.w / 2;
          mouseY_ = proTableRect_.y + proTableRect_.h / 2;
          handleMouseWheel(std::stoi(parts[2]));
          remoteCommandDetail_ = "pro_rows=" + std::to_string(proWheelRows_);
          return;
        }
        if (parts.size() == 3 && toUpper(parts[1]) == "RUNDOWN") {
          if (rundownListRect_.w <= 0) {
            failRemoteCommand("WHEEL RUNDOWN: the Rundown layout's list is not on screen");
            return;
          }
          mouseX_ = rundownListRect_.x + rundownListRect_.w / 2;
          mouseY_ = rundownListRect_.y + rundownListRect_.h / 2;
          handleMouseWheel(std::stoi(parts[2]));
          remoteCommandDetail_ = "rundown_rows=" + std::to_string(rundownWheelRows_) +
                                 " rundown_fit=" + std::to_string(rundownRowsFit_);
          return;
        }
        if (parts.size() < 4) {
          failRemoteCommand("WHEEL: expected x y notches, or RUNDOWN notches");
          return;
        }
        mouseX_ = std::stoi(parts[1]);
        mouseY_ = std::stoi(parts[2]);
        handleMouseWheel(std::stoi(parts[3]));
        remoteCommandDetail_ = "wheel " + parts[3];
      } catch (...) {
        failRemoteCommand("WHEEL: expected x y notches, or RUNDOWN notches");
      }
      return;
    }
    if (command == "CLICK") {
      // CLICK x y HOLD presses without letting go, so HOVER can drag what was
      // pressed; CLICK UP lets go. (A patch crosspoint is dragged that way.)
      if (parts.size() == 2 && toUpper(parts[1]) == "UP") {
        endPatchScrub();
        endMotionZoneDrag();
        endDrawEditorDrag();
        endMaskEditorDrag();
        liftFromTurntable(0);
        endObjectPadDrag();
        // A cue row held by CLICK HOLD: let go where HOVER left it, as a real
        // mouse-up does (app_update.ipp) -- over the monitor, into the Surf.
        if (drag_.active && drag_.moving && drag_.cueIndex >= 0) {
          surfDropRowOnMonitor(drag_.deckIndex, drag_.cueIndex, static_cast<int>(mouseX_), static_cast<int>(mouseY_));
        }
        drag_.active = false;
        drag_.cueIndex = -1;
        remoteCommandDetail_ = "released";
        return;
      }
      if (parts.size() < 3) {
        failRemoteCommand("CLICK: expected x y [HOLD|RIGHT], or UP");
        return;
      }
      const bool hold = parts.size() > 3 && toUpper(parts[3]) == "HOLD";
      try {
        // A CONTEXT MENU IS A SEPARATE DISPATCH, and entering at
        // handleMouseDown skipped it entirely.
        //
        // The real event path (app_update.ipp) branches on contextMenuOpen_
        // BEFORE handleMouseDown, so a click while a menu is up goes to
        // handleContextMenuClick and never reaches the hit-testing below.
        // CLICK called handleMouseDown directly, which meant it could OPEN a
        // menu -- that button lives in handleMouseDown -- and could never
        // choose anything from one. Everything reachable only through a menu
        // was therefore unreachable over the wire: eleven cue types behind
        // SOURCE alone, none of which could be created in a scripted test.
        //
        // Mirroring the branch makes CLICK more faithful to the real path,
        // not less, which is the whole reason it enters at the event layer.
        // CLICK x y RIGHT: the right button, which opens a cue's own menu
        // (handleRightClick, the same call the event loop makes).
        const bool right = parts.size() > 3 && toUpper(parts[3]) == "RIGHT";
        if (right) {
          handleRightClick(std::stoi(parts[1]), std::stoi(parts[2]));
        } else if (contextMenuOpen_) {
          handleContextMenuClick(std::stoi(parts[1]), std::stoi(parts[2]));
        } else {
          handleMouseDown(std::stoi(parts[1]), std::stoi(parts[2]), SDL_BUTTON_LEFT);
          // A CLICK is a press and a release; a patch crosspoint decides
          // what the press was on the release.
          if (!hold) {
            endPatchScrub();
            endMotionZoneDrag();
            // A value cell decides on the release too: a press that never
            // moved is a click and runs the cell's own action (the exact-entry
            // editor, or a row's KILL), as the real mouse-up does in
            // app_update.ipp. Without this a click on a value did nothing
            // over the wire, though it worked with a mouse.
            if (valueScrubPending_ && !valueScrubEngaged_) {
              valueScrubPending_ = false;
              if (activeValueScrub_.hasClickAction) {
                lastInlineEditorAnchorRect_ = activeValueScrub_.rect;
                dispatchQuickAction(activeValueScrub_.clickAction, activeValueScrub_.param);
              }
            }
            liftFromTurntable(0);
          }
        }
        // Reports WHICH modal was up afterwards. A click that lands on a
        // covered control is silently swallowed by whatever claimed it first,
        // and without this the only symptom is "the button does nothing".
        remoteCommandDetail_ = "clicked " + parts[1] + "," + parts[2]
          + " [menu=" + std::to_string(contextMenuOpen_ ? 1 : 0)
          + " splash=" + std::to_string(showSplashOverlay_ ? 1 : 0)
          + " startup=" + std::to_string(showStartupDialog_ ? 1 : 0)
          + " dash=" + std::to_string(dashboardOverlayOpen_ ? 1 : 0)
          + " dashbtns=" + std::to_string(dashButtons_.size())
          + " editor=" + std::to_string(inlineEditor_.open ? 1 : 0)
          + " drop=" + std::to_string(dropdown_.open ? 1 : 0) + "]";
      } catch (...) {
        failRemoteCommand("CLICK: expected two numbers");
      }
      return;
    }
    if (command == "MIDICLOCK") {
      // DEV VERB, like CLICK and HOVER. Feeds the clock follower a run of
      // ticks at a known spacing so the tempo maths can be checked without a
      // MIDI cable, a virtual port, or a controller on the desk. It drives the
      // SAME function the real clock drives -- a test that exercised a copy of
      // the maths would prove nothing about the copy that ships.
      if (parts.size() < 3 || toUpper(parts[1]) != "SIM") {
        failRemoteCommand("MIDICLOCK: expected SIM <bpm> [beats]");
        return;
      }
      double bpm = 0.0;
      int beats = 4;
      try {
        bpm = deckboy::core::utils::finiteStod(parts[2]);
        if (parts.size() > 3) {
          beats = std::clamp(std::stoi(parts[3]), 1, 64);
        }
      } catch (...) {
        failRemoteCommand("MIDICLOCK SIM: expected a number");
        return;
      }
      if (bpm < 20.0 || bpm > 600.0) {
        failRemoteCommand("MIDICLOCK SIM: bpm must be 20..600");
        return;
      }
      // Synthetic timestamps: a beat is 60000/bpm ms, and 24 ticks divide it.
      const double beatMs = 60000.0 / bpm;
      Uint64 stamp = SDL_GetTicks();
      onMidiRealtime(0xFA, stamp);
      for (int beat = 0; beat < beats; ++beat) {
        for (int tick = 1; tick <= 24; ++tick) {
          const double at = beatMs * beat + (beatMs * tick) / 24.0;
          onMidiRealtime(0xF8, stamp + static_cast<Uint64>(std::llround(at)));
        }
      }
      std::ostringstream out;
      out << "fed " << beats << " beats at " << std::fixed << std::setprecision(1)
          << bpm << "; measured " << std::setprecision(2) << midiClockBpm_
          << "; vj tempo " << std::setprecision(2) << project_.vjTempoBpm;
      remoteCommandDetail_ = out.str();
      return;
    }
    if (command == "SCOPES") {
      // SCOPES [PROGRAM|SCOPES|BOTH|TOGGLE] | SCOPES BIG <panel>|OFF |
      // SCOPES FREEZE [ON|OFF] | SCOPES MATRIX 709|2020 | SCOPES STATS
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (sub.empty()) {
        remoteCommandDetail_ = std::string(monitorViewName(monitorView_)) +
          (scopesFrozen_ ? " frozen" : "") +
          (scopesBig_ >= 0 ? std::string(" big=") + scopePanelName(scopesBig_) : std::string());
        return;
      }
      if (sub == "PROGRAM" || sub == "OFF") { monitorView_ = MonitorView::Program; scopesBig_ = -1; releaseScopesCapture(); return; }
      if (sub == "SCOPES" || sub == "ON") { monitorView_ = MonitorView::Scopes; releaseScopesCapture(); return; }
      if (sub == "BOTH") { monitorView_ = MonitorView::Both; scopesBig_ = -1; releaseScopesCapture(); return; }
      if (sub == "TOGGLE") { cycleMonitorView(); return; }
      if (sub == "FREEZE") {
        const std::string value = parts.size() > 2 ? toUpper(parts[2]) : std::string("TOGGLE");
        setScopesFrozen(value == "ON" ? true : value == "OFF" ? false : !scopesFrozen_);
        remoteCommandDetail_ = scopesFrozen_ ? "frozen" : "live";
        return;
      }
      if (sub == "MATRIX") {
        const std::string value = parts.size() > 2 ? toUpper(parts[2]) : std::string();
        if (value != "709" && value != "2020") {
          failRemoteCommand("SCOPES MATRIX: expected 709 or 2020");
          return;
        }
        scopesBt2020_ = value == "2020";
        releaseScopesCapture();
        return;
      }
      if (sub == "BIG") {
        const std::string value = parts.size() > 2 ? toLower(parts[2]) : std::string("off");
        if (value == "off") { scopesBig_ = -1; return; }
        for (int panel = 0; panel < kScopePanelCount; ++panel) {
          if (value == scopePanelName(panel)) { setScopeBig(panel); return; }
        }
        failRemoteCommand("SCOPES BIG: expected waveform, parade, vector, diamond, histogram, falsecolour, "
                          "sound, avsync or off");
        return;
      }
      if (sub == "STATS") {
        remoteCommandDetail_ = scopesStats();
        return;
      }
      // SCOPES SOUND [RESET | SPECTROGRAM [ON|OFF] | SPECTRUM]: the sound
      // scopes' readings, start the integrated loudness and true peak again,
      // or pick the view of the spectrum panel.
      if (sub == "SOUND") {
        const std::string value = parts.size() > 2 ? toUpper(parts[2]) : std::string();
        if (value == "RESET") {
          resetSoundScope(vuFocusedDeck_.load(std::memory_order_relaxed));
          return;
        }
        if (value == "SPECTROGRAM" || value == "SPECTRUM") {
          const std::string mode = parts.size() > 3 ? toUpper(parts[3]) : std::string();
          if (value == "SPECTRUM" || mode == "OFF") {
            soundSpectrogram_ = false;
          } else if (mode.empty() || mode == "ON") {
            if (!soundSpectrogram_) clearSpectrogram();
            soundSpectrogram_ = true;
          } else {
            failRemoteCommand("SCOPES SOUND SPECTROGRAM: expected ON or OFF");
            return;
          }
          return;
        }
        if (!value.empty()) {
          failRemoteCommand("SCOPES SOUND: expected nothing, RESET, SPECTROGRAM [ON|OFF] or SPECTRUM");
          return;
        }
        remoteCommandDetail_ = soundScopeReadings();
        return;
      }
      // SCOPES AVSYNC [ON | OFF | RESET]: the A/V sync analyser's reading; ON
      // keeps it measuring with the screen shut, RESET starts again.
      if (sub == "AVSYNC") {
        const std::string value = parts.size() > 2 ? toUpper(parts[2]) : std::string();
        if (value == "ON") { avSyncArmed_ = true; return; }
        if (value == "OFF") { avSyncArmed_ = false; return; }
        if (value == "RESET") { resetAvSync(); return; }
        if (value == "CALIBRATE") {
          const std::string how = parts.size() > 3 ? toUpper(parts[3]) : std::string();
          if (how == "OFF") { clearAvSyncCalibration(); return; }
          if (!calibrateAvSync()) {
            failRemoteCommand("SCOPES AVSYNC CALIBRATE: needs five readings first (a source known to be in sync, through this input)");
            return;
          }
          char done[64];
          std::snprintf(done, sizeof(done), "calibration=%+.1f", project_.avSyncCalibrationMs);
          remoteCommandDetail_ = done;
          return;
        }
        if (!value.empty()) {
          failRemoteCommand("SCOPES AVSYNC: expected nothing, ON, OFF, RESET or CALIBRATE [OFF]");
          return;
        }
        remoteCommandDetail_ = avSyncReadings();
        return;
      }
      if (sub == "SOURCE") {
        // SCOPES SOURCE PROGRAMME | <output number>
        const std::string value = parts.size() > 2 ? toUpper(parts[2]) : std::string();
        if (value.empty()) {
          remoteCommandDetail_ = scopesSourceLabel();
          return;
        }
        if (value == "PROGRAMME" || value == "PROGRAM" || value == "PGM") {
          scopesSource_ = -1;
          releaseScopesCapture();
          return;
        }
        const int n = std::atoi(value.c_str());
        if (n < 1 || n > static_cast<int>(project_.outputs.size())) {
          failRemoteCommand("SCOPES SOURCE: expected PROGRAMME or an output number, 1-" +
                            std::to_string(project_.outputs.size()));
          return;
        }
        scopesSource_ = n - 1;
        releaseScopesCapture();
        return;
      }
      failRemoteCommand("SCOPES: expected PROGRAM, SCOPES, BOTH, TOGGLE, BIG, FREEZE, MATRIX, SOURCE, STATS or SOUND");
      return;
    }
    if (command == "TRUST") {
      // TRUST <ip | a.b.c.d/bits> | TRUST REMOVE <entry> | TRUST LIST | TRUST CLEAR
      // | TRUST LAST (the last machine refused). Only this computer may use it.
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("LIST");
      if (sub == "LIST") {
        remoteCommandDetail_ = trim(project_.trustedControllers).empty()
          ? std::string("none (only this computer)") : project_.trustedControllers;
        return;
      }
      if (sub == "CLEAR") {
        project_.trustedControllers.clear();
        markProjectDirty();
        refreshControlTrust();
        triggerToast("trusted controllers: none");
        return;
      }
      if (sub == "LAST") {
        if (controlLastRefused_.empty()) {
          failRemoteCommand("TRUST LAST: nothing has been refused");
          return;
        }
        if (trustController(controlLastRefused_)) remoteCommandDetail_ = controlLastRefused_;
        return;
      }
      if (sub == "REMOVE" && parts.size() > 2) {
        std::string kept;
        bool removed = false;
        for (const auto& entry : splitByChar(project_.trustedControllers, ',')) {
          if (trim(entry).empty()) continue;
          if (trim(entry) == trim(parts[2])) { removed = true; continue; }
          kept += (kept.empty() ? "" : ", ") + trim(entry);
        }
        if (!removed) {
          failRemoteCommand("TRUST REMOVE: " + parts[2] + " is not in the list");
          return;
        }
        project_.trustedControllers = kept;
        markProjectDirty();
        refreshControlTrust();
        return;
      }
      if (trustController(parts[1])) remoteCommandDetail_ = project_.trustedControllers;
      return;
    }
    if (command == "COMPANIONPASS") {
      // COMPANIONPASS <passphrase> | OFF. Only this computer may use it.
      if (parts.size() < 2) {
        remoteCommandDetail_ = project_.companionPassphrase.empty() ? "off" : "set";
        return;
      }
      const std::string value = joinParts(parts, 1);
      if (toUpper(value) == "OFF") {
        project_.companionPassphrase.clear();
      } else if (value.size() < 8) {
        failRemoteCommand("COMPANIONPASS: use 8 or more characters");
        return;
      } else {
        project_.companionPassphrase = value;
      }
      markProjectDirty();
      refreshControlTrust();
      triggerToast(project_.companionPassphrase.empty() ? "companion passphrase: off"
                                                        : "companion passphrase: set");
      return;
    }
    if (command == "PRESS") {
      // Holds the pointer down at x y, or lets go (PRESS OFF), WITHOUT
      // clicking: so a test can see a control's pressed look and its
      // release flash, which a CLICK is over too quickly to capture.
      if (parts.size() == 2 && parts[1] == "OFF") {
        notePress(false, mouseX_, mouseY_);
        remoteCommandDetail_ = pressFlashUntilMs_ > SDL_GetTicks()
          ? "released, flash on " + std::to_string(pressFlashRect_.x) + "," + std::to_string(pressFlashRect_.y)
          : "released, nothing was pressed";
        return;
      }
      if (parts.size() >= 2 && parts[1].find_first_not_of("-0123456789") != std::string::npos) {
        // Or a button by its label, so a test does not have to know the
        // layout at this window size and scale: the open settings modal's
        // first, then the bottom bar. A label may be several words.
        const std::string wanted = toUpper(joinParts(parts, 1));
        auto pressAt = [&](const SDL_Rect& rect, const std::string& label) {
          mouseX_ = rect.x + rect.w / 2;
          mouseY_ = rect.y + rect.h / 2;
          notePress(true, mouseX_, mouseY_);
          remoteCommandDetail_ = "press " + label + " at " + std::to_string(rect.x) + "," +
            std::to_string(rect.y) + " " + std::to_string(rect.w) + "x" + std::to_string(rect.h);
        };
        if (settingsOpen_) {
          for (const auto& button : settingsBtns_) {
            if (toUpper(button.label) == wanted) {
              pressAt(button.rect, button.label);
              return;
            }
          }
        }
        // An open right-click menu's items, by their words (the leading
        // spaces and the "* " of a current choice are not part of them).
        if (contextMenuOpen_) {
          for (const auto& item : contextItems_) {
            std::string words = trim(item.label);
            if (words.rfind("* ", 0) == 0) words = trim(words.substr(2));
            if (item.action && item.rect.w > 0 && toUpper(words) == wanted) {
              pressAt(item.rect, words);
              return;
            }
          }
        }
        for (const auto& button : buttons_) {
          if (toUpper(button.label) == wanted) {
            pressAt(button.rect, button.label);
            return;
          }
        }
        failRemoteCommand("PRESS: no button named " + joinParts(parts, 1));
        return;
      }
      if (parts.size() < 3) {
        failRemoteCommand("PRESS: expected x y, a button label, or OFF");
        return;
      }
      try {
        mouseX_ = std::stoi(parts[1]);
        mouseY_ = std::stoi(parts[2]);
        notePress(true, mouseX_, mouseY_);
      } catch (...) {
        failRemoteCommand("PRESS: expected two numbers");
      }
      return;
    }
    if (command == "HOVER") {
      // CLICK's sibling. Hover state drives the tips and the mascot's advice,
      // and none of that could be exercised without a way to put the pointer
      // somewhere -- a test that cannot move the mouse cannot test a tooltip.
      if (parts.size() < 3) {
        failRemoteCommand("HOVER: expected x y");
        return;
      }
      try {
        // BOTH halves, exactly as SDL_EVENT_MOUSE_MOTION does them: the event
        // handler sets mouseX_/mouseY_ and THEN calls handleMouseMotion, which
        // only deals with drags. Calling the handler alone moved nothing, so
        // every hover reported "no tip" while looking like it had worked.
        mouseX_ = std::stoi(parts[1]);
        mouseY_ = std::stoi(parts[2]);
        handleMouseMotion(mouseX_, mouseY_);
        // HOVER x y WHEEL <n>: and turn the wheel there, through the same
        // handler a real wheel reaches (negative is down). A scripted check
        // can then scroll to a control the way an operator would, rather than
        // trusting --settings-scroll, which is clamped by the first frame.
        if (parts.size() >= 5 && toUpper(parts[3]) == "WHEEL") {
          handleMouseWheel(std::stoi(parts[4]));
        }
        remoteCommandDetail_ = "hover " + parts[1] + "," + parts[2]
          + (hoverTipLast_.empty() ? std::string(" [no tip]")
                                   : (" [" + hoverTipLast_ + "]"));
      } catch (...) {
        failRemoteCommand("HOVER: expected two numbers");
      }
      return;
    }
    if (command == "MESH" || command == "MESH3D") {
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("MESH: no cue selected");
        return;
      }
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
      auto number = [&](int at, float lo, float hi, float& into) {
        if (parts.size() <= static_cast<std::size_t>(at)) return false;
        try {
          into = std::clamp(deckboy::core::utils::finiteStof(parts[at]), lo, hi);
          return true;
        } catch (...) { return false; }
      };
      if (sub == "STATUS") {
        std::ostringstream s;
        s << (cue->meshEnabled ? "on" : "off")
          << " height=" << cue->meshHeight
          << " tilt=" << cue->meshTiltX
          << " yaw=" << cue->meshTiltY
          << " spin=" << cue->meshSpin
          << " grid=" << cue->meshGrid;
        remoteCommandDetail_ = s.str();
        return;
      }
      if (sub == "ON" || sub == "OFF" || sub == "TOGGLE") {
        cue->meshEnabled = (sub == "TOGGLE") ? !cue->meshEnabled : (sub == "ON");
        markProjectDirty();
        triggerToast(cue->meshEnabled ? "mesh on" : "mesh off");
        return;
      }
      if (sub == "HEIGHT" && number(2, 0.0f, 1.0f, cue->meshHeight)) {
        markProjectDirty();
        return;
      }
      if (sub == "TILT" && number(2, -1.0f, 1.0f, cue->meshTiltX)) {
        markProjectDirty();
        return;
      }
      if (sub == "YAW" && number(2, -1.0f, 1.0f, cue->meshTiltY)) {
        markProjectDirty();
        return;
      }
      if (sub == "SPIN" && number(2, 0.0f, 1.0f, cue->meshSpin)) {
        markProjectDirty();
        return;
      }
      if (sub == "GRID" && parts.size() > 2) {
        try {
          cue->meshGrid = std::clamp(std::stoi(parts[2]), 8, 160);
          markProjectDirty();
          return;
        } catch (...) {}
      }
      failRemoteCommand("MESH: expected on|off|toggle|height|tilt|yaw|spin|grid");
      return;
    }
    if (command == "AUDIOVIS" || command == "AUDIOVISUAL") {
      Cue* cue = selectedCueMutable();
      if (!cue || cue->kind != CueKind::Audio) {
        failRemoteCommand("no audio cue selected");
        return;
      }
      if (parts.size() < 2) {
        remoteCommandDetail_ = audioVisualToken(cue->audioVisual);
        return;
      }
      const std::string want = toLower(parts[1]);
      // parseAudioVisualToken falls back to waveform for anything it does not
      // know, which is right when READING A SHOW FILE and wrong here: a surface
      // sending a misspelled mode must be told, not quietly given the default.
      if (want != audioVisualToken(AudioVisual::Waveform) &&
          parseAudioVisualToken(want) == AudioVisual::Waveform) {
        failRemoteCommand("expected waveform|scope|lissajous|spectrum|level|cover");
        return;
      }
      const AudioVisual mode = parseAudioVisualToken(want);
      bool any = forEachFocusedSelectedCueMutable([&](Cue& each, int) {
        if (each.kind == CueKind::Audio) {
          each.audioVisual = mode;
        }
      });
      if (!any) {
        failRemoteCommand("no audio cue selected");
        return;
      }
      markProjectDirty();
      triggerToast("audio visual: " + audioVisualLabel(mode));
      return;
    }
    // TWO VERBS WERE CALLED "OVERLAY" AND THE FIRST ONE WON.
    //
    // This is the time-code overlay toggle. Further down there is a second
    // `command == "OVERLAY"` for the cue overlay bin -- PUSH, POP, CLEAR --
    // and it was unreachable: every OVERLAY message stopped here. Worse than
    // dead, it was WRONG. "OVERLAY PUSH 3" is not a toggle word, so it fell
    // into the no-argument branch and flipped the timecode burn-in on air,
    // answering OK for a cue overlay it never pushed.
    //
    // This one now claims only what is its own -- a bare OVERLAY, or one
    // followed by a toggle word -- and anything else falls through to the
    // cue overlay handler that was always meant to have it.
    // ONE BRANCH FOR ONE VERB.
    //
    // OVERLAY used to be tested twice at the top level: this timecode
    // burn-in toggle, and a second branch for the cue overlay bin. The
    // first won, so PUSH/POP/CLEAR were unreachable -- and "OVERLAY PUSH 3"
    // is not a toggle word, so it fell into the no-argument branch and
    // flipped the burn-in on air while answering OK.
    //
    // Both live here now, so there is no order to get wrong.
    if (command == "OVERLAY" || command == "TIMEOVERLAY") {
      const std::string overlaySub =
        (command == "OVERLAY" && parts.size() > 1) ? toUpper(parts[1]) : std::string();
      if (overlaySub == "PUSH" || overlaySub == "POP" || overlaySub == "CLEAR") {
        std::string sub = toUpper(parts[1]);
        if (sub == "CLEAR") { clearOverlay(); return; }
        if (sub == "POP")   { popOverlay();   return; }
        if (sub == "PUSH") {
          if (parts.size() < 3) {
            failRemoteCommand("PUSH expects a cue number");
            return;
          }
          int idx = 0;
          try {
            idx = std::stoi(parts[2]) - 1;  // 1-based
          } catch (...) {
            failRemoteCommand("PUSH expects a cue number, got \""
                              + parts[2] + "\"");
            return;
          }
          Deck& deck = focusedDeckMutable();
          if (idx < 0 || idx >= static_cast<int>(deck.cues.size())) {
            failRemoteCommand("no cue " + parts[2] + " to push");
            return;
          }
          auto& ov = deck.overlayActiveIndices;
          if (std::find(ov.begin(), ov.end(), idx) != ov.end()) {
            // Not a failure -- it is already up. Said out loud so a surface is
            // not left wondering whether the press registered.
            remoteCommandDetail_ = deck.cues[idx].name + " is already an overlay";
            return;
          }
          if (ov.size() >= 4) ov.erase(ov.begin());
          ov.push_back(idx);
          triggerToast("overlay pushed: " + deck.cues[idx].name);
          markProjectDirty();
          return;
        }
        return;
        return;
      }
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        toggleTimeOverlayEnabled();
      } else {
        setTimeOverlayEnabled(*state);
      }
      return;
    }
    if (command == "SFX") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        toggleUiSounds();
      } else if (*state != project_.uiSoundsEnabled) {
        project_.uiSoundsEnabled = *state && uiAudioStream_ != nullptr;
        if (project_.uiSoundsEnabled) {
          playUiSound(UiSoundEffect::Toggle);
        }
        triggerToast(project_.uiSoundsEnabled ? "little bloops on" : "little bloops off");
        markProjectDirty();
      }
      return;
    }
    if (command == "ANIM" || command == "ANIMATION") {
      toggleUiTransitions();
      return;
    }
    if (command == "DELETE") {
      // DELETE ANSWERS HONESTLY. Deleting a cue that is on air asks for a
      // second DELETE to confirm, and activeIndex never clears on a stop --
      // so a cue that has ever been taken keeps asking. Replying OK to a
      // delete that did not happen makes that indistinguishable from one that
      // did, which is the exact failure `failRemoteCommand` exists for.
      const int deckIndex = project_.focusedDeckIndex;
      const std::size_t before =
        deckIndex >= 0 && deckIndex < static_cast<int>(project_.decks.size())
          ? project_.decks[deckIndex].cues.size() : 0;
      deleteSelected();
      const std::size_t after =
        deckIndex >= 0 && deckIndex < static_cast<int>(project_.decks.size())
          ? project_.decks[deckIndex].cues.size() : 0;
      if (after == before) {
        failRemoteCommand("DELETE: nothing deleted - send DELETE again to "
                          "confirm a cue that is on air");
        return;
      }
      remoteCommandDetail_ = "deleted " + std::to_string(before - after) + " cue(s)";
      return;
    }
    if (command == "LOOP") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        toggleSelectedLoop();
      } else {
        setSelectedLoop(*state);
      }
      return;
    }
    if (command == "LOCKSCREEN") {
      // LOCKSCREEN [on|off]: the selected cue plays at the screen's rate when
      // it is within 0.2% of it (Cue::lockToScreen). No word toggles.
      const Cue* cue = selectedCuePtr();
      if (!cue) {
        failRemoteCommand("lockscreen: no cue selected");
        return;
      }
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      setSelectedLockToScreen(state ? *state : !cue->lockToScreen);
      return;
    }
    if (command == "HOLD" || command == "HOLDLAST" || command == "PAUSEEND" || command == "PAUSEATEND") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        toggleSelectedPauseOnLastFrame();
      } else {
        setSelectedPauseOnLastFrame(*state);
      }
      return;
    }
    if (command == "PAUSEBEGIN" || command == "PAUSEATBEGIN" || command == "PAUSESTART") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        toggleSelectedPauseAtBeginning();
      } else {
        setSelectedPauseAtBeginning(*state);
      }
      return;
    }
    if (command == "CUEAUDIO" || command == "AUDIOCUE" || command == "AUDIOENABLED") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        toggleSelectedAudioEnabled();
      } else {
        setSelectedAudioEnabled(*state);
      }
      return;
    }
    if (command == "NEXTTRANS" || command == "TRANSITIONTONEXT" || command == "CUEXNEXT") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        toggleSelectedTransitionToNext();
      } else {
        setSelectedTransitionToNext(*state);
      }
      return;
    }
    if (command == "CUEGOTO" || command == "GOTOTARGET") {
      if (parts.size() <= 1) {
        Cue* cue = selectedCueMutable();
        if (!cue) {
          return;
        }
        triggerToast(cue->gotoTarget.empty() ? "goto target: none" : ("goto target: " + cue->gotoTarget));
      } else {
        setSelectedGotoTarget(joinParts(parts, 1));
      }
      return;
    }
    if (command == "CUEIDSHORT" || command == "SHORTID" || command == "CUESHORTID") {
      Cue* cue = selectedCueMutable();
      if (!cue) {
        return;
      }
      if (parts.size() <= 1) {
        triggerToast("cue id: " + (cue->cueId.empty() ? std::string("(none)") : cue->cueId));
        // The answer goes to the CALLER as well as the screen: a query
        // whose reply is a bare OK has not answered.
        remoteCommandDetail_ = "cue id: " + (cue->cueId.empty() ? std::string("(none)") : cue->cueId);
      } else {
        std::string cueIdShort = normalizeCueIdShort(parts[1]);
        forEachFocusedSelectedCueMutable([&](Cue& each, int) {
          each.cueId = cueIdShort;
        });
        triggerToast("cue id: " + (cueIdShort.empty() ? std::string("(none)") : cueIdShort));
        markProjectDirty();
      }
      return;
    }
    if (command == "FADEIN") {
      auto value = parseNumber(1);
      if (value) {
        setSelectedFade(true, *value);
      }
      return;
    }
    if (command == "FADEOUT") {
      auto value = parseNumber(1);
      if (value) {
        setSelectedFade(false, *value);
      }
      return;
    }
    if (command == "AUTONEXT" || command == "AUTOADVANCE") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        toggleAutoAdvance();
      } else {
        setAutoAdvance(*state);
      }
      return;
    }
    if (command == "PLAYLISTLOOP") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        togglePlaylistLoop();
      } else {
        setPlaylistLoop(*state);
      }
      return;
    }
    if (command == "PLAYLISTOPACITY" || command == "DECKOPACITY" || command == "DECKDIM") {
      if (parts.size() <= 1) {
        // A QUERY ANSWERS THE CALLER. This toasted the number onto the screen
        // and sent back a bare OK, so the one thing a remote asking "what is
        // the opacity" wanted was the one thing it could not have.
        int pct = static_cast<int>(std::lround(std::clamp(focusedDeck().playlistOpacity, 0.0f, 1.0f) * 100.0f));
        triggerToast("deck opacity: " + std::to_string(pct) + "%");
        remoteCommandDetail_ = std::to_string(pct) + "%";
        return;
      }
      std::string value = toUpper(parts[1]);
      if (value == "UP" || value == "+" || value == "INC") {
        setFocusedDeckPlaylistOpacity(focusedDeck().playlistOpacity + 0.05f, true);
        return;
      }
      if (value == "DOWN" || value == "-" || value == "DEC") {
        setFocusedDeckPlaylistOpacity(focusedDeck().playlistOpacity - 0.05f, true);
        return;
      }
      if (value == "ON" || value == "100") {
        setFocusedDeckPlaylistOpacity(1.0f, true);
        return;
      }
      if (value == "OFF" || value == "0") {
        setFocusedDeckPlaylistOpacity(0.0f, true);
        return;
      }
      if (auto parsed = parseNumber(1); parsed) {
        double normalized = *parsed > 1.0 ? *parsed / 100.0 : *parsed;
        setFocusedDeckPlaylistOpacity(static_cast<float>(normalized), true);
      }
      return;
    }
    if (command == "PLAYLISTAUTOFADE" || command == "DECKAUTOFADE") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        toggleFocusedDeckPlaylistAutoFade();
      } else {
        setFocusedDeckPlaylistAutoFade(*state);
      }
      return;
    }
    if (command == "PLAYLISTFADE" || command == "DECKFADE") {
      if (parts.size() <= 1) {
        setFocusedDeckPlaylistFadeSeconds(focusedDeck().playlistFadeSeconds);
        return;
      }
      if (auto parsed = parseNumber(1); parsed) {
        setFocusedDeckPlaylistFadeSeconds(*parsed);
      }
      return;
    }
    if (command == "SHUFFLE") {
      auto state = parseToggleWord(1);
      if (toggleWordIsBad(1)) return;
      if (!state) {
        toggleShuffle();
      } else {
        Deck& deck = focusedDeckMutable();
        if (deck.shuffle != *state) {
          deck.shuffle = *state;
          triggerToast(deck.shuffle ? "shuffle on" : "shuffle off");
          markProjectDirty();
        }
      }
      return;
    }
    if (command == "ENDACTION") {
      // Only a cue that plays for a length has an end action
      // (cueKindHasEndAction). On anything else this answered OK and changed
      // nothing, and a word it did not know quietly meant INHERIT.
      // ENDACTION GOTO <cue> sets the goto target with it.
      const std::string endWord = parts.size() >= 2 ? toUpper(parts[1]) : std::string();
      if (!endWord.empty() && endWord != "INHERIT" && endWord != "STOP" && endWord != "LOOP" &&
          endWord != "HOLD" && endWord != "NEXT" && endWord != "GOTO") {
        failRemoteCommand("ENDACTION: expected INHERIT, STOP, LOOP, HOLD, NEXT or GOTO");
        return;
      }
      if (!firstFocusedSelectedCueMutable([](const Cue& each) { return cueKindHasEndAction(each.kind); })) {
        failRemoteCommand(selectedCueMutable() ? "ENDACTION: this kind of cue has no end action"
                                               : "ENDACTION: select a cue first");
        return;
      }
      if (endWord.empty()) {
        cycleSelectedEndAction();
      } else {
        setSelectedEndAction(parseCueEndAction(toLower(endWord)));
        if (endWord == "GOTO" && parts.size() >= 3) {
          setSelectedGotoTarget(joinParts(parts, 2));
        }
      }
      return;
    }
    // STILL: the frame the selected video cue is on, as a PNG in Stills/
    // beside the show and an image cue after the video. The picture is made
    // in the background; the cue arrives when it is written.
    if (command == "STILL") {
      const int deckIdx = project_.focusedDeckIndex;
      const int cueIdx = (deckIdx >= 0 && deckIdx < static_cast<int>(project_.decks.size()))
                           ? project_.decks[deckIdx].selectedIndex
                           : -1;
      std::string why;
      if (cueIdx < 0) {
        failRemoteCommand("STILL: select a video cue first");
        return;
      }
      const auto src = stillSourceFor(deckIdx, cueIdx, why);
      if (!src || !makeStillOfCueFrame(deckIdx, cueIdx, why)) {
        failRemoteCommand("STILL: " + why);
        return;
      }
      char at[32];
      std::snprintf(at, sizeof(at), "%.3f", src->seconds);
      remoteCommandDetail_ = std::string("still at ") + at + " s (" +
                             (src->fromPlayhead ? "the playhead" : "where a take opens") + ")";
      return;
    }
    // FILL: the selected Colour cue (pattern "colour-fill"). STATUS; HUE
    // <0-360>, SATURATION or BRIGHTNESS <0-100>; or SET <colour>, a hex, three
    // numbers or a name as the colour picker takes them. (COLOR is the cue's
    // tag in the list, so this is not COLOUR.)
    if (command == "FILL") {
      Cue* cue = selectedCueMutable();
      if (!cue || !cueIsColourFill(*cue)) {
        failRemoteCommand("FILL: select a Colour cue first");
        return;
      }
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "STATUS";
      if (sub == "STATUS" && parts.size() <= 2) {
        std::ostringstream status;
        status << "fill hue=" << std::lround(cue->colourFill.hue)
               << " saturation=" << std::lround(cue->colourFill.saturation * 100.0)
               << " brightness=" << std::lround(cue->colourFill.brightness * 100.0)
               << " rgb=" << hexOfColour(colourFillRgb(cue->colourFill));
        remoteCommandDetail_ = status.str();
        return;
      }
      if (sub == "SET") {
        std::string wanted;
        for (std::size_t i = 2; i < parts.size(); ++i) wanted += (i > 2 ? " " : "") + parts[i];
        const auto match = deckboy::colours::findColour(wanted, colourLibraries_);
        if (wanted.empty() || !match) {
          failRemoteCommand("FILL SET: no colour called \"" + wanted + "\" (a hex, three numbers or a name)");
          return;
        }
        pushUndoSnapshot();
        forEachFocusedSelectedCueMutable([&](Cue& each, int) {
          if (cueIsColourFill(each)) setColourFillFromRgb(each.colourFill, match->rgb);
        });
        remoteCommandDetail_ = "fill " + hexOfColour(match->rgb);
        markProjectDirty();
        return;
      }
      auto fillId = [](const std::string& name) {
        return name == "HUE" ? NumericParam::ColourHue
             : name == "SATURATION" || name == "SAT" ? NumericParam::ColourSaturation
             : name == "BRIGHTNESS" ? NumericParam::ColourBrightness : NumericParam::None;
      };
      // FILL LFO <HUE|SATURATION|BRIGHTNESS> <ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC|BEATS> [value]
      if (sub == "LFO") {
        const NumericParam lfoId = parts.size() > 2 ? fillId(toUpper(parts[2])) : NumericParam::None;
        deckboy::effects::ParamLfo* lfo = lfoId == NumericParam::None ? nullptr : deckboy::params::paramLfoFor(*cue, lfoId);
        if (!lfo) {
          failRemoteCommand("FILL LFO <HUE|SATURATION|BRIGHTNESS> <ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC|BEATS> [value]");
          return;
        }
        if (setLfoFromRemote(*lfo, parts, 3, "FILL LFO")) {
          markProjectDirty();
          remoteCommandDetail_ = toLower(parts[2]) + (lfo->on ? " moving" : " still");
        }
        return;
      }
      const NumericParam id = fillId(sub);
      const NumericParamSpec* spec = numericParamSpec(id);
      const auto value = parseNumber(2);
      if (parts.size() != 3 || !spec || !value || !std::isfinite(*value) || *value < spec->lo || *value > spec->hi) {
        failRemoteCommand("FILL: STATUS | HUE <0-360> | SATURATION <0-100> | BRIGHTNESS <0-100> | SET <colour>");
        return;
      }
      forEachFocusedSelectedCueMutable([&](Cue& each, int) {
        double ignored = 0.0;
        if (readNumericParam(each, id, ignored)) writeNumericParam(each, id, *value);
      });
      markProjectDirty();
      return;
    }
    // SUTEKH: the selected Sutekh Time Tunneller. STATUS; MACHINES (the list);
    // MACHINE / FROM / TO by number (1-29), year or name; a control and a
    // value in the units the inspector shows; BOUNCE ON|OFF; DETAIL; or
    // LFO <control> <ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC ...>.
    if (command == "SUTEKH") {
      static const char* kUsage =
        "STATUS | MACHINES | MACHINE|FROM|TO <1-29|year|name> | "
        "TRAVEL|LINGER|GLIDE|SPEED|SCALE|COLOUR|FEEDBACK|LISTENS|BRIGHT <0-100> | BOUNCE ON|OFF | "
        "DETAIL <0-2|coarse|normal|fine> | LFO <control> ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC [value] | "
        "SET <machine> <control> <0-100> | LFO <machine> <control> ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC [value] | "
        "RESET <machine|ALL> | KNOBS <machine>";
      const auto& machines = deckboy::sutekh::stations();
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "STATUS";
      if (sub == "MACHINES") {
        std::ostringstream list;
        for (std::size_t i = 0; i < machines.size(); ++i) {
          list << (i ? "\n" : "") << (i + 1) << ' ' << machines[i].year << ' ' << machines[i].name;
        }
        remoteCommandDetail_ = list.str();
        return;
      }
      Cue* cue = selectedCueMutable();
      if (!cue || cue->kind != CueKind::Pattern || normalizePatternTypeId(cue->path) != "sutekh") {
        failRemoteCommand("select a Sutekh Time Tunneller cue first");
        return;
      }
      auto controlId = [](const std::string& name) {
        return name == "MACHINE" ? NumericParam::SutekhMachine
             : name == "TRAVEL" ? NumericParam::SutekhTravel
             : name == "LINGER" ? NumericParam::SutekhLinger
             : name == "GLIDE" ? NumericParam::SutekhGlide
             : name == "FROM" ? NumericParam::SutekhFrom
             : name == "TO" ? NumericParam::SutekhTo
             : name == "BOUNCE" ? NumericParam::SutekhBounce
             : name == "SPEED" ? NumericParam::SutekhSpeed
             : name == "SCALE" ? NumericParam::SutekhScale
             : name == "COLOUR" || name == "COLOR" ? NumericParam::SutekhColour
             : name == "FEEDBACK" ? NumericParam::SutekhFeedback
             : name == "LISTENS" ? NumericParam::SutekhListens
             : name == "BRIGHT" || name == "BRIGHTNESS" ? NumericParam::SutekhBright
             : name == "DETAIL" ? NumericParam::SutekhDetail : NumericParam::None;
      };
      if (sub == "STATUS" && parts.size() <= 2) {
        const SutekhSettings& t = cue->sutekh;
        auto named = [&](int i) {
          i = std::clamp(i, 0, static_cast<int>(machines.size()) - 1);
          return std::to_string(machines[static_cast<std::size_t>(i)].year) + " " + machines[static_cast<std::size_t>(i)].name;
        };
        std::ostringstream status;
        status << "sutekh machine=" << (t.machine + 1.0) << " (" << named(static_cast<int>(std::lround(t.machine)))
               << ") travel=" << std::lround(t.travel * 100) << " linger=" << std::lround(t.linger * 100)
               << " glide=" << std::lround(t.glide * 100) << " from=" << (t.from + 1) << " to=" << (t.to + 1)
               << " bounce=" << (t.bounce ? "on" : "off") << " speed=" << std::lround(t.speed * 100)
               << " scale=" << std::lround(t.scale * 100) << " colour=" << std::lround(t.colour * 100)
               << " feedback=" << std::lround(t.feedback * 100) << " listens=" << std::lround(t.listens * 100)
               << " bright=" << std::lround(t.bright * 100) << " detail=" << t.detail;
        // Where it is now (travelling or gliding), once a picture of it was drawn.
        const double nowAt = MediaEngine::sutekhPositionNow(cue->id);
        // The nearer of the two machines it is between (a route goes between any two).
        int legA = 0, legB = 0;
        double legW = 0.0;
        if (nowAt >= 0.0 && MediaEngine::sutekhLegNow(cue->id, legA, legB, legW)) {
          status << " now=" << (nowAt + 1.0) << " (" << named(legW < 0.5 ? legA : legB) << ")";
        }
        remoteCommandDetail_ = status.str();
        return;
      }
      // EACH MACHINE'S OWN CONTROLS. SET <machine> <control> <0-100> (50 as
      // built), RESET <machine|ALL>, KNOBS <machine>. The machine by number,
      // year or name; the control by its name as the inspector shows it,
      // spaces and case not counting (SUTEKH KNOBS lists them).
      // LFO <machine> <control> <verb> [value] moves one machine's own control.
      // A word the global LFO knows (MACHINE, TRAVEL, ...) stays the global one.
      const bool machineLfo = sub == "LFO" && parts.size() > 3 && controlId(toUpper(parts[2])) == NumericParam::None;
      if (sub == "SET" || sub == "RESET" || sub == "KNOBS" || machineLfo) {
        auto squashed = [](const std::string& text) {
          std::string out;
          for (char ch : text) if (std::isalnum(static_cast<unsigned char>(ch))) out += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
          return out;
        };
        auto machineOf = [&](const std::string& arg) -> int {
          char* end = nullptr;
          const double d = deckboy::core::utils::finiteStrtod(arg.c_str(), &end);
          if (!arg.empty() && end && *end == '\0' && std::isfinite(d) && std::floor(d) == d) {
            if (d >= 1 && d <= static_cast<double>(machines.size())) return static_cast<int>(d) - 1;
            for (std::size_t i = 0; i < machines.size(); ++i) if (machines[i].year == static_cast<int>(d)) return static_cast<int>(i);
            return -1;
          }
          const std::string want = squashed(arg);
          for (std::size_t i = 0; i < machines.size() && !want.empty(); ++i) {
            if (squashed(machines[i].name).rfind(want, 0) == 0) return static_cast<int>(i);
          }
          return -1;
        };
        if (machineLfo) {
          const int m = machineOf(parts[2]);
          if (m < 0) {
            failRemoteCommand("LFO <machine> <control> ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC|BEATS|AMOUNT [value] "
                              "(a machine by 1-29, year or name; SUTEKH MACHINES lists them)");
            return;
          }
          // The control's name runs up to the first word the oscillator takes.
          static const char* const kLfoWords[] = {"ON", "OFF", "SYNC", "SHAPE", "AMOUNT", "ZONE", "CHANNEL",
                                                  "CC", "LISTEN", "RATE", "DEPTH", "PHASE", "BEATS"};
          std::size_t verbAt = 0;
          for (std::size_t i = 4; i < parts.size() && verbAt == 0; ++i) {
            const std::string word = toUpper(parts[i]);
            for (const char* w : kLfoWords) {
              if (word == w) { verbAt = i; break; }
            }
          }
          if (verbAt == 0) {
            failRemoteCommand("LFO " + parts[2] + " <control> ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC|BEATS|AMOUNT [value]");
            return;
          }
          const std::string named = joinParts(std::vector<std::string>(parts.begin(), parts.begin() + static_cast<std::ptrdiff_t>(verbAt)), 3);
          const std::string control = squashed(named);
          int field = -1;
          for (int f = 0; f < deckboy::sutekh::kRecipeFields && field < 0; ++f) {
            if (squashed(deckboy::sutekh::knobLabel(f)) == control) field = f;
          }
          if (field < 0) {
            failRemoteCommand("LFO: no control called " + named + " (SUTEKH KNOBS " + parts[2] + " lists them)");
            return;
          }
          const NumericParam knob = deckboy::params::sutekhKnobParam(m, field);
          deckboy::effects::ParamLfo* lfo = deckboy::params::paramLfoFor(*cue, knob);
          if (!lfo) {
            failRemoteCommand("LFO: this cue cannot move " + named);
            return;
          }
          if (setLfoFromRemote(*lfo, parts, verbAt, "SUTEKH LFO")) {
            // Every selected Tunneller moves the same way, as SET does.
            const deckboy::effects::ParamLfo set = *lfo;
            forEachFocusedSelectedCueMutable([&](Cue& each, int) {
              if (&each == cue || !deckboy::params::isSutekhCue(each)) return;
              if (deckboy::effects::ParamLfo* other = deckboy::params::paramLfoFor(each, knob)) *other = set;
            });
            markProjectDirty();
            remoteCommandDetail_ = std::string(machines[static_cast<std::size_t>(m)].name) + " " +
                                   deckboy::sutekh::knobLabel(field) + (lfo->on ? " moving" : " still");
          }
          return;
        }
        if (sub == "RESET" && parts.size() == 3 && toUpper(parts[2]) == "ALL") {
          forEachFocusedSelectedCueMutable([&](Cue& each, int) {
            if (deckboy::params::isSutekhCue(each)) each.sutekh.tweak.clear();
          });
          markProjectDirty();
          remoteCommandDetail_ = "every machine as built";
          return;
        }
        const int m = parts.size() > 2 ? machineOf(parts[2]) : -1;
        if (m < 0 || (sub == "SET" && parts.size() < 5) || (sub != "SET" && parts.size() != 3)) {
          failRemoteCommand("SET <machine> <control> <0-100> | RESET <machine|ALL> | KNOBS <machine> "
                            "(a machine by 1-29, year or name; SUTEKH MACHINES lists them)");
          return;
        }
        if (sub == "RESET") {
          forEachFocusedSelectedCueMutable([&](Cue& each, int) { deckboy::params::resetSutekhMachine(each, m); });
          markProjectDirty();
          remoteCommandDetail_ = std::string(machines[static_cast<std::size_t>(m)].name) + " as built";
          return;
        }
        if (sub == "KNOBS") {
          std::ostringstream list;
          const auto& mine = deckboy::sutekh::shortSet(m);
          for (int f : deckboy::sutekh::machineFields(m)) {
            double v = 50.0;
            readNumericParam(*cue, deckboy::params::sutekhKnobParam(m, f), v);
            const bool inShort = std::find(mine.begin(), mine.end(), f) != mine.end();
            list << (list.tellp() > 0 ? "\n" : "") << deckboy::sutekh::knobLabel(f) << '=' << std::lround(v)
                 << (inShort ? " (short set)" : "");
          }
          remoteCommandDetail_ = list.str();
          return;
        }
        const std::string control = squashed(joinParts(std::vector<std::string>(parts.begin(), parts.end() - 1), 3));
        int field = -1;
        for (int f = 0; f < deckboy::sutekh::kRecipeFields && field < 0; ++f) {
          if (squashed(deckboy::sutekh::knobLabel(f)) == control) field = f;
        }
        if (field < 0) {
          failRemoteCommand("SET: no control called " + joinParts(std::vector<std::string>(parts.begin(), parts.end() - 1), 3) +
                            " (SUTEKH KNOBS " + parts[2] + " lists them)");
          return;
        }
        char* end = nullptr;
        const double v = deckboy::core::utils::finiteStrtod(parts.back().c_str(), &end);
        if (parts.back().empty() || !end || *end != '\0' || !std::isfinite(v) || v < 0.0 || v > 100.0) {
          failRemoteCommand("SET: a value 0-100, 50 being the machine as built");
          return;
        }
        const NumericParam knob = deckboy::params::sutekhKnobParam(m, field);
        forEachFocusedSelectedCueMutable([&](Cue& each, int) { writeNumericParam(each, knob, v); });
        markProjectDirty();
        remoteCommandDetail_ = std::string(machines[static_cast<std::size_t>(m)].name) + " " +
                               deckboy::sutekh::knobLabel(field) + "=" + std::to_string(std::lround(v));
        return;
      }
      if (sub == "LFO") {
        const NumericParam lfoId = parts.size() > 2 ? controlId(toUpper(parts[2])) : NumericParam::None;
        const NumericParamSpec* lfoSpec = numericParamSpec(lfoId);
        deckboy::effects::ParamLfo* lfo = (lfoSpec && !lfoSpec->integral) ? deckboy::params::paramLfoFor(*cue, lfoId) : nullptr;
        if (!lfo) {
          failRemoteCommand("LFO <MACHINE|TRAVEL|LINGER|GLIDE|SPEED|SCALE|COLOUR|FEEDBACK|LISTENS|BRIGHT> "
                            "<ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC|BEATS> [value]");
          return;
        }
        if (setLfoFromRemote(*lfo, parts, 3, "SUTEKH LFO")) {
          markProjectDirty();
          remoteCommandDetail_ = toLower(parts[2]) + (lfo->on ? " moving" : " still");
        }
        return;
      }
      const NumericParam id = controlId(sub);
      const NumericParamSpec* spec = numericParamSpec(id);
      if (!spec || parts.size() < 3) {
        failRemoteCommand(kUsage);
        return;
      }
      const std::string arg = joinParts(parts, 2);
      std::optional<double> value;
      if (id == NumericParam::SutekhMachine || id == NumericParam::SutekhFrom || id == NumericParam::SutekhTo) {
        // A machine by its number, its year (the first machine of that year)
        // or its name (spaces and case do not matter).
        auto squash = [](std::string text) {
          std::string out;
          for (char ch : text) if (std::isalnum(static_cast<unsigned char>(ch))) out += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
          return out;
        };
        // A name is not a number: read it here, not with parseNumber, which
        // reports anything else as a fault of its own.
        std::optional<double> n;
        {
          char* end = nullptr;
          const double d = deckboy::core::utils::finiteStrtod(arg.c_str(), &end);
          if (!arg.empty() && end && *end == '\0') n = d;
        }
        if (n && std::isfinite(*n) && *n >= 1000) {
          for (std::size_t i = 0; i < machines.size(); ++i) {
            if (machines[i].year == static_cast<int>(*n) && std::floor(*n) == *n) { value = static_cast<double>(i + 1); break; }
          }
          if (!value) {
            failRemoteCommand(sub + ": no machine from " + arg + " (SUTEKH MACHINES lists them)");
            return;
          }
        } else if (n) {
          value = n;
        } else {
          const std::string want = squash(arg);
          for (std::size_t i = 0; i < machines.size() && !want.empty(); ++i) {
            if (squash(machines[i].name).rfind(want, 0) == 0) { value = static_cast<double>(i + 1); break; }
          }
          if (!value) {
            failRemoteCommand(sub + ": no machine called " + arg + " (SUTEKH MACHINES lists them)");
            return;
          }
        }
      } else if (id == NumericParam::SutekhBounce) {
        const std::string word = toUpper(arg);
        if (word == "ON" || word == "1") value = 1.0;
        else if (word == "OFF" || word == "0") value = 0.0;
      } else if (id == NumericParam::SutekhDetail) {
        const std::string word = toLower(arg);
        if (word == "coarse") value = 0.0;
        else if (word == "normal") value = 1.0;
        else if (word == "fine") value = 2.0;
        else value = parseNumber(2);
      } else {
        value = parseNumber(2);
      }
      if (!value || !std::isfinite(*value) || *value < spec->lo || *value > spec->hi ||
          (spec->integral && std::floor(*value) != *value)) {
        failRemoteCommand(sub + ": " + spec->hint);
        return;
      }
      forEachFocusedSelectedCueMutable([&](Cue& each, int) {
        double ignored = 0.0;
        if (readNumericParam(each, id, ignored)) writeNumericParam(each, id, *value);
      });
      markProjectDirty();
      return;
    }
    // NEONDRIFT: the selected Neon Drift. STATUS; a control and a value in
    // the units the inspector shows; VIEW FLAT|360; DETAIL; or
    // LFO <control> <ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC ...>.
    if (command == "NEONDRIFT") {
      static const char* kUsage =
        "STATUS | VIEW FLAT|360 | SPEED|DENSITY|SIZE|SPIN|RIBBONS|WIND|BANK|GLOW|LENS|COLOUR|BRIGHT <0-100> | "
        "LOOK <0-360> | DETAIL <0-2|coarse|normal|fine> | RASTER DETAIL|NATIVE | LFO <control> ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC [value] | "
        "PALETTE <club|ice|sunset|acid|mono|candy|yours> | PAINT <1-7> <colour> | "
        "OBJECTS <everything|shapes|lights|toys|yours> | MIX <kind> <0-100> | "
        "PICTUREON <panels|screens|lanterns|ribbons> | PICTURE <file|NONE> | LOGO <file|NONE> | "
        "MODEL ADD <file> | MODEL OFF | MODEL CLEAR";
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "STATUS";
      Cue* cue = selectedCueMutable();
      if (!cue || cue->kind != CueKind::Pattern || normalizePatternTypeId(cue->path) != "neondrift") {
        failRemoteCommand("select a Neon Drift cue first");
        return;
      }
      auto controlId = [](const std::string& name) {
        return name == "VIEW" ? NumericParam::NeonView
             : name == "SPEED" ? NumericParam::NeonSpeed
             : name == "DENSITY" ? NumericParam::NeonDensity
             : name == "SIZE" ? NumericParam::NeonSize
             : name == "SPIN" ? NumericParam::NeonSpin
             : name == "RIBBONS" ? NumericParam::NeonRibbons
             : name == "WIND" ? NumericParam::NeonWind
             : name == "LOOK" ? NumericParam::NeonLook
             : name == "BANK" || name == "ROLL" ? NumericParam::NeonRoll
             : name == "GLOW" ? NumericParam::NeonGlow
             : name == "LENS" || name == "FOV" ? NumericParam::NeonFov
             : name == "COLOUR" || name == "COLOR" ? NumericParam::NeonColour
             : name == "BRIGHT" || name == "BRIGHTNESS" ? NumericParam::NeonBright
             : name == "DETAIL" ? NumericParam::NeonDetail
             : name == "RASTER" ? NumericParam::NeonRaster : NumericParam::None;
      };
      if (sub == "STATUS" && parts.size() <= 2) {
        const NeonDriftSettings& n = cue->neonDrift;
        std::ostringstream status;
        status << "neondrift view=" << neonDriftViewName(n.view) << " speed=" << std::lround(n.speed * 100)
               << " density=" << std::lround(n.density * 100) << " size=" << std::lround(n.size * 100)
               << " spin=" << std::lround(n.spin * 100) << " ribbons=" << std::lround(n.ribbons * 100)
               << " wind=" << std::lround(n.wind * 100) << " look=" << std::lround(n.look * 360)
               << " bank=" << std::lround(n.roll * 100) << " glow=" << std::lround(n.glow * 100)
               << " lens=" << std::lround(n.fov * 100) << " colour=" << std::lround(n.colour * 100)
               << " bright=" << std::lround(n.bright * 100) << " detail=" << n.detail
               << " raster=" << (n.nativeRaster ? "native" : "detail")
               << " palette=" << neonDriftPaletteName(n.palette) << " objects=" << neonDriftObjectsName(n.objects)
               << " pictureon=" << (n.pictureOn == 0 ? "panels" : neonDriftPictureOnName(n.pictureOn) + 2)
               << " picture=" << (n.picture.empty() ? 0 : 1) << " logo=" << (n.logo.empty() ? 0 : 1)
               << " models=" << n.models.size();
        remoteCommandDetail_ = status.str();
        return;
      }
      if (sub == "LFO") {
        const NumericParam lfoId = parts.size() > 2 ? controlId(toUpper(parts[2])) : NumericParam::None;
        const NumericParamSpec* lfoSpec = numericParamSpec(lfoId);
        deckboy::effects::ParamLfo* lfo = (lfoSpec && !lfoSpec->integral) ? deckboy::params::paramLfoFor(*cue, lfoId) : nullptr;
        if (!lfo) {
          failRemoteCommand("LFO <SPEED|DENSITY|SIZE|SPIN|RIBBONS|WIND|LOOK|BANK|GLOW|LENS|COLOUR|BRIGHT> "
                            "<ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC|BEATS> [value]");
          return;
        }
        if (setLfoFromRemote(*lfo, parts, 3, "NEONDRIFT LFO")) {
          markProjectDirty();
          remoteCommandDetail_ = toLower(parts[2]) + (lfo->on ? " moving" : " still");
        }
        return;
      }
      // A choice by its name or its number: PALETTE, OBJECTS, PICTUREON.
      auto byName = [&](const char* (*nameOf)(int), int count, const std::string& word) -> int {
        const std::string w = toLower(word);
        for (int i = 0; i < count; ++i) {
          std::string name = nameOf(i);
          if (name.rfind("+ ", 0) == 0) name = name.substr(2);
          if (w == name) return i;
        }
        if (!w.empty() && std::all_of(w.begin(), w.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
          const int n = std::atoi(w.c_str());
          if (n >= 0 && n < count) return n;
        }
        return -1;
      };
      if (sub == "PALETTE" || sub == "COLOURS" || sub == "COLORS" || sub == "OBJECTS" || sub == "PICTUREON") {
        const bool palette = sub == "PALETTE" || sub == "COLOURS" || sub == "COLORS";
        const bool objects = sub == "OBJECTS";
        const int pick = parts.size() > 2
                           ? byName(palette ? neonDriftPaletteName : objects ? neonDriftObjectsName : neonDriftPictureOnName,
                                    palette ? kNeonDriftPalettes : objects ? kNeonDriftObjectSets : kNeonDriftPictureOns,
                                    joinParts(parts, 2))
                           : -1;
        if (pick < 0) {
          failRemoteCommand(palette ? "PALETTE <club|ice|sunset|acid|mono|candy|yours>"
                            : objects ? "OBJECTS <everything|shapes|lights|toys|yours>"
                                      : "PICTUREON <panels|screens|lanterns|ribbons>");
          return;
        }
        const NumericParam which = palette ? NumericParam::NeonPalette
                                 : objects ? NumericParam::NeonObjects : NumericParam::NeonPictureOn;
        forEachFocusedSelectedCueMutable([&](Cue& each, int) {
          double ignored = 0.0;
          if (readNumericParam(each, which, ignored)) writeNumericParam(each, which, pick);
        });
        markProjectDirty();
        remoteCommandDetail_ = palette ? neonDriftPaletteName(pick) : objects ? neonDriftObjectsName(pick)
                                                                            : neonDriftPictureOnName(pick);
        return;
      }
      if (sub == "PAINT") {
        const int slot = parts.size() > 2 ? std::atoi(parts[2].c_str()) : 0;
        const std::string wanted = parts.size() > 3 ? joinParts(parts, 3) : std::string();
        std::optional<deckboy::colours::ColourMatch> match;
        if (!wanted.empty()) match = deckboy::colours::findColour(wanted, colourLibraries_);
        if (slot < 1 || slot > 7 || !match) {
          failRemoteCommand("PAINT <1-7> <colour>: a hex, three numbers or a name");
          return;
        }
        pushUndoSnapshot();
        cue->neonDrift.colours[static_cast<std::size_t>(slot - 1)] = static_cast<int>(match->rgb & 0xFFFFFF);
        markProjectDirty();
        remoteCommandDetail_ = "colour " + std::to_string(slot) + " " + hexOfColour(match->rgb & 0xFFFFFF) +
                               (cue->neonDrift.palette == kNeonDriftPalettes - 1 ? "" : " (shows with PALETTE yours)");
        return;
      }
      if (sub == "MIX") {
        int kind = -1;
        const std::string word = parts.size() > 2 ? toLower(parts[2]) : std::string();
        for (int k = 0; k < kNeonDriftMixKinds; ++k) {
          const std::string name = neonDriftKindName(k);
          if (word == name || word + "s" == name) kind = k;
        }
        const std::optional<double> amount = parts.size() > 3 ? parseNumber(3) : std::nullopt;
        if (kind < 0 || !amount || !std::isfinite(*amount) || *amount < 0 || *amount > 100) {
          failRemoteCommand("MIX <cubes|frames|triangles|lanterns|discs|balls|arrows|lamps|rings|crystals|cages|"
                            "pills|stars|drums|pictures|logos|models> <0-100>: 0 none, 50 as built, 100 twice as many");
          return;
        }
        const auto mixId = static_cast<NumericParam>(static_cast<int>(NumericParam::NeonMixCubes) + kind);
        forEachFocusedSelectedCueMutable([&](Cue& each, int) {
          double ignored = 0.0;
          if (readNumericParam(each, mixId, ignored)) writeNumericParam(each, mixId, *amount);
        });
        markProjectDirty();
        return;
      }
      if (sub == "PICTURE" || sub == "LOGO") {
        const std::string path = parts.size() > 2 ? joinParts(parts, 2) : std::string();
        if (path.empty()) {
          failRemoteCommand(sub + " <file|NONE>");
          return;
        }
        const bool none = toUpper(path) == "NONE";
        if (!none) {
          std::error_code ec;
          if (!dbfs::is_regular_file(dbfs::u8path(path), ec)) {
            failRemoteCommand(sub + ": no file at " + path);
            return;
          }
        }
        if (setNeonDriftFile(sub == "PICTURE" ? 'P' : 'L', none ? std::string() : path))
          remoteCommandDetail_ = toLower(sub) + " " + (none ? std::string("none") : neonDriftFileName(path));
        return;
      }
      if (sub == "MODEL") {
        const std::string how = parts.size() > 2 ? toUpper(parts[2]) : std::string();
        if (how == "ADD" && parts.size() > 3) {
          const std::string path = joinParts(parts, 3);
          std::error_code ec;
          if (!dbfs::is_regular_file(dbfs::u8path(path), ec)) {
            failRemoteCommand("MODEL ADD: no file at " + path);
            return;
          }
          if (setNeonDriftFile('M', path)) remoteCommandDetail_ = "model " + neonDriftFileName(path);
          return;
        }
        if (how == "OFF") {
          clearNeonDriftFile('M');
          remoteCommandDetail_ = std::to_string(cue->neonDrift.models.size()) + " models";
          return;
        }
        if (how == "CLEAR") {
          if (!cue->neonDrift.models.empty()) {
            pushUndoSnapshot();
            cue->neonDrift.models.clear();
            markProjectDirty();
          }
          remoteCommandDetail_ = "0 models";
          return;
        }
        failRemoteCommand("MODEL ADD <file> | MODEL OFF | MODEL CLEAR");
        return;
      }
      const NumericParam id = controlId(sub);
      const NumericParamSpec* spec = numericParamSpec(id);
      if (!spec || parts.size() < 3) {
        failRemoteCommand(kUsage);
        return;
      }
      const std::string arg = joinParts(parts, 2);
      std::optional<double> value;
      if (id == NumericParam::NeonView) {
        const std::string word = toUpper(arg);
        if (word == "FLAT" || word == "0") value = 0.0;
        else if (word == "360" || word == "1" || word == "EQUIRECT" || word == "EQUIRECTANGULAR") value = 1.0;
      } else if (id == NumericParam::NeonRaster) {
        const std::string word = toUpper(arg);
        if (word == "DETAIL" || word == "0") value = 0.0;
        else if (word == "NATIVE" || word == "1") value = 1.0;
      } else if (id == NumericParam::NeonDetail) {
        const std::string word = toLower(arg);
        if (word == "coarse") value = 0.0;
        else if (word == "normal") value = 1.0;
        else if (word == "fine") value = 2.0;
        else value = parseNumber(2);
      } else {
        value = parseNumber(2);
      }
      if (!value || !std::isfinite(*value) || *value < spec->lo || *value > spec->hi ||
          (spec->integral && std::floor(*value) != *value)) {
        failRemoteCommand(sub + ": " + spec->hint);
        return;
      }
      forEachFocusedSelectedCueMutable([&](Cue& each, int) {
        double ignored = 0.0;
        if (readNumericParam(each, id, ignored)) writeNumericParam(each, id, *value);
      });
      markProjectDirty();
      return;
    }
    if (command == "SWIRL") {
      Cue* cue = selectedCueMutable();
      if (!cue || cue->kind != CueKind::Pattern || normalizePatternTypeId(cue->path) != "swirl") {
        failRemoteCommand("SWIRL: select a swirl cue first");
        return;
      }
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "STATUS";
      if (sub == "STATUS" && parts.size() <= 2) {
        std::ostringstream status;
        status << "swirl speed=" << cue->swirl.speed << " twist=" << cue->swirl.twist
               << " pixels=" << cue->swirl.cells << " colour=" << cue->swirl.hue
               << " zoom=" << cue->swirl.zoom << " flow=" << cue->swirl.flow
               << " centre=" << cue->swirl.centreX << "," << cue->swirl.centreY
               << " bands=" << cue->swirl.bands << " palette=" << swirlPaletteName(cue->swirl.palette)
               << " mode=" << swirlModeName(cue->swirl.mode);
        remoteCommandDetail_ = status.str();
        return;
      }
      const NumericParam id = sub == "SPEED" ? NumericParam::SwirlSpeed
        : sub == "TWIST" ? NumericParam::SwirlTwist
        : sub == "PIXELS" ? NumericParam::SwirlCells
        : sub == "COLOUR" || sub == "COLOR" ? NumericParam::SwirlHue
        : sub == "ZOOM" ? NumericParam::SwirlZoom
        : sub == "FLOW" ? NumericParam::SwirlFlow
        : sub == "CENTREX" || sub == "CENTERX" ? NumericParam::SwirlCentreX
        : sub == "CENTREY" || sub == "CENTERY" ? NumericParam::SwirlCentreY
        : sub == "BANDS" ? NumericParam::SwirlBands
        : sub == "PALETTE" ? NumericParam::SwirlPalette
        : sub == "MODE" ? NumericParam::SwirlMode : NumericParam::None;
      const NumericParamSpec* spec = numericParamSpec(id);
      const auto value = parseNumber(2);
      if (parts.size() != 3 || !spec || !value || !std::isfinite(*value) ||
          *value < spec->lo || *value > spec->hi ||
          (spec->integral && std::floor(*value) != *value)) {
        failRemoteCommand("SWIRL: STATUS | SPEED <-3-3> | TWIST <0-4> | PIXELS <64-960> | COLOUR <0-1> | "
                          "ZOOM <0.25-4> | FLOW <0-3> | CENTREX <0-1> | CENTREY <0-1> | BANDS <2-8> | "
                          "PALETTE <0-4> | MODE <0 swirl, 1 strata, 2 paint, 3 echo>");
        return;
      }
      forEachFocusedSelectedCueMutable([&](Cue& each, int) {
        double ignored = 0.0;
        if (readNumericParam(each, id, ignored)) writeNumericParam(each, id, *value);
      });
      markProjectDirty();
      return;
    }
    // MOIRE: the selected Moire cue. STATUS; a control and a value in the
    // units the inspector shows (percent, degrees, a shape or palette number);
    // or LFO <control> <ON|OFF|SHAPE|RATE|DEPTH|PHASE|SYNC ...> as GEOLFO.
    if (command == "MOIRE") {
      Cue* cue = selectedCueMutable();
      if (!cue || cue->kind != CueKind::Pattern || normalizePatternTypeId(cue->path) != "moire-field") {
        failRemoteCommand("select a moire cue first");
        return;
      }
      static const std::pair<const char*, NumericParam> kControls[] = {
        {"SHAPE", NumericParam::MoireShape}, {"PALETTE", NumericParam::MoirePalette},
        {"DENSITY", NumericParam::MoireDensity}, {"SPEED", NumericParam::MoireSpeed},
        {"WARP", NumericParam::MoireWarp}, {"TURN", NumericParam::MoireTurn},
        {"CENTREX", NumericParam::MoireCentreX}, {"CENTERX", NumericParam::MoireCentreX},
        {"CENTREY", NumericParam::MoireCentreY}, {"CENTERY", NumericParam::MoireCentreY},
        {"GREY", NumericParam::MoireGrey}, {"GRAY", NumericParam::MoireGrey},
        {"HUE", NumericParam::MoireHue},
      };
      auto controlFor = [&](const std::string& word) {
        for (const auto& c : kControls) if (word == c.first) return c.second;
        return NumericParam::None;
      };
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "STATUS";
      const MoireSettings& m = cue->moire;
      if (sub == "STATUS" && parts.size() <= 2) {
        std::ostringstream status;
        status << "moire shape=" << moireShapeName(m.shape) << " palette=" << moirePaletteName(m.palette)
               << " density=" << m.density << " speed=" << m.speed << " warp=" << m.warp
               << " turn=" << m.turn << " centre=" << m.centreX << "," << m.centreY
               << " grey=" << m.grey << " hue=" << m.hue << " moving=";
        int moving = 0;
        for (int slot = 0; slot < kMoireLfoCount; ++slot) moving += m.lfo[static_cast<std::size_t>(slot)].on ? 1 : 0;
        status << moving;
        remoteCommandDetail_ = status.str();
        return;
      }
      if (sub == "LFO") {
        const NumericParam id = parts.size() > 2 ? controlFor(toUpper(parts[2])) : NumericParam::None;
        const int slot = moireLfoSlotFor(id);
        if (slot < 0) {
          failRemoteCommand("LFO: density, speed, warp, turn, centrex, centrey, grey or hue");
          return;
        }
        if (setLfoFromRemote(cue->moire.lfo[static_cast<std::size_t>(slot)], parts, 3, "LFO")) {
          markProjectDirty();
          remoteCommandDetail_ = toLower(parts[2]) +
            (cue->moire.lfo[static_cast<std::size_t>(slot)].on ? " moving" : " still");
        }
        return;
      }
      const NumericParam id = controlFor(sub);
      const NumericParamSpec* spec = numericParamSpec(id);
      const auto value = parseNumber(2);
      if (parts.size() != 3 || !spec || !value || !std::isfinite(*value) ||
          *value < spec->lo || *value > spec->hi ||
          (spec->integral && std::floor(*value) != *value)) {
        failRemoteCommand("STATUS | SHAPE <0-5> | PALETTE <0-3> | DENSITY|SPEED|WARP|CENTREX|"
                          "CENTREY|GREY <0-100> | TURN|HUE <0-360> | LFO <control> <setting>");
        return;
      }
      forEachFocusedSelectedCueMutable([&](Cue& each, int) {
        double ignored = 0.0;
        if (readNumericParam(each, id, ignored)) writeNumericParam(each, id, *value);
      });
      markProjectDirty();
      return;
    }
    // ILLUSION: the selected Illusion cue. STATUS; a control and a value in the
    // units the inspector shows (percent, degrees, a shape, form, flow or
    // palette by number or name, ON or OFF for FLIP); or LFO <control> ... as
    // MOIRE does.
    if (command == "ILLUSION") {
      Cue* cue = selectedCueMutable();
      if (!cue || cue->kind != CueKind::Pattern || normalizePatternTypeId(cue->path) != "illusion") {
        failRemoteCommand("select an illusion cue first");
        return;
      }
      static const std::pair<const char*, NumericParam> kControls[] = {
        {"SHAPE", NumericParam::IllusionShape}, {"FORM", NumericParam::IllusionForm},
        {"FLOW", NumericParam::IllusionFlow}, {"FLIP", NumericParam::IllusionFlip},
        {"PALETTE", NumericParam::IllusionPalette}, {"SIZE", NumericParam::IllusionSize},
        {"COUNT", NumericParam::IllusionCount}, {"EDGE", NumericParam::IllusionEdge},
        {"SPEED", NumericParam::IllusionSpeed}, {"CENTREX", NumericParam::IllusionCentreX},
        {"ROTATION", NumericParam::IllusionAngle},
        {"CENTERX", NumericParam::IllusionCentreX}, {"CENTREY", NumericParam::IllusionCentreY},
        {"CENTERY", NumericParam::IllusionCentreY}, {"GREY", NumericParam::IllusionTone},
        {"GRAY", NumericParam::IllusionTone}, {"HUE1", NumericParam::IllusionHue1},
        {"HUE2", NumericParam::IllusionHue2},
      };
      auto controlFor = [&](const std::string& word) {
        for (const auto& c : kControls) if (word == c.first) return c.second;
        return NumericParam::None;
      };
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "STATUS";
      const IllusionSettings& il = cue->illusion;
      if (sub == "STATUS" && parts.size() <= 2) {
        std::ostringstream status;
        status << "illusion shape=" << illusionShapeName(il.shape) << " form=" << illusionFormName(il.form)
               << " flow=" << illusionFlowName(il.flow) << " flip=" << (il.flip ? "on" : "off")
               << " palette=" << illusionPaletteName(il.palette) << " size=" << il.size << " count=" << il.count
               << " edge=" << il.edge << " speed=" << il.speed << " centre=" << il.centreX << "," << il.centreY
               << " grey=" << il.tone << " hue1=" << il.hue1 << " hue2=" << il.hue2 << " moving=";
        int moving = 0;
        for (int slot = 0; slot < kIllusionLfoSlots; ++slot) moving += il.lfo[static_cast<std::size_t>(slot)].on ? 1 : 0;
        status << moving;
        remoteCommandDetail_ = status.str();
        return;
      }
      if (sub == "LFO") {
        const NumericParam id = parts.size() > 2 ? controlFor(toUpper(parts[2])) : NumericParam::None;
        const int slot = illusionLfoSlotFor(id);
        if (slot < 0) {
          failRemoteCommand("LFO: size, count, edge, speed, centrex, centrey, grey, hue1 or hue2");
          return;
        }
        if (setLfoFromRemote(cue->illusion.lfo[static_cast<std::size_t>(slot)], parts, 3, "LFO")) {
          markProjectDirty();
          remoteCommandDetail_ = toLower(parts[2]) +
            (cue->illusion.lfo[static_cast<std::size_t>(slot)].on ? " moving" : " still");
        }
        return;
      }
      const NumericParam id = controlFor(sub);
      const NumericParamSpec* spec = numericParamSpec(id);
      // A picker by its name too: SHAPE cafe, FORM ring, FLOW wave, PALETTE hues.
      std::optional<double> value;
      if (parts.size() == 3) {
        const std::string word = toLower(parts[2]);
        auto byName = [&](int n, const char* (*name)(int)) -> std::optional<double> {
          for (int i = 0; i < n; ++i) if (word == name(i)) return static_cast<double>(i);
          return std::nullopt;
        };
        if (id == NumericParam::IllusionShape) value = byName(kIllusionShapeCount, illusionShapeName);
        else if (id == NumericParam::IllusionForm) value = byName(kIllusionFormCount, illusionFormName);
        else if (id == NumericParam::IllusionFlow) value = byName(kIllusionFlowCount, illusionFlowName);
        else if (id == NumericParam::IllusionPalette) value = byName(kIllusionPaletteCount, illusionPaletteName);
        else if (id == NumericParam::IllusionFlip && (word == "on" || word == "off")) value = word == "on" ? 1.0 : 0.0;
        if (!value) value = parseNumber(2);
      }
      if (parts.size() != 3 || !spec || !value || !std::isfinite(*value) ||
          *value < spec->lo || *value > spec->hi ||
          (spec->integral && std::floor(*value) != *value)) {
        failRemoteCommand("STATUS | SHAPE drift|ouchi|cafe|vanish|grid|dancer | FORM leaf|petal|scale|ring | FLOW turn|out|in|wave | "
                          "FLIP ON|OFF | PALETTE classic|theme|hues | SIZE|COUNT|EDGE|SPEED|CENTREX|CENTREY|GREY "
                          "<0-100> | HUE1|HUE2 <0-360> | LFO <control> <setting>");
        return;
      }
      forEachFocusedSelectedCueMutable([&](Cue& each, int) {
        double ignored = 0.0;
        if (readNumericParam(each, id, ignored)) writeNumericParam(each, id, *value);
      });
      markProjectDirty();
      return;
    }
    // LUMIA: the selected Lumia cue. STATUS; a control and a value in the
    // units the inspector shows (percent, a panel count, a palette or mode by
    // number or name, ON or OFF for the two switches); or LFO <control> ...
    // as MOIRE does.
    if (command == "LUMIA") {
      Cue* cue = selectedCueMutable();
      if (!cue || cue->kind != CueKind::Pattern || normalizePatternTypeId(cue->path) != "lumia") {
        failRemoteCommand("select a lumia cue first");
        return;
      }
      static const std::pair<const char*, NumericParam> kControls[] = {
        {"PALETTE", NumericParam::LumiaPalette}, {"MODE", NumericParam::LumiaMode},
        {"TOPBOTTOM", NumericParam::LumiaTopBottom}, {"LISTENS", NumericParam::LumiaListens},
        {"FLOW", NumericParam::LumiaFlow}, {"WATER", NumericParam::LumiaWater},
        {"RIPPLE", NumericParam::LumiaRipple}, {"JET", NumericParam::LumiaJet},
        {"PRISM", NumericParam::LumiaPrism}, {"SPLIT", NumericParam::LumiaSplit},
        {"FOCUS", NumericParam::LumiaFocus}, {"SHIMMER", NumericParam::LumiaShimmer},
        {"MIRRORS", NumericParam::LumiaMirrors}, {"ANGLE", NumericParam::LumiaAngle},
        {"SPIN", NumericParam::LumiaSpin}, {"LENS", NumericParam::LumiaLens},
        {"GLOW", NumericParam::LumiaGlow}, {"BRIGHT", NumericParam::LumiaBright},
        {"TRAIL", NumericParam::LumiaTrail},
      };
      auto controlFor = [&](const std::string& word) {
        for (const auto& c : kControls) if (word == c.first) return c.second;
        return NumericParam::None;
      };
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "STATUS";
      const LumiaSettings& l = cue->lumia;
      if (sub == "STATUS" && parts.size() <= 2) {
        std::ostringstream status;
        status << "lumia palette=" << lumiaPaletteName(l.palette) << " mode=" << lumiaModeName(l.mode)
               << " topbottom=" << (l.topBottom ? "on" : "off") << " listens=" << (l.listens ? "on" : "off")
               << " flow=" << l.flow << " water=" << l.water << " ripple=" << l.ripple << " jet=" << l.jet
               << " prism=" << l.prism << " split=" << l.split << " focus=" << l.focus
               << " shimmer=" << l.shimmer << " mirrors=" << l.mirrors << " angle=" << l.angle
               << " spin=" << l.spin << " lens=" << l.lens << " glow=" << l.glow
               << " bright=" << l.bright << " trail=" << l.trail << " moving=";
        int moving = 0;
        for (int slot = 0; slot < kLumiaLfoCount; ++slot) moving += l.lfo[static_cast<std::size_t>(slot)].on ? 1 : 0;
        status << moving;
        remoteCommandDetail_ = status.str();
        return;
      }
      if (sub == "LFO") {
        const NumericParam id = parts.size() > 2 ? controlFor(toUpper(parts[2])) : NumericParam::None;
        const int slot = lumiaLfoSlotFor(id);
        if (slot < 0) {
          failRemoteCommand("LFO: flow, water, ripple, jet, prism, split, focus, shimmer, mirrors, "
                            "angle, spin, lens, glow, bright or trail");
          return;
        }
        if (setLfoFromRemote(cue->lumia.lfo[static_cast<std::size_t>(slot)], parts, 3, "LFO")) {
          markProjectDirty();
          remoteCommandDetail_ = toLower(parts[2]) +
            (cue->lumia.lfo[static_cast<std::size_t>(slot)].on ? " moving" : " still");
        }
        return;
      }
      const NumericParam id = controlFor(sub);
      const NumericParamSpec* spec = numericParamSpec(id);
      std::optional<double> value;
      if (parts.size() == 3 && id != NumericParam::None) {
        const std::string word = toUpper(parts[2]);
        if (id == NumericParam::LumiaTopBottom || id == NumericParam::LumiaListens) {
          if (word == "ON") value = 1.0;
          else if (word == "OFF") value = 0.0;
        } else if (id == NumericParam::LumiaPalette || id == NumericParam::LumiaMode) {
          const int count = id == NumericParam::LumiaPalette ? kLumiaPaletteCount : kLumiaModeCount;
          for (int i = 0; i < count; ++i) {
            const char* name = id == NumericParam::LumiaPalette ? lumiaPaletteName(i) : lumiaModeName(i);
            if (word == toUpper(name)) value = static_cast<double>(i);
          }
        }
        if (!value) value = parseNumber(2);
      }
      if (parts.size() != 3 || !spec || !value || !std::isfinite(*value) ||
          *value < spec->lo || *value > spec->hi ||
          (spec->integral && std::floor(*value) != *value)) {
        failRemoteCommand("STATUS | PALETTE <0-5 or name> | MODE <0-2 or name> | TOPBOTTOM|LISTENS ON|OFF | "
                          "FLOW|WATER|RIPPLE|JET|PRISM|SPLIT|FOCUS|SHIMMER|ANGLE|SPIN|LENS|GLOW|BRIGHT|TRAIL "
                          "<0-100> | MIRRORS <0-12> | LFO <control> <setting>");
        return;
      }
      forEachFocusedSelectedCueMutable([&](Cue& each, int) {
        double ignored = 0.0;
        if (readNumericParam(each, id, ignored)) writeNumericParam(each, id, *value);
      });
      markProjectDirty();
      return;
    }
    if (command == "MATTE") {
      handleMatteCommand(parts);
      return;
    }
    // SHADER: the selected shader cue's file and inputs (app_isf.ipp).
    if (command == "SHADER") {
      handleShaderCommand(parts);
      return;
    }
    // Bug Swat, the Motion lesson's game (app_bugswat.ipp).
    if (command == "BUGSWAT") {
      handleBugSwatCommand(parts);
      return;
    }
    if (command == "LESSONS") {
      handleLessonsCommand(parts);
      return;
    }
    // LEARN THE BASICS from the wire: what a Companion button or a test needs.
    // TUTORIAL [START|SHOWME|SKIP|EXIT|STATUS]; bare TUTORIAL starts it.
    if (command == "TUTORIAL") {
      const std::string tutorialArg = parts.size() > 1 ? toUpper(parts[1]) : std::string("START");
      if (tutorialArg == "START") {
        std::string why;
        if (!beginTutorial(&why)) { failRemoteCommand("TUTORIAL: " + why); return; }
      } else if (tutorialArg == "SHOWME" || tutorialArg == "SHOW") {
        if (!tutorial_.active) { failRemoteCommand("TUTORIAL: not running"); return; }
        if (tutorial_.step == tutorialStepCount() - 1) endTutorial(true, tutorial_.lesson == 0); else tutorialShowMe();
      } else if (tutorialArg == "STEP" && tutorialStepCount() > 0) {
        // TUTORIAL STEP <n>: what clicking the n-th progress dot does.
        if (!tutorial_.active) { failRemoteCommand("TUTORIAL: not running"); return; }
        const int n = parts.size() > 2 ? std::atoi(parts[2].c_str()) : 0;
        if (n < 1 || n > tutorialStepCount()) { failRemoteCommand("TUTORIAL STEP: 1 to " + std::to_string(tutorialStepCount())); return; }
        enterTutorialStep(n - 1);
      } else if (tutorialArg == "RESTART") {
        if (!tutorial_.active || tutorial_.lesson <= 0) { failRemoteCommand("TUTORIAL: no lesson running"); return; }
        restartLesson();
      } else if (tutorialArg == "SKIP") {
        if (!tutorial_.active) { failRemoteCommand("TUTORIAL: not running"); return; }
        if (tutorial_.step + 1 < tutorialStepCount()) enterTutorialStep(nextTutorialStep());
      } else if (tutorialArg == "EXIT" || tutorialArg == "CLOSE") {
        if (!tutorial_.active) { failRemoteCommand("TUTORIAL: not running"); return; }
        endTutorial(tutorial_.step == tutorialStepCount() - 1);
      } else if (tutorialArg == "SCREENS") {
        // TUTORIAL SCREENS 1|2|3|MIRRORED|REAL: the screens the tour believes
        // are there, for tools/check_tutorial.py on a runner that has one.
        // From this computer only.
        const std::string want = parts.size() > 2 ? toLower(parts[2]) : std::string("real");
        if (want != "real" && want != "mirrored" && std::atoi(want.c_str()) <= 0) {
          failRemoteCommand("TUTORIAL SCREENS: expected a count, MIRRORED or REAL");
          return;
        }
        tutorialScreensOverride_ = want == "real" ? std::string() : want;
      } else if (tutorialArg != "STATUS") {
        failRemoteCommand("TUTORIAL: expected START, SHOWME, SKIP, STEP <n>, RESTART, EXIT, STATUS or SCREENS");
        return;
      }
      serviceTutorial();
      remoteCommandDetail_ = tutorial_.active
        ? "step " + std::to_string(tutorial_.step + 1) + " of " + std::to_string(tutorialStepCount()) +
            " " + tutorialLineNow().title +
            (tutorial_.deskEatenOutput >= 0 ? " (the output has the desk)" : "") +
            (tutorial_.resumeAt > 0 ? " (then back to step " + std::to_string(tutorial_.resumeAt + 1) + ")" : "") +
            // Where the pointer is, so a check can find a step that asks for a
            // click and points at nothing.
            [this] {
              const SDL_Rect r = tutorialTargetRect();
              const SDL_Rect& c = tutorial_.cardRect;
              return " target=" + std::to_string(r.x) + "," + std::to_string(r.y) + "," +
                     std::to_string(r.w) + "x" + std::to_string(r.h) +
                     " card=" + std::to_string(c.x) + "," + std::to_string(c.y) + "," +
                     std::to_string(c.w) + "x" + std::to_string(c.h) +
                     " pixel=" + std::to_string(tutorial_.pixelPortraitRect.x) + "," +
                     std::to_string(tutorial_.pixelPortraitRect.y) + "," +
                     std::to_string(tutorial_.pixelPortraitRect.w) + "x" +
                     std::to_string(tutorial_.pixelPortraitRect.h);
            }() +
            " says: " + tutorialPixelSays()
        : std::string("off");
      return;
    }
    if (command == "TRANSITION" || command == "XFADE") {
      if (parts.size() < 2) {
        return;
      }
      std::string value = toUpper(parts[1]);
      if (value == "OFF" || value == "0" || value == "CUT") {
        setTransitionSeconds(0.0);
        if (value == "CUT") {
          setTransitionStyle(TransitionStyle::Cut);
        }
      } else if (value == "STYLE") {
        if (parts.size() > 2) {
          setTransitionStyle(parseTransitionStyleToken(parts[2]));
        }
      } else {
        auto seconds = parseNumber(1);
        if (seconds) {
          setTransitionSeconds(*seconds);
          if (focusedDeck().transitionStyle == "cut" && *seconds > 0.0) {
            setTransitionStyle(TransitionStyle::Crossfade);
          }
        } else {
          setTransitionStyle(parseTransitionStyleToken(parts[1]));
        }
      }
      return;
    }
    if (command == "TRANSITIONSTYLE") {
      if (parts.size() > 1) {
        // SAY SO WHEN IT IS NOT A STYLE. An unknown token reads as a
        // crossfade, which is the right default for an old show file and a
        // silent wrong answer on the wire -- the operator asks for a push,
        // gets a dissolve, and nothing anywhere says why.
        bool recognised = false;
        const TransitionStyle style =
          parseTransitionStyleToken(parts[1], &recognised);
        if (!recognised) {
          failRemoteCommand("transitionstyle: unknown style \"" + parts[1] +
                            "\" -- try cut, crossfade, dip, dipwhite, "
                            "push-left/right/up/down, wipe-left/right/up/down, iris, portal, matte");
          return;
        }
        setTransitionStyle(style);
      }
      return;
    }
    if (command == "TCMARK" || command == "TIMECODEMARK") {
      if (parts.size() < 2) {
        return;
      }
      std::string value = toUpper(parts[1]);
      if (value == "NOW" || value == "HERE") {
        setSelectedCueTimecodeTrigger(focusedDeck().timecodeCurrentSeconds);
        return;
      }
      if (value == "CLEAR" || value == "NONE" || value == "OFF") {
        clearSelectedCueTimecodeTrigger();
        return;
      }
      auto parsed = parseTimecodeSeconds(joinParts(parts, 1), focusedDeck().timecodeFps);
      if (parsed) {
        setSelectedCueTimecodeTrigger(*parsed);
      }
      return;
    }
    if (command == "TIMECODE" || command == "TC") {
      if (parts.size() < 2) {
        triggerToast("tc " + formatTimecode(focusedDeck().timecodeCurrentSeconds, focusedDeck().timecodeFps));
        // The answer goes to the CALLER as well as the screen: a query
        // whose reply is a bare OK has not answered.
        remoteCommandDetail_ = "tc " + formatTimecode(focusedDeck().timecodeCurrentSeconds, focusedDeck().timecodeFps);
        return;
      }
      std::string sub = toUpper(parts[1]);
      if (sub == "CHASE") {
        auto state = parseToggleWord(2);
        if (state) {
          setTimecodeChaseEnabled(*state);
        }
        return;
      }
      if (sub == "RUN") {
        auto state = parseToggleWord(2);
        if (state) {
          setTimecodeRunEnabled(*state);
        }
        return;
      }
      if (sub == "TRIGGER") {
        auto state = parseToggleWord(2);
        if (state) {
          focusedDeckMutable().timecodeTriggerEnabled = *state;
          triggerToast(*state ? "tc trigger on" : "tc trigger off");
          markProjectDirty();
        }
        return;
      }
      if (sub == "JAM") {
        auto state = parseToggleWord(2);
        if (state) {
          setTimecodeJamSyncEnabled(*state);
        } else {
          triggerToast(focusedDeck().timecodeJamSyncEnabled ? "tc jam on" : "tc jam off");
        }
        return;
      }
      if (sub == "FREEWHEEL" || sub == "FREE") {
        if (parts.size() < 3) {
          std::ostringstream label;
          label << std::fixed << std::setprecision(1) << focusedDeck().timecodeFreewheelSeconds;
          triggerToast("tc freewheel " + label.str() + "s");
        } else if (auto value = parseNumber(2); value) {
          setTimecodeFreewheelSeconds(*value);
        }
        return;
      }
      if (sub == "FPS") {
        auto value = parseNumber(2);
        if (value) {
          setTimecodeFps(*value);
        }
        return;
      }
      if (sub == "SET") {
        auto parsed = parseTimecodeSeconds(joinParts(parts, 2), focusedDeck().timecodeFps);
        if (parsed) {
          setFocusedDeckTimecode(*parsed, true);
        }
        return;
      }
      auto parsed = parseTimecodeSeconds(joinParts(parts, 1), focusedDeck().timecodeFps);
      if (parsed) {
        setFocusedDeckTimecode(*parsed, false);
      }
      return;
    }
    // RENAME <text> -- rename the selected cue on the focused deck. Blank
    // restores the file name, matching the menu entry.
    //
    // Worth having over the wire and not only in the menu: a show that builds
    // its playlist from a controller wants to label what it just made, and
    // until now nothing outside the app could name anything.
    // LANGUAGE [code]: the desk's interface language, as the settings list
    // sets it (ar, fa, ja, zh-Hans, en ...). No code answers the current one.
    if (command == "LANGUAGE" || command == "LANG") {
      if (parts.size() < 2) {
        remoteCommandDetail_ = deckboy::core::i18n::activeCode() + " " +
                               deckboy::core::i18n::activeName();
        return;
      }
      std::string error;
      if (!applyInterfaceLanguage(trim(parts[1]), error)) {
        failRemoteCommand("LANGUAGE: " + error);
        return;
      }
      remoteCommandDetail_ = deckboy::core::i18n::activeCode() + " " +
                             deckboy::core::i18n::activeName();
      return;
    }
    if (command == "RENAME") {
      Deck& deck = focusedDeckMutable();
      const int idx = deck.selectedIndex;
      if (idx < 0 || idx >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("RENAME: no cue selected");
        return;
      }
      Cue& target = deck.cues[idx];
      const std::string wanted = parts.size() > 1 ? trim(joinParts(parts, 1)) : std::string();
      if (wanted.empty()) {
        const fs::path p = fs::path(target.path);
        target.name = p.has_stem() ? p.stem().string() : target.path;
      } else {
        target.name = wanted;
      }
      markProjectDirty();
      triggerToast("renamed: " + target.name);
      return;
    }
    if (command == "PATTERN") {
      if (parts.size() > 1) {
        std::string sub = toUpper(parts[1]);
        if (sub == "LIST") {
          triggerToast("patterns: " + std::to_string(patternTypes().size()) + " types");
          return;
        }
        // ADD a pattern cue to the focused deck. PATTERN SET changes the cue
        // that is already there; there was no way to make one, which meant a
        // controller could reach every generator in the program except by
        // asking somebody to click first.
        if (sub == "ADD") {
          if (parts.size() < 3) {
            failRemoteCommand("PATTERN ADD needs a pattern id");
            return;
          }
          addPatternCue(joinParts(parts, 2));
          return;
        }
        if (sub == "SET") {
          std::string typeId = parts.size() > 2 ? normalizePatternTypeId(joinParts(parts, 2)) : "";
          if (typeId == "checker") {
            typeId = "checkerboard";
          }
          if (typeId.empty() || !isKnownPatternType(typeId)) {
            // Same OK-that-wasn't-true as PATTERN ADD had, and name the id
            // rather than saying "invalid" about something the caller cannot
            // see from the reply.
            failRemoteCommand(typeId.empty()
              ? "PATTERN SET needs a pattern id"
              : ("pattern default: \"" + typeId + "\" is not a pattern type"));
            return;
          }
          patternDefaultTypeId_ = typeId;
          triggerToast("pattern default: " + patternLabelForType(typeId));
          return;
        }
      }

      std::string typeId;
      if (parts.size() > 2) {
        std::string tail = toUpper(parts.back());
        if (tail == "MOTION" || tail == "ANIM" || tail == "ANIMATED") {
          typeId = normalizePatternTypeId(parts[1] + "-motion");
        }
      }
      if (typeId.empty()) {
        typeId = parts.size() > 1 ? normalizePatternTypeId(joinParts(parts, 1)) : patternDefaultTypeId_;
      }
      addPatternCue(typeId);
      return;
    }
    if (command == "SOURCE" || command == "SRC" || command == "WINDOWSOURCE" ||
        command == "CAMERACUE" || command == "SYPHONCUE" || command == "SPOUTCUE" ||
        command == "NDICUE") {
      CueKind kind = CueKind::WindowSource;
      size_t refStartIndex = 1;
      if (command == "CAMERACUE") {
        kind = CueKind::Camera;
      } else if (command == "SYPHONCUE" || command == "SPOUTCUE") {
        kind = CueKind::Syphon;
      } else if (command == "NDICUE") {
        // NDI was the one live-source kind with no verb: addNdiSourceCue
        // existed and could only be reached from a prompt in the UI, so an NDI
        // input could not be added from a surface -- or tested without a human
        // typing into a dialog.
        kind = CueKind::NdiSource;
      } else if (parts.size() > 1) {
        std::string typeArg = toUpper(parts[1]);
        if (typeArg == "WINDOW" || typeArg == "WINDOWSOURCE" || typeArg == "WINDOWS") {
          kind = CueKind::WindowSource;
          refStartIndex = 2;
        } else if (typeArg == "CAMERA" || typeArg == "CAM" || typeArg == "WEBCAM") {
          kind = CueKind::Camera;
          refStartIndex = 2;
        } else if (typeArg == "SYPHON" || typeArg == "SIPHON" || typeArg == "SPOUT") {
          kind = CueKind::Syphon;
          refStartIndex = 2;
        } else if (typeArg == "NDI") {
          kind = CueKind::NdiSource;
          refStartIndex = 2;
        }
      }
      std::string sourceRef = parts.size() > refStartIndex ? joinParts(parts, refStartIndex) : "";
      // A name with spaces is naturally typed in quotes -- NDICUE "WINDY
      // (Graphics PC)" -- and the quotes are not part of it: kept, they made a
      // source called "WINDY (Graphics PC)" WITH the quote marks, which no
      // sender is named.
      sourceRef = trim(sourceRef);
      if (sourceRef.size() >= 2 && sourceRef.front() == '"' && sourceRef.back() == '"') {
        sourceRef = sourceRef.substr(1, sourceRef.size() - 2);
      }

      // A SOURCE WITH NO REFERENCE OPENS A PICKER, AND A PICKER CANNOT BE
      // ANSWERED OVER A SOCKET. addSourceCue asks which window or which camera
      // when it is not told, which is right for an operator and useless for a
      // controller: the dropdown opens on the desk, this command answers OK,
      // and no cue is ever made. Measured with SOURCE CAMERA over the port --
      // "OK SOURCE", then a deck with no cue on it at all.
      //
      // So the caller is told what to name, and given the list to choose from.
      {
        const std::string refLower = toLower(trim(sourceRef));
        const bool wantsPicker =
          (kind == CueKind::Camera &&
           (refLower.empty() || refLower == "default-camera" || refLower == "default")) ||
          (kind == CueKind::WindowSource &&
           (refLower.empty() || refLower == "active-window"));
        if (wantsPicker) {
          std::string reason = (kind == CueKind::Camera)
            ? "SOURCE CAMERA: name the device"
            : "SOURCE WINDOW: name the window, e.g. title:Firefox (or \"desktop\")";
          std::vector<std::string> choices;
          if (kind == CueKind::WindowSource) {
            for (const auto& window : deckboy::platform::listCaptureWindows()) {
              choices.push_back(window.displayName);
            }
          }
#ifdef _WIN32
          if (kind == CueKind::Camera) {
            choices = listDshowVideoDevices();
          }
#endif
          if (!choices.empty()) {
            reason += " -- available:";
            for (std::size_t i = 0; i < choices.size() && i < 8; ++i) {
              reason += (i == 0 ? " \"" : ", \"") + choices[i] + "\"";
            }
          }
          failRemoteCommand(reason);
          return;
        }
      }

      // NDI has its OWN builder, and it is not interchangeable: an NDI cue's
      // path is "ndi://<name>" while addSourceCue writes "source://<kind>/...".
      // Routing it through the general one would have produced a cue that
      // looked right in the list and resolved to nothing.
      if (kind == CueKind::NdiSource) {
        addNdiSourceCue(sourceRef);
      } else {
        addSourceCue(kind, sourceRef);
      }
      return;
    }
    if (command == "STILLDUR" || command == "DURATION") {
      // FOUR WAYS THIS USED TO ANSWER "OK" HAVING DONE NOTHING: no argument, an
      // argument that is not a number, no cue selected, and a cue this does not
      // apply to. Each returned through a swallowed exception or a false `if`,
      // and the caller was told it had worked -- the exact silent success the
      // remote contract exists to stop.
      if (parts.size() < 2) {
        failRemoteCommand("expected a number of seconds");
        return;
      }
      double dur = 0.0;
      try {
        dur = deckboy::core::utils::finiteStod(parts[1]);
      } catch (...) {
        failRemoteCommand("expected a number of seconds, got \"" + parts[1] + "\"");
        return;
      }
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("no cue selected");
        return;
      }
      if (cue->kind == CueKind::Video) {
        failRemoteCommand("a video cue's duration comes from its file; "
                          "still duration applies to stills, patterns and browsers");
        return;
      }
      cue->stillDurationSeconds = std::max(0.0, dur);
      triggerToast(cue->stillDurationSeconds > 0.0
        ? "still dur " + formatSeconds(cue->stillDurationSeconds)
        : "still dur: hold");
      markProjectDirty();
      return;
    }
    if (command == "GRAPHIC" || command == "LOWERTHIRD") {
      // The lower third the SOURCE menu makes: a text cue laid out as one,
      // fired from its own playlist over another. TEXTCUE TITLE / SUB / LOOK
      // / IN / OUTMOVE / OUT drive it from there.
      addLowerThirdTextCue();
      remoteCommandDetail_ = "Lower Third added to " + focusedDeckLabel();
      return;
    }
    if (command == "PIP") {
      // Retired 2026-09-30: scaling a second deck over the first already
      // does this, with a whole playlist behind it instead of one fixed
      // box. A show that already has a PIP cue still loads and plays it —
      // this verb just no longer makes new ones, the same call as the UI
      // menu made (app_cue_mgmt.ipp).
      failRemoteCommand("PIP: retired -- scale a second deck over this one instead");
      return;
    }
    // MULTIVIEW WAS AN ALIAS HERE, on a PARKED cue kind that answers "not
    // built yet" -- and the name now belongs to the monitor grid, which is
    // both the industry meaning of the word and a thing that exists. This
    // branch keeps its own two names. Caught by audit_remote_help, which saw
    // two branches for one verb and said the second could never run.
    if (command == "COMPOSITE" || command == "SCENE") {
      triggerParkedCueCreationToast("scene");
      return;
    }
    if (command == "LOWERTEXT" || command == "LOWERSUB") {
      // DESIGNED OR LEGACY, the same split LOWERSTYLE and LOWERANIM use below.
      // This used to check only CueKind::LowerThird -- the retired standalone
      // overlay kind -- so it answered OK and touched nothing on the lower
      // third the LOWERTHIRD verb and the SOURCE menu actually make, which is
      // a CueKind::Text cue with lowerThird.on set. TEXTCUE TITLE / SUB write
      // the same two textBody lines; this is the Companion-button shortcut
      // for them, so it has to land in the same place.
      std::string txt = joinParts(parts, 1);
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand(command + ": select a cue first");
        return;
      }
      const bool designed = cue->lowerThird.on;
      const bool legacy = cue->kind == CueKind::LowerThird;
      if (!designed && !legacy) {
        failRemoteCommand(command + ": this cue is not a Lower Third");
        return;
      }
      const int line = command == "LOWERTEXT" ? 0 : 1;
      if (designed) {
        setTextBodyLine(cue->textBody, line, txt);
      } else if (command == "LOWERTEXT") {
        cue->lowerThirdText = txt;
      } else {
        cue->lowerThirdSubtext = txt;
      }
      triggerToast(command == "LOWERTEXT" ? "lower text set" : "lower sub set");
      markProjectDirty();
      return;
    }
    if (command == "LOWERSTYLE") {
      // LOWERSTYLE                 -> how this lower third comes on
      // LOWERSTYLE NEXT            -> step to the next move
      // LOWERSTYLE <name>          -> cut | fade | left | right | rise |
      //                               wipe | grow | typewriter | pop
      //
      // Acts on the TEXT-CUE lower third, which is what the SOURCE menu and
      // the LOWERTHIRD verb make. It used to require CueKind::LowerThird --
      // the other, older overlay kind -- so it answered "select a lower third
      // first" about the cue you had just created. TEXTCUE IN / OUTMOVE are
      // the fuller controls; these two stay because they are documented and
      // scripts may already use them.
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("LOWERSTYLE: select a cue first");
        return;
      }
      const bool designed = cue->lowerThird.on;
      const bool legacy = cue->kind == CueKind::LowerThird;
      if (!designed && !legacy) {
        failRemoteCommand("LOWERSTYLE: this cue is not a Lower Third");
        return;
      }
      if (parts.size() < 2) {
        remoteCommandDetail_ = designed
          ? lowerThirdMoveLabel(cue->lowerThird.moveIn)
          : lowerThirdStyleLabel(cue->lowerThirdStyle);
        return;
      }
      if (designed) {
        const std::string arg = toUpper(parts[1]);
        if (arg == "NEXT") {
          const int count = static_cast<int>(LowerThirdMove::Count);
          cue->lowerThird.moveIn = static_cast<LowerThirdMove>(
            (static_cast<int>(cue->lowerThird.moveIn) + 1) % count);
        } else {
          // NAMED OR REFUSED. An unknown name quietly becoming `cut` would be
          // a move that does nothing and answers OK.
          const std::string token = toLower(parts[1]);
          const LowerThirdMove picked = lowerThirdMoveFromToken(token);
          if (picked == LowerThirdMove::None && token != "cut") {
            failRemoteCommand("LOWERSTYLE: no move called '" + parts[1] + "'");
            return;
          }
          cue->lowerThird.moveIn = picked;
        }
        markProjectDirty();
        remoteCommandDetail_ = lowerThirdMoveLabel(cue->lowerThird.moveIn);
        return;
      }
      // The legacy overlay kind, for a show that still has one.
      const std::string arg = toUpper(parts[1]);
      if (arg == "NEXT") {
        cue->lowerThirdStyle =
          (cue->lowerThirdStyle + 1) % kLowerThirdStyleCount;
      } else {
        const int picked = lowerThirdStyleFromToken(toLower(parts[1]));
        if (picked == 0 && toLower(parts[1]) != "none") {
          failRemoteCommand("LOWERSTYLE: expected none, fade, rise, slide, "
                            "wipe or NEXT");
          return;
        }
        cue->lowerThirdStyle = picked;
      }
      markProjectDirty();
      remoteCommandDetail_ = lowerThirdStyleLabel(cue->lowerThirdStyle);
      return;
    }
    if (command == "LOWERANIM") {
      // LOWERANIM [<seconds>] -- how long the move takes, each way.
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("LOWERANIM: select a cue first");
        return;
      }
      const bool designed = cue->lowerThird.on;
      const bool legacy = cue->kind == CueKind::LowerThird;
      if (!designed && !legacy) {
        failRemoteCommand("LOWERANIM: this cue is not a Lower Third");
        return;
      }
      if (parts.size() < 2) {
        remoteCommandDetail_ = formatSeconds(
          designed ? cue->lowerThird.inSeconds : cue->lowerThirdAnimSeconds);
        return;
      }
      auto seconds = parseNumber(1);
      if (!seconds) {
        failRemoteCommand("LOWERANIM: '" + parts[1] + "' is not a number");
        return;
      }
      const double value = std::clamp(*seconds, 0.0, 5.0);
      if (designed) {
        // BOTH WAYS, which is what this verb has always meant. TEXTCUE IN and
        // TEXTCUE OUT set them apart when that is wanted.
        cue->lowerThird.inSeconds = value;
        cue->lowerThird.outSeconds = value;
      } else {
        cue->lowerThirdAnimSeconds = value;
      }
      markProjectDirty();
      remoteCommandDetail_ = formatSeconds(value);
      return;
    }
    if (command == "LOWERALPHA") {
      // Same four silent paths as STILLDUR had.
      if (parts.size() < 2) {
        failRemoteCommand("expected an alpha, 0-255");
        return;
      }
      int alpha = 0;
      try {
        alpha = std::stoi(parts[1]);
      } catch (...) {
        failRemoteCommand("expected an alpha 0-255, got \"" + parts[1] + "\"");
        return;
      }
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("no cue selected");
        return;
      }
      if (cue->kind != CueKind::LowerThird) {
        failRemoteCommand("the background alpha belongs to a Lower Third");
        return;
      }
      cue->lowerThirdBgAlpha = std::clamp(alpha, 0, 255);
      triggerToast("overlay alpha " + std::to_string(cue->lowerThirdBgAlpha));
      markProjectDirty();
      return;
    }
    if (command == "CLEAROVERLAY") {
      clearOverlay();
      return;
    }
    if (command == "BROWSER") {
      // BROWSER <url> still makes a cue, because that is what it has always
      // done. The sub-verbs drive the page that is already live on the focused
      // deck -- scrolling it, clicking through whatever it has put in the way,
      // and going back if that was the wrong link.
      const std::string first = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      const bool isSubVerb =
        first == "SCROLL" || first == "CLICK" || first == "SCROLLBAR" ||
        first == "BACK" || first == "FORWARD" || first == "RELOAD" ||
        first == "URL" || first == "TOP" || first == "BOTTOM" ||
        first == "INTERACT" || first == "TYPE" || first == "KEY";
      if (!isSubVerb) {
        std::string url = joinParts(parts, 1);
        if (!url.empty()) {
          addBrowserCue(url);
        }
        return;
      }

      deckboy::platform::browser::BrowserRenderer* page = liveBrowserRenderer();
      if (!page) {
        failRemoteCommand("BROWSER: no browser cue is live on this deck");
        return;
      }
      if (first == "SCROLL") {
        // One argument scrolls vertically, which is what a page needs 99 times
        // in 100; two scroll both ways.
        int dy = 0;
        int dx = 0;
        try {
          if (parts.size() > 2) {
            dy = std::stoi(parts[2]);
          } else {
            failRemoteCommand("BROWSER SCROLL: expected pixels (negative is up)");
            return;
          }
          if (parts.size() > 3) {
            dx = dy;
            dy = std::stoi(parts[3]);
          }
        } catch (...) {
          failRemoteCommand("BROWSER SCROLL: expected a number");
          return;
        }
        // SAY SO WHEN THE BACKEND CANNOT DO IT.
        //
        // These are delivered as JavaScript, and only the Windows WebView2
        // backend implements executeJavaScript today -- the Linux Xvfb path
        // and the macOS scaffold both return false. Reporting OK for a command
        // that did nothing is the exact failure this codebase keeps finding;
        // an honest ERR is worth more than a tidy reply.
        if (!page->scrollBy(dx, dy)) {
          failRemoteCommand("BROWSER SCROLL: this browser backend cannot drive the page");
          return;
        }
        remoteCommandDetail_ = "scrolled " + std::to_string(dy);
        return;
      }
      if (first == "TOP" || first == "BOTTOM") {
        if (!page->scrollBy(0, first == "TOP" ? -100000 : 100000)) {
          failRemoteCommand("BROWSER: this browser backend cannot drive the page");
        }
        return;
      }
      if (first == "CLICK") {
        // Fractions of the frame, so a Companion button or a click in the
        // preview means the same thing at any raster size.
        double fx = 0.5;
        double fy = 0.5;
        try {
          if (parts.size() > 3) {
            fx = deckboy::core::utils::finiteStod(parts[2]);
            fy = deckboy::core::utils::finiteStod(parts[3]);
          }
        } catch (...) {
          failRemoteCommand("BROWSER CLICK: expected two fractions 0..1");
          return;
        }
        if (fx < 0.0 || fx > 1.0 || fy < 0.0 || fy > 1.0) {
          failRemoteCommand("BROWSER CLICK: fractions must be 0..1");
          return;
        }
        if (!page->clickAtFraction(fx, fy)) {
          failRemoteCommand("BROWSER CLICK: this browser backend cannot drive the page");
          return;
        }
        return;
      }
      if (first == "SCROLLBAR") {
        const bool show = parts.size() > 2 && toUpper(parts[2]) == "ON";
        if (!page->setScrollbarsVisible(show)) {
          failRemoteCommand("BROWSER SCROLLBAR: this browser backend cannot drive the page");
          return;
        }
        project_.browserScrollbars = show;
        markProjectDirty();
        remoteCommandDetail_ = show ? "scrollbar shown" : "scrollbar hidden";
        return;
      }
      if (first == "TYPE") {
        // Types into whatever the page has focused. The reason this exists is
        // logging in: a click can dismiss a banner, but only a keystroke gets
        // past a sign-in form.
        const std::string text = joinParts(parts, 2);
        if (text.empty()) {
          failRemoteCommand("BROWSER TYPE: expected some text");
          return;
        }
        if (!page->sendText(text)) {
          failRemoteCommand("BROWSER TYPE: this browser backend cannot type");
          return;
        }
        remoteCommandDetail_ = std::to_string(text.size()) + " characters";
        return;
      }
      if (first == "KEY") {
        const std::string name = parts.size() > 2 ? parts[2] : std::string();
        if (name.empty()) {
          failRemoteCommand("BROWSER KEY: expected Enter|Tab|Backspace|Escape");
          return;
        }
        if (!page->sendKey(name)) {
          failRemoteCommand("BROWSER KEY: this backend cannot send \"" + name + "\"");
          return;
        }
        return;
      }
      if (first == "INTERACT") {
        // The hand icon, as a verb. Shows the real browser window so the
        // operator can click, scroll, type and LOG IN -- the things no
        // synthetic event can do.
        const bool want = parts.size() > 2 ? (toUpper(parts[2]) == "ON")
                                           : !page->isInteractive();
        if (!page->setInteractive(want)) {
          failRemoteCommand("BROWSER INTERACT: this browser backend has no hands-on mode");
          return;
        }
#if defined(__linux__)
        remoteCommandDetail_ = want ? "hands-on: clicks and keys go to the page"
                                    : "hands-on off";
#else
        remoteCommandDetail_ = want ? "browser window shown - click, type, log in"
                                    : "browser window hidden";
#endif
        return;
      }
      if (first == "BACK") {
        page->goBack();
        return;
      }
      if (first == "FORWARD") {
        page->goForward();
        return;
      }
      if (first == "RELOAD") {
        page->reload();
        return;
      }
      if (first == "URL") {
        const std::string url = joinParts(parts, 2);
        if (url.empty()) {
          failRemoteCommand("BROWSER URL: expected an address");
          return;
        }
        page->loadUrl(url);
        remoteCommandDetail_ = url;
        return;
      }
      return;
    }
    if (command == "AUDIO") {
      if (parts.size() > 1) {
        std::string value = toUpper(parts[1]);
        if (value == "NEXT") {
          cycleAudioOutputDevice(1);
        } else if (value == "PREV" || value == "PREVIOUS") {
          cycleAudioOutputDevice(-1);
        } else if (value == "DEFAULT") {
          setAudioOutputDevice("");
        } else {
          setAudioOutputDevice(joinParts(parts, 1));
        }
      } else {
        // Where the sound is actually going, next to what was asked for and
        // what the system plays to: the three answers a "no sound" or "wrong
        // speakers" report needs, and the three that disagreed when a Mac
        // kept playing into its speakers with headphones in.
        const Deck& deck = focusedDeck();
        const DeckRuntime* rt = runtimeForDeck(project_.focusedDeckIndex);
        const std::string on = rt ? audioStreamDeviceName(rt->audioStream) : std::string();
        const std::string system = systemDefaultPlaybackName();
        const std::string desk = audioStreamDeviceName(uiAudioStream_);
        remoteCommandDetail_ =
          "asks " + (deck.audioOutputDeviceName.empty() ? std::string("system output")
                                                         : deck.audioOutputDeviceName) +
          " | on " + (on.empty() ? std::string("no device") : on) +
          " | system output " + (system.empty() ? std::string("none") : system) +
          " | desk sounds on " + (desk.empty() ? std::string("no device") : desk);
      }
      return;
    }
    if (command == "DISPLAY") {
      if (parts.size() > 1) {
        std::string value = toUpper(parts[1]);
        if (value == "NONE" || value == "NOSCREEN" || value == "OFF") {
          // NO SCREEN: feeds only (NDI, Spout, DeckLink, ST 2110, a stream).
          // DISPLAY NONE [WxH] [rate|AUTO]: its own raster and rate.
          int w = 0, h = 0;
          double hz = -1.0;
          for (std::size_t i = 2; i < parts.size(); ++i) {
            const std::string arg = toUpper(parts[i]);
            const auto x = arg.find('X');
            try {
              if (arg == "AUTO") {
                hz = 0.0;
              } else if (x != std::string::npos && x > 0 && x + 1 < arg.size()) {
                w = std::stoi(arg.substr(0, x));
                h = std::stoi(arg.substr(x + 1));
              } else {
                hz = deckboy::core::utils::finiteStod(arg);
              }
            } catch (...) {
              failRemoteCommand("DISPLAY NONE: '" + parts[i] + "' is not WIDTHxHEIGHT, a rate or AUTO");
              return;
            }
          }
          if (!setFocusedOutputNoScreen(true)) {
            failRemoteCommand("DISPLAY: no screen could not be set");
          } else if (w > 0 || hz >= 0.0) {
            setFocusedNoScreenFormat(w, h, hz);
          }
        } else if (value == "NEXT") {
          cycleOutputDisplay(1);
        } else if (value == "PREV" || value == "PREVIOUS") {
          cycleOutputDisplay(-1);
        } else {
          try {
            int displayIndex = std::stoi(parts[1]);
            setOutputDisplayIndex(std::max(0, displayIndex - 1));
          } catch (...) {
          }
        }
      }
      return;
    }
    if (command == "ROUTE") {
      triggerToast("route command: removed");
      return;
    }
    if (command == "LAYER") {
      triggerToast("layer command: removed");
      return;
    }
    if (command == "LAYERNAME") {
      // Layer names removed (single-deck).
      return;
    }
    if (command == "CANVAS" || command == "VIEW" || command == "WARP" || command == "BLEND") {
      std::string forwarded = "VIDEO " + command;
      if (parts.size() > 1) {
        forwarded += " " + joinParts(parts, 1);
      }
      handleRemoteCommand(forwarded);
      return;
    }
    if (command == "VIDEO" || command == "OUTPUTMODE") {
      if (parts.size() <= 1) {
        std::string canvasLabel = project_.outputCanvasEnabled
          ? (" canvas " + std::to_string(project_.outputCanvasWidth) + "x" + std::to_string(project_.outputCanvasHeight))
          : " canvas off";
        triggerToast("video: " + outputSizingModeLabel() + " " + outputResolutionLabelForOutput(project_.focusedOutputIndex)
          + " @" + outputRefreshRateLabel() + " " + outputBitDepthModeLabel() + canvasLabel);
        return;
      }

      auto applyRasterToken = [&](std::string token) -> bool {
        token = toUpper(trim(token));
        double hzOverride = -1.0;
        auto atPos = token.find('@');
        if (atPos != std::string::npos && atPos + 1 < token.size()) {
          try {
            hzOverride = deckboy::core::utils::finiteStod(token.substr(atPos + 1));
          } catch (...) {
            hzOverride = -1.0;
          }
          token = token.substr(0, atPos);
        }
        auto xPos = token.find('X');
        if (xPos == std::string::npos || xPos == 0 || xPos + 1 >= token.size()) {
          return false;
        }
        try {
          int w = std::stoi(token.substr(0, xPos));
          int h = std::stoi(token.substr(xPos + 1));
          if (w > 0 && h > 0) {
            setOutputSizingModeFixed(w, h);
            if (hzOverride >= 0.0) {
              setOutputRefreshRate(hzOverride);
            }
            return true;
          }
        } catch (...) {
        }
        return false;
      };

      auto parsePointToken = [&](std::string token) -> std::optional<std::pair<int, int>> {
        token = trim(token);
        if (token.empty()) {
          return std::nullopt;
        }
        size_t split = token.find(',');
        if (split == std::string::npos) {
          split = token.find('x');
        }
        if (split == std::string::npos) {
          split = token.find('X');
        }
        if (split == std::string::npos || split == 0 || split + 1 >= token.size()) {
          return std::nullopt;
        }
        try {
          int x = std::stoi(token.substr(0, split));
          int y = std::stoi(token.substr(split + 1));
          return std::make_pair(x, y);
        } catch (...) {
          return std::nullopt;
        }
      };

      auto parseBlendValue = [&](size_t tokenIndex) -> std::optional<float> {
        auto value = parseNumber(tokenIndex);
        if (!value) {
          return std::nullopt;
        }
        float normalized = static_cast<float>(*value);
        if (std::abs(normalized) > 1.0f) {
          normalized /= 100.0f;
        }
        return normalized;
      };

      std::string value = toUpper(parts[1]);
      if (value == "OUTPUT" || value == "OUT") {
        if (parts.size() <= 2) {
          triggerToast("output: " + outputLabel(project_.focusedOutputIndex)
            + " host:" + deckLabel(focusedOutput().hostDeckIndex));
          return;
        }
        std::string outputArg = toUpper(parts[2]);
        if (outputArg == "NEXT") {
          cycleFocusedOutput(1);
          return;
        }
        if (outputArg == "PREV" || outputArg == "PREVIOUS") {
          cycleFocusedOutput(-1);
          return;
        }
        if (outputArg == "ADD" || outputArg == "NEW" || outputArg == "CREATE") {
          // Every output kind, and an unknown one is refused: this answered
          // OK to "ADD MULTIVIEW" and quietly made a window.
          std::string newType = "window";
          if (parts.size() > 3) {
            const std::string typeArg = toUpper(parts[3]);
            if (typeArg == "STREAM") newType = "stream";
            else if (typeArg == "MULTIVIEW" || typeArg == "MULTI") newType = "multiview";
            else if (typeArg == "PRESENTER" || typeArg == "NOTES") newType = "presenter";
            else if (typeArg == "PROMPTER" || typeArg == "TELEPROMPTER") newType = "prompter";
            else if (typeArg == "SCOPES" || typeArg == "SCOPE") newType = "scopes";
            else if (typeArg != "WINDOW" && typeArg != "DISPLAY") {
              failRemoteCommand("VIDEO OUTPUT ADD: WINDOW | STREAM | MULTIVIEW | PRESENTER | PROMPTER | SCOPES");
              return;
            }
          }
          addOutput(project_.focusedDeckIndex, newType);
          return;
        }
        if (outputArg == "ON" || outputArg == "ENABLE") {
          setFocusedOutputEnabled(true);
          return;
        }
        if (outputArg == "OFF" || outputArg == "DISABLE") {
          setFocusedOutputEnabled(false);
          return;
        }
        if (outputArg == "TOGGLE") {
          toggleFocusedOutputEnabled();
          return;
        }
        if (outputArg == "ASSIGN") {
          std::optional<int> layer;
          if (parts.size() > 3) {
            try {
              layer = std::stoi(parts[3]);
            } catch (...) {
              layer = std::nullopt;
            }
          }
          // IT CAN ACT NOW. This used to refuse with "per-deck output
          // routing is not available yet" -- correctly, because every output
          // composited the programme whatever it was told. Super Deckboy is
          // that routing, so the refusal is gone and the verb does what its
          // name has always said.
          if (!assignFocusedDeckToFocusedOutput(layer)) {
            failRemoteCommand("VIDEO OUTPUT ASSIGN: already on this output, or "
                              "no such deck or output");
          }
          return;
        }
        if (outputArg == "UNASSIGN") {
          if (!unassignDeckFromOutput(project_.focusedDeckIndex,
                                      project_.focusedOutputIndex)) {
            failRemoteCommand("VIDEO OUTPUT UNASSIGN: this deck is not on this "
                              "output, or it is the only thing on it");
          }
          return;
        }
        if (outputArg == "LAYER") {
          // No argument: report the whole stack, which is the only way to see
          // it over the wire and the first thing a test asks for.
          if (parts.size() <= 3) {
            const OutputTarget& out = focusedOutput();
            std::ostringstream report;
            report << layerLetter(0) << ":" << deckLabel(out.hostDeckIndex);
            for (std::size_t i = 0; i < out.layerDecks.size(); ++i) {
              report << " | " << layerLetter(static_cast<int>(i) + 1) << ":"
                     << deckLabel(out.layerDecks[i].deckIndex);
            }
            remoteCommandDetail_ = report.str();
            return;
          }
          auto parsed = parseNumber(3);
          if (!parsed) {
            failRemoteCommand("VIDEO OUTPUT LAYER: expected a layer number "
                              "(1 is the base)");
            return;
          }
          // Spoken as 1 = the base, because that is how the UI numbers them;
          // stored as 0 = the base.
          const int wanted = static_cast<int>(std::lround(*parsed)) - 1;
          if (!setDeckOutputAssignmentLayer(project_.focusedDeckIndex,
                                            project_.focusedOutputIndex, wanted)) {
            failRemoteCommand("VIDEO OUTPUT LAYER: this deck is not on this "
                              "output, or it is already at that layer");
          }
          return;
        }
        if (outputArg == "LAYERBLEND") {
          // VIDEO OUTPUT LAYERBLEND            -> the focused playlist's blend on the focused output
          // VIDEO OUTPUT LAYERBLEND <mode>|NEXT|LIST
          const OutputTarget& out = focusedOutput();
          const OutputLayer* layer = nullptr;
          for (const OutputLayer& candidate : out.layerDecks) {
            if (candidate.deckIndex == project_.focusedDeckIndex) {
              layer = &candidate;
              break;
            }
          }
          const std::string want = parts.size() > 3 ? toLower(parts[3]) : std::string();
          if (want == "list") {
            std::string names;
            for (const auto& m : vjBlendModes()) names += (names.empty() ? "" : " ") + m;
            remoteCommandDetail_ = std::to_string(vjBlendModes().size()) + ": " + names;
            return;
          }
          if (!layer) {
            failRemoteCommand("VIDEO OUTPUT LAYERBLEND: " + deckLabel(project_.focusedDeckIndex) +
                              " is not a layer on " + outputLabel(project_.focusedOutputIndex) +
                              " (the base has no blend: it is what the layers blend with)");
            return;
          }
          const std::string current = layer->blendMode.empty() ? std::string("dissolve") : layer->blendMode;
          if (want.empty()) {
            remoteCommandDetail_ = current;
            return;
          }
          const std::string mode = want == "next" ? vjBlendModeAfter(current) : want;
          if (!isVjBlendMode(mode)) {
            failRemoteCommand("VIDEO OUTPUT LAYERBLEND: unknown mode " + want + " (LIST names them)");
            return;
          }
          setLayerBlend(project_.focusedDeckIndex, project_.focusedOutputIndex, mode);
          remoteCommandDetail_ = mode;
          return;
        }
        if (outputArg == "LAYERWARP") {
          // VIDEO OUTPUT LAYERWARP
          //   -> the focused playlist's corner pin on the focused output
          // VIDEO OUTPUT LAYERWARP OFF
          // VIDEO OUTPUT LAYERWARP <tlx> <tly> <trx> <try> <brx> <bry> <blx> <bly>
          //
          // Eight numbers, clockwise from the top left, each a FRACTION of
          // the layer's own rect -- so a pin means the same thing after the
          // layer is moved or resized. The output's warp is in pixels for
          // the opposite reason: its raster does not move.
          OutputTarget& out = focusedOutputMutable();
          OutputLayer* layer = nullptr;
          for (OutputLayer& candidate : out.layerDecks) {
            if (candidate.deckIndex == project_.focusedDeckIndex) {
              layer = &candidate;
              break;
            }
          }
          if (!layer) {
            // The HOST is not a layer and has no pin of its own -- the
            // output's warp is its mapping. Saying so is better than
            // silently doing nothing to a deck that is plainly on the output.
            failRemoteCommand("VIDEO OUTPUT LAYERWARP: " +
                              deckLabel(project_.focusedDeckIndex) +
                              " is not a layer on " + outputLabel(project_.focusedOutputIndex) +
                              " (the base uses "
                              "the output's own warp)");
            return;
          }
          if (parts.size() <= 3) {
            std::ostringstream report;
            report << (layer->warpEnabled ? "on" : "off");
            if (layer->warpEnabled) {
              report << " " << layer->warpTopLeftX << "," << layer->warpTopLeftY
                     << " " << layer->warpTopRightX << "," << layer->warpTopRightY
                     << " " << layer->warpBottomRightX << "," << layer->warpBottomRightY
                     << " " << layer->warpBottomLeftX << "," << layer->warpBottomLeftY
                     << (layer->warpPerspective ? " perspective" : " linear");
            }
            remoteCommandDetail_ = report.str();
            return;
          }
          const std::string mode = toUpper(parts[3]);
          if (mode == "OFF" || mode == "RESET" || mode == "NONE") {
            layer->warpEnabled = false;
            layer->warpTopLeftX = layer->warpTopLeftY = 0.0f;
            layer->warpTopRightX = layer->warpTopRightY = 0.0f;
            layer->warpBottomRightX = layer->warpBottomRightY = 0.0f;
            layer->warpBottomLeftX = layer->warpBottomLeftY = 0.0f;
            markProjectDirty();
            remoteCommandDetail_ = "off";
            return;
          }
          // VIDEO OUTPUT LAYERWARP MODE linear|perspective -- how the pinned
          // picture is drawn between its corners. Kept when the pin is off,
          // so it is already right the next time the pin goes on.
          if (mode == "MODE") {
            const std::string how = parts.size() > 4 ? toUpper(parts[4]) : std::string();
            if (how == "PERSPECTIVE" || how == "PERSP" || how == "PROJECTIVE") {
              layer->warpPerspective = true;
            } else if (how == "LINEAR") {
              layer->warpPerspective = false;
            } else if (how.empty()) {
              remoteCommandDetail_ = layer->warpPerspective ? "perspective" : "linear";
              return;
            } else {
              failRemoteCommand("VIDEO OUTPUT LAYERWARP MODE: linear or perspective");
              return;
            }
            markProjectDirty();
            remoteCommandDetail_ = layer->warpPerspective ? "perspective" : "linear";
            return;
          }
          if (parts.size() < 11) {
            failRemoteCommand("VIDEO OUTPUT LAYERWARP: expected OFF, MODE, or eight "
                              "numbers clockwise from the top left");
            return;
          }
          float corners[8];
          for (int i = 0; i < 8; ++i) {
            // `corner`, not `value`: the VIDEO branch already has a `value`
            // in scope and hiding it is what the warnings audit fails on.
            auto corner = parseNumber(3 + i);
            if (!corner) {
              failRemoteCommand("VIDEO OUTPUT LAYERWARP: '" + parts[3 + i] +
                                "' is not a number");
              return;
            }
            // A corner may legitimately go outside the layer -- that is what
            // pinning onto a bigger surface looks like -- but not so far that
            // the quad turns inside out or leaves the raster entirely.
            corners[i] = std::clamp(static_cast<float>(*corner), -2.0f, 2.0f);
          }
          layer->warpTopLeftX = corners[0];  layer->warpTopLeftY = corners[1];
          layer->warpTopRightX = corners[2]; layer->warpTopRightY = corners[3];
          layer->warpBottomRightX = corners[4]; layer->warpBottomRightY = corners[5];
          layer->warpBottomLeftX = corners[6];  layer->warpBottomLeftY = corners[7];
          layer->warpEnabled = true;
          markProjectDirty();
          remoteCommandDetail_ = "on for " + deckLabel(project_.focusedDeckIndex);
          return;
        }
        if (outputArg == "HOST") {
          if (parts.size() <= 3) {
            setFocusedOutputHostDeck(project_.focusedDeckIndex);
            return;
          }
          std::optional<int> targetDeck = parseDeckReferenceToken(parts[3]);
          if (!targetDeck && parts.size() > 4) {
            targetDeck = parseDeckReferenceToken(joinParts(parts, 3));
          }
          if (targetDeck) {
            setFocusedOutputHostDeck(*targetDeck);
          }
          return;
        }
        if (outputArg == "TYPE") {
          if (parts.size() <= 3) {
            const OutputTarget& focused = focusedOutput();
            triggerToast("type: " + normalizeOutputType(focused.outputType));
            return;
          }
          std::string typeArg = toUpper(parts[3]);
          if (typeArg == "WINDOW" || typeArg == "DISPLAY") {
            setFocusedOutputType("window");
            return;
          }
          if (typeArg == "STREAM") {
            setFocusedOutputType("stream");
            return;
          }
          if (typeArg == "MULTIVIEW" || typeArg == "MULTI") {
            setFocusedOutputType("multiview");
            return;
          }
          if (typeArg == "PROMPTER" || typeArg == "TELEPROMPTER") {
            setFocusedOutputType("prompter");
            return;
          }
          if (typeArg == "PRESENTER" || typeArg == "NOTES") {
            setFocusedOutputType("presenter");
            return;
          }
          if (typeArg == "SCOPES" || typeArg == "SCOPE") {
            setFocusedOutputType("scopes");
            return;
          }
          // Said, not swallowed: an unrecognised type used to return quietly
          // and leave the output exactly as it was.
          failRemoteCommand("output type: expected window|stream|multiview|presenter|prompter|scopes, got "
                            + parts[3]);
          return;
        }
        if (outputArg == "MIRROR") {
          if (parts.size() <= 3) {
            cycleFocusedOutputMirrorSource(1);
            return;
          }
          std::string mirrorArg = toUpper(parts[3]);
          if (mirrorArg == "OFF" || mirrorArg == "NONE") {
            setFocusedOutputMirrorSource(-1);
            return;
          }
          if (mirrorArg == "NEXT") {
            cycleFocusedOutputMirrorSource(1);
            return;
          }
          if (mirrorArg == "PREV" || mirrorArg == "PREVIOUS") {
            cycleFocusedOutputMirrorSource(-1);
            return;
          }
          try {
            int sourceOutput = std::stoi(parts[3]);
            setFocusedOutputMirrorSource(std::max(0, sourceOutput - 1));
          } catch (...) {
          }
          return;
        }
        if (outputArg == "ALPHA" || outputArg == "DIM" || outputArg == "OPACITY") {
          if (parts.size() <= 3) {
            int pct = static_cast<int>(std::lround(std::clamp(focusedOutput().outputAlpha, 0.0f, 1.0f) * 100.0f));
            triggerToast("output alpha: " + std::to_string(pct) + "%");
            return;
          }
          std::string alphaArg = toUpper(parts[3]);
          if (alphaArg == "UP" || alphaArg == "+" || alphaArg == "INC") {
            setFocusedOutputAlpha(focusedOutput().outputAlpha + 0.05f);
            return;
          }
          if (alphaArg == "DOWN" || alphaArg == "-" || alphaArg == "DEC") {
            setFocusedOutputAlpha(focusedOutput().outputAlpha - 0.05f);
            return;
          }
          if (alphaArg == "ON") {
            setFocusedOutputAlpha(1.0f);
            return;
          }
          if (alphaArg == "OFF") {
            setFocusedOutputAlpha(0.0f);
            return;
          }
          try {
            double alpha = deckboy::core::utils::finiteStod(parts[3]);
            if (alpha > 1.0) {
              alpha /= 100.0;
            }
            setFocusedOutputAlpha(static_cast<float>(alpha));
          } catch (...) {
          }
          return;
        }
        if (outputArg == "DELAY" || outputArg == "LATENCY") {
          if (parts.size() <= 3) {
            triggerToast("output delay: " + std::to_string(focusedOutput().outputDelayMs) + " ms");
            return;
          }
          std::string delayArg = toUpper(parts[3]);
          if (delayArg == "OFF" || delayArg == "NONE") {
            setFocusedOutputDelayMs(0);
            return;
          }
          if (delayArg == "UP" || delayArg == "+" || delayArg == "INC") {
            setFocusedOutputDelayMs(focusedOutput().outputDelayMs + 100);
            return;
          }
          if (delayArg == "DOWN" || delayArg == "-" || delayArg == "DEC") {
            setFocusedOutputDelayMs(focusedOutput().outputDelayMs - 100);
            return;
          }
          try {
            setFocusedOutputDelayMs(std::stoi(parts[3]));
          } catch (...) {
          }
          return;
        }
        if (outputArg == "OVERLAY" || outputArg == "TIMEOVERLAY") {
          if (parts.size() <= 3) {
            toggleFocusedOutputTimeOverlayEnabled();
            return;
          }
          if (auto state = parseToggleWord(3); state) {
            setFocusedOutputTimeOverlayEnabled(*state);
          }
          return;
        }
        if (outputArg == "COLORSPACE" || outputArg == "COLOR" || outputArg == "SPACE") {
          size_t colorTokenIndex = 3;
          if (outputArg == "COLOR" && parts.size() > 4 && toUpper(parts[3]) == "SPACE") {
            colorTokenIndex = 4;
          }
          if (parts.size() <= colorTokenIndex) {
            triggerToast("color space: " + toUpper(normalizeOutputColorSpace(focusedOutput().outputColorSpace)));
            return;
          }
          std::string colorArg = toUpper(parts[colorTokenIndex]);
          if (colorArg == "NEXT") {
            cycleFocusedOutputColorSpace(1);
            return;
          }
          if (colorArg == "PREV" || colorArg == "PREVIOUS") {
            cycleFocusedOutputColorSpace(-1);
            return;
          }
          setFocusedOutputColorSpace(parts[colorTokenIndex]);
          return;
        }
        if (outputArg == "LAYOUT" || outputArg == "MODE") {
          if (parts.size() <= 3) {
            triggerToast("layout: " + normalizeOutputLayoutMode(focusedOutput().outputLayoutMode));
            return;
          }
          std::string modeArg = toUpper(parts[3]);
          if (modeArg == "NEXT") {
            cycleFocusedOutputLayoutMode(1);
            return;
          }
          if (modeArg == "PREV" || modeArg == "PREVIOUS") {
            cycleFocusedOutputLayoutMode(-1);
            return;
          }
          if (modeArg == "SPAN") {
            setFocusedOutputLayoutMode("span");
            return;
          }
          if (modeArg == "DUP" || modeArg == "DUPLICATE" || modeArg == "CLONE") {
            setFocusedOutputLayoutMode("duplicate");
            return;
          }
          return;
        }
        if (outputArg == "FLIP") {   // VIDEO OUTPUT FLIP [OFF|H|V|BOTH|NEXT]: the picture mirrored (Settings > Mirror)
          const OutputTarget& o = focusedOutput();
          const int now = (o.outputFlipHorizontal ? 1 : 0) | (o.outputFlipVertical ? 2 : 0);
          if (parts.size() <= 3) {
            remoteCommandDetail_ = outputFlipLabel(now);
            return;
          }
          const std::string to = toUpper(parts[3]);
          const int flips = to == "OFF" || to == "NONE" ? 0 : to == "H" || to == "HORIZONTAL" ? 1
                          : to == "V" || to == "VERTICAL" ? 2 : to == "BOTH" || to == "HV" ? 3
                          : to == "NEXT" ? (now + 1) % 4 : -1;
          if (flips < 0) {
            failRemoteCommand("VIDEO OUTPUT FLIP OFF, H, V, BOTH or NEXT");
            return;
          }
          setFocusedOutputFlips(flips);
          remoteCommandDetail_ = outputFlipLabel(flips);
          return;
        }
        if (outputArg == "ORIENTATION" || outputArg == "ORIENT" || outputArg == "ROTATE" || outputArg == "ROT") {
          if (parts.size() <= 3) {
            triggerToast("orientation: " + outputOrientationLabel(focusedOutput().outputOrientationDegrees));
            return;
          }
          std::string rotateArg = toUpper(parts[3]);
          if (rotateArg == "NEXT" || rotateArg == "CW" || rotateArg == "RIGHT") {
            cycleFocusedOutputOrientation(1);
            return;
          }
          if (rotateArg == "PREV" || rotateArg == "PREVIOUS" || rotateArg == "CCW" || rotateArg == "LEFT") {
            cycleFocusedOutputOrientation(-1);
            return;
          }
          if (rotateArg == "RESET" || rotateArg == "NORMAL") {
            setFocusedOutputOrientationDegrees(0);
            return;
          }
          try {
            setFocusedOutputOrientationDegrees(std::stoi(parts[3]));
          } catch (...) {
          }
          return;
        }
        if (outputArg == "TESTCARD" || outputArg == "TEST") {
          if (parts.size() <= 3) {
            toggleFocusedOutputTestCardEnabled();
            return;
          }
          std::string testArg = toUpper(parts[3]);
          if (testArg == "ALL") {
            if (parts.size() > 4) {
              if (auto state = parseToggleWord(4); state) {
                setAllOutputsTestCardEnabled(*state);
              }
            } else {
              setAllOutputsTestCardEnabled(allTestCardToggleTurnsOn());
            }
            return;
          }
          if (testArg == "TOGGLE") {
            toggleFocusedOutputTestCardEnabled();
            return;
          }
          if (auto state = parseToggleWord(3); state) {
            setFocusedOutputTestCardEnabled(*state);
          }
          return;
        }
        try {
          int outputIndex = std::stoi(parts[2]);
          setFocusedOutputIndex(std::max(0, outputIndex - 1));
        } catch (...) {
          // NOT SILENTLY OK. Anything that is not a number here is a sub-verb
          // this branch does not have, and answering OK to one is how
          // "VIDEO OUTPUT SELECT 1" came back successful while selecting
          // nothing -- which then made a measurement of the layer stack look
          // like a product fault.
          failRemoteCommand("VIDEO OUTPUT: no such option '" + parts[2] +
                            "' -- try ADD, ON, OFF, ASSIGN, UNASSIGN, LAYER, "
                            "HOST, TYPE, MIRROR or an output number");
        }
        return;
      }
      if (value == "STREAM") {
        if (parts.size() <= 2) {
          const OutputTarget& output = focusedOutput();
          std::string protocol = normalizeOutputStreamProtocol(output.streamProtocol);
          triggerToast("stream: "
            + std::string(output.streamEnabled ? "on " : "off ")
            + toUpper(protocol)
            + " " + std::to_string(output.streamBitrateKbps) + "k");
          return;
        }
        std::string streamArg = toUpper(parts[2]);
        if (streamArg == "ON") {
          setFocusedOutputStreamEnabled(true);
          return;
        }
        if (streamArg == "OFF") {
          setFocusedOutputStreamEnabled(false);
          return;
        }
        if (streamArg == "TOGGLE") {
          toggleFocusedOutputStreamEnabled();
          return;
        }
        if (streamArg == "SRT" || streamArg == "RTMP") {
          setFocusedOutputStreamProtocol(toLower(streamArg));
          return;
        }
        if ((streamArg == "PROTO" || streamArg == "PROTOCOL") && parts.size() > 3) {
          setFocusedOutputStreamProtocol(toLower(parts[3]));
          return;
        }
        if ((streamArg == "URL" || streamArg == "TARGET") && parts.size() > 3) {
          setFocusedOutputStreamUrl(joinParts(parts, 3));
          return;
        }
        // The stream key. NEVER ECHOED -- not in the reply, not in the toast,
        // not in the show log. It is the one field here that is a credential:
        // anyone holding it can broadcast to the channel, and a value that
        // gets read back is a value that ends up in a screenshot.
        if (streamArg == "KEY" && parts.size() > 3) {
          const std::string key = trim(joinParts(parts, 3));
          project_.outputs[project_.focusedOutputIndex].streamKey = key;
          stopOutputStream(project_.focusedOutputIndex);
          markProjectDirty();
          triggerToast("stream key set (" + std::to_string(key.size()) + " chars)");
          remoteCommandDetail_ = "stream key set (" + std::to_string(key.size()) + " chars)";
          return;
        }
        if (streamArg == "KEY") {   // no argument clears it
          project_.outputs[project_.focusedOutputIndex].streamKey.clear();
          stopOutputStream(project_.focusedOutputIndex);
          markProjectDirty();
          triggerToast("stream key cleared");
          return;
        }
        if ((streamArg == "BITRATE" || streamArg == "RATE") && parts.size() > 3) {
          try {
            setFocusedOutputStreamBitrateKbps(std::stoi(parts[3]));
          } catch (...) {
          }
          return;
        }
        return;
      }
      if (value == "CANVAS") {
        if (parts.size() <= 2) {
          std::string label = project_.outputCanvasEnabled
            ? (std::to_string(project_.outputCanvasWidth) + "x" + std::to_string(project_.outputCanvasHeight))
            : "off";
          triggerToast("canvas: " + label);
          return;
        }
        std::string canvasArg = toUpper(parts[2]);
        if (canvasArg == "OFF" || canvasArg == "0") {
          setOutputCanvasMode(false);
          return;
        }
        if (canvasArg == "ON" || canvasArg == "1") {
          if (parts.size() > 3) {
            if (auto size = parsePointToken(parts[3]); size) {
              setOutputCanvasMode(true, size->first, size->second);
              return;
            }
          }
          setOutputCanvasMode(true, project_.outputCanvasWidth, project_.outputCanvasHeight);
          return;
        }
        if (canvasArg == "DISPLAY" || canvasArg == "NATIVE") {
          auto [rasterW, rasterH] = outputRenderSizeForOutput(project_.focusedOutputIndex);
          setOutputCanvasMode(true, rasterW, rasterH);
          return;
        }
        if (canvasArg == "DOUBLE" || canvasArg == "2X") {
          auto [rasterW, rasterH] = outputRenderSizeForOutput(project_.focusedOutputIndex);
          setOutputCanvasMode(true, std::max(320, rasterW * 2), std::max(180, rasterH));
          return;
        }
        if ((canvasArg == "SIZE" || canvasArg == "SET") && parts.size() > 3) {
          if (auto size = parsePointToken(parts[3]); size) {
            setOutputCanvasMode(true, size->first, size->second);
          }
          return;
        }
        if (auto size = parsePointToken(parts[2]); size) {
          setOutputCanvasMode(true, size->first, size->second);
        }
        return;
      }
      if (value == "VIEW" || value == "PAN") {
        if (parts.size() <= 2) {
          // The DECK, deliberately: canvas panning is where this playlist
          // looks within a larger canvas, which did not move with warp.
          const Deck& focused = focusedDeck();
          triggerToast("view: " + std::to_string(focused.canvasViewX) + "," + std::to_string(focused.canvasViewY));
          return;
        }
        std::string viewArg = toUpper(parts[2]);
        if (viewArg == "LEFT" || viewArg == "RIGHT" || viewArg == "UP" || viewArg == "DOWN") {
          int amount = 100;
          if (parts.size() > 3) {
            try {
              amount = std::stoi(parts[3]);
            } catch (...) {
              amount = 100;
            }
          }
          amount = std::clamp(std::abs(amount), 1, 8192);
          if (viewArg == "LEFT") nudgeFocusedDeckCanvasView(-amount, 0);
          if (viewArg == "RIGHT") nudgeFocusedDeckCanvasView(amount, 0);
          if (viewArg == "UP") nudgeFocusedDeckCanvasView(0, -amount);
          if (viewArg == "DOWN") nudgeFocusedDeckCanvasView(0, amount);
          return;
        }
        if (viewArg == "NUDGE" && parts.size() > 4) {
          try {
            int dx = std::stoi(parts[3]);
            int dy = std::stoi(parts[4]);
            nudgeFocusedDeckCanvasView(dx, dy);
          } catch (...) {
          }
          return;
        }
        if (auto point = parsePointToken(parts[2]); point) {
          setFocusedDeckCanvasView(point->first, point->second);
          return;
        }
        if (parts.size() > 3) {
          try {
            int x = std::stoi(parts[2]);
            int y = std::stoi(parts[3]);
            setFocusedDeckCanvasView(x, y);
          } catch (...) {
          }
        }
        return;
      }
      if (value == "WARP") {
        if (parts.size() <= 2) {
          // Reports the OUTPUT, which is where every setter below writes.
          // Reading the deck meant WARP always answered 'off'.
          const OutputTarget& out = focusedOutput();
          triggerToast(std::string("warp: ") + (out.warpEnabled ? "on" : "off")
                       + " (" + toLower(warpModeLabel(out.warpMode)) + ")");
          return;
        }
        std::string warpArg = toUpper(parts[2]);
        if (warpArg == "ON") {
          setFocusedDeckWarpEnabled(true);
          return;
        }
        // WARP EDIT [ON|OFF]          -> the editor on the programme monitor
        // WARP SELECT TL|TR|BR|BL     -> the point typed values and arrows act on
        // WARP SELECT <col> <row>     -> a grid point (1-based)
        // WARP AT <x> <y>             -> put the selected point there, in output
        //                                pixels (percent on a layer's pin)
        if (warpArg == "EDIT") {
          const bool on = parts.size() <= 3 || toUpper(parts[3]) != "OFF";
          if (on && !focusedOutput().warpEnabled && !focusedLayerPin()) {
            setFocusedDeckWarpEnabled(true);
          }
          warpEditMode_ = on;
          remoteCommandDetail_ = on ? "warp editor open" : "warp editor closed";
          return;
        }
        if (warpArg == "SELECT" && parts.size() >= 4) {
          const std::string which = toUpper(parts[3]);
          static const char* kCorners[] = {"TL", "TR", "BR", "BL"};
          int chosen = -1;
          for (int i = 0; i < 4; ++i) {
            if (which == kCorners[i]) chosen = i;
          }
          if (chosen < 0 && parts.size() >= 5) {
            const OutputTarget& out = focusedOutput();
            const int col = std::atoi(parts[3].c_str()) - 1;
            const int row = std::atoi(parts[4].c_str()) - 1;
            if (warpGridActive(out) && col >= 0 && col < out.warpGridCols &&
                row >= 0 && row < out.warpGridRows) {
              chosen = 100 + row * out.warpGridCols + col;
            }
          }
          if (chosen < 0) {
            failRemoteCommand("WARP SELECT: expected TL, TR, BR, BL or a grid <col> <row>");
            return;
          }
          warpSelPoint_ = chosen;
          remoteCommandDetail_ = "selected";
          return;
        }
        if (warpArg == "AT" && parts.size() >= 5) {
          char* endX = nullptr;
          char* endY = nullptr;
          const float vx = deckboy::core::utils::finiteStrtof(parts[3].c_str(), &endX);
          const float vy = deckboy::core::utils::finiteStrtof(parts[4].c_str(), &endY);
          if (endX == parts[3].c_str() || endY == parts[4].c_str()) {
            failRemoteCommand("WARP AT: expected two numbers");
            return;
          }
          if (!setWarpSelectedPointValue(vx, vy)) {
            failRemoteCommand("WARP AT: open the editor (WARP EDIT) and select a point first");
            return;
          }
          float gx = 0.0f;
          float gy = 0.0f;
          warpSelectedPointValue(gx, gy);
          char buf[64];
          std::snprintf(buf, sizeof(buf), "%.1f %.1f", gx, gy);
          remoteCommandDetail_ = buf;
          return;
        }
        if (warpArg == "OFF") {
          setFocusedDeckWarpEnabled(false);
          return;
        }
        if (warpArg == "TOGGLE") {
          toggleFocusedDeckWarpEnabled();
          return;
        }
        if (warpArg == "RESET") {
          resetFocusedDeckWarp();
          return;
        }
        if (warpArg == "MODE") {
          if (parts.size() <= 3) {
            triggerToast("warp mode: " + toLower(warpModeLabel(focusedOutput().warpMode)));
            return;
          }
          std::string modeArg = toUpper(parts[3]);
          if (modeArg == "NEXT") {
            cycleFocusedDeckWarpMode(1);
            return;
          }
          if (modeArg == "PREV" || modeArg == "PREVIOUS") {
            cycleFocusedDeckWarpMode(-1);
            return;
          }
          setFocusedDeckWarpMode(parts[3]);
          return;
        }
        if (warpArg == "LINEAR" || warpArg == "PERSPECTIVE" || warpArg == "PERSP" || warpArg == "PROJECTIVE") {
          setFocusedDeckWarpMode(warpArg);
          return;
        }
        // WARP GRID                     -> the grid, as "5x5 smooth" or "off"
        // WARP GRID <n> | <cols> <rows> -> set its size (2-9), keeping its shape
        // WARP GRID OFF                 -> back to the corner pin alone
        // WARP GRID SMOOTH | STRAIGHT   -> curve through the points, or not
        if (warpArg == "GRID") {
          OutputTarget& out = focusedOutputMutable();
          auto report = [&]() {
            remoteCommandDetail_ = warpGridActive(out)
              ? std::to_string(out.warpGridCols) + "x" + std::to_string(out.warpGridRows) +
                  (out.warpGridSmooth ? " smooth" : " straight")
              : std::string("off");
          };
          if (parts.size() <= 3) {
            report();
            return;
          }
          const std::string g = toUpper(parts[3]);
          if (g == "OFF" || g == "NONE" || g == "0") {
            resizeWarpGrid(out, 0, 0);
          } else if (g == "SMOOTH" || g == "STRAIGHT") {
            out.warpGridSmooth = g == "SMOOTH";
          } else {
            int cols = 0, rows = 0;
            try {
              cols = std::stoi(parts[3]);
              rows = parts.size() > 4 ? std::stoi(parts[4]) : cols;
            } catch (...) {
              failRemoteCommand("warp grid: expected <n>, <cols> <rows>, off, smooth or straight");
              return;
            }
            if (cols < 2 || cols > 9 || rows < 2 || rows > 9) {
              failRemoteCommand("warp grid: 2 to 9 points each way");
              return;
            }
            resizeWarpGrid(out, cols, rows);
            if (!out.warpEnabled) {
              setFocusedDeckWarpEnabled(true);   // a grid that is not drawn edits nothing
            }
          }
          markProjectDirty();
          report();
          return;
        }
        // WARP POINT <col> <row> <dx> <dy> -- one grid point's nudge, in output
        // pixels, counted from 1 at the top left. Corners are the corner pins.
        if (warpArg == "POINT") {
          OutputTarget& out = focusedOutputMutable();
          if (!warpGridActive(out)) {
            failRemoteCommand("warp point: no grid -- WARP GRID <n> first");
            return;
          }
          if (parts.size() < 7) {
            failRemoteCommand("warp point: expected <col> <row> <dx> <dy>");
            return;
          }
          try {
            const int col = std::stoi(parts[3]) - 1;
            const int row = std::stoi(parts[4]) - 1;
            const float dx = deckboy::core::utils::finiteStof(parts[5]);
            const float dy = deckboy::core::utils::finiteStof(parts[6]);
            if (col < 0 || col >= out.warpGridCols || row < 0 || row >= out.warpGridRows) {
              failRemoteCommand("warp point: no point " + parts[3] + "," + parts[4]);
              return;
            }
            if ((col == 0 || col == out.warpGridCols - 1) && (row == 0 || row == out.warpGridRows - 1)) {
              failRemoteCommand("warp point: that is a corner -- move it with WARP <corner> dx dy");
              return;
            }
            const std::size_t i = static_cast<std::size_t>(row * out.warpGridCols + col) * 2;
            out.warpGridOffsets[i] = dx;
            out.warpGridOffsets[i + 1] = dy;
          } catch (...) {
            failRemoteCommand("warp point: expected numbers");
            return;
          }
          markProjectDirty();
          return;
        }
        std::string corner = warpArg;
        size_t deltaIndex = 3;
        if ((warpArg == "MOVE" || warpArg == "ADJUST" || warpArg == "SET") && parts.size() > 3) {
          corner = parts[3];
          deltaIndex = 4;
        }
        if (parts.size() <= deltaIndex + 1) {
          return;
        }
        try {
          float dx = static_cast<float>(deckboy::core::utils::finiteStod(parts[deltaIndex]));
          float dy = static_cast<float>(deckboy::core::utils::finiteStod(parts[deltaIndex + 1]));
          // "<n>%": a share of the output's own picture, for a controller
          // that does not know the projector's pixels (a phone's drag).
          const auto size = outputRenderSizeForOutput(project_.focusedOutputIndex);
          if (!parts[deltaIndex].empty() && parts[deltaIndex].back() == '%') dx = dx / 100.0f * static_cast<float>(size.first);
          if (!parts[deltaIndex + 1].empty() && parts[deltaIndex + 1].back() == '%') dy = dy / 100.0f * static_cast<float>(size.second);
          adjustFocusedDeckWarpCorner(corner, dx, dy);
        } catch (...) {
        }
        return;
      }
      if (value == "BLEND") {
        if (parts.size() <= 2) {
          // Said over the wire too, not only shown: a script can read it.
          const OutputTarget& focused = focusedOutput();
          remoteCommandDetail_ =
            "blend: L" + std::to_string(static_cast<int>(std::lround(focused.edgeBlendLeft * 100.0f))) +
            " R" + std::to_string(static_cast<int>(std::lround(focused.edgeBlendRight * 100.0f))) +
            " T" + std::to_string(static_cast<int>(std::lround(focused.edgeBlendTop * 100.0f))) +
            " B" + std::to_string(static_cast<int>(std::lround(focused.edgeBlendBottom * 100.0f)));
          triggerToast(remoteCommandDetail_);
          return;
        }
        std::string edge = toUpper(parts[2]);
        if (edge == "RESET") {
          setFocusedDeckEdgeBlend("L", 0.0f);
          setFocusedDeckEdgeBlend("R", 0.0f);
          setFocusedDeckEdgeBlend("T", 0.0f);
          setFocusedDeckEdgeBlend("B", 0.0f);
          triggerToast("blend reset");
          return;
        }
        // BLEND CURVE PROJECTOR|LINEAR, BLEND GAMMA <1-3>, BLEND LIFT <0-20 %>:
        // how the focused output's blend fades (types.hpp, edgeBlendProjectorCurve).
        if (edge == "CURVE" || edge == "GAMMA" || edge == "LIFT") {
          OutputTarget& out = focusedOutputMutable();
          const std::string arg = parts.size() > 3 ? toUpper(parts[3]) : std::string();
          if (edge == "CURVE") {
            if (arg != "PROJECTOR" && arg != "LINEAR") {
              failRemoteCommand("BLEND CURVE: expected PROJECTOR or LINEAR");
              return;
            }
            out.edgeBlendProjectorCurve = arg == "PROJECTOR";
          } else {
            const auto amount = parseNumber(3);
            if (edge == "GAMMA" && (!amount || *amount < 1.0 || *amount > 3.0)) {
              failRemoteCommand("BLEND GAMMA: expected 1.0..3.0 (2.2 suits most projectors)");
              return;
            }
            if (edge == "LIFT" && (!amount || *amount < 0.0 || *amount > 20.0)) {
              failRemoteCommand("BLEND LIFT: expected 0..20 percent");
              return;
            }
            if (edge == "GAMMA") out.edgeBlendGamma = static_cast<float>(*amount);
            else out.edgeBlendBlackLift = static_cast<float>(*amount / 100.0);
          }
          markProjectDirty();
          char text[96];
          std::snprintf(text, sizeof(text), "blend %s, gamma %.1f, black lift %d%%",
                        out.edgeBlendProjectorCurve ? "projector" : "linear", out.edgeBlendGamma,
                        static_cast<int>(std::lround(out.edgeBlendBlackLift * 100.0f)));
          remoteCommandDetail_ = text;
          return;
        }
        // BLEND PAIR <output> <overlap px>: the focused output is the LEFT
        // projector and <output> (counted from 1) the right; overlapping by
        // that many projector pixels. Sets both outputs' areas and blends so
        // the overlap shows the same strip of picture on both and fades
        // across exactly it. Each shows a = 1 / (2 - o/P) of the picture's
        // width, P the projector's width: two of them minus the shared strip
        // (a * o/P of the picture) is the whole picture.
        //
        // BLEND STACK <output> <overlap>: the same, one above the other (the
        // focused output on top). Either overlap may be given as a share of
        // the PICTURE instead, "<n>%": a part strip o of the picture is
        // shared when s / (2 - s) = o, so s = 2o / (1 + o).
        if (edge == "PAIR" || edge == "STACK") {
          const bool across = edge == "PAIR";
          const char* verb = across ? "BLEND PAIR" : "BLEND STACK";
          const int first = project_.focusedOutputIndex;
          const auto other = parseNumber(3);
          const int second = other ? static_cast<int>(*other) - 1 : -1;
          const std::string overlapText = parts.size() > 4 ? parts[4] : std::string();
          const bool percent = !overlapText.empty() && overlapText.back() == '%';
          const auto overlap = parseNumber(4, true);
          if (second < 0 || second >= static_cast<int>(project_.outputs.size()) || second == first || !overlap) {
            failRemoteCommand(std::string(verb) + ": expected <other output number> <overlap in pixels, or n% of the picture>");
            return;
          }
          // In the output's own raster: the projector's pixels.
          const auto size = outputRenderSizeForOutput(first);
          const int projectorSide = std::max(16, across ? size.first : size.second);
          double share = 0.0;
          if (percent) {
            const double o = *overlap / 100.0;
            share = o > 0.0 ? 2.0 * o / (1.0 + o) : 0.0;
          } else {
            share = *overlap / projectorSide;
          }
          if (share <= 0.0 || share > 0.49) {
            failRemoteCommand(std::string(verb) + ": the overlap must be 1 to " + std::to_string(projectorSide * 49 / 100) +
                              " pixels (or up to 32% of the picture)");
            return;
          }
          const float crop = static_cast<float>(1.0 - 1.0 / (2.0 - share));
          OutputTarget& a = project_.outputs[static_cast<std::size_t>(first)];
          OutputTarget& b = project_.outputs[static_cast<std::size_t>(second)];
          if (across) {
            a.aoiLeft = 0.0f;  a.aoiRight = crop;
            b.aoiLeft = crop;  b.aoiRight = 0.0f;
            a.edgeBlendLeft = 0.0f;  a.edgeBlendRight = static_cast<float>(share);
            b.edgeBlendLeft = static_cast<float>(share);  b.edgeBlendRight = 0.0f;
            a.aoiTop = a.aoiBottom = b.aoiTop = b.aoiBottom = 0.0f;
            a.edgeBlendTop = a.edgeBlendBottom = b.edgeBlendTop = b.edgeBlendBottom = 0.0f;
          } else {
            a.aoiTop = 0.0f;  a.aoiBottom = crop;
            b.aoiTop = crop;  b.aoiBottom = 0.0f;
            a.edgeBlendTop = 0.0f;  a.edgeBlendBottom = static_cast<float>(share);
            b.edgeBlendTop = static_cast<float>(share);  b.edgeBlendBottom = 0.0f;
            a.aoiLeft = a.aoiRight = b.aoiLeft = b.aoiRight = 0.0f;
            a.edgeBlendLeft = a.edgeBlendRight = b.edgeBlendLeft = b.edgeBlendRight = 0.0f;
          }
          b.edgeBlendProjectorCurve = a.edgeBlendProjectorCurve;
          b.edgeBlendGamma = a.edgeBlendGamma;
          b.edgeBlendBlackLift = a.edgeBlendBlackLift;
          normalizeProject(project_);
          markProjectDirty();
          const int overlapPx = static_cast<int>(std::lround(share * projectorSide));
          remoteCommandDetail_ = "output " + std::to_string(first + 1) + (across ? " left, output " : " top, output ") +
                                 std::to_string(second + 1) + (across ? " right" : " bottom") + ", overlap " +
                                 std::to_string(overlapPx) + " px";
          triggerToast((across ? "blend pair: " : "blend stack: ") + remoteCommandDetail_);
          return;
        }
        // BLEND ROW <first output> <count> <overlap px>: PAIR for a row --
        // outputs first..first+count-1, left to right, each overlapping the
        // next by that many projector pixels. Each shows a = 1 / (n - (n-1)s)
        // of the picture's width (s = overlap / projector width), starting
        // a(1-s) further along than the one before; blended across exactly
        // the strip it shares. (The Screens window's STAGE planner sends it.)
        if (edge == "ROW") {
          const auto firstN = parseNumber(3);
          const auto countN = parseNumber(4);
          const auto overlap = parseNumber(5);
          const int first = firstN ? static_cast<int>(*firstN) - 1 : -1;
          const int n = countN ? static_cast<int>(*countN) : 0;
          if (first < 0 || n < 2 || !overlap || first + n > static_cast<int>(project_.outputs.size())) {
            failRemoteCommand("BLEND ROW: expected <first output> <how many, 2 or more> <overlap in pixels>, "
                              "with that many outputs");
            return;
          }
          const int projectorW = std::max(16, outputRenderSizeForOutput(first).first);
          const double share = *overlap / projectorW;
          if (share <= 0.0 || share > 0.45) {
            failRemoteCommand("BLEND ROW: the overlap must be 1 to " + std::to_string(projectorW * 45 / 100) + " pixels");
            return;
          }
          const double a = 1.0 / (n - (n - 1) * share);
          const OutputTarget& lead = project_.outputs[static_cast<std::size_t>(first)];
          for (int i = 0; i < n; ++i) {
            OutputTarget& o = project_.outputs[static_cast<std::size_t>(first + i)];
            const double left = i * a * (1.0 - share);
            o.aoiLeft = static_cast<float>(left);
            o.aoiRight = static_cast<float>(std::max(0.0, 1.0 - (left + a)));
            o.edgeBlendLeft = i > 0 ? static_cast<float>(share) : 0.0f;
            o.edgeBlendRight = i < n - 1 ? static_cast<float>(share) : 0.0f;
            if (i > 0) {
              o.edgeBlendProjectorCurve = lead.edgeBlendProjectorCurve;
              o.edgeBlendGamma = lead.edgeBlendGamma;
              o.edgeBlendBlackLift = lead.edgeBlendBlackLift;
            }
          }
          normalizeProject(project_);
          markProjectDirty();
          remoteCommandDetail_ = "outputs " + std::to_string(first + 1) + " to " + std::to_string(first + n) +
                                 ", left to right, overlap " + std::to_string(static_cast<int>(std::lround(*overlap))) +
                                 " px";
          triggerToast("blend row: " + remoteCommandDetail_);
          return;
        }
        if (edge == "ALL" && parts.size() > 3) {
          if (auto amount = parseBlendValue(3); amount) {
            setFocusedDeckEdgeBlend("L", *amount);
            setFocusedDeckEdgeBlend("R", *amount);
            setFocusedDeckEdgeBlend("T", *amount);
            setFocusedDeckEdgeBlend("B", *amount);
          }
          return;
        }
        if (parts.size() > 3) {
          if (auto amount = parseBlendValue(3); amount) {
            setFocusedDeckEdgeBlend(edge, *amount);
          }
        }
        return;
      }
      if (value == "REFRESH" || value == "RATE" || value == "HZ") {
        if (parts.size() <= 2) {
          triggerToast("video refresh: " + outputRefreshRateLabel());
          return;
        }
        std::string rateArg = toUpper(parts[2]);
        if (rateArg == "AUTO") {
          setOutputRefreshRate(0.0);
          return;
        }
        if (rateArg == "NEXT") {
          cycleOutputRefreshRate(1);
          return;
        }
        if (rateArg == "PREV" || rateArg == "PREVIOUS") {
          cycleOutputRefreshRate(-1);
          return;
        }
        try {
          setOutputRefreshRate(deckboy::core::utils::finiteStod(parts[2]));
        } catch (...) {
        }
        return;
      }
      if (value == "BITDEPTH" || value == "DEPTH" || value == "FORMAT") {
        if (parts.size() <= 2) {
          triggerToast("video depth: " + outputBitDepthModeLabel() + " (" + outputBitDepthActiveLabelForOutput(project_.focusedOutputIndex) + ")");
          return;
        }
        std::string depthArg = toUpper(parts[2]);
        if (depthArg == "AUTO") {
          setOutputBitDepthMode(0);
          return;
        }
        if (depthArg == "8" || depthArg == "8BIT" || depthArg == "8BPC") {
          setOutputBitDepthMode(8);
          return;
        }
        if (depthArg == "10" || depthArg == "10BIT" || depthArg == "10BPC") {
          setOutputBitDepthMode(10);
          return;
        }
        return;
      }
      if (value == "8BIT" || value == "8BPC") {
        setOutputBitDepthMode(8);
        return;
      }
      if (value == "10BIT" || value == "10BPC") {
        setOutputBitDepthMode(10);
        return;
      }
      if (value == "NATIVE" || value == "AUTO" || value == "DISPLAY") {
        setOutputSizingModeDisplayNative();
        return;
      }
      if (value == "SIZE") {
        if (parts.size() > 2) {
          std::string sub = toUpper(parts[2]);
          if (sub == "DISPLAY" || sub == "NATIVE") {
            setOutputSizingModeDisplayNative();
            return;
          }
        }
        sizeFocusedOutputToSelectedDisplay();
        return;
      }
      if (value == "4K" || value == "UHD" || value == "2160P" || value == "2160") {
        setOutputSizingModeFixed(3840, 2160);
        return;
      }
      if (value == "1440P" || value == "1440") {
        setOutputSizingModeFixed(2560, 1440);
        return;
      }
      if (value == "1080P" || value == "1080") {
        setOutputSizingModeFixed(1920, 1080);
        return;
      }
      if (value == "720P" || value == "720") {
        setOutputSizingModeFixed(1280, 720);
        return;
      }
      if ((value == "CUSTOM" || value == "SET") && parts.size() > 2) {
        applyRasterToken(parts[2]);
        return;
      }
      if (applyRasterToken(value)) {
        return;
      }
      return;
    }
    // THE DASHBOARD, which is a list of commands with labels on.
    //
    // Firing a slot RUNS ITS COMMAND through this same dispatcher, so a slot
    // can do anything the protocol can and needs no dispatch of its own. That
    // is why the on-screen panel and a Companion button are the same feature:
    // both end up here, at DASH <n>, running the line the operator wrote.
    //
    // Guarded against a slot that fires DASH, which would otherwise be a way
    // to build a loop that takes the show down with it.
    // SHOW THE SHORTCUTS PAGE. The same reasoning as DASH SHOW below: a
    // surface that can fire an action should be able to put the page of
    // actions on screen. It was reachable only from the keyboard, which is the
    // one input an operator driving Deckboy from a Stream Deck does not have
    // their hands on.
    // GET PAST THE BOOT SCREEN.
    //
    // Several verbs refuse while the startup dialog is up -- SHORTCUTS and
    // DASH say so in as many words -- and nothing could put it down. The only
    // ways past were a bare show path on the command line or --import, which
    // both mean a scripted run has to have a FILE to hand just to reach the
    // app. That is a real gap for anything driving Deckboy without a keyboard:
    // scripted capture, a Stream Deck at a kiosk, and the driven tests this
    // codebase relies on to prove a control actually works.
    //
    // DISMISS is Escape, exactly: it closes the dialog and chooses NOTHING. It
    // does not start a new show, open a picker or load a recent -- each of
    // those is a separate decision with its own button, and a verb that
    // silently picked one would be a verb that quietly discards whatever was
    // already loaded.
    // SYNTH <shape|mirror|palette> <name>   -- the video synth's LOOK.
    //
    // These three were reachable only by clicking an inspector dropdown, which
    // meant the runtime path -- changing the look of a synth cue that is
    // ALREADY PLAYING -- could not be exercised at all. That is where this
    // class of thing breaks: a control that works on a stopped cue and does
    // nothing, or restarts it, on a live one.
    //
    // NAMED, not indexed, for the same reason AUDIOVIS and MESH are: a surface
    // button sending "7" would follow the enum if a value were ever inserted,
    // and silently start selecting a different picture on every show using it.
    // Palettes especially -- the list has grown twice already.
    //
    // A bare sub-verb is a question, like a bare AUDIOGAIN, so a controller can
    // read the current look back rather than track it.
    // CHIP <voice|duty|noise|env|quantise> ...  -- the 2A03's TIMBRE.
    //
    // SYNTHNOTEON could play a note and nothing could choose what played it,
    // so every part recorded came out as the same pulse at the same duty --
    // four copies of one instrument rather than four voices. Voice and duty
    // are what make Pulse-at-eighth and Pulse-at-half two different parts.
    //
    // Named after the chip rather than SYNTH, which the VIDEO synth already
    // owns. Named values, not indices, for the same reason as everything else
    // on this surface.
    // TONECUE -- make a chip-synth cue.
    //
    // The same gap NDICUE closed: addToneCue() existed and could be reached
    // only from the SOURCE menu, so the one cue kind that is nothing but audio
    // could not be created from a controller, and could not be tested without
    // a human clicking. CHIP, SYNTHNOTEON and the whole keyboard surface all
    // need a tone cue to exist before they do anything.
    if (command == "STING") {
      // STING              -> report it
      // STING ON           -> make the selected tone cue a sting
      // STING PITCH <hz> | LENGTH <s> | SWEEP <semitones> | BODY <0-100>
      //
      // The built-in walk-up sting: generated, not a file. A tone cue with
      // this waveform ENDS by itself, unlike every other signal here.
      Cue* cue = selectedCueMutable();
      if (!cue || cue->kind != CueKind::Tone) {
        failRemoteCommand("STING: select a tone cue first (TONECUE makes one)");
        return;
      }
      ToneSettings& t = cue->tone;
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (sub == "ON") {
        t.waveform = ToneWaveform::Sting;
        markProjectDirty();
        refreshAllLiveCueRuntimes();
        remoteCommandDetail_ = "sting";
        return;
      }
      if (sub.empty()) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "%s | %.0f Hz | %.2f s | %+.1f semitones | body %.0f%%",
                      t.waveform == ToneWaveform::Sting ? "sting"
                                                        : "NOT a sting (set STING ON)",
                      t.stingPitchHz, t.stingSeconds, t.stingSweepSemitones,
                      t.stingBody * 100.0);
        remoteCommandDetail_ = buf;
        return;
      }
      if (parts.size() >= 3) {
        auto parsed = parseNumber(2);
        if (!parsed) {
          failRemoteCommand("STING " + sub + ": expected a number");
          return;
        }
        // REFUSED RATHER THAN CLAMPED, the rule the whole protocol follows:
        // a clamp is what makes wrong units invisible.
        if (sub == "PITCH") {
          if (*parsed < 20.0 || *parsed > 12000.0) {
            failRemoteCommand("STING PITCH: expected 20-12000 Hz");
            return;
          }
          t.stingPitchHz = *parsed;
        } else if (sub == "LENGTH" || sub == "LEN") {
          if (*parsed < 0.05 || *parsed > 10.0) {
            failRemoteCommand("STING LENGTH: expected 0.05-10 seconds");
            return;
          }
          t.stingSeconds = *parsed;
        } else if (sub == "SWEEP") {
          if (*parsed < -24.0 || *parsed > 24.0) {
            failRemoteCommand("STING SWEEP: expected -24 to 24 semitones");
            return;
          }
          t.stingSweepSemitones = *parsed;
        } else if (sub == "BODY") {
          if (*parsed < 0.0 || *parsed > 100.0) {
            failRemoteCommand("STING BODY: expected 0-100");
            return;
          }
          t.stingBody = *parsed / 100.0;
        } else {
          failRemoteCommand("STING: expected ON, PITCH, LENGTH, SWEEP or BODY");
          return;
        }
        markProjectDirty();
        refreshAllLiveCueRuntimes();
        remoteCommandDetail_ = parts[2];
        return;
      }
      failRemoteCommand("STING: expected ON, PITCH, LENGTH, SWEEP or BODY");
      return;
    }
    if (command == "VOICE") {
      // VOICE SAY <text>             -> the selected Voice cue says this; with no Voice cue selected, make one
      // VOICE CHARACTER <name>|CUSTOM, VOICE MODE WORDS|SOUNDS
      // VOICE PITCH <hz> | SIZE <x> | BREATH <0-100>   (CUSTOM's three numbers)
      // VOICE STATUS                 -> what it says, who says it, and whether the speech is ready
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      auto rest = [&](std::size_t from) {
        std::string joined;
        for (std::size_t i = from; i < parts.size(); ++i) joined += (i > from ? " " : "") + parts[i];
        return joined;
      };
      Cue* cue = selectedCueMutable();
      const bool isVoice = cue && cue->kind == CueKind::Tone && cue->tone.waveform == ToneWaveform::Voice;
      if (sub == "SAY") {
        const std::string text = rest(2);
        if (text.empty()) {
          failRemoteCommand("VOICE SAY: expected the words to say");
          return;
        }
        if (isVoice) {
          setVoiceText(*cue, text);
          remoteCommandDetail_ = "voice says: " + text;
        } else {
          addVoiceCue(text);
          remoteCommandDetail_ = "voice cue " + std::to_string(focusedDeck().cues.size());
        }
        return;
      }
      if (sub == "STATUS" || sub.empty()) {
        if (!isVoice) {
          failRemoteCommand("VOICE: select a Voice cue first (VOICE SAY <text> makes one)");
          return;
        }
        const ToneSettings& t = cue->tone;
        std::string speech = "not playing";
        const Deck& deck = focusedDeck();
        const MediaEngine* engine = focusedMediaEngine();
        if (engine && deck.activeIndex == deck.selectedIndex && engine->activeCue() &&
            engine->activeCue()->kind == CueKind::Tone) {
          char buf[64];
          std::snprintf(buf, sizeof(buf), "ready, %.2f s, made to %.2f s", engine->voiceSeconds(),
                        engine->voiceSaidSeconds());
          speech = engine->voiceReady() ? std::string(buf) : std::string("rendering");
        }
        remoteCommandDetail_ = std::string("\"") + t.voiceText + "\" | " + t.voiceCharacter + " | " +
                               (t.voiceSounds ? "SOUNDS" : "WORDS") + " | " + speech;
        return;
      }
      if (!isVoice) {
        failRemoteCommand("VOICE: select a Voice cue first (VOICE SAY <text> makes one)");
        return;
      }
      ToneSettings& t = cue->tone;
      if (sub == "CHARACTER") {
        const std::string name = voiceCastMatch(rest(2));
        if (name.empty()) {
          std::string list;
          for (const std::string& n : voiceCastNames()) list += (list.empty() ? "" : ", ") + n;
          failRemoteCommand("VOICE CHARACTER: expected one of " + list);
          return;
        }
        t.voiceCharacter = name;
        markProjectDirty();
        remoteCommandDetail_ = name;
        return;
      }
      if (sub == "MODE") {
        const std::string mode = parts.size() > 2 ? toUpper(parts[2]) : std::string();
        if (mode != "WORDS" && mode != "SOUNDS") {
          failRemoteCommand("VOICE MODE: expected WORDS or SOUNDS");
          return;
        }
        t.voiceSounds = mode == "SOUNDS";
        markProjectDirty();
        remoteCommandDetail_ = mode;
        return;
      }
      if (sub == "PITCH" || sub == "SIZE" || sub == "BREATH") {
        auto parsed = parseNumber(2);
        if (!parsed) {
          failRemoteCommand("VOICE " + sub + ": expected a number");
          return;
        }
        // Refused, not clamped (see MASTERVOL).
        if (sub == "PITCH") {
          if (*parsed < 50.0 || *parsed > 400.0) {
            failRemoteCommand("VOICE PITCH: expected 50-400 Hz");
            return;
          }
          t.voicePitchHz = *parsed;
        } else if (sub == "SIZE") {
          if (*parsed < 0.8 || *parsed > 1.25) {
            failRemoteCommand("VOICE SIZE: expected 0.8-1.25");
            return;
          }
          t.voiceSize = *parsed;
        } else {
          if (*parsed < 0.0 || *parsed > 100.0) {
            failRemoteCommand("VOICE BREATH: expected 0-100");
            return;
          }
          t.voiceBreath = *parsed / 100.0;
        }
        markProjectDirty();
        remoteCommandDetail_ = parts[2];
        return;
      }
      failRemoteCommand("VOICE: expected SAY, CHARACTER, MODE, PITCH, SIZE, BREATH or STATUS");
      return;
    }
    if (command == "MIC") {
      // MIC                          -> the selected mic cue: input, level, latency
      // MIC ADD [device|TEST]        -> a mic cue (TEST: the built-in test signal)
      // MIC LIST                     -> the inputs this computer has
      // MIC INPUT SETTINGS|TEST|<device> | MIC CHANNEL L|R|STEREO | MIC GAIN <dB>
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      auto rest = [&](std::size_t from) {
        std::string joined;
        for (std::size_t i = from; i < parts.size(); ++i) joined += (i > from ? " " : "") + parts[i];
        return joined;
      };
      if (sub == "LIST") {
        std::string out;
        for (const std::string& name : micInputNames()) out += (out.empty() ? "" : " | ") + name;
        remoteCommandDetail_ = out.empty() ? std::string("no inputs") : out;
        return;
      }
      if (sub == "ADD") {
        const std::string device = rest(2);
        addMicCue(toUpper(device) == "TEST" ? std::string(MediaEngine::kMicTestSignal) : device);
        remoteCommandDetail_ = "mic cue " + std::to_string(focusedDeck().cues.size());
        return;
      }
      Cue* cue = selectedMicCue();
      if (!cue) {
        failRemoteCommand("MIC: select a mic cue first (MIC ADD makes one)");
        return;
      }
      if (sub.empty()) {
        bool clipped = false;
        const float level = micCueLevel(*cue, &clipped);
        char text[96];
        std::snprintf(text, sizeof(text), " level=%.1fdBFS clip=%d channel=%s gain=%.0fdB",
                      level > 0.0f ? 20.0 * std::log10(static_cast<double>(level)) : -90.0,
                      clipped ? 1 : 0, micChannelLabel(cue->micChannel),
                      static_cast<double>(cue->audioGainDb));
        int latency = 0, drift = 0, underruns = 0, dropped = 0;
        if (MediaEngine* engine = engineHoldingMicCue(*cue)) {
          latency = engine->micLatencyMs();
          drift = engine->micDriftPpm();
          underruns = engine->micUnderruns();
          dropped = engine->micDropped();
        }
        remoteCommandDetail_ = "input=" + micCueInputLabel(*cue) + text +
                               " latency_ms=" + std::to_string(latency) + " drift_ppm=" + std::to_string(drift) +
                               " underruns=" + std::to_string(underruns) + " dropped=" + std::to_string(dropped) +
                               " status=" + micCueStatusText(*cue);
        return;
      }
      if (sub == "INPUT") {
        const std::string value = rest(2);
        if (value.empty()) {
          failRemoteCommand("MIC INPUT: expected SETTINGS, TEST or a device name (MIC LIST)");
          return;
        }
        const std::string upper = toUpper(value);
        setMicCueDevice(*cue, upper == "SETTINGS" ? std::string()
                              : upper == "TEST" ? std::string(MediaEngine::kMicTestSignal) : value);
        return;
      }
      if (sub == "CHANNEL") {
        const std::string value = parts.size() > 2 ? toUpper(parts[2]) : std::string();
        if (value == "L" || value == "LEFT") cue->micChannel = MicChannel::MonoLeft;
        else if (value == "R" || value == "RIGHT") cue->micChannel = MicChannel::MonoRight;
        else if (value == "STEREO" || value == "LR") cue->micChannel = MicChannel::Stereo;
        else {
          failRemoteCommand("MIC CHANNEL: expected L, R or STEREO");
          return;
        }
        markProjectDirty();
        return;
      }
      if (sub == "GAIN") {
        char* end = nullptr;
        const std::string value = parts.size() > 2 ? parts[2] : std::string();
        const double db = deckboy::core::utils::finiteStrtod(value.c_str(), &end);
        if (value.empty() || end == value.c_str() || db < kCueAudioGainMinDb || db > kCueAudioGainMaxDb) {
          failRemoteCommand("MIC GAIN: expected -40 to 40 (dB)");
          return;
        }
        cue->audioGainDb = static_cast<float>(db);
        markProjectDirty();
        return;
      }
      failRemoteCommand("MIC: expected ADD, LIST, INPUT, CHANNEL or GAIN");
      return;
    }
    if (command == "TONECUE") {
      // TONECUE LFO FREQ|LEVEL <on|off|shape|rate|depth|phase|sync|zone> [value]:
      // the selected tone's pitch or level on an oscillator (a Motion shape
      // plays it like a theremin). Plain TONECUE makes a tone cue.
      if (parts.size() > 1 && toUpper(parts[1]) == "LFO") {
        Cue* cue = selectedCueMutable();
        const std::string which = parts.size() > 2 ? toUpper(parts[2]) : std::string();
        if (!cue || cue->kind != CueKind::Tone) {
          failRemoteCommand("TONECUE LFO: select a tone cue first");
          return;
        }
        if (which != "FREQ" && which != "LEVEL") {
          failRemoteCommand("TONECUE LFO: FREQ or LEVEL");
          return;
        }
        auto& lfo = cue->toneLfo[static_cast<std::size_t>(which == "FREQ" ? kToneLfoFreq : kToneLfoLevel)];
        if (setLfoFromRemote(lfo, parts, 3, "TONECUE LFO")) {
          markProjectDirty();
          remoteCommandDetail_ = toLower(which) + (lfo.on ? " moving: " : " still: ") +
                                 deckboy::effects::lfoShapeToken(lfo.shape);
        }
        return;
      }
      addToneCue();
      const Deck& deck = focusedDeck();
      remoteCommandDetail_ = "tone cue " + std::to_string(deck.cues.size());
      return;
    }
    if (command == "CHIP") {
      // CHIP ADD [NES|FDS]: a chip synth cue, as SOURCE > MADE BY DECKBOY
      // makes one -- SYNTH ADD makes a VIDEO synth.
      if (parts.size() > 1 && toUpper(parts[1]) == "ADD") {
        const std::string which = parts.size() > 2 ? toUpper(parts[2]) : std::string("NES");
        if (which != "NES" && which != "FDS") {
          failRemoteCommand("CHIP ADD: expected NES or FDS");
          return;
        }
        addSynthCue(which == "FDS" ? SynthChip::Fds : SynthChip::Nes);
        remoteCommandDetail_ = "added " + which + " synth cue " + std::to_string(focusedDeck().selectedIndex + 1);
        return;
      }
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("CHIP: no cue selected");
        return;
      }
      if (cue->kind != CueKind::Tone) {
        failRemoteCommand("CHIP: the selected cue is not a chip synth");
        return;
      }
      // VOICE, DUTY and NOISE are 2A03 registers and have no FDS equivalent --
      // the FDS makes its timbre from a wavetable and a modulator instead. The
      // envelope is shared, so ENV is allowed on either rather than refused
      // for a chip that genuinely has one.
      const bool isNes = cue->tone.synth.chip == SynthChip::Nes;
      auto report = [&]() {
        const auto& s = cue->tone.synth;
        const char* voice = s.nesVoice == NesVoice::Triangle ? "triangle"
                          : s.nesVoice == NesVoice::Noise    ? "noise" : "pulse";
        const char* duty = s.nesDuty == NesDuty::Eighth       ? "eighth"
                         : s.nesDuty == NesDuty::Quarter      ? "quarter"
                         : s.nesDuty == NesDuty::ThreeQuarter ? "threequarter" : "half";
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "voice=%s duty=%s noise=%s attack=%.3f release=%.3f quantise=%d",
                      voice, duty, s.nesNoiseShort ? "short" : "long",
                      s.attackSeconds, s.releaseSeconds, s.nesQuantise ? 1 : 0);
        remoteCommandDetail_ = buf;
      };
      if (parts.size() < 2) {
        report();
        return;
      }
      const std::string sub = toUpper(parts[1]);
      std::string want;
      for (std::size_t i = 2; i < parts.size() && i < 3; ++i) {
        for (char c : parts[i]) {
          if (c != ' ' && c != '_' && c != '-') {
            want += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
          }
        }
      }

      if (sub == "VOICE") {
        if (!isNes) { failRemoteCommand("CHIP VOICE: this cue is an FDS synth, which has no voice"); return; }
        if (want == "pulse")         cue->tone.synth.nesVoice = NesVoice::Pulse;
        else if (want == "triangle") cue->tone.synth.nesVoice = NesVoice::Triangle;
        else if (want == "noise")    cue->tone.synth.nesVoice = NesVoice::Noise;
        else {
          failRemoteCommand("CHIP VOICE: expected pulse|triangle|noise, got '" + want + "'");
          return;
        }
      } else if (sub == "DUTY") {
        if (!isNes) { failRemoteCommand("CHIP DUTY: this cue is an FDS synth, which has no duty"); return; }
        // 75% is included because trackers expose it and people look for it.
        // It is the phase inverse of 25% and sounds identical -- which is
        // worth knowing before spending a take trying to hear the difference.
        if (want == "eighth" || want == "12.5" || want == "125")   cue->tone.synth.nesDuty = NesDuty::Eighth;
        else if (want == "quarter" || want == "25")                cue->tone.synth.nesDuty = NesDuty::Quarter;
        else if (want == "half" || want == "50")                   cue->tone.synth.nesDuty = NesDuty::Half;
        else if (want == "threequarter" || want == "75")           cue->tone.synth.nesDuty = NesDuty::ThreeQuarter;
        else {
          failRemoteCommand("CHIP DUTY: expected eighth|quarter|half|threequarter, got '" + want + "'");
          return;
        }
      } else if (sub == "NOISE") {
        if (!isNes) { failRemoteCommand("CHIP NOISE: this cue is an FDS synth, which has no noise"); return; }
        if (want == "short" || want == "periodic")  cue->tone.synth.nesNoiseShort = true;
        else if (want == "long" || want == "hiss")  cue->tone.synth.nesNoiseShort = false;
        else {
          failRemoteCommand("CHIP NOISE: expected short|long, got '" + want + "'");
          return;
        }
      } else if (sub == "QUANTISE" || sub == "QUANTIZE") {
        if (want == "on" || want == "1")       cue->tone.synth.nesQuantise = true;
        else if (want == "off" || want == "0") cue->tone.synth.nesQuantise = false;
        else {
          failRemoteCommand("CHIP QUANTISE: expected on|off, got '" + want + "'");
          return;
        }
      } else if (sub == "ENV") {
        if (parts.size() < 4) {
          failRemoteCommand("CHIP ENV: expected <attack> <release> in seconds");
          return;
        }
        const auto attack = leadingNumber(2), release = leadingNumber(3);
        if (!attack || !release) return;
        cue->tone.synth.attackSeconds = std::clamp(*attack, 0.0, 5.0);
        cue->tone.synth.releaseSeconds = std::clamp(*release, 0.0, 10.0);
      } else {
        failRemoteCommand("CHIP: expected voice|duty|noise|env|quantise, got " + parts[1]);
        return;
      }
      // LIVE, like SYNTH: the edit reaches the engine's cue snapshot on the
      // next tick, so the timbre changes under a held note rather than at the
      // next take.
      markProjectDirty();
      report();
      return;
    }
    if (command == "SYNTH") {
      if (parts.size() > 1 && toUpper(parts[1]) == "ADD") {
        if (parts.size() != 2) {
          failRemoteCommand("SYNTH ADD takes no arguments");
          return;
        }
        addVideoSynthCue();
        remoteCommandDetail_ = "added Video Synth cue " +
          std::to_string(focusedDeck().selectedIndex + 1);
        return;
      }
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("SYNTH: no cue selected");
        return;
      }
      if (cue->kind != CueKind::VideoSynth) {
        failRemoteCommand("SYNTH: the selected cue is not a video synth");
        return;
      }
      if (parts.size() < 2) {
        remoteCommandDetail_ =
          std::string("shape=") + vsShapeLabel(cue->videoSynth.shape) +
          " mirror=" + vsMirrorLabel(cue->videoSynth.mirror) +
          " palette=" + vsPaletteLabel(cue->videoSynth.palette);
        return;
      }
      const std::string sub = toUpper(parts[1]);
      // The value, lower-cased and stripped of the spaces the labels carry --
      // so "game boy", "gameboy" and "GAMEBOY" all work. An operator reading
      // the name off the inspector should not have to guess the spelling.
      std::string want;
      for (std::size_t i = 2; i < parts.size(); ++i) {
        for (char c : parts[i]) {
          if (c != ' ' && c != '_' && c != '-') {
            want += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
          }
        }
      }

      auto named = [&](std::initializer_list<std::pair<const char*, int>> table,
                       const char* what) -> std::optional<int> {
        if (want.empty()) {
          std::string known;
          for (const auto& entry : table) {
            if (!known.empty()) known += " ";
            known += entry.first;
          }
          failRemoteCommand(std::string("SYNTH ") + what + ": expected one of: " + known);
          return std::nullopt;
        }
        for (const auto& entry : table) {
          if (want == entry.first) return entry.second;
        }
        std::string known;
        for (const auto& entry : table) {
          if (!known.empty()) known += " ";
          known += entry.first;
        }
        failRemoteCommand(std::string("SYNTH ") + what + ": unknown '" + want +
                          "' (one of: " + known + ")");
        return std::nullopt;
      };

      if (sub == "SHAPE") {
        auto v = named({{"plasma", 0}, {"diamond", 1}, {"rings", 2},
                        {"grid", 3}, {"moire", 4}}, "SHAPE");
        if (!v) return;
        cue->videoSynth.shape = static_cast<VideoSynthShape>(*v);
      } else if (sub == "MIRROR") {
        auto v = named({{"none", 0}, {"horizontal", 1}, {"quad", 2},
                        {"kaleido", 3}}, "MIRROR");
        if (!v) return;
        cue->videoSynth.mirror = static_cast<VideoSynthMirror>(*v);
      } else if (sub == "PALETTE") {
        auto v = named({{"spectrum", 0}, {"amber", 1}, {"ice", 2}, {"fire", 3},
                        {"mono", 4}, {"ega16", 5}, {"ega", 5}, {"c64", 6},
                        {"gameboy", 7}, {"cga", 8}, {"nes", 9},
                        {"vapor", 10}}, "PALETTE");
        if (!v) return;
        cue->videoSynth.palette = static_cast<VideoSynthPalette>(*v);
      } else {
        failRemoteCommand("SYNTH: expected shape|mirror|palette, got " + parts[1]);
        return;
      }
      // LIVE. markProjectDirty publishes the edit to the engine's cue snapshot
      // on the next tick, which is what lets the look change under a cue that
      // is already playing rather than at the next take.
      markProjectDirty();
      remoteCommandDetail_ =
        std::string("shape=") + vsShapeLabel(cue->videoSynth.shape) +
        " mirror=" + vsMirrorLabel(cue->videoSynth.mirror) +
        " palette=" + vsPaletteLabel(cue->videoSynth.palette);
      return;
    }
    if (command == "STARTUP") {
      // A bare STARTUP is a question, like a bare AUDIOGAIN.
      if (parts.size() < 2) {
        remoteCommandDetail_ = showStartupDialog_ ? "dialog"
                             : (showSplashOverlay_ ? "splash" : "clear");
        return;
      }
      const std::string sub = toUpper(parts[1]);
      // SHOW: past the splash to the startup screen itself, so a test (or a
      // help desk) can put up the screen a first launch shows.
      if (sub == "SHOW") {
        showSplashOverlay_ = false;
        showStartupDialog_ = true;
        remoteCommandDetail_ = "dialog";
        return;
      }
      if (sub != "DISMISS") {
        failRemoteCommand("STARTUP: expected show or dismiss, got " + parts[1]);
        return;
      }
      const bool had = showStartupDialog_ || showSplashOverlay_;
      showStartupDialog_ = false;
      showSplashOverlay_ = false;
      remoteCommandDetail_ = had ? "dismissed" : "nothing was up";
      return;
    }
    if (command == "TEMPO") {   // a track's tempo and SYNC, for the DJ decks (app_dj_tempo.ipp)
      handleTempoCommand(parts);
      return;
    }
    if (command == "INFO") {   // the info panel over the monitor (app_info_panel.ipp)
      handleInfoCommand(parts);
      return;
    }
    if (command == "ROUTES") {   // the routing map over the monitor (app_routing_map.ipp)
      handleRoutesCommand(parts);
      return;
    }
    if (command == "SHORTCUTS" || command == "KEYS") {
      if (handleShortcutsRemote(parts)) {
        return;
      }
      const std::string sub = parts.size() < 2 ? std::string("TOGGLE") : toUpper(parts[1]);
      if (sub != "SHOW" && sub != "HIDE" && sub != "TOGGLE") {
        failRemoteCommand("SHORTCUTS: expected show|hide|toggle, got " + parts[1]);
        return;
      }
      if (showStartupDialog_ || showSplashOverlay_) {
        failRemoteCommand("SHORTCUTS: the startup dialog is up");
        return;
      }
      shortcutsOverlayOpen_ = (sub == "TOGGLE") ? !shortcutsOverlayOpen_
                                                : (sub == "SHOW");
      remoteCommandDetail_ = shortcutsOverlayOpen_ ? "shortcuts shown" : "shortcuts hidden";
      return;
    }
    if (command == "SEQ") {
      // SEQ <step> ; <step> ; WAIT <s> ; WAIT GO ; ...   (see startSequence)
      const std::string rest = parts.size() > 1 ? trim(joinParts(parts, 1)) : std::string();
      if (rest.empty()) {
        std::ostringstream s;
        s << sequenceRuns_.size() << " running";
        for (const SequenceRun& run : sequenceRuns_) {
          s << " | " << (run.owner >= 0 ? "DASH " + std::to_string(run.owner + 1) : std::string("SEQ"))
            << " step " << std::min(run.next, run.steps.size()) << "/" << run.steps.size()
            << (run.waitingForGo ? " waiting for GO" : "");
        }
        remoteCommandDetail_ = s.str();
        return;
      }
      if (toUpper(rest) == "STOP") {
        stopAllSequences();
        remoteCommandDetail_ = "stopped";
        return;
      }
      std::string reply;
      if (!startSequence(sequenceOwnerHint_, rest, reply)) {
        failRemoteCommand(reply);
        return;
      }
      remoteCommandDetail_ = reply;
      return;
    }
    if (command == "DASH" || command == "DASHBOARD") {
      const std::string sub = parts.size() < 2 ? std::string("LIST") : toUpper(parts[1]);

      if (sub == "LIST") {
        if (project_.dashboard.empty()) {
          remoteCommandDetail_ = "empty (DASH SET <n> <label> | <command>)";
          return;
        }
        std::ostringstream s;
        for (std::size_t n = 0; n < project_.dashboard.size(); ++n) {
          const DashboardSlot& slot = project_.dashboard[n];
          if (n) s << " | ";
          s << (n + 1) << ':';
          if (!slot.glyph.empty()) s << slot.glyph << ' ';
          s << (slot.label.empty() ? "(unset)" : slot.label);
          if (!slot.command.empty()) s << " -> " << slot.command;
        }
        remoteCommandDetail_ = s.str();
        return;
      }

      if (sub == "SET" && parts.size() >= 3) {
        // DASH SET <n> <label> | <command> [| <glyph>]
        int at = 0;
        try {
          at = std::stoi(parts[2]) - 1;
        } catch (...) {
          failRemoteCommand("DASH SET: <n> <label> | <command> [| <glyph>]");
          return;
        }
        if (at < 0 || at >= 512) {
          failRemoteCommand("DASH SET: slot number out of range");
          return;
        }
        const std::string rest = parts.size() > 3 ? joinParts(parts, 3) : std::string();
        std::vector<std::string> bits;
        std::size_t from = 0;
        for (;;) {
          const std::size_t bar = rest.find('|', from);
          bits.push_back(trim(rest.substr(from, bar == std::string::npos
                                                  ? std::string::npos : bar - from)));
          if (bar == std::string::npos) break;
          from = bar + 1;
        }
        if (bits.size() < 2 || bits[1].empty()) {
          failRemoteCommand("DASH SET: needs a command -- "
                            "DASH SET <n> <label> | <command> [| <glyph>]");
          return;
        }
        if (toUpper(bits[1]).rfind("DASH", 0) == 0) {
          // A slot that fires the dashboard is a loop waiting to happen, and
          // it would run during a show rather than while it was written.
          failRemoteCommand("DASH SET: a slot cannot fire the dashboard");
          return;
        }
        if (static_cast<int>(project_.dashboard.size()) <= at) {
          project_.dashboard.resize(at + 1);
        }
        DashboardSlot& slot = project_.dashboard[at];
        slot.label = bits[0];
        slot.command = bits[1];
        if (bits.size() > 2) slot.glyph = bits[2];
        markProjectDirty();
        remoteCommandDetail_ = std::to_string(at + 1) + ": " + slot.label +
                               " -> " + slot.command;
        return;
      }

      if (sub == "CLEAR" && parts.size() >= 3) {
        int at = -1;
        try { at = std::stoi(parts[2]) - 1; } catch (...) { at = -1; }
        if (at < 0 || at >= static_cast<int>(project_.dashboard.size())) {
          failRemoteCommand("DASH CLEAR: no slot " + (parts.size() > 2 ? parts[2] : ""));
          return;
        }
        project_.dashboard[at] = DashboardSlot{};
        markProjectDirty();
        remoteCommandDetail_ = "slot " + std::to_string(at + 1) + " cleared";
        return;
      }

      // Which view the page shows, and show it: a Companion page that runs
      // the master sequence wants the tracker up, not the tiles.
      if (sub == "TRACKER" || sub == "TILES") {
        if (showStartupDialog_ || showSplashOverlay_) {
          failRemoteCommand("DASH: the startup dialog is up");
          return;
        }
        project_.dashboardMode = sub == "TRACKER" ? 1 : 0;
        dashboardOverlayOpen_ = true;
        markProjectDirty();
        remoteCommandDetail_ = sub == "TRACKER" ? "tracker shown" : "tiles shown";
        return;
      }
      // Put the page on screen. A surface that can fire a slot should also
      // be able to show the operator the page those slots live on.
      if (sub == "SHOW" || sub == "HIDE" || sub == "TOGGLE") {
        if (showStartupDialog_ || showSplashOverlay_) {
          failRemoteCommand("DASH: the startup dialog is up");
          return;
        }
        dashboardOverlayOpen_ = (sub == "TOGGLE") ? !dashboardOverlayOpen_
                                                  : (sub == "SHOW");
        remoteCommandDetail_ = dashboardOverlayOpen_ ? "dashboard shown"
                                                     : "dashboard hidden";
        return;
      }

      // A bare number fires that slot -- the whole point, and the shortest
      // thing to bind a Companion button to.
      int at = -1;
      try { at = std::stoi(parts[1]) - 1; } catch (...) { at = -1; }
      if (at >= 0 && at < static_cast<int>(project_.dashboard.size())) {
        const DashboardSlot slot = project_.dashboard[at];
        if (slot.command.empty()) {
          failRemoteCommand("DASH: slot " + std::to_string(at + 1) + " is empty");
          return;
        }
        sequenceOwnerHint_ = at;          // a SEQ on this tile belongs to it
        handleShowCommand(slot.command);
        sequenceOwnerHint_ = -1;
        if (!remoteCommandRecognized_) {
          failRemoteCommand("DASH: unknown command in slot " + std::to_string(at + 1));
        }
        // The slot's own answer, not the inner command's, so a surface sees
        // what it pressed.
        remoteCommandRecognized_ = true;
        if (!remoteCommandError_.empty()) return;
        remoteCommandDetail_ = slot.label.empty() ? slot.command : slot.label;
        return;
      }
      failRemoteCommand("DASH: LIST | <n> | SET <n> <label> | <command> | CLEAR <n>");
      return;
    }

    // EVERY NAMED PROJECT SETTING, readable and writable.
    //
    // Taken from what Resolume gets right: a surface should be able to ask what
    // a setting IS, not only tell it what to be. Deckboy had 86 project
    // settings with names, defaults and validated setters -- all of it built
    // for the show file -- and not one of them reachable over the wire. The
    // only way to change most was to edit a .deckboy by hand, which is exactly
    // how several things got tested today.
    //
    // BOTH DIRECTIONS GO THROUGH THE SHOW FILE'S OWN CODE. SET builds the same
    // "key<TAB>value" line the loader reads and hands it to
    // applyProjectScalarLine, so every clamp and alias applies unchanged; GET
    // runs the writer into a string and reads the line back. A second table
    // mapping names to fields would drift the first time a setting was added,
    // and drift here means a command that silently sets nothing -- which is
    // the exact fault this session kept finding.
    if (command == "GET" || command == "SET") {
      std::ostringstream dump;
      writeProjectScalars(dump, project_);
      const std::string scalars = dump.str();

      if (parts.size() < 2) {
        // No key: list them, so the space is discoverable rather than
        // something you have to read the source to learn.
        std::ostringstream keys;
        std::istringstream in(scalars);
        std::string line;
        int n = 0;
        while (std::getline(in, line)) {
          const std::size_t tab = line.find('	');
          if (tab == std::string::npos) continue;
          if (n++) keys << ' ';
          keys << line.substr(0, tab);
        }
        remoteCommandDetail_ = std::to_string(n) + " keys: " + keys.str();
        return;
      }

      const std::string key = toLower(parts[1]);
      auto valueOf = [&](const std::string& want) -> std::optional<std::string> {
        std::istringstream in(scalars);
        std::string line;
        while (std::getline(in, line)) {
          const std::size_t tab = line.find('	');
          if (tab == std::string::npos) continue;
          if (line.substr(0, tab) == want) {
            return line.substr(tab + 1);
          }
        }
        return std::nullopt;
      };

      if (command == "GET") {
        if (auto value = valueOf(key)) {
          remoteCommandDetail_ = key + " = " + *value;
          return;
        }
        failRemoteCommand("GET: no setting called \"" + key +
                          "\" (GET with no key lists them)");
        return;
      }

      if (parts.size() < 3) {
        failRemoteCommand("SET: needs a value -- SET <key> <value>");
        return;
      }
      // Refused rather than ignored. applyProjectScalarLine returns false for
      // a name it does not know, and answering OK to that would be the same
      // silent-success fault as everything else fixed today.
      if (!valueOf(key)) {
        failRemoteCommand("SET: no setting called \"" + key +
                          "\" (GET with no key lists them)");
        return;
      }
      std::vector<std::string> fields {key, joinParts(parts, 2)};
      auto ensureDeck = [this](std::size_t index) -> Deck& {
        while (project_.decks.size() <= index) {
          Deck added;
          added.name = deckDefaultName(static_cast<int>(project_.decks.size()));
          project_.decks.push_back(added);
        }
        return project_.decks[index];
      };
      if (!applyProjectScalarLine(project_, fields, ensureDeck)) {
        failRemoteCommand("SET: \"" + key + "\" is not a settable scalar");
        return;
      }
      markProjectDirty();
      // SOME SETTINGS NEED APPLYING, not just storing.
      //
      // applyProjectScalarLine assigns the field, which is all the show file
      // loader needs -- the loader is followed by a startup pass that applies
      // everything. Reached from a command there is no such pass, so SET theme
      // stored the name, answered OK, and left the old palette on screen.
      // Which is the silent success this whole verb exists to avoid, shipped
      // in the verb itself.
      //
      // Only the keys with a side effect are listed; the rest are read where
      // they are used and need nothing.
      if (key == "theme" && !project_.theme.empty()) {
        loadTheme(project_.theme);
      } else if (key == "ui_scale") {
        applyUiScale();
      } else if (key == "splash_character") {
        refreshSplashAsset();
      }
      // Read back what it BECAME, not what was asked for: these setters clamp,
      // and an operator is owed the number that actually took.
      std::ostringstream after;
      writeProjectScalars(after, project_);
      std::istringstream in(after.str());
      std::string line;
      while (std::getline(in, line)) {
        const std::size_t tab = line.find('	');
        if (tab != std::string::npos && line.substr(0, tab) == key) {
          remoteCommandDetail_ = key + " = " + line.substr(tab + 1);
          break;
        }
      }
      return;
    }

    // THE OUTPUT ITSELF, and the sinks that had no verb.
    //
    // NDI and DeckLink have had commands since they were written; Spout never
    // did, and neither did the output's own enable -- so arming an output or
    // routing it to Spout could not be done from a surface at all. Testing it
    // meant editing the show file by hand, which is exactly what it took.
    //
    // OUT is the trim out-point and cannot be reused, which is also why HELP
    // advertising "OUT <on|off>" was wrong.
    // NAME <text>: rename the focused playlist (DECK <n> NAME <text> for
    // another); blank gives the default name back.
    if (command == "NAME") {
      renamePlaylist(project_.focusedDeckIndex, joinParts(parts, 1));
      remoteCommandDetail_ = focusedDeck().name;
      return;
    }
    if (command == "OUTPUT") {
      const std::string sub = parts.size() < 2 ? std::string("STATUS") : toUpper(parts[1]);
      // OUTPUT PHONES, OUTPUT PHONE <name|number> PLAYS <FOCUS|DARK|n> | IDENTIFY
      if (sub == "PHONE" || sub == "PHONES") {
        handlePhoneOutputCommand(parts);
        return;
      }
      // OUTPUT NAME <text>: rename the focused output (OUTPUT SELECT <n> first)
      if (sub == "NAME") {
        if (project_.outputs.empty()) {
          failRemoteCommand("OUTPUT NAME: no outputs");
          return;
        }
        renameOutput(project_.focusedOutputIndex, joinParts(parts, 2));
        remoteCommandDetail_ = outputLabel(project_.focusedOutputIndex);
        return;
      }
      // OUTPUT MONITOR [<n> | PLAYLIST]: which output's picture the desk's
      // monitor shows (the picker under the monitor). Bare: says which.
      if (sub == "MONITOR") {
        if (parts.size() >= 3) {
          const std::string word = toUpper(parts[2]);
          if (word == "PLAYLIST" || word == "PLAYLIST'S" || word == "AUTO") {
            setMonitorOutput(-1);
          } else {
            char* end = nullptr;
            const long n = std::strtol(parts[2].c_str(), &end, 10);
            if (!end || *end != '\0' || n < 1 || n > static_cast<long>(project_.outputs.size())) {
              failRemoteCommand("OUTPUT MONITOR: expected PLAYLIST or an output from 1 to " +
                                std::to_string(project_.outputs.size()));
              return;
            }
            setMonitorOutput(static_cast<int>(n) - 1);
          }
        }
        remoteCommandDetail_ = monitorPickedOutput_ < 0 ? std::string("the playlist's output")
                                                        : outputLabel(monitorPickedOutput_);
        return;
      }
      // OUTPUT TRANSITION [PLAYLIST | <style> [<seconds>] | <seconds>]: the
      // focused output's own transition (every output is its own programme).
      if (sub == "TRANSITION") {
        const int o = project_.focusedOutputIndex;
        if (o < 0 || o >= static_cast<int>(project_.outputs.size())) {
          failRemoteCommand("OUTPUT TRANSITION: no outputs");
          return;
        }
        if (parts.size() < 3) {
          remoteCommandDetail_ = outputLabel(o) + ": " + outputTransitionLabel(o);
          return;
        }
        const std::string word = toLower(parts[2]);
        auto secondsOf = [](const std::string& text, double& out) {
          char* end = nullptr;
          const double v = deckboy::core::utils::finiteStrtod(text.c_str(), &end);
          if (!end || *end != '\0' || !(v >= 0.0 && v <= 10.0)) return false;
          out = v;
          return true;
        };
        double seconds = -1.0;
        if (word == "playlist" || word == "playlist's" || word == "playlists" || word == "cue" ||
            word == "follow") {
          setOutputTransition(o, "playlist", -1.0);
        } else if (secondsOf(word, seconds)) {
          const OutputTarget& cur = project_.outputs[static_cast<std::size_t>(o)];
          setOutputTransition(o, outputFollowsPlaylist(cur) ? std::string(kDefaultTransitionStyle) : cur.transitionMode,
                              seconds);
        } else {
          bool known = false;
          const TransitionStyle style = parseTransitionStyleToken(word, &known);
          if (!known) {
            failRemoteCommand("OUTPUT TRANSITION: expected PLAYLIST, a style (CUT, CROSSFADE, DIPBLACK...) or seconds 0-10");
            return;
          }
          if (parts.size() >= 4 && !secondsOf(parts[3], seconds)) {
            failRemoteCommand("OUTPUT TRANSITION: seconds must be 0-10");
            return;
          }
          setOutputTransition(o, transitionStyleToken(style), seconds);
        }
        remoteCommandDetail_ = outputLabel(o) + ": " + outputTransitionLabel(o);
        return;
      }
      // OUTPUT ADD [<deck>]  -> a second output, hosted by that deck
      // OUTPUT DECK <n>      -> point the focused output at deck n
      // OUTPUT SELECT <n>    -> which output the other verbs act on
      //
      // Until now a deck other than the first had nowhere to go: adding a deck
      // created no output, and every output composited deck 1 regardless. So
      // these three are what make a second deck visible at all.
      if (sub == "ADD" || sub == "NEW") {
        int host = static_cast<int>(project_.decks.size()) - 1;
        if (parts.size() >= 3) {
          try {
            host = std::stoi(parts[2]) - 1;
          } catch (...) {
            failRemoteCommand("OUTPUT ADD: expected a deck number");
            return;
          }
        }
        if (host < 0 || host >= static_cast<int>(project_.decks.size())) {
          failRemoteCommand("OUTPUT ADD: no deck " +
                            (parts.size() >= 3 ? parts[2] : std::to_string(host + 1)));
          return;
        }
        const int added = addOutput(host);
        if (added < 0 || added >= static_cast<int>(project_.outputs.size())) {
          failRemoteCommand("OUTPUT ADD: could not add an output");
          return;
        }
        setFocusedOutputIndex(added);
        markProjectDirty();
        remoteCommandDetail_ = "output " + std::to_string(added + 1) +
                               " hosting deck " + std::to_string(host + 1);
        return;
      }
      // OUTPUT SCOPES [DESK|WAVEFORM|PARADE|VECTOR|DIAMOND|HISTOGRAM|FALSECOLOUR]
      //   -> what the focused SCOPES output shows: the desk's panels, or one alone
      if (sub == "SCOPES") {
        if (project_.outputs.empty()) {
          failRemoteCommand("OUTPUT SCOPES: no outputs");
          return;
        }
        if (parts.size() < 3) {
          remoteCommandDetail_ = std::string("output ") + std::to_string(project_.focusedOutputIndex + 1) + " scopes " +
                                 scopesPanelLabel(outputScopesPanel(project_.focusedOutputIndex));
          return;
        }
        std::string want = toUpper(joinParts(parts, 2));
        want.erase(std::remove(want.begin(), want.end(), ' '), want.end());
        int panel = -2;
        for (int p = -1; p <= kScopeFalseColour; ++p) {
          std::string name = scopesPanelLabel(p);
          name.erase(std::remove(name.begin(), name.end(), ' '), name.end());
          if (want == name) panel = p;
        }
        if (want == "FALSECOLOR") panel = kScopeFalseColour;
        if (panel == -2) {
          failRemoteCommand("OUTPUT SCOPES: DESK, WAVEFORM, PARADE, VECTOR, DIAMOND, HISTOGRAM or FALSECOLOUR");
          return;
        }
        focusedOutputMutable().scopesPanel = panel;
        refreshFalseColourWanted();
        markProjectDirty();
        remoteCommandDetail_ = std::string("output ") + std::to_string(project_.focusedOutputIndex + 1) + " scopes " +
                               scopesPanelLabel(panel);
        return;
      }
      // OUTPUT AOI                      -> the focused output's area of interest
      // OUTPUT AOI <WxH>|FULL [<x> <y>]  -> set its size (centred where it is,
      //                                     or at x,y in raster pixels)
      if (sub == "AOI") {
        if (project_.outputs.empty()) {
          failRemoteCommand("OUTPUT AOI: no outputs");
          return;
        }
        if (parts.size() >= 4 && toUpper(parts[2]) == "MODE") {
          const std::string mode = toUpper(parts[3]);
          if (mode != "PIXEL" && mode != "FILL") {
            failRemoteCommand("OUTPUT AOI MODE: expected PIXEL or FILL");
            return;
          }
          focusedOutputMutable().aoiPixelForPixel = mode == "PIXEL";
          markProjectDirty();
        } else if (parts.size() >= 3) {
          const std::string size = parts[2];
          if (toUpper(size) == "FULL") {
            applyFocusedOutputAoiSizeToken("full");
          } else {
            int w = 0;
            int h = 0;
            if (!parseAoiSizeText(size, w, h)) {
              failRemoteCommand("OUTPUT AOI: expected a size like 256x256, or FULL");
              return;
            }
            if (parts.size() >= 5) {
              applyFocusedOutputAoiRectPx(std::atoi(parts[3].c_str()),
                                          std::atoi(parts[4].c_str()), w, h);
            } else {
              applyFocusedOutputAoiSizeToken(std::to_string(w) + "x" + std::to_string(h));
            }
          }
        }
        const AoiRectPx aoi = focusedOutputAoiRectPx();
        remoteCommandDetail_ = std::to_string(aoi.w) + "x" + std::to_string(aoi.h) +
                               " @ " + std::to_string(aoi.x) + "," + std::to_string(aoi.y) +
                               " of " + std::to_string(aoi.rasterW) + "x" +
                               std::to_string(aoi.rasterH) +
                               (focusedOutput().aoiPixelForPixel ? " | pixel" : " | fill");
        return;
      }
      if (sub == "SELECT" && parts.size() >= 3) {
        int which = 0;
        try {
          which = std::stoi(parts[2]) - 1;
        } catch (...) {
          failRemoteCommand("OUTPUT SELECT: expected an output number");
          return;
        }
        if (which < 0 || which >= static_cast<int>(project_.outputs.size())) {
          failRemoteCommand("OUTPUT SELECT: no output " + parts[2]);
          return;
        }
        setFocusedOutputIndex(which);
        remoteCommandDetail_ = "output " + parts[2];
        return;
      }
      if (sub == "HDR") {
        // OUTPUT HDR ON|OFF|STATUS for the focused output: an scRGB window and
        // a float compositor (Project::hdrOutputs). The output is rebuilt.
        const int at = project_.focusedOutputIndex;
        if (at < 0 || at >= static_cast<int>(project_.outputs.size()) || at >= 32) {
          failRemoteCommand("OUTPUT HDR: no output");
          return;
        }
        const std::string what = parts.size() > 2 ? toUpper(parts[2]) : std::string("STATUS");
        if (what == "WHITE") {
          // OUTPUT HDR WHITE <nits>: where SDR material sits on HDR outputs.
          const int nits = parts.size() > 3 ? std::atoi(parts[3].c_str()) : 0;
          if (nits < 80 || nits > 500) {
            failRemoteCommand("OUTPUT HDR WHITE: expected 80..500 nits (203 is BT.2408)");
            return;
          }
          project_.hdrSdrWhiteNits = nits;
          markProjectDirty();
          remoteCommandDetail_ = "SDR material at " + std::to_string(nits) + " nits";
          return;
        }
        if (what == "SIGNAL") {
          // OUTPUT HDR SIGNAL PQ|HLG: how this output's HDR leaves as a
          // signal (recording, stream, send). The screen is unaffected.
          const std::string signal = parts.size() > 3 ? toUpper(parts[3]) : std::string();
          if (signal != "PQ" && signal != "HLG") {
            failRemoteCommand("OUTPUT HDR SIGNAL: expected PQ or HLG");
            return;
          }
          const std::uint32_t bit = 1u << at;
          project_.hdrHlgOutputs = signal == "HLG" ? (project_.hdrHlgOutputs | bit) : (project_.hdrHlgOutputs & ~bit);
          markProjectDirty();
          remoteCommandDetail_ = signal == "HLG" ? "signal HLG (BT.2100)" : "signal PQ (HDR10)";
          return;
        }
        if (what == "ON" || what == "OFF" || what == "AUTO") {
          const std::uint32_t bit = 1u << at;
          project_.hdrOutputs = what == "ON" ? (project_.hdrOutputs | bit) : (project_.hdrOutputs & ~bit);
          project_.hdrAutoOutputs = what == "AUTO" ? (project_.hdrAutoOutputs | bit) : (project_.hdrAutoOutputs & ~bit);
          markProjectDirty();
          if (at < static_cast<int>(outputRuntimes_.size()) && outputRuntimes_[at].outputWindow) {
            recreateOutputRuntime(at);
          }
        } else if (what != "STATUS") {
          failRemoteCommand("OUTPUT HDR: expected ON, OFF, AUTO, SIGNAL PQ|HLG, WHITE <nits> or STATUS");
          return;
        }
        const OutputRuntime* rt = at < static_cast<int>(outputRuntimes_.size()) ? &outputRuntimes_[at] : nullptr;
        std::string detail = std::string(((project_.hdrOutputs >> at) & 1u) ? "asked"
                                         : ((project_.hdrAutoOutputs >> at) & 1u)
                                             ? (outputScreenInHdr(at) ? "auto (screen in HDR)" : "auto (screen SDR)")
                                             : "off");
        detail += hdrSignalHlg(at) ? " | signal HLG" : " | signal PQ";
        if (rt && rt->outputWindow) {
          const SDL_PropertiesID wp = SDL_GetWindowProperties(rt->outputWindow);
          char text[160];
          std::snprintf(text, sizeof(text), " | running %s | display SDR white %.2f headroom %.2f",
                        rt->hdr ? "HDR (scRGB, float compositor)" : "SDR",
                        SDL_GetFloatProperty(wp, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 1.0f),
                        SDL_GetFloatProperty(wp, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f));
          detail += text;
        }
        remoteCommandDetail_ = detail;
        return;
      }
      if (sub == "DECK") {
        if (project_.outputs.empty()) {
          failRemoteCommand("OUTPUT DECK: no outputs");
          return;
        }
        if (parts.size() < 3) {
          remoteCommandDetail_ = "deck " +
            std::to_string(std::clamp(focusedOutput().hostDeckIndex, 0,
                                      static_cast<int>(project_.decks.size()) - 1) + 1);
          return;
        }
        int host = 0;
        try {
          host = std::stoi(parts[2]) - 1;
        } catch (...) {
          failRemoteCommand("OUTPUT DECK: expected a deck number");
          return;
        }
        if (host < 0 || host >= static_cast<int>(project_.decks.size())) {
          failRemoteCommand("OUTPUT DECK: no deck " + parts[2]);
          return;
        }
        project_.outputs[project_.focusedOutputIndex].hostDeckIndex = host;
        markProjectDirty();
        remoteCommandDetail_ = "output " +
                               std::to_string(project_.focusedOutputIndex + 1) +
                               " -> deck " + parts[2];
        return;
      }
      // OUTPUT TESTCARD [ON|OFF|TOGGLE] on the focused output (OUTPUT SELECT
      // n first), or OUTPUT TESTCARD ALL [ON|OFF] for every output. The same
      // switch as DISPLAY OUTPUT TESTCARD, under the verb people look for.
      if (sub == "TESTCARD") {
        const std::string arg = parts.size() > 2 ? toUpper(parts[2]) : std::string("TOGGLE");
        // OUTPUT TESTCARD EXPORT [seconds] [WxH] [<n>FPS] [folder]: the moving
        // card as H.264 files (see exportTestCard). Defaults: 30 s, 60 fps,
        // the show's rasters, the state folder's "test-cards".
        if (arg == "EXPORT") {
          double seconds = 30.0;
          int fps = 60, w = 0, h = 0;
          std::size_t at = 3;
          for (; at < parts.size(); ++at) {
            const std::string word = toUpper(parts[at]);
            int a = 0, b = 0;
            char tail = 0;
            if (std::sscanf(word.c_str(), "%dX%d%c", &a, &b, &tail) == 2 && a > 0 && b > 0) {
              w = a; h = b;
            } else if (word.size() > 3 && word.compare(word.size() - 3, 3, "FPS") == 0 &&
                       std::sscanf(word.c_str(), "%d", &a) == 1 && a > 0) {
              fps = a;
            } else if (!word.empty() && std::all_of(word.begin(), word.end(), [](unsigned char ch) {
                         return std::isdigit(ch) || ch == '.'; })) {
              seconds = deckboy::core::utils::finiteAtofD(word.c_str());
            } else {
              break;
            }
          }
          const std::string folder = at < parts.size() ? joinParts(parts, at) : std::string();
          const std::string why = exportTestCard(seconds, fps, w, h, dbfs::u8path(folder));
          if (!why.empty()) {
            failRemoteCommand("OUTPUT TESTCARD EXPORT: " + why);
            return;
          }
          remoteCommandDetail_ = "exporting " + std::to_string(testCardExport_->files.size()) + " file(s) to " +
                                 testCardExport_->folder.string();
          return;
        }
        if (arg == "ALL") {
          const std::string state = parts.size() > 3 ? toUpper(parts[3]) : std::string();
          setAllOutputsTestCardEnabled(state == "ON" ? true : state == "OFF" ? false : allTestCardToggleTurnsOn());
          // The reply names what ALL did, not the focused output alone.
          remoteCommandDetail_ = allTestCardToggleTurnsOn() ? "test card off every output" : "test card on every output";
          return;
        } else if (arg == "ON" || arg == "OFF") {
          setFocusedOutputTestCardEnabled(arg == "ON");
        } else if (arg == "TOGGLE") {
          toggleFocusedOutputTestCardEnabled();
        } else {
          failRemoteCommand("OUTPUT TESTCARD: ON | OFF | TOGGLE | ALL [ON|OFF]");
          return;
        }
        remoteCommandDetail_ = std::string("test card ") +
          (focusedOutput().outputTestCardEnabled ? "on " : "off ") + outputLabel(project_.focusedOutputIndex);
        return;
      }
      // OUTPUT HEALTH: every output's health in one line ("1=LIVE 2=ERROR"),
      // for a controller watching several at once (a two-projector table
      // telling its phone the moment one drops out).
      if (sub == "HEALTH") {
        std::ostringstream s;
        for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i)
          s << (i ? " " : "") << (i + 1) << "=" << outputHealthLabel(i);
        remoteCommandDetail_ = s.str();
        return;
      }
      if (sub == "STATUS") {
        if (project_.outputs.empty()) {
          failRemoteCommand("OUTPUT: no outputs");
          return;
        }
        const OutputTarget& o = focusedOutput();
        std::ostringstream s;
        s << (project_.focusedOutputIndex + 1) << "/" << project_.outputs.size()
          << " \"" << o.name << "\""
          << " enabled=" << (o.enabled ? 1 : 0)
          << " type=" << o.outputType
          << " display=" << o.displayIndex
          << " ndi=" << (o.ndiEnabled ? 1 : 0)
          << " spout=" << (o.spoutEnabled ? 1 : 0)
          << " decklink=" << (o.deckLinkEnabled ? 1 : 0)
          << " stream=" << (o.streamEnabled ? 1 : 0)
          << " health=" << outputHealthLabel(project_.focusedOutputIndex);
        remoteCommandDetail_ = s.str();
        return;
      }
      if (sub == "LIST") {
        std::ostringstream s;
        for (std::size_t n = 0; n < project_.outputs.size(); ++n) {
          if (n) s << " | ";
          s << (n + 1) << ":" << project_.outputs[n].name
            << (project_.outputs[n].enabled ? "(on)" : "(off)");
        }
        remoteCommandDetail_ = s.str();
        return;
      }
      if (sub == "ON" || sub == "OFF" || sub == "TOGGLE") {
        const bool want = (sub == "TOGGLE") ? !focusedOutput().enabled : (sub == "ON");
        if (want != focusedOutput().enabled) {
          toggleFocusedOutputEnabled();
        }
        remoteCommandDetail_ = focusedOutput().enabled ? "on" : "off";
        return;
      }
      if (sub == "SPOUT") {
        if (parts.size() >= 4 && toUpper(parts[2]) == "NAME") {
          setFocusedOutputSpoutName(joinParts(parts, 3));
          remoteCommandDetail_ = focusedOutput().spoutSenderName;
          return;
        }
        const std::string arg = parts.size() < 3 ? std::string("TOGGLE") : toUpper(parts[2]);
        if (arg == "ON" || arg == "OFF" || arg == "TOGGLE") {
          setFocusedOutputSpoutEnabled(arg == "TOGGLE" ? !focusedOutput().spoutEnabled
                                                       : (arg == "ON"));
          remoteCommandDetail_ = focusedOutput().spoutEnabled
            ? ("on as \"" + focusedOutput().spoutSenderName + "\"") : "off";
          return;
        }
        failRemoteCommand("OUTPUT SPOUT: ON | OFF | TOGGLE | NAME <sender name>");
        return;
      }
      // A bare number focuses that output, so every other verb here can stay
      // about "the focused one" rather than growing an index argument.
      // OUTPUT n <verb> focuses n and then runs the verb on it, like DECK n.
      try {
        const int want = std::stoi(parts[1]) - 1;
        if (want >= 0 && want < static_cast<int>(project_.outputs.size())) {
          project_.focusedOutputIndex = want;
          remoteCommandDetail_ = focusedOutput().name;
          if (parts.size() > 2) handleRemoteCommand("OUTPUT " + joinParts(parts, 2));
          return;
        }
      } catch (...) {
      }
      failRemoteCommand("OUTPUT: STATUS | LIST | ON|OFF|TOGGLE | TESTCARD ... | SPOUT ... | <n>");
      return;
    }

    if (command == "NDI") {
      if (parts.size() == 1) {
        toggleFocusedOutputNdi();
        return;
      }
      std::string value = toUpper(parts[1]);
      if (value == "ON") {
        setFocusedOutputNdiEnabled(true);
        // CHECK THAT IT HAPPENED. A build without the NDI SDK answered
        // "OK NDI" here while ndiEnabled stayed false and nothing appeared on
        // the network -- measured with an NDI receiver that saw every other
        // source on the LAN. The operator gets the toast either way; the
        // caller now gets the reason instead of a false success.
        if (!focusedOutput().ndiEnabled) {
#if defined(DECKBOY_HAS_NDI_SDK)
          failRemoteCommand("NDI: output could not be enabled -- is the NDI runtime installed?");
#else
          failRemoteCommand("NDI: this build has no NDI output");
#endif
        }
      } else if (value == "OFF") {
        setFocusedOutputNdiEnabled(false);
      } else if (value == "TOGGLE") {
        toggleFocusedOutputNdi();
      } else if (value == "KEY") {
        if (parts.size() == 2) {
          toggleFocusedOutputNdiKey();
        } else {
          std::string keyValue = toUpper(parts[2]);
          if (keyValue == "ON") {
            setFocusedOutputNdiKeyEnabled(true);
          } else if (keyValue == "OFF") {
            setFocusedOutputNdiKeyEnabled(false);
          } else if (keyValue == "TOGGLE") {
            toggleFocusedOutputNdiKey();
          } else if (keyValue == "NAME") {
            setFocusedOutputNdiKeyName(joinParts(parts, 3));
          } else if (keyValue == "DEFAULT" || keyValue == "CLEAR") {
            setFocusedOutputNdiKeyName("");
          }
        }
      } else if (value == "NAME") {
        setFocusedOutputNdiName(joinParts(parts, 2));
      } else if (value == "KEYNAME") {
        setFocusedOutputNdiKeyName(joinParts(parts, 2));
      } else if (value == "DEFAULT" || value == "CLEAR") {
        setFocusedOutputNdiName("");
      } else if (value == "STATUS") {
        triggerToast("ndi: " + currentNdiOutputLabel());
      }
      return;
    }
    if (command == "NDINAME") {
      setFocusedOutputNdiName(joinParts(parts, 1));
      return;
    }
    if (command == "NDIKEY" || command == "NDIKEYER") {
      if (parts.size() <= 1) {
        toggleFocusedOutputNdiKey();
        return;
      }
      std::string value = toUpper(parts[1]);
      if (value == "ON") {
        setFocusedOutputNdiKeyEnabled(true);
      } else if (value == "OFF") {
        setFocusedOutputNdiKeyEnabled(false);
      } else if (value == "TOGGLE") {
        toggleFocusedOutputNdiKey();
      } else if (value == "NAME") {
        setFocusedOutputNdiKeyName(joinParts(parts, 2));
      } else if (value == "DEFAULT" || value == "CLEAR") {
        setFocusedOutputNdiKeyName("");
      }
      return;
    }
    if (command == "NDIKEYNAME") {
      setFocusedOutputNdiKeyName(joinParts(parts, 1));
      return;
    }
    if (command == "DECKLINK") {
      int foIdx = project_.focusedOutputIndex;
      if (foIdx < 0 || foIdx >= static_cast<int>(project_.outputs.size())) {
        return;
      }
      OutputTarget& output = project_.outputs[foIdx];
      std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "TOGGLE";
      if (sub == "ON" || sub == "TOGGLE") {
        // Goes through the dep-gated wrapper; toast lives there. Without the
        // Desktop Video driver it prompts and changes nothing, so say so
        // rather than answer OK.
        const bool want = sub == "ON" || !output.deckLinkEnabled;
        setFocusedOutputDeckLinkEnabled(want);
        if (want && !project_.outputs[foIdx].deckLinkEnabled) {
          failRemoteCommand("DECKLINK: no DeckLink driver on this computer (Blackmagic Desktop Video)");
          return;
        }
      } else if (sub == "OFF") {
        setFocusedOutputDeckLinkEnabled(false);
      } else if (sub == "DEVICE") {
        auto val = parseNumber(2);
        if (val) {
          output.deckLinkDeviceId = static_cast<int>(*val);
          triggerToast("DeckLink device " + std::to_string(output.deckLinkDeviceId));
        }
      } else if (sub == "MODE") {
        if (parts.size() > 2) {
          output.deckLinkMode = parts[2];
          triggerToast("DeckLink mode " + output.deckLinkMode);
        }
      } else if (sub == "10BIT") {
        std::string bitSub = parts.size() > 2 ? toUpper(parts[2]) : "TOGGLE";
        if (bitSub == "ON") output.deckLink10Bit = true;
        else if (bitSub == "OFF") output.deckLink10Bit = false;
        else output.deckLink10Bit = !output.deckLink10Bit;
        triggerToast(output.deckLink10Bit ? "DeckLink 10-bit ON" : "DeckLink 10-bit off");
      } else if (sub == "KEYFILL") {
        // DECKLINK KEYFILL ON|OFF|TOGGLE [key device index]
        const std::string kfSub = parts.size() > 2 ? toUpper(parts[2]) : "TOGGLE";
        if (kfSub == "ON") output.deckLinkKeyFill = true;
        else if (kfSub == "OFF") output.deckLinkKeyFill = false;
        else output.deckLinkKeyFill = !output.deckLinkKeyFill;
        if (parts.size() > 3) {
          output.deckLinkKeyDeviceId = std::atoi(parts[3].c_str());
        }
        // SAY WHEN IT CANNOT WORK. Key+fill with no second device sends the
        // fill and nothing else -- a premultiplied picture on black, which
        // looks almost right and is not what was asked for.
        if (output.deckLinkKeyFill && output.deckLinkKeyDeviceId < 0) {
          triggerToast("key+fill ON, but no key device set "
                       "(DECKLINK KEYFILL ON <device>)",
                       ToastKind::Warning, kToastReadableMs);
        } else {
          triggerToast(output.deckLinkKeyFill
                         ? ("key+fill ON, key on device " +
                            std::to_string(output.deckLinkKeyDeviceId))
                         : std::string("key+fill off"));
        }
      } else if (sub == "KEYDEVICE") {
        auto val = parseNumber(2);
        if (val) {
          output.deckLinkKeyDeviceId = static_cast<int>(*val);
          triggerToast("DeckLink key device " +
                       std::to_string(output.deckLinkKeyDeviceId));
        }
      }
      markProjectDirty();
      return;
    }
    if (command == "LTCOUT") {
      std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "STATUS";
      if (sub == "STATUS") {
        char buf[200];
        const int queued = ltcOutStream_
          ? std::max(0, SDL_GetAudioStreamQueued(ltcOutStream_)) : 0;
        std::snprintf(buf, sizeof(buf),
                      "ltcout %s fps=%.2f queued=%dB emitted=%lld tc=%s dev=%s",
                      project_.ltcOutputEnabled ? "on" : "off",
                      project_.ltcOutputFps, queued,
                      static_cast<long long>(ltcOutEmittedFrames_),
                      formatTimecode(ltcOutputTimecodeSeconds(),
                                     std::clamp(project_.ltcOutputFps, 23.0, 60.0)).c_str(),
                      ltcOutDeviceName_.empty() ? "(default)" : ltcOutDeviceName_.c_str());
        // stdout so a scripted check can read it; toast for the operator.
        std::cout << buf << std::endl;
        triggerToast(buf);
        return;
      }
      if (sub == "ON" || sub == "OFF" || sub == "TOGGLE") {
        project_.ltcOutputEnabled = (sub == "ON") ? true
                                  : (sub == "OFF") ? false : !project_.ltcOutputEnabled;
        if (!project_.ltcOutputEnabled) {
          stopLtcOutput();
          triggerToast("ltc out: off");
        }
        markProjectDirty();
        return;
      }
      if (sub == "FPS" && parts.size() > 2) {
        if (auto v = parseNumber(2); v) {
          project_.ltcOutputFps = std::clamp(*v, 23.0, 60.0);
          triggerToast("ltc out fps: " + fmtFloat(project_.ltcOutputFps, 2));
          markProjectDirty();
        }
        return;
      }
      if (sub == "DEVICE") {
        project_.ltcOutputDeviceName = parts.size() > 2 ? trim(joinParts(parts, 2)) : std::string();
        stopLtcOutput();  // reopen on the new device next tick
        triggerToast("ltc out device: " + (project_.ltcOutputDeviceName.empty()
                                           ? std::string("(default)")
                                           : project_.ltcOutputDeviceName));
        markProjectDirty();
        return;
      }
      return;
    }
    if (command == "ST2110") {
      int foIdx = project_.focusedOutputIndex;
      if (foIdx < 0 || foIdx >= static_cast<int>(project_.outputs.size())) {
        return;
      }
      OutputTarget& output = project_.outputs[foIdx];
      std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "STATUS";
      if (sub == "STATUS") {
        triggerToast("st2110 " + std::string(output.st2110Enabled ? "on " : "off ")
                     + output.st2110Address + ":" + std::to_string(output.st2110Port)
                     + (output.st2110TenBit ? " 10-bit" : " 8-bit"));
        return;
      }
      if (sub == "ON" || sub == "OFF" || sub == "TOGGLE") {
        output.st2110Enabled = (sub == "ON") ? true
                             : (sub == "OFF") ? false : !output.st2110Enabled;
        if (!output.st2110Enabled) {
          shutdownOutputSt2110(outputRuntimes_[foIdx]);
        }
        triggerToast(std::string("st2110: ") + (output.st2110Enabled ? "on" : "off"));
      } else if (sub == "ADDR" || sub == "GROUP") {
        if (parts.size() > 2) {
          output.st2110Address = trim(parts[2]);
          shutdownOutputSt2110(outputRuntimes_[foIdx]);
          triggerToast("st2110 group " + output.st2110Address);
        }
      } else if (sub == "PORT") {
        if (auto val = parseNumber(2); val) {
          output.st2110Port = std::clamp(static_cast<int>(*val), 1, 65535);
          shutdownOutputSt2110(outputRuntimes_[foIdx]);
          triggerToast("st2110 port " + std::to_string(output.st2110Port));
        }
      } else if (sub == "DEPTH") {
        std::string d = parts.size() > 2 ? toUpper(parts[2]) : "TOGGLE";
        output.st2110TenBit = (d == "10") ? true : (d == "8") ? false : !output.st2110TenBit;
        shutdownOutputSt2110(outputRuntimes_[foIdx]);
        triggerToast(output.st2110TenBit ? "st2110 10-bit" : "st2110 8-bit");
      } else if (sub == "SDP") {
        // Printed to stdout so a scripted receiver can capture it directly.
        std::cout << focusedOutputSt2110Sdp() << std::flush;
        triggerToast("st2110 sdp written to stdout");
      }
      markProjectDirty();
      return;
    }
    if (command == "NMOS") {
      // Mirrors ST2110 above. NMOS is machine-wide, so unlike ST2110 there is
      // no focused-output lookup here.
      std::string sub = parts.size() > 1 ? toUpper(parts[1]) : "STATUS";
      if (sub == "STATUS") {
        // stdout as well as a toast: this is the one command a test harness
        // needs to read back, and a toast is not capturable.
        const std::string node = nmosNode_.nodeApiUrl();
        const std::string configured = trim(project_.nmosRegistryUrl);
        const std::string registry = configured.empty() ? nmosNode_.registryUrl() : configured;
        remoteCommandDetail_ = nmosStatusLabel() + "  node=" + (node.empty() ? "-" : node) +
          "  registry=" + (registry.empty() ? "-" : registry) + "  registry_source=" +
          (!configured.empty() ? "typed" : !registry.empty() ? "mdns" :
           nmosStarted_ && project_.allowRemoteNetwork ? "searching" : "none");
        std::cout << remoteCommandDetail_ << std::endl;
        triggerToast(nmosStatusLabel());
        return;
      }
      if (sub == "ON" || sub == "OFF" || sub == "TOGGLE") {
        project_.nmosEnabled = (sub == "ON") ? true
                             : (sub == "OFF") ? false : !project_.nmosEnabled;
        if (!project_.nmosEnabled) {
          shutdownNmosNode();
        }
        triggerToast(std::string("nmos: ") + (project_.nmosEnabled ? "on" : "off"));
      } else if (sub == "REGISTRY") {
        // Bare "NMOS REGISTRY" clears it — that is how you deliberately go back
        // to automatic mDNS registry discovery.
        const std::string url = parts.size() > 2 ? trim(parts[2]) : std::string();
        if (!url.empty()) {
          std::string host, path;
          int port = 0;
          if (!deckboy::platform::video::nmosParseUrl(url, host, port, path)) {
            triggerToast("nmos: need http://host:port");
            return;
          }
        }
        project_.nmosRegistryUrl = url;
        triggerToast("nmos registry " + (url.empty() ? std::string("cleared") : url));
      } else if (sub == "PORT") {
        if (auto val = parseNumber(2); val) {
          project_.nmosPort = std::clamp(static_cast<int>(*val), 1, 65535);
          triggerToast("nmos port " + std::to_string(project_.nmosPort));
        }
      } else if (sub == "NIC" || sub == "INTERFACE") {
        if (parts.size() > 2) {
          project_.nmosInterfaceName = trim(parts[2]);
          triggerToast("nmos nic " + project_.nmosInterfaceName);
        }
      }
      markProjectDirty();
      syncNmosNode();   // apply immediately so a scripted STATUS reads the truth
      return;
    }
    if (command == "BLACKOUT") {
#if defined(DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH)
      cancelBeatLookMorph(false);
#endif
      std::string val = parts.size() > 1 ? toUpper(parts[1]) : "TOGGLE";
      if (val == "ON")           masterDimmerTarget_ = 0.0;
      else if (val == "OFF")     masterDimmerTarget_ = 1.0;
      else if (val == "TOGGLE")  masterDimmerTarget_ = (masterDimmerTarget_ < 0.5) ? 1.0 : 0.0;
      else if (auto v = parseNumber(1); v) masterDimmerTarget_ = std::clamp(*v, 0.0, 1.0);
      triggerToast(masterDimmerTarget_ < 0.5 ? "blackout ON" : "blackout off");
      markProjectDirty();
      return;
    }
    if (command == "RECFORMAT") {
      // RECFORMAT <WxH|program> [fps|program] -- the recording's STANDARD,
      // independent of the programme raster and of the display.
      if (parts.size() < 2) {
        failRemoteCommand("recformat: expected <WxH|program> [fps]");
        return;
      }
      const std::string raster = toUpper(parts[1]);
      if (raster == "PROGRAM" || raster == "PROGRAMME") {
        project_.recordingWidth = 0;
        project_.recordingHeight = 0;
      } else {
        int w = 0, h = 0;
        if (std::sscanf(parts[1].c_str(), "%dx%d", &w, &h) != 2 ||
            w < 16 || h < 16 || w > 7680 || h > 4320) {
          failRemoteCommand("recformat: bad raster '" + parts[1] + "'");
          return;
        }
        // Even dimensions: yuv420p has half-resolution chroma and an odd
        // raster cannot be encoded.
        project_.recordingWidth = w & ~1;
        project_.recordingHeight = h & ~1;
      }
      if (parts.size() > 2) {
        const std::string rateTok = toUpper(parts[2]);
        if (rateTok == "PROGRAM" || rateTok == "PROGRAMME") {
          project_.recordingFps = 0.0;
        } else {
          const double r = deckboy::core::utils::finiteAtofD(parts[2].c_str());
          if (!(r > 0.0) || r > 120.0) {
            failRemoteCommand("recformat: bad rate '" + parts[2] + "'");
            return;
          }
          project_.recordingFps = r;
        }
      }
      markProjectDirty();
      triggerToast("recording format " + recordingFormatLabel());
      return;
    }
    if (command == "RECCODEC") {
      // RECCODEC <token>  -- h264|hevc|prores_*|dnxhr_*
      if (parts.size() < 2) {
        failRemoteCommand("reccodec: expected a codec token");
        return;
      }
      const std::string want = toLower(trim(parts[1]));
      const std::string normalized = normalizeRecordingCodec(want);
      if (normalized != want) {
        failRemoteCommand("reccodec: unknown codec '" + parts[1] + "'");
        return;
      }
      project_.recordingCodec = normalized;
      markProjectDirty();
      triggerToast("recording codec " + normalized);
      return;
    }
    if (command == "RECTC") {
      // RECTC <value HH:MM:SS:FF | timeofday> [df|ndf|auto]
      if (parts.size() < 2) {
        failRemoteCommand("rectc: expected <hh:mm:ss:ff|timeofday> [df|ndf|auto]");
        return;
      }
      const std::string first = toLower(trim(parts[1]));
      if (first == "timeofday" || first == "tod") {
        project_.recordingTimecodeMode = "timeofday";
      } else {
        int hh = 0, mm = 0, ss = 0, ff = 0;
        if (std::sscanf(first.c_str(), "%d:%d:%d:%d", &hh, &mm, &ss, &ff) != 4) {
          failRemoteCommand("rectc: bad timecode '" + parts[1] + "'");
          return;
        }
        project_.recordingTimecodeMode = "value";
        project_.recordingTimecodeStart = first;
      }
      if (parts.size() > 2) {
        const std::string df = toLower(trim(parts[2]));
        if (df != "df" && df != "ndf" && df != "auto") {
          failRemoteCommand("rectc: expected df|ndf|auto, got " + parts[2]);
          return;
        }
        project_.recordingTimecodeDropFrame = df;
      }
      markProjectDirty();
      triggerToast("recording tc " + project_.recordingTimecodeMode + " " +
                   project_.recordingTimecodeDropFrame);
      return;
    }
    if (command == "RECSEGMENT") {
      // RECSEGMENT <minutes|0> [megabytes|0]
      if (parts.size() < 2) {
        failRemoteCommand("recsegment: expected <minutes> [megabytes]");
        return;
      }
      project_.recordingSegmentMinutes = std::clamp(std::atoi(parts[1].c_str()), 0, 240);
      if (parts.size() > 2) {
        project_.recordingSegmentMegabytes =
          std::clamp(std::atoi(parts[2].c_str()), 0, 1024 * 1024);
      }
      markProjectDirty();
      triggerToast("segment " + std::to_string(project_.recordingSegmentMinutes) +
                   "min / " + std::to_string(project_.recordingSegmentMegabytes) + "MB");
      return;
    }
    // STREAM ADD <url>: a stream cue (SRT, RTMP, RTSP, UDP) on the focused deck.
    // STREAM HDR SDR|PQ|HLG: what the selected stream cue's feed carries.
    if (command == "STREAM") {
      const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
      if (sub == "ADD") {
        const std::string url = parts.size() > 2 ? joinParts(parts, 2) : std::string();
        if (url.find("://") == std::string::npos) {
          failRemoteCommand("STREAM ADD: expected a URL, e.g. srt://host:port");
          return;
        }
        addSrtStreamCue(url);
        remoteCommandDetail_ = "stream cue " + std::to_string(focusedDeck().cues.size());
        return;
      }
      if (sub != "HDR") {
        failRemoteCommand("STREAM: expected ADD <url> or HDR SDR|PQ|HLG");
        return;
      }
      const std::string value = parts.size() > 2 ? toUpper(parts[2]) : std::string();
      const int transfer = value == "SDR" ? 0 : value == "PQ" ? 1 : value == "HLG" ? 2 : -1;
      if (transfer < 0) {
        failRemoteCommand("STREAM HDR: expected SDR, PQ or HLG");
        return;
      }
      if (!setSelectedStreamHdr(transfer)) {
        failRemoteCommand("STREAM HDR: select a stream cue first");
        return;
      }
      remoteCommandDetail_ = std::string("HDR input ") + liveHdrLabel(transfer);
      return;
    }
    if (command == "RECORD" || command == "REC") {
      // toggleRecording already answers with failRemoteCommand when it cannot
      // create the output, so the caller gets a reason rather than a silent OK.
      const std::string val = parts.size() > 1 ? toUpper(parts[1]) : "TOGGLE";
      const bool rolling = recordingActive();
      if (val == "ON" || val == "START") {
        if (!rolling) toggleRecording();
      } else if (val == "OFF" || val == "STOP") {
        if (rolling) toggleRecording();
      } else if (val == "TOGGLE") {
        toggleRecording();
      } else {
        failRemoteCommand("record: expected on|off|toggle, got " + parts[1]);
      }
      return;
    }
    if (command == "DIMMER") {
#if defined(DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH)
      cancelBeatLookMorph(false);
#endif
      auto value = parseNumber(1);
      if (value) {
        // 0-100 range
        masterDimmerTarget_ = std::clamp(*value / 100.0, 0.0, 1.0);
        triggerToast("dimmer " + std::to_string(static_cast<int>(std::round(masterDimmerTarget_ * 100.0))) + "%");
        markProjectDirty();
      }
      return;
    }
    if (command == "MASTERVOL" || command == "MASTERVOLUME") {
      // UNITS: PERCENT, 0-200. Everything else in the system already spoke
      // percent — STATE's master_vol, the toast, the Companion module's 0-200
      // action, the MIDI CC and OSC senders — while this handler alone read a
      // 0-2 multiplier and CLAMPED. So "MASTERVOL 60" quietly pinned the show
      // at 200%, and every Companion master-volume press did the same.
      //
      // Explicit spellings: "150%" percent, "1.5x" multiplier. A bare
      // fractional value <= 2 is still read as a multiplier so scripts written
      // against the old units keep meaning what they said. Out of range is
      // refused with a message rather than clamped — the clamp is what made
      // the wrong units invisible.
      if (parts.size() < 2) {
        failRemoteCommand("master vol: expected 0-200 (percent)");
        return;
      }
      std::string token = parts[1];
      // +N / -N: a step in percent from where it is (a controller's stick
      // nudging the level, James 2026-11-29), held to 0-200%. A step is the
      // only form that is held to the range: an absolute value out of range
      // is still refused, as below.
      if (token.size() > 1 && (token[0] == '+' || token[0] == '-')) {
        double step = 0.0;
        try {
          step = deckboy::core::utils::finiteStod(token);
        } catch (...) {
          failRemoteCommand("master vol: not a number (" + parts[1] + ")");
          return;
        }
        project_.masterVolume = std::clamp(project_.masterVolume + step / 100.0, 0.0, 2.0);
        const int stepped = static_cast<int>(std::round(project_.masterVolume * 100.0));
        triggerToast("master vol " + std::to_string(stepped) + "%");
        remoteCommandDetail_ = std::to_string(stepped) + "%";
        markProjectDirty();
        return;
      }
      bool asMultiplier = false;
      bool asPercent = false;
      if (!token.empty() && (token.back() == 'x' || token.back() == 'X')) {
        token.pop_back();
        asMultiplier = true;
      } else if (!token.empty() && token.back() == '%') {
        token.pop_back();
        asPercent = true;
      }
      double parsed = 0.0;
      try {
        parsed = deckboy::core::utils::finiteStod(token);
      } catch (...) {
        failRemoteCommand("master vol: not a number (" + parts[1] + ")");
        return;
      }
      const bool legacyMultiplier =
        !asMultiplier && !asPercent && token.find('.') != std::string::npos && parsed <= 2.0;
      const double gain = (asMultiplier || legacyMultiplier) ? parsed : parsed / 100.0;
      if (!(gain >= 0.0) || gain > 2.0) {
        failRemoteCommand("master vol: 0-200% (got " + parts[1] + ")");
        return;
      }
      project_.masterVolume = gain;
      int pct = static_cast<int>(std::round(project_.masterVolume * 100.0));
      triggerToast("master vol " + std::to_string(pct) + "%");
      markProjectDirty();
      return;
    }
    if (command == "SPEED") {
      // Every way it can not act says so (audit, 2026-12-12: "SPEED nonsense"
      // and "SPEED 100" answered OK; 100 was clamped to 4 without a word).
      auto value = parseNumber(1);
      if (!value) {
        failRemoteCommand("SPEED: give a speed, 0.25 to 4 (1 = normal)");
        return;
      }
      if (*value < 0.25 || *value > 4.0) {
        failRemoteCommand("SPEED: " + parts[1] + " is out of range -- 0.25 to 4");
        return;
      }
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("SPEED: no cue selected");
        return;
      }
      if (cue->kind != CueKind::Video && cue->kind != CueKind::Audio) {
        failRemoteCommand("SPEED: only video and audio cues have a speed");
        return;
      }
      cue->playbackSpeed = *value;
      refreshFocusedLiveCueRuntimeIfSelected();
      std::ostringstream ss;
      ss << std::fixed << std::setprecision(2) << cue->playbackSpeed;
      triggerToast("speed " + ss.str() + "x");
      markProjectDirty();
      return;
    }
    if (command == "AUDIOGAIN") {
      // Per-cue gain trim in dB (range: kCueAudioGainMinDb..kCueAudioGainMaxDb)
      // — same write path as the inspector gain row, applied live with no
      // decode restart.
      // A BARE AUDIOGAIN IS A QUESTION, and it used to answer "OK" while
      // saying nothing at all -- so there was no way to check what normalize
      // had actually done except by eye.
      if (parts.size() < 2) {
        const Cue* cue = selectedCuePtr();
        if (!cue) {
          failRemoteCommand("AUDIOGAIN: no cue selected");
          return;
        }
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%+.1f dB", cue->audioGainDb);
        remoteCommandDetail_ = buf;
        return;
      }
      // AUDIOGAIN BY <dB>: every selected cue moves by that much from where it
      // is -- the desk's - / + -- where AUDIOGAIN <dB> sets them all to one value.
      if (toUpper(parts[1]) == "BY") {
        auto delta = parseNumber(2);
        if (!delta) {
          failRemoteCommand("AUDIOGAIN BY: expected a number of dB");
          return;
        }
        if (!adjustSelectedAudioGain(*delta)) {
          failRemoteCommand("AUDIOGAIN BY: no selected cue has audio");
          return;
        }
        int moved = 0;
        forEachSelectedCueEverywhere([&](Cue& each, int) {
          if (each.hasAudio) ++moved;
        });
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%d cues moved %+.1f dB", moved, *delta);
        remoteCommandDetail_ = buf;
        triggerToast(std::string(buf) + audioEditScopeSuffix());
        return;
      }
      auto value = parseNumber(1);
      if (value && setSelectedAudioGainDb(*value)) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "gain %+.1f dB", std::clamp(*value, static_cast<double>(kCueAudioGainMinDb), static_cast<double>(kCueAudioGainMaxDb)));
        triggerToast(std::string(buf) + audioEditScopeSuffix());
      }
      return;
    }
    if (command == "AUDIOPAN") {
      // Stereo balance -1..+1 (0 = center). Not a number, out of range, or
      // no cue with sound selected: said, not answered OK (audit 2026-12-12).
      auto value = parseNumber(1);
      if (!value || *value < -1.0 || *value > 1.0) {
        failRemoteCommand("AUDIOPAN: give a pan from -1 (left) to 1 (right), 0 = centre");
        return;
      }
      if (!setSelectedAudioPan(*value)) {
        failRemoteCommand("AUDIOPAN: no selected cue has sound");
        return;
      }
      triggerToast("pan set");
      return;
    }
    if (command == "AUDIOMONO") {
      // ON/OFF, or a number as it always took (0.5 and up = mono).
      auto mono = parseToggleWord(1);
      if (!mono) {
        if (auto number = parseNumber(1)) mono = *number >= 0.5;
      }
      if (!mono) {
        failRemoteCommand("AUDIOMONO: give ON or OFF");
        return;
      }
      if (!setSelectedAudioMono(*mono)) {
        failRemoteCommand("AUDIOMONO: no selected cue has sound");
        return;
      }
      triggerToast(*mono ? "cue audio: mono" : "cue audio: stereo");
      return;
    }
    if (command == "AUDIOFX") {
      // AUDIOFX                          -- read the chain back
      // AUDIOFX CLEAR                    -- empty it
      // AUDIOFX ADD <token> [amount%]    -- append an effect
      // AUDIOFX <n> OFF                  -- remove the nth (1-based)
      // AUDIOFX <n> BYPASS ON|OFF
      // AUDIOFX <n> <amount%> [a% [b% [c% [d%]]]]
      //
      // A BARE AUDIOFX IS A QUESTION, like a bare AUDIOGAIN. Without it there
      // is no way to check what a chain actually is except by eye and ear,
      // which is not a check at all -- and it is the only way a scripted test
      // can prove the effect it asked for is the effect that landed.
      Cue* cue = selectedCueMutable();
      if (!cue) {
        failRemoteCommand("AUDIOFX: no cue selected");
        return;
      }
      if (parts.size() < 2) {
        std::string reply;
        for (std::size_t i = 0; i < cue->audioEffects.size(); ++i) {
          const auto& fx = cue->audioEffects[i];
          char buf[128];
          std::snprintf(buf, sizeof(buf), "%zu:%s amount=%d%% a=%d b=%d c=%d d=%d%s",
                        i + 1, deckboy::audiofx::audioEffectToken(fx.kind),
                        static_cast<int>(std::lround(fx.amount * 100.0f)),
                        static_cast<int>(std::lround(fx.paramA * 100.0f)),
                        static_cast<int>(std::lround(fx.paramB * 100.0f)),
                        static_cast<int>(std::lround(fx.paramC * 100.0f)),
                        static_cast<int>(std::lround(fx.paramD * 100.0f)),
                        fx.bypassed ? " BYPASSED" : "");
          if (!reply.empty()) reply += "; ";
          reply += buf;
          // WHICH plugin, or the read-back cannot tell two plugin slots apart
          // -- and telling them apart is the only reason to read it back.
          if (fx.kind == deckboy::audiofx::AudioEffectKind::Plugin) {
            reply += " plugin=" +
                     (fx.pluginId.empty() ? std::string("(none)")
                                          : audioPluginSlotLabel(fx));
          }
        }
        remoteCommandDetail_ = reply.empty() ? "empty" : reply;
        return;
      }
      const std::string first = toUpper(parts[1]);
      if (first == "CLEAR") {
        forEachSelectedAudioStack([](std::vector<deckboy::audiofx::AudioEffect>& s) {
          s.clear();
        });
        triggerToast("audio chain cleared" + audioEditScopeSuffix());
        return;
      }
      if (first == "ADD") {
        if (parts.size() < 3) {
          failRemoteCommand("AUDIOFX ADD: needs an effect token");
          return;
        }
        const std::string token = toLower(parts[2]);
        const auto kind = deckboy::audiofx::audioEffectKindFromToken(token);
        if (kind == deckboy::audiofx::AudioEffectKind::None) {
          // NAME THE OPTIONS. "unknown effect: hipass" and nothing else makes
          // the caller guess at spelling; the list is nine words long.
          std::string known;
          for (int i = 1; i < static_cast<int>(deckboy::audiofx::AudioEffectKind::Count); ++i) {
            if (!known.empty()) known += " ";
            known += deckboy::audiofx::audioEffectToken(
              static_cast<deckboy::audiofx::AudioEffectKind>(i));
          }
          failRemoteCommand("AUDIOFX ADD: unknown effect '" + token +
                            "' (one of: " + known + ")");
          return;
        }
        deckboy::audiofx::AudioEffect fx =
          deckboy::audiofx::audioEffectDefaults(kind);
        if (parts.size() > 3) {
          if (auto amount = parseNumber(3)) {
            fx.amount = std::clamp(static_cast<float>(*amount / 100.0), 0.0f, 1.0f);
          }
        }
        bool full = false;
        const bool any = forEachSelectedAudioStack(
          [&fx, &full](std::vector<deckboy::audiofx::AudioEffect>& s) {
            if (s.size() >= 8) { full = true; return; }
            s.push_back(fx);
          });
        if (!any) {
          failRemoteCommand("AUDIOFX ADD: no cue with audio selected");
          return;
        }
        if (full) {
          failRemoteCommand("AUDIOFX ADD: chain full (8)");
          return;
        }
        remoteCommandDetail_ = std::string("added ") +
                               deckboy::audiofx::audioEffectLabel(kind);
        return;
      }
      // Everything else addresses one slot by its 1-based position, which is
      // what the read-back prints -- the caller never has to convert.
      auto slot = parseNumber(1);
      if (!slot) {
        failRemoteCommand("AUDIOFX: expected CLEAR, ADD or a slot number");
        return;
      }
      const int index = static_cast<int>(std::lround(*slot)) - 1;
      if (!audioEffectIndexValid(&cue->audioEffects, index)) {
        failRemoteCommand("AUDIOFX: no effect in slot " + parts[1]);
        return;
      }
      if (parts.size() >= 3) {
        const std::string verb = toUpper(parts[2]);
        if (verb == "OFF") {
          audioEffectStackRemove(index);
          return;
        }
        if (verb == "PLUGIN") {
          // AUDIOFX <n> PLUGIN <id or part of a name>
          //
          // A plugin slot is the one kind whose identity is not its kind, so
          // without this the remote can create the slot and never fill it.
          // Matched on the NAME as well as the id because an id is a full
          // path on Windows and nobody is typing that into a cue list.
          if (cue->audioEffects[index].kind !=
              deckboy::audiofx::AudioEffectKind::Plugin) {
            failRemoteCommand("AUDIOFX PLUGIN: slot " + parts[1] +
                              " is a " +
                              deckboy::audiofx::audioEffectToken(
                                cue->audioEffects[index].kind) +
                              ", not a plugin slot");
            return;
          }
          std::string wanted;
          for (std::size_t at = 3; at < parts.size(); ++at) {
            if (!wanted.empty()) wanted += " ";
            wanted += parts[at];
          }
          std::string id, why;
          if (!findAudioPlugin(wanted, id, why)) {
            failRemoteCommand("AUDIOFX PLUGIN: " + why);
            return;
          }
          // It opens on a thread of its own, and can take a while: AUDIOFX
          // says that it is loading, and whether it did.
          audioEffectStackPutPlugin(index, id);
          remoteCommandDetail_ = "loading " + id;
          return;
        }
        if (verb == "BYPASS") {
          const bool want = parts.size() < 4 || toUpper(parts[3]) != "OFF";
          forEachSelectedAudioStack(
            [index, want](std::vector<deckboy::audiofx::AudioEffect>& s) {
              if (index < static_cast<int>(s.size())) {
                s[index].bypassed = want;
              }
            });
          remoteCommandDetail_ = want ? "bypassed" : "active";
          return;
        }
      }
      // AUDIOFX <n> <amount%> [a% [b% [c% [d%]]]] -- every number is a
      // percentage, the same units the inspector rows and the read-back show.
      // Mixing 0-1 and 0-100 across the two is how somebody types 37 meaning
      // 37% and pins the parameter to its maximum.
      bool wrote = false;
      for (std::size_t at = 2; at < parts.size() && at < 7; ++at) {
        auto value = parseNumber(static_cast<int>(at));
        if (!value) {
          continue;
        }
        const float next = std::clamp(static_cast<float>(*value / 100.0), 0.0f, 1.0f);
        const std::size_t which = at - 2;   // 0 = amount, 1-4 = paramA-D
        forEachSelectedAudioStack(
          [index, which, next](std::vector<deckboy::audiofx::AudioEffect>& s) {
            if (index >= static_cast<int>(s.size())) {
              return;
            }
            auto& target = s[index];
            switch (which) {
              case 0: target.amount = next; break;
              case 1: target.paramA = next; break;
              case 2: target.paramB = next; break;
              case 3: target.paramC = next; break;
              default: target.paramD = next; break;
            }
          });
        wrote = true;
      }
      if (!wrote) {
        failRemoteCommand("AUDIOFX: expected OFF, BYPASS, or amount and "
                          "parameters as percentages");
        return;
      }
      remoteCommandDetail_ = deckboy::audiofx::audioEffectToken(
        cue->audioEffects[index].kind);
      return;
    }
    if (command == "SELECTALL") {
      // Ctrl+A's verb. Companion needs it to drive the multi-select edits, and
      // without it the cross-deck audio edits could not be exercised at all.
      selectAllCuesInFocusedDeck();
      const Deck& deck = focusedDeck();
      remoteCommandDetail_ = std::to_string(deck.selectedIndices.size()) + " selected";
      return;
    }
    if (command == "AUDIONORM") {
      // AUDIONORM ALL matches every cue in the focused deck, which is the
      // whole point of normalising: levels that agree with each other.
      if (parts.size() > 1 && toUpper(parts[1]) == "ALL") {
        normalizeAllCuesInFocusedDeck();
        return;
      }
      normalizeSelectedCueAudio();  // async; result toasts when the analysis lands
      return;
    }
    if (command == "AUDIOOUTS") {
      // AUDIOOUTS <pair> — 1-based output pair (1 = outs 1-2, 2 = outs 3-4...).
      auto value = parseNumber(1);
      if (value) {
        if (const Cue* cue = selectedCuePtr()) {
          int target = static_cast<int>(*value) - 1;
          adjustSelectedAudioOutPair(target - cue->audioOutputPair);
        }
      }
      return;
    }
    if (command == "WIDTH" || command == "HEIGHT" || command == "SCALE" ||
        command == "SCALEX" || command == "SCALEY") {
      const bool pixels = command == "WIDTH" || command == "HEIGHT";
      const bool both = command == "SCALE";
      const bool axisX = command == "WIDTH" || command == "SCALEX";
      if (parts.size() == 1) {
        const Cue* cue = selectedCuePtr();
        if (!cueSupportsGeometry(cue)) {
          failRemoteCommand("selected cue has no geometry");
          return;
        }
        if (pixels) {
          const auto base = cueBaseRenderSize(*cue);
          const double size = axisX ? base.first * cue->outputScaleX
                                    : base.second * cue->outputScaleY;
          if (size <= 0.0) {
            failRemoteCommand("cannot determine rendered size");
            return;
          }
          remoteCommandDetail_ = fmtFloat(size, 2) + " px";
        } else if (both) {
          remoteCommandDetail_ = fmtFloat(cue->outputScaleX, 4) + " " +
                                 fmtFloat(cue->outputScaleY, 4);
        } else {
          remoteCommandDetail_ = fmtFloat(axisX ? cue->outputScaleX : cue->outputScaleY, 4);
        }
        return;
      }
      std::vector<double> values;
      if (!remoteGeometryNumbers(parts, 1, values)) return;
      const double value = values[0];
      if (value <= 0.0 || (!pixels && (value < 0.25 || value > 4.0))) {
        failRemoteCommand(pixels ? "expected positive pixels" : "expected factor 0.25..4");
        return;
      }
      auto scales = [&](const Cue& cue) -> std::pair<double, double> {
        if (both) return {value, value};
        double next = value;
        if (pixels) {
          const auto base = cueBaseRenderSize(cue);
          const double span = axisX ? base.first : base.second;
          if (span <= 0.0) return {0.0, 0.0};
          next /= span;
        }
        double x = axisX ? next : cue.outputScaleX;
        double y = axisX ? cue.outputScaleY : next;
        if (project_.geometryAspectLinked) {
          if (axisX) y *= next / cue.outputScaleX;
          else       x *= next / cue.outputScaleY;
        }
        return {x, y};
      };
      editRemoteGeometry(command + " " + fmtFloat(value, 4) + (pixels ? " px" : "x") +
                           (!both && project_.geometryAspectLinked ? " aspect linked" : ""),
        [&](const Cue& cue) -> std::string {
          const auto next = scales(cue);
          if (!std::isfinite(next.first) || !std::isfinite(next.second) ||
              next.first < 0.25 || next.first > 4.0 || next.second < 0.25 || next.second > 4.0) {
            return "size requires a scale outside 0.25..4 (including the linked axis)";
          }
          return {};
        },
        [&](Cue& cue) {
          const auto next = scales(cue);
          cue.outputScaleX = static_cast<float>(next.first);
          cue.outputScaleY = static_cast<float>(next.second);
        });
      return;
    }
    if (command == "SCALEMODE") {
      // How the source maps into the output: fit (letterbox), fill (cover and
      // crop), stretch (ignore aspect), unscaled (1:1). Until now this was
      // reachable only by clicking the inspector's cycle button -- so it could
      // not be driven from Companion, and it could not be TESTED without a
      // human at the desk, which is why "is fit/fill/stretch even working?"
      // had no cheap answer.
      //
      // A bare SCALEMODE is a question, like a bare AUDIOGAIN.
      const Cue* selected = selectedCuePtr();
      if (parts.size() < 2) {
        if (!cueSupportsGeometry(selected)) {
          failRemoteCommand("SCALEMODE: selected cue has no geometry");
          return;
        }
        remoteCommandDetail_ = scaleModeToken(selected->scaleMode);
        return;
      }
      if (parts.size() != 2) {
        failRemoteCommand("SCALEMODE: expected one mode");
        return;
      }
      const std::string want = toLower(trim(parts[1]));
      ScaleMode mode = ScaleMode::Fit;
      if (want == "fit")            mode = ScaleMode::Fit;
      else if (want == "fill")      mode = ScaleMode::Fill;
      else if (want == "stretch")   mode = ScaleMode::Stretch;
      else if (want == "unscaled" || want == "none" || want == "1:1")
                                    mode = ScaleMode::Unscaled;
      else {
        failRemoteCommand("SCALEMODE: expected fit|fill|stretch|unscaled");
        return;
      }
      editRemoteGeometry(scaleModeToken(mode),
        [](const Cue&) { return std::string(); },
        [&](Cue& cue) { cue.scaleMode = mode; });
      return;
    }
    if (command == "OFFSET" || command == "OFFSETX" || command == "OFFSETY" || command == "ROTATION") {
      const bool pair = command == "OFFSET";
      const bool rotation = command == "ROTATION";
      if (parts.size() == 1) {
        const Cue* cue = selectedCuePtr();
        if (!cueSupportsGeometry(cue)) {
          failRemoteCommand("selected cue has no geometry");
          return;
        }
        if (pair) remoteCommandDetail_ = fmtFloat(cue->outputOffsetX, 2) + " " +
                                         fmtFloat(cue->outputOffsetY, 2) + " px";
        else remoteCommandDetail_ = fmtFloat(rotation ? cue->outputRotationDegrees :
          command == "OFFSETX" ? cue->outputOffsetX : cue->outputOffsetY, 2) +
          (rotation ? " deg" : " px");
        return;
      }
      std::vector<double> values;
      if (!remoteGeometryNumbers(parts, pair ? 2 : 1, values)) return;
      // Bound offsets well within the integer coordinates used by renderers.
      const double limit = rotation ? 180.0 : 1000000.0;
      for (double value : values) {
        if (value < -limit || value > limit) {
          failRemoteCommand(rotation ? "expected degrees -180..180" : "expected pixels -1000000..1000000");
          return;
        }
      }
      const std::string detail = command + " " + fmtFloat(values[0], 2) +
        (pair ? " " + fmtFloat(values[1], 2) : "") + (rotation ? " deg" : " px");
      editRemoteGeometry(detail, [](const Cue&) { return std::string(); }, [&](Cue& cue) {
        if (rotation) cue.outputRotationDegrees = static_cast<float>(values[0]);
        else {
          if (pair || command == "OFFSETX") cue.outputOffsetX = static_cast<float>(values[0]);
          if (pair || command == "OFFSETY") cue.outputOffsetY = static_cast<float>(values[pair ? 1 : 0]);
        }
      });
      return;
    }
    if (command == "CROP" || command == "CROPLEFT" || command == "CROPRIGHT" ||
        command == "CROPTOP" || command == "CROPBOTTOM") {
      const bool all = command == "CROP";
      const int edge = command == "CROPLEFT" ? 0 : command == "CROPRIGHT" ? 1 :
                       command == "CROPTOP" ? 2 : 3;
      auto cropValues = [](const Cue& cue) {
        return std::array<double, 4>{cue.cropLeft, cue.cropRight, cue.cropTop, cue.cropBottom};
      };
      if (parts.size() == 1) {
        const Cue* cue = selectedCuePtr();
        if (!cueSupportsGeometry(cue)) {
          failRemoteCommand("selected cue has no geometry");
          return;
        }
        const auto crop = cropValues(*cue);
        remoteCommandDetail_ = all ? fmtFloat(crop[0] * 100, 2) + " " + fmtFloat(crop[1] * 100, 2) +
          " " + fmtFloat(crop[2] * 100, 2) + " " + fmtFloat(crop[3] * 100, 2) : fmtFloat(crop[edge] * 100, 2);
        remoteCommandDetail_ += " %";
        return;
      }
      std::vector<double> values;
      if (!remoteGeometryNumbers(parts, all ? 4 : 1, values)) return;
      for (double value : values) {
        if (value < 0.0 || value > 90.0) {
          failRemoteCommand("expected crop percentages 0..90");
          return;
        }
      }
      auto nextCrop = [&](const Cue& cue) {
        auto crop = cropValues(cue);
        if (all) {
          for (std::size_t i = 0; i < crop.size(); ++i) crop[i] = values[i] / 100.0;
        } else crop[edge] = values[0] / 100.0;
        return crop;
      };
      std::string detail = command;
      for (double value : values) detail += " " + fmtFloat(value, 2);
      editRemoteGeometry(detail + " %", [&](const Cue& cue) -> std::string {
        const auto crop = nextCrop(cue);
        // Stored edges are floats: permit rounding at exactly 95%.
        if (crop[0] + crop[1] > 0.9500001 || crop[2] + crop[3] > 0.9500001)
          return "opposing crop edges must total at most 95%";
        return {};
      }, [&](Cue& cue) {
        const auto crop = nextCrop(cue);
        cue.cropLeft = static_cast<float>(crop[0]);
        cue.cropRight = static_cast<float>(crop[1]);
        cue.cropTop = static_cast<float>(crop[2]);
        cue.cropBottom = static_cast<float>(crop[3]);
      });
      return;
    }
    if (command == "COLOR" || command == "COLORTAG") {
      std::string tag = parts.size() > 1 ? toLower(parts[1]) : "";
      if (tag == "none" || tag == "clear") tag = "";
      static const std::vector<std::string> kValid =
        {"", "red", "orange", "yellow", "cyan", "blue", "purple", "pink"};
      if (std::find(kValid.begin(), kValid.end(), tag) != kValid.end()) {
        if (Cue* cue = selectedCueMutable()) {
          cue->colorTag = tag;
          triggerToast("color: " + (tag.empty() ? "none" : tag));
          markProjectDirty();
        }
      }
      return;
    }
    if (command == "LOOPCOUNT") {
      auto value = parseNumber(1);
      if (value) {
        if (Cue* cue = selectedCueMutable()) {
          // Said OK and did nothing on anything but a video.
          if (!cueKindHasEndAction(cue->kind)) {
            failRemoteCommand("LOOPCOUNT: this cue has no repeats");
            return;
          }
          setCueRepeats(*cue, static_cast<int>(*value));
          triggerToast("repeats: " + cueRepeatsText(*cue));
          markProjectDirty();
        }
      }
      return;
    }
    if (command == "CUENOTES") {
      if (parts.size() < 2) return;
      std::string token = parts[1];
      std::string text = parts.size() > 2 ? joinParts(parts, 2) : "";
      Deck& deck = focusedDeckMutable();
      auto index = cueIndexByToken(deck, token);
      if (index) {
        deck.cues[*index].notes = text;
        triggerToast("notes set");
        markProjectDirty();
      }
      return;
    }

    if (command == "SUBTITLE" || command == "SUBTITLES" || command == "SUB" || command == "CC") {
      if (parts.size() < 2) {
        // Toggle subtitles on active cue
        Cue* cue = activeCueMutable();
        if (!cue) {
          failRemoteCommand("SUBTITLE: nothing live");
          return;
        }
        cue->subtitleEnabled = !cue->subtitleEnabled;
        triggerToast(cue->subtitleEnabled ? "subtitles on" : "subtitles off");
        markProjectDirty();
        return;
      }
      std::string sub = toUpper(parts[1]);
      // SUBTITLE LOOK [SIZE <1-20> | PLACE BOTTOM|TOP | EDGE <0-45> |
      // STYLE BOX|OUTLINE|SHADOW | COLOUR <colour>]: the selected cue's.
      if (sub == "LOOK") {
        Cue* cue = selectedCueMutable();
        if (!cue) {
          failRemoteCommand("SUBTITLE LOOK: select a cue");
          return;
        }
        static const char* kStyles[3] = {"box", "outline", "shadow"};
        auto report = [&] {
          char colour[8];
          std::snprintf(colour, sizeof(colour), "%06X", cue->subtitleColour & 0xFFFFFF);
          std::ostringstream out;
          out << "size=" << cue->subtitleSize * 100.0 << " place=" << (cue->subtitlePlace == 1 ? "top" : "bottom")
              << " edge=" << cue->subtitleEdge * 100.0 << " style=" << kStyles[std::clamp(cue->subtitleStyle, 0, 2)]
              << " colour=#" << colour;
          remoteCommandDetail_ = out.str();
        };
        if (parts.size() < 4) {
          report();
          return;
        }
        const std::string what = toUpper(parts[2]);
        const std::string value = joinParts(parts, 3);
        pushUndoSnapshot();
        if (what == "SIZE" || what == "EDGE") {
          char* end = nullptr;
          const double v = deckboy::core::utils::finiteStrtod(value.c_str(), &end);
          const double hi = what == "SIZE" ? 20.0 : 45.0;
          const double lo = what == "SIZE" ? 1.0 : 0.0;
          if (end == value.c_str() || v < lo || v > hi) {
            failRemoteCommand("SUBTITLE LOOK " + what + ": a percent of the picture's height, " +
                              (what == "SIZE" ? "1-20" : "0-45"));
            return;
          }
          writeNumericParam(*cue, what == "SIZE" ? NumericParam::SubtitleSize : NumericParam::SubtitleEdge, v);
        } else if (what == "PLACE") {
          const std::string v = toUpper(value);
          if (v != "TOP" && v != "BOTTOM") {
            failRemoteCommand("SUBTITLE LOOK PLACE: BOTTOM or TOP");
            return;
          }
          cue->subtitlePlace = v == "TOP" ? 1 : 0;
        } else if (what == "STYLE") {
          const std::string v = toUpper(value);
          const int style = v == "BOX" ? 0 : v == "OUTLINE" ? 1 : v == "SHADOW" ? 2 : -1;
          if (style < 0) {
            failRemoteCommand("SUBTITLE LOOK STYLE: BOX, OUTLINE or SHADOW");
            return;
          }
          cue->subtitleStyle = style;
        } else if (what == "COLOUR" || what == "COLOR") {
          const auto match = deckboy::colours::findColour(value, colourLibraries_);
          if (!match) {
            failRemoteCommand("SUBTITLE LOOK COLOUR: no colour called " + value);
            return;
          }
          cue->subtitleColour = static_cast<int>(match->rgb & 0xFFFFFF);
        } else {
          failRemoteCommand("SUBTITLE LOOK: SIZE, PLACE, EDGE, STYLE or COLOUR");
          return;
        }
        markProjectDirty();
        report();
        return;
      }
      if (sub == "ON" || sub == "OFF" || sub == "TOGGLE") {
        Cue* cue = activeCueMutable();
        if (!cue) {
          failRemoteCommand("SUBTITLE: nothing live");
          return;
        }
        if (sub == "ON") cue->subtitleEnabled = true;
        else if (sub == "OFF") cue->subtitleEnabled = false;
        else cue->subtitleEnabled = !cue->subtitleEnabled;
        triggerToast(cue->subtitleEnabled ? "subtitles on" : "subtitles off");
        markProjectDirty();
        return;
      }
      // CONVERT: read the cue's caption file and write it out in whatever
      // format the destination extension asks for. Deckboy can read SubRip,
      // WebVTT, SCC and TTML, so being able to write three of them makes it
      // the converter an operator would otherwise have gone looking for.
      if (sub == "CONVERT" && parts.size() >= 3) {
        Cue* cue = selectedCueMutable();
        if (!cue || cue->subtitlePath.empty()) {
          failRemoteCommand("SUBTITLE CONVERT: the cue has no caption file");
          return;
        }
        const std::string destination = joinParts(parts, 2);
        const auto target = deckboy::captions::formatForPath(destination);
        if (target == deckboy::captions::Format::Unknown ||
            target == deckboy::captions::Format::Scc ||
            target == deckboy::captions::Format::Ttml) {
          // SCC and TTML are read but not written: writing SCC means encoding
          // 608 byte pairs and choosing a timebase, which is a real piece of
          // work and not one to half-do.
          failRemoteCommand("SUBTITLE CONVERT: destination must be .srt or .vtt");
          return;
        }
        const deckboy::core::SubtitleTrack track = loadSubtitleTrack(*cue);
        if (track.entries.empty()) {
          failRemoteCommand("SUBTITLE CONVERT: nothing to convert");
          return;
        }
        const std::string text = target == deckboy::captions::Format::WebVtt
          ? deckboy::captions::writeWebVtt(track)
          : deckboy::captions::writeSrt(track);
        std::ofstream out(destination, std::ios::binary);
        if (!out) {
          failRemoteCommand("SUBTITLE CONVERT: could not write " + destination);
          return;
        }
        out << text;
        out.close();
        if (!out) {   // a full disk or a pulled drive: said, not toasted as done
          failRemoteCommand("SUBTITLE CONVERT: could not finish writing " + destination);
          return;
        }
        triggerToast("captions converted: " +
                     std::to_string(track.entries.size()) + " lines");
        return;
      }
      if ((sub == "FILE" || sub == "PATH" || sub == "SRT") && parts.size() >= 3) {
        Cue* cue = selectedCueMutable();
        if (!cue) {
          failRemoteCommand("no cue selected");
          return;
        }
        std::string subPath = joinParts(parts, 2);
        // Reject absolute paths and path traversal from remote commands
        if (subPath.find("..") != std::string::npos
            || (!subPath.empty() && (subPath[0] == '/' || subPath[0] == '\\'))
            || (subPath.size() >= 2 && subPath[1] == ':')) {
          failRemoteCommand("subtitle: path rejected (security)");   // toasted by failRemoteCommand
          return;
        }
        cue->subtitlePath = subPath;
        triggerToast("subtitle file set");
        markProjectDirty();
        return;
      }
      if (sub == "CLEAR" || sub == "NONE") {
        Cue* cue = selectedCueMutable();
        if (!cue) {
          failRemoteCommand("no cue selected");
          return;
        }
        cue->subtitlePath.clear();
        cue->subtitleStreamId.clear();
        triggerToast("subtitles cleared");
        markProjectDirty();
        return;
      }
      // Every command answers (CLAUDE.md, Remote Protocol): an unknown word
      // here used to come back OK having done nothing.
      failRemoteCommand("SUBTITLE: expected ON, OFF, TOGGLE, LOOK, CONVERT, FILE or CLEAR");
      return;
    }

    // Fell through every branch: the verb is not one we know. Only reachable
    // this way — every recognized command returns above — so this is what
    // turns an unknown command into an ERR reply instead of silence.
    remoteCommandRecognized_ = false;
  }
