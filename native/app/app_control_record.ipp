// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.
  // ── CONTROL RECORDS ───────────────────────────────────────────────────────
  //
  // A real turntable with a control record on it, leading a deck that is a
  // turntable here (app_turntable.ipp). Decks A and B each have an input, a
  // pair of its channels and a kind of record. Those belong to this computer,
  // where the turntables are plugged in, not to the show.
  //
  // WHAT MUST NEVER HAPPEN is a clip stopping on air because of a wire. So a
  // deck is led only once its record has been heard; a needle lifted plays on
  // at the speed it had; an input that goes away puts the deck back on its own
  // motor and says so; and INTERNAL does that by hand at any time.

  struct ControlRecordSide {
    // kept, in control_records.tsv
    std::string device;            // "" is none; a name as the system gives it
    int firstChannel = 0;
    std::string tone = "1000";
    bool rightLeads = true;
    bool follow = false;           // the record leads; off is INTERNAL
    // now
    deckboy::engine::RecordInput input;
    std::string open;              // the device it was opened for
    Uint64 retryMs = 0, lookedMs = 0;
    bool missing = false;          // looked for and not found, or refused
    std::shared_ptr<deckboy::vinyl::Platter::Lead> lead = std::make_shared<deckboy::vinyl::Platter::Lead>();
    // SET UP
    bool settingUp = false;
    Uint64 setUpBeganMs = 0;
    std::uint64_t setUpWindows = 0;   // of the tone, already looked at
    double setUpTone = 0.0;
  };
  std::array<ControlRecordSide, 2> controlRecords_ {};
  bool controlRecordsLoaded_ = false;

  static fs::path controlRecordsPath() { return Paths::stateDir() / "control_records.tsv"; }

  void ensureControlRecordsLoaded() {
    if (controlRecordsLoaded_) return;
    controlRecordsLoaded_ = true;
    controlRecords_[1].firstChannel = 2;
    std::ifstream in(controlRecordsPath(), std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      std::vector<std::string> f;
      std::stringstream fields(line);
      for (std::string one; std::getline(fields, one, '\t');) f.push_back(one);
      if (f.size() < 6 || (f[0] != "A" && f[0] != "B")) continue;
      ControlRecordSide& side = controlRecords_[f[0] == "A" ? 0 : 1];
      side.follow = f[1] == "1";
      side.firstChannel = std::clamp(std::atoi(f[2].c_str()), 1, 7) - 1;
      side.tone = std::string(deckboy::vinyl::controlToneFromId(f[3]).id);
      side.rightLeads = f[4] != "0";
      side.device = f[5];
    }
  }

  void saveControlRecords() {
    std::string text = "# The turntables plugged into this computer (TURNTABLE NEEDLE).\n"
                       "# deck, needle leads, first channel, tone, right channel leads, input\n";
    for (std::size_t s = 0; s < 2; ++s) {
      const ControlRecordSide& side = controlRecords_[s];
      text += std::string(s == 0 ? "A" : "B") + "\t" + (side.follow ? "1" : "0") + "\t" + std::to_string(side.firstChannel + 1) + "\t" +
              side.tone + "\t" + (side.rightLeads ? "1" : "0") + "\t" + side.device + "\n";
    }
    if (!deckboy::core::replaceFileAtomically(controlRecordsPath(), text)) showLog("TURNTABLE", "could not save control_records.tsv");
  }

  int controlRecordDeck(int side) const {
    return project_.vjModeEnabled ? (side == 0 ? project_.vjDeckA : project_.vjDeckB) : side;
  }
  // Which of the two turntables leads this playlist, or -1.
  int controlRecordSideOf(int deckIndex) const {
    for (int s = 0; s < 2; ++s) if (controlRecordDeck(s) == deckIndex) return s;
    return -1;
  }

  static deckboy::engine::RecordInput::Wiring recordWiring(const ControlRecordSide& side) {
    return {side.firstChannel, deckboy::vinyl::controlToneFromId(side.tone).hz, side.rightLeads};
  }

  void closeRecordInput(ControlRecordSide& side) {
    side.input.close();
    side.open.clear();
  }

  // Every frame, after the turntables.
  void serviceControlRecords() {
    ensureControlRecordsLoaded();
    const Uint64 now = SDL_GetTicks();
    for (int s = 0; s < 2; ++s) {
      ControlRecordSide& side = controlRecords_[static_cast<std::size_t>(s)];
      const Turntable* t = turntableOf(controlRecordDeck(s));
      const bool wanted = !side.device.empty() && t && (side.follow || t->needleOpen || side.settingUp);
      // A card pulled out goes on "recording" silence, so its name is looked for.
      const bool look = !side.open.empty() && side.open != kDefaultRecordInput && now - side.lookedMs > 1000;
      if (look) side.lookedMs = now;
      if (!side.open.empty() && (!side.input.running() || (look && audioRecordingDeviceIdForName(side.open) == 0))) {
        showLog("TURNTABLE", "the control record input is gone: " + side.open);
        closeRecordInput(side);
        if (side.follow) triggerToast("the turntable's input is gone; the deck plays on by itself", ToastKind::Warning, kToastReadableMs);
      }
      if (!side.open.empty() && (!wanted || side.open != side.device)) closeRecordInput(side);
      if (wanted && side.open.empty() && now >= side.retryMs) {
        const SDL_AudioDeviceID device =
          side.device == kDefaultRecordInput ? SDL_AUDIO_DEVICE_DEFAULT_RECORDING : audioRecordingDeviceIdForName(side.device);
        std::string why;
        if (device != 0 && side.input.open(device, recordWiring(side), [lead = side.lead](double seconds, double speed) { lead->moved(seconds, speed); }, &why)) {
          side.open = side.device;
          side.missing = false;
          // A new stream starts its tone-window count at zero. Never compare
          // its windows or tone with the previous input during SET UP.
          if (side.settingUp) {
            side.setUpWindows = side.input.reading().toneWindows + 1;
            side.setUpTone = 0.0;
          }
          showLog("TURNTABLE", "control record on " + side.device + ", " + std::to_string(side.input.channels()) + " channels at " +
                                 std::to_string(side.input.rate()));
        } else {
          if (!side.missing) showLog("TURNTABLE", "no control record input: " + side.device + (why.empty() ? std::string() : " (" + why + ")"));
          side.missing = true;
          side.retryMs = now + (device != 0 ? 15000 : 2000);   // opening can take a moment; asking whether it is there does not
        }
      }
      if (!side.open.empty()) side.input.setWiring(recordWiring(side));
      serviceRecordSetUp(side);
    }
    // Who leads each deck: its record, once it has been heard, or its motor.
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      MediaEngine* engine = mediaEngineForDeck(d);
      if (engine) engine->vinylFollow(controlRecordLeads(d) ? controlRecords_[static_cast<std::size_t>(controlRecordSideOf(d))].lead : nullptr);
    }
  }

  bool controlRecordLeads(int deckIndex) const {
    const int s = controlRecordSideOf(deckIndex);
    if (s < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return false;
    const ControlRecordSide& side = controlRecords_[static_cast<std::size_t>(s)];
    return project_.decks[static_cast<std::size_t>(deckIndex)].turntable && side.follow && !side.settingUp && !side.open.empty() &&
           side.input.reading().state != deckboy::vinyl::ControlRecord::State::Silent;
  }

  // SET UP: the record turning at 33, its tone tells which make it is and the
  // way round it goes which channel is which. Two halves of a second that agree.
  static void startRecordSetUp(ControlRecordSide& side) {
    side.settingUp = true;
    side.setUpBeganMs = SDL_GetTicks();
    side.setUpWindows = side.input.reading().toneWindows + 1;   // not the one under way
    side.setUpTone = 0.0;
  }

  void serviceRecordSetUp(ControlRecordSide& side) {
    if (!side.settingUp) return;
    if (SDL_GetTicks() - side.setUpBeganMs > 8000) {
      side.settingUp = false;
      const std::string trouble = recordTrouble(side);
      triggerToast(trouble.empty() ? "play the record at 33" : trouble, ToastKind::Warning, kToastReadableMs);
      return;
    }
    const auto r = side.input.reading();
    if (side.open.empty() || r.toneWindows <= side.setUpWindows) return;
    side.setUpWindows = r.toneWindows;
    const bool steady = std::fabs(r.tone) > 200.0 && std::fabs(r.tone - side.setUpTone) < 0.02 * std::fabs(r.tone);
    side.setUpTone = r.tone;
    if (!steady) return;
    const deckboy::vinyl::ControlTone* known = deckboy::vinyl::controlToneNear(std::fabs(r.tone));
    if (!known) return;                       // 45, or music: until the time is up
    side.tone = std::string(known->id);
    side.rightLeads = r.tone < 0.0;           // whatever the wires, forwards is forwards
    side.follow = true;
    side.settingUp = false;
    saveControlRecords();
  }

  // What is wrong with what comes in, in words a person can act on; empty when nothing is.
  static std::string recordTrouble(const ControlRecordSide& side) {
    using State = deckboy::vinyl::ControlRecord::State;
    if (side.device.empty()) return "no input chosen";
    if (side.open.empty()) return side.missing ? "that input is not there" : "";
    if (side.firstChannel + 1 >= side.input.channels()) return "one channel is missing";
    const auto r = side.input.reading();
    if (r.state == State::Silent) return "nothing heard";
    if (r.level > 1.35) return "too loud: turn it down";
    if (r.state == State::Turning && r.level < 0.05) return "very quiet: use a phono input";
    if (r.state == State::Turning && r.roundness > 0.0 && r.roundness < 0.3) return "one channel is missing";
    return {};
  }

  static std::string recordStateWords(const deckboy::engine::RecordInput::Reading& r) {
    using State = deckboy::vinyl::ControlRecord::State;
    if (r.state == State::Held) return "held still";
    if (r.state == State::Lifted) return "needle up: playing on";
    if (r.state == State::Silent) return "nothing heard";
    char speed[32];
    std::snprintf(speed, sizeof speed, "%.2fx", r.speed);
    return speed;
  }

  static constexpr const char* kDefaultRecordInput = "(default)";

  void chooseRecordInput(ControlRecordSide& side, const std::string& name) {
    side.device = name;
    side.retryMs = 0;
    side.missing = side.settingUp = false;
    saveControlRecords();
  }

  // ── its panel, beside the platter ─────────────────────────────────────────

  void drawNeedlePanel(int deckIndex, const SDL_Rect& room) {
    const int s = controlRecordSideOf(deckIndex);
    const int gap = uiScaled(6);
    const int rowH = std::max(uiScaled(26), textLineHeight(fontSmall_) + uiScaled(10));
    const int lineH = textLineHeight(fontSmall_) + uiScaled(2);
    if (s < 0) {
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {room.x, room.y, room.w, lineH},
                   ellipsizeToPixelWidth(fontSmall_, deckboy::core::i18n::translate("only decks A and B take a turntable"), room.w), pal.fgSoft);
      return;
    }
    const ControlRecordSide& side = controlRecords_[static_cast<std::size_t>(s)];
    const int rows = 3 * rowH + 3 * gap;
    const int size = std::clamp(room.h - rows, 0, room.w * 45 / 100);
    int textX = room.x;
    if (size >= uiScaled(36)) {
      const SDL_Rect scope {room.x, room.y, size, size};
      drawRecordScope(side, scope);
      textX += size + gap;
    }
    // How it is, in words.
    const int textW = room.x + room.w - textX;
    std::string first, second;
    if (side.settingUp) {
      first = "listening";
      second = "play the record at 33";
    } else {
      first = recordTrouble(side);
      if (!side.open.empty()) {
        if (first.empty()) first = recordStateWords(side.input.reading());
        second = std::string(deckboy::vinyl::controlToneFromId(side.tone).label);
      }
    }
    int y = room.y;
    for (const std::string& say : {first, second}) {
      if (say.empty()) continue;
      const auto lines = wrapForWidth(fontSmall_, deckboy::core::i18n::translate(say), textW);
      for (const std::string& line : lines) {
        if (y + lineH > room.y + std::max(size, lineH)) break;
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {textX, y, textW, lineH}, line, &say == &first ? pal.fg : pal.fgSoft);
        y += lineH;
      }
    }
    y = room.y + size + gap;
    const auto button = [&](const SDL_Rect& r, const std::string& text, int id, const SDL_Color& fill) {
      drawLayoutButton(r, text, "", fill, pal.deep, fontSmall_);
      layoutHit(r, LayoutHitKind::Turntable, deckIndex, id);
    };
    button({room.x, y, room.w, rowH},
           ellipsizeToPixelWidth(fontSmall_, deckboy::core::i18n::translate(side.device.empty() ? std::string("CHOOSE AN INPUT")
                                                              : side.device == kDefaultRecordInput ? std::string("system default") : side.device), room.w - uiScaled(16)),
           kTurntableInput, pal.tile);
    y += rowH + gap;
    const int half = (room.w - gap) / 2;
    button({room.x, y, half, rowH}, "CH " + std::to_string(side.firstChannel + 1) + "-" + std::to_string(side.firstChannel + 2), kTurntableChannels, pal.tile);
    button({room.x + half + gap, y, room.w - half - gap, rowH}, "SET UP", kTurntableSetUp, pal.tile);
    y += rowH + gap;
    button({room.x, y, half, rowH}, "INTERNAL", kTurntableInternal, paletteToggleFill(!side.follow));
    button({room.x + half + gap, y, room.w - half - gap, rowH}, "NEEDLE", kTurntableFollow, paletteToggleFill(side.follow));
  }

  // What the needle hears, left across and right up: a good control record is
  // a round ring, a lifted needle a dot.
  void drawRecordScope(const ControlRecordSide& side, const SDL_Rect& r) {
    drawUIPanel(r, pal.deep, pal.deep, pal.mid);
    const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f, big = r.w * 0.42f;
    std::array<SDL_FPoint, 65> ring {};
    for (std::size_t k = 0; k < ring.size(); ++k) {
      const double a = 2.0 * deckboy::vinyl::kPi * static_cast<double>(k) / static_cast<double>(ring.size() - 1);
      ring[k] = {cx + static_cast<float>(std::cos(a)) * big, cy + static_cast<float>(std::sin(a)) * big};
    }
    const SDL_Color faint = paletteMix(pal.deep, pal.mid, 0.5);
    SDL_SetRenderDrawColor(controlRenderer_, faint.r, faint.g, faint.b, 255);
    SDL_RenderLines(controlRenderer_, ring.data(), static_cast<int>(ring.size()));
    if (side.open.empty()) return;
    side.input.scope(recordScope_);
    const float level = std::max(0.02f, static_cast<float>(side.input.reading().level));
    std::vector<SDL_FRect>& dots = recordScopeDots_;
    dots.clear();
    const float dot = static_cast<float>(std::max(1, uiScaled(2)));
    for (std::size_t k = 0; k + 1 < recordScope_.size(); k += 2) {
      const float x = std::clamp(recordScope_[k] / level, -1.15f, 1.15f) * big, y = std::clamp(recordScope_[k + 1] / level, -1.15f, 1.15f) * big;
      dots.push_back({cx + x - dot * 0.5f, cy - y - dot * 0.5f, dot, dot});
    }
    SDL_SetRenderDrawColor(controlRenderer_, pal.light.r, pal.light.g, pal.light.b, 255);
    SDL_RenderFillRects(controlRenderer_, dots.data(), static_cast<int>(dots.size()));
  }
  std::vector<float> recordScope_;
  std::vector<SDL_FRect> recordScopeDots_;

  void needleButton(int deckIndex, int button) {
    const int s = controlRecordSideOf(deckIndex);
    if (s < 0) return;
    ControlRecordSide& side = controlRecords_[static_cast<std::size_t>(s)];
    if (button == kTurntableInput) {
      std::vector<std::pair<std::string, std::string>> choices {{"", "none"}, {kDefaultRecordInput, "system default"}};
      for (const std::string& name : micInputNames()) choices.push_back({name, name});
      openDropdown("turntable.input", turntableChip_, choices, side.device, [this, &side](const std::string& v) { chooseRecordInput(side, v); });
    } else if (button == kTurntableChannels) {
      std::vector<std::pair<std::string, std::string>> choices;
      const int channels = side.open.empty() ? 8 : std::max(2, side.input.channels());
      for (int c = 0; c + 1 < channels; c += 2) choices.push_back({std::to_string(c), std::to_string(c + 1) + "-" + std::to_string(c + 2)});
      openDropdown("turntable.channels", turntableChip_, choices, std::to_string(side.firstChannel), [this, &side](const std::string& v) {
        side.firstChannel = std::atoi(v.c_str());
        saveControlRecords();
      });
    } else if (button == kTurntableSetUp) {
      startRecordSetUp(side);
    } else {
      side.follow = button == kTurntableFollow;
      saveControlRecords();
    }
  }

  // TURNTABLE [A|B] NEEDLE [ON|OFF|SETUP|CHANNELS <first>|TONE <1000|1300|2000|2500>|REVERSE|INPUT <name>|INPUTS]
  // ON: the control record leads the deck. OFF: its own motor does.
  void handleNeedleCommand(int deckIndex, const std::vector<std::string>& parts, std::size_t at) {
    ensureControlRecordsLoaded();
    const int s = controlRecordSideOf(deckIndex);
    const std::string verb = parts.size() > at ? toUpper(parts[at]) : std::string("STATUS");
    const std::string arg = parts.size() > at + 1 ? joinParts(parts, at + 1) : std::string();
    if (verb == "INPUTS") {
      for (const std::string& name : micInputNames()) remoteCommandDetail_ += (remoteCommandDetail_.empty() ? "" : " | ") + name;
      return;
    }
    if (s < 0) {
      failRemoteCommand("TURNTABLE NEEDLE: decks A and B only");
      return;
    }
    ControlRecordSide& side = controlRecords_[static_cast<std::size_t>(s)];
    if (verb == "ON" || verb == "OFF") {
      side.follow = verb == "ON";
      saveControlRecords();
    } else if (verb == "SETUP") {
      startRecordSetUp(side);
    } else if (verb == "INPUT") {
      chooseRecordInput(side, toUpper(arg) == "DEFAULT" ? std::string(kDefaultRecordInput) : toUpper(arg) == "NONE" ? std::string() : arg);
    } else if (verb == "CHANNELS") {
      const int first = std::atoi(arg.c_str());
      if (first < 1 || first > 7) {
        failRemoteCommand("TURNTABLE NEEDLE CHANNELS: the left one of the pair, 1 to 7");
        return;
      }
      side.firstChannel = first - 1;
      saveControlRecords();
    } else if (verb == "TONE") {
      const auto known = std::find_if(deckboy::vinyl::kControlTones.begin(), deckboy::vinyl::kControlTones.end(),
                                      [&](const deckboy::vinyl::ControlTone& t) { return t.id == arg; });
      if (known == deckboy::vinyl::kControlTones.end()) {
        failRemoteCommand("TURNTABLE NEEDLE TONE: 1000, 1300, 2000 or 2500");
        return;
      }
      side.tone = arg;
      side.rightLeads = known->rightLeads;
      saveControlRecords();
    } else if (verb == "REVERSE") {
      side.rightLeads = !side.rightLeads;
      saveControlRecords();
    } else if (verb != "STATUS") {
      failRemoteCommand("TURNTABLE NEEDLE: ON, OFF, SETUP, INPUT, INPUTS, CHANNELS, TONE, REVERSE or STATUS");
      return;
    }
    using State = deckboy::vinyl::ControlRecord::State;
    const auto r = side.input.reading();
    char text[320];
    std::snprintf(text, sizeof text, "needle=%s leads=%d input=%s channels=%d rate=%d pair=%d tone=%s right_leads=%d state=%s speed=%.3f level=%.3f round=%.2f heard_hz=%.1f setup=%d",
                  side.follow ? "on" : "off", controlRecordLeads(deckIndex) ? 1 : 0, side.open.empty() ? "closed" : "open",
                  side.input.channels(), side.input.rate(), side.firstChannel + 1, side.tone.c_str(), side.rightLeads ? 1 : 0,
                  r.state == State::Turning ? "turning" : r.state == State::Held ? "held" : r.state == State::Lifted ? "lifted" : "silent",
                  r.speed, r.level, r.roundness, r.tone, side.settingUp ? 1 : 0);
    remoteCommandDetail_ = text;
    const std::string trouble = recordTrouble(side);
    if (!trouble.empty()) remoteCommandDetail_ += " says=\"" + trouble + "\"";
  }
