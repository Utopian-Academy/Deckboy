  // ═══════════════════════════════════════════════════════════════════════
  // GAME CONTROLLERS (James 2026-11-29: "lets do it and pre map it for
  // several common controllers (including logitech flight controllers) also
  // allowing remapping"; board 8F7dCzSrRHz7iHobvqNS6B)
  // ═══════════════════════════════════════════════════════════════════════
  //
  // A gamepad (anything SDL knows as one: Switch Pro, Joy-Con pair, Xbox,
  // PlayStation, 8BitDo, Logitech F310/F710, Steam Deck) or a joystick (flight
  // stick, HOTAS, wheel) is one more input to the MIDI map: its buttons, axes,
  // stick and hat directions arrive as map messages (core/midi_map.hpp,
  // Source::Pad* / Joy*), so LEARN, the monitor, holds and pickup all work as
  // they do for MIDI. Each connected controller gets a READY-MADE map
  // (Origin::Controller, never saved) unless its map is OFF or made the
  // operator's OWN (its rows copied into the computer's map to edit). Events
  // come on the main thread from SDL's queue; they only queue messages, which
  // serviceMidiMap reads once a frame like the MIDI thread's.

  // The map's gamepad numbers are SDL's own (core/midi_map.hpp has no SDL).
  static_assert(deckboy::midimap::pad::South == SDL_GAMEPAD_BUTTON_SOUTH &&
                deckboy::midimap::pad::East == SDL_GAMEPAD_BUTTON_EAST &&
                deckboy::midimap::pad::West == SDL_GAMEPAD_BUTTON_WEST &&
                deckboy::midimap::pad::North == SDL_GAMEPAD_BUTTON_NORTH &&
                deckboy::midimap::pad::Back == SDL_GAMEPAD_BUTTON_BACK &&
                deckboy::midimap::pad::Start == SDL_GAMEPAD_BUTTON_START &&
                deckboy::midimap::pad::LeftShoulder == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER &&
                deckboy::midimap::pad::RightShoulder == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER &&
                deckboy::midimap::pad::DpadUp == SDL_GAMEPAD_BUTTON_DPAD_UP &&
                deckboy::midimap::pad::DpadRight == SDL_GAMEPAD_BUTTON_DPAD_RIGHT &&
                deckboy::midimap::pad::Touchpad == SDL_GAMEPAD_BUTTON_TOUCHPAD,
                "midi_map.hpp pad:: buttons must be SDL's");
  static_assert(deckboy::midimap::pad::LeftX == SDL_GAMEPAD_AXIS_LEFTX &&
                deckboy::midimap::pad::RightY == SDL_GAMEPAD_AXIS_RIGHTY &&
                deckboy::midimap::pad::LeftTrigger == SDL_GAMEPAD_AXIS_LEFT_TRIGGER &&
                deckboy::midimap::pad::RightTrigger == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,
                "midi_map.hpp pad:: axes must be SDL's");

  struct ControllerSlot {
    SDL_JoystickID id = 0;
    SDL_Gamepad* pad = nullptr;      // a gamepad
    SDL_Joystick* joy = nullptr;     // a joystick SDL does not know as a gamepad
    std::string name;
    Uint16 vendor = 0;
    Uint16 product = 0;
    bool confirmIsEast = false;      // A sits on the right (a Nintendo layout)
    std::map<int, int> axisSent;     // axis -> the last value queued (0-16383)
    std::set<int> directionsOn;      // stick / axis directions held as buttons
    Uint8 hats[8] = {};
  };
  std::map<SDL_JoystickID, ControllerSlot> controllers_;
  int controllersVersion_ = 0;       // a controller came or went: the map's rows change

  void initControllers() {
    // A controller is a control surface: it answers while another window has
    // the focus, as MIDI does (the operator's hand is on it, not the mouse).
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK)) {
      std::cerr << "controllers: " << SDL_GetError() << std::endl;
    }
  }

  void shutdownControllers() {
    for (auto& [id, slot] : controllers_) {
      (void) id;
      if (slot.pad) SDL_CloseGamepad(slot.pad);
      if (slot.joy) SDL_CloseJoystick(slot.joy);
    }
    controllers_.clear();
  }

  // What a controller's map is: "ready" (the ready-made one), "off", or "own"
  // (its rows are in the computer's map). By name, in a desk setting.
  std::string controllerMapMode(const std::string& name) const {
    for (const std::string& entry : splitByChar(project_.controllerMapModes, ';')) {
      const std::size_t eq = entry.rfind('=');
      if (eq != std::string::npos && entry.substr(0, eq) == name) return entry.substr(eq + 1);
    }
    return "ready";
  }
  void setControllerMapMode(const std::string& name, const std::string& mode) {
    std::string kept;
    for (const std::string& entry : splitByChar(project_.controllerMapModes, ';')) {
      const std::size_t eq = entry.rfind('=');
      if (entry.empty() || (eq != std::string::npos && entry.substr(0, eq) == name)) continue;
      kept += (kept.empty() ? "" : ";") + entry;
    }
    if (mode != "ready") kept += (kept.empty() ? "" : ";") + name + "=" + mode;
    project_.controllerMapModes = kept;
    ++controllersVersion_;
    markProjectDirty();
  }

  // The ready-made rows for one connected controller, or none.
  std::vector<deckboy::midimap::Row> readyMadeRowsFor(const ControllerSlot& slot) const {
    if (slot.pad) return deckboy::midimap::gamepadMapRows(slot.name, slot.confirmIsEast);
    return deckboy::midimap::joystickMapRows(slot.name, slot.vendor, slot.product);
  }
  std::vector<deckboy::midimap::Row> controllerMapRows() const {
    std::vector<deckboy::midimap::Row> rows;
    std::set<std::string> done;   // two of one controller share its name and its rows
    for (const auto& [id, slot] : controllers_) {
      (void) id;
      if (!done.insert(slot.name).second || controllerMapMode(slot.name) != "ready") continue;
      for (auto& r : readyMadeRowsFor(slot)) rows.push_back(std::move(r));
    }
    return rows;
  }

  // MAKE IT MY OWN: its ready-made rows into the computer's map, to edit.
  bool makeControllerMapOwn(const std::string& name) {
    for (const auto& [id, slot] : controllers_) {
      (void) id;
      if (slot.name != name) continue;
      auto rows = midiMapRowsOf(deckboy::midimap::Origin::Computer);
      for (auto& r : readyMadeRowsFor(slot)) rows.push_back(std::move(r));
      midiMapStore(deckboy::midimap::Origin::Computer, std::move(rows));
      setControllerMapMode(name, "own");
      return true;
    }
    return false;
  }

  void controllerAdded(SDL_JoystickID id, bool asGamepad) {
    if (controllers_.count(id)) return;
    ControllerSlot slot;
    slot.id = id;
    if (asGamepad) {
      slot.pad = SDL_OpenGamepad(id);
      if (!slot.pad) return;
      const char* n = SDL_GetGamepadName(slot.pad);
      slot.name = n && *n ? n : "gamepad";
      slot.vendor = SDL_GetGamepadVendor(slot.pad);
      slot.product = SDL_GetGamepadProduct(slot.pad);
      // Which side A is on: SDL names the bottom button's printed label.
      slot.confirmIsEast = SDL_GetGamepadButtonLabel(slot.pad, SDL_GAMEPAD_BUTTON_SOUTH) == SDL_GAMEPAD_BUTTON_LABEL_B;
    } else {
      slot.joy = SDL_OpenJoystick(id);
      if (!slot.joy) return;
      const char* n = SDL_GetJoystickName(slot.joy);
      slot.name = n && *n ? n : "joystick";
      slot.vendor = SDL_GetJoystickVendor(slot.joy);
      slot.product = SDL_GetJoystickProduct(slot.joy);
    }
    const std::string name = slot.name;
    controllers_[id] = std::move(slot);
    ++controllersVersion_;
    triggerToast(deckboy::core::i18n::format("controller connected: {1}", {name}));
  }

  void controllerRemoved(SDL_JoystickID id) {
    auto it = controllers_.find(id);
    if (it == controllers_.end()) return;
    const std::string name = it->second.name;
    if (it->second.pad) SDL_CloseGamepad(it->second.pad);
    if (it->second.joy) SDL_CloseJoystick(it->second.joy);
    controllers_.erase(it);
    ++controllersVersion_;
    triggerToast(deckboy::core::i18n::format("controller gone: {1}", {name}), ToastKind::Warning,
                 kToastReadableMs);
  }

  void queueControllerMessage(const ControllerSlot& slot, deckboy::midimap::Source source, int number, int value,
                              bool on) {
    deckboy::midimap::Message m;
    m.source = source;
    m.channel = 1;
    m.number = number;
    m.value = value;
    m.on = on;
    m.port = slot.name;
    m.device = static_cast<int>(slot.id);
    MidiMapQueued q;
    q.from = slot.name;
    q.msg = std::move(m);
    queueMidiMapMessage(std::move(q));
  }

  // An axis: as a fader (0-16383, sent when it has moved a little, so a
  // resting stick's noise sends nothing) and, pushed most of the way one
  // way, as a button (on past 60%, off under 40%).
  void controllerAxis(ControllerSlot& slot, bool asPad, int axis, int raw, bool trigger) {
    namespace mm = deckboy::midimap;
    const int value = trigger ? std::clamp(raw, 0, 32767) / 2 : std::clamp((raw + 32768) / 4, 0, 16383);
    auto sent = slot.axisSent.find(axis);
    if (sent == slot.axisSent.end() || std::abs(sent->second - value) >= 164 || value == 0 || value == 16383) {
      if (sent == slot.axisSent.end() || sent->second != value) {
        slot.axisSent[axis] = value;
        queueControllerMessage(slot, asPad ? mm::Source::PadAxis : mm::Source::JoyAxis, axis, value, true);
      }
    }
    const double d = trigger ? raw / 32767.0 : raw / 32767.0;
    for (const bool positive : {false, true}) {
      const int n = axis * 2 + (positive ? 1 : 0);
      const double along = positive ? d : -d;
      const bool held = slot.directionsOn.count(n) != 0;
      if (!held && along > 0.6) {
        slot.directionsOn.insert(n);
        queueControllerMessage(slot, asPad ? mm::Source::PadStick : mm::Source::JoyStick, n, 127, true);
      } else if (held && along < 0.4) {
        slot.directionsOn.erase(n);
        queueControllerMessage(slot, asPad ? mm::Source::PadStick : mm::Source::JoyStick, n, 0, false);
      }
    }
  }

  // SDL's controller events, from the event loop. True when it was one.
  bool handleControllerEvent(const SDL_Event& event) {
    namespace mm = deckboy::midimap;
    switch (event.type) {
      case SDL_EVENT_GAMEPAD_ADDED:
        controllerAdded(event.gdevice.which, true);
        return true;
      case SDL_EVENT_GAMEPAD_REMOVED:
        controllerRemoved(event.gdevice.which);
        return true;
      case SDL_EVENT_JOYSTICK_ADDED:
        // A gamepad comes as a joystick too: it is opened as the gamepad.
        if (!SDL_IsGamepad(event.jdevice.which)) controllerAdded(event.jdevice.which, false);
        return true;
      case SDL_EVENT_JOYSTICK_REMOVED: {
        auto it = controllers_.find(event.jdevice.which);
        if (it != controllers_.end() && it->second.joy) controllerRemoved(event.jdevice.which);
        return true;
      }
      case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
      case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        auto it = controllers_.find(event.gbutton.which);
        if (it != controllers_.end()) {
          queueControllerMessage(it->second, mm::Source::PadButton, event.gbutton.button,
                                 event.gbutton.down ? 127 : 0, event.gbutton.down);
        }
        return true;
      }
      case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        auto it = controllers_.find(event.gaxis.which);
        if (it != controllers_.end()) {
          const bool trigger = event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ||
                               event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
          controllerAxis(it->second, true, event.gaxis.axis, event.gaxis.value, trigger);
        }
        return true;
      }
      case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
      case SDL_EVENT_JOYSTICK_BUTTON_UP: {
        auto it = controllers_.find(event.jbutton.which);
        if (it != controllers_.end() && it->second.joy) {
          queueControllerMessage(it->second, mm::Source::JoyButton, event.jbutton.button,
                                 event.jbutton.down ? 127 : 0, event.jbutton.down);
        }
        return true;
      }
      case SDL_EVENT_JOYSTICK_AXIS_MOTION: {
        auto it = controllers_.find(event.jaxis.which);
        if (it != controllers_.end() && it->second.joy) {
          controllerAxis(it->second, false, event.jaxis.axis, event.jaxis.value, false);
        }
        return true;
      }
      case SDL_EVENT_JOYSTICK_HAT_MOTION: {
        auto it = controllers_.find(event.jhat.which);
        if (it != controllers_.end() && it->second.joy && event.jhat.hat < 8) {
          ControllerSlot& slot = it->second;
          static const Uint8 kBits[4] = {SDL_HAT_UP, SDL_HAT_RIGHT, SDL_HAT_DOWN, SDL_HAT_LEFT};
          const Uint8 was = slot.hats[event.jhat.hat];
          for (int dir = 0; dir < 4; ++dir) {
            const bool now = (event.jhat.value & kBits[dir]) != 0;
            if (now != ((was & kBits[dir]) != 0)) {
              queueControllerMessage(slot, mm::Source::JoyHat, event.jhat.hat * 4 + dir, now ? 127 : 0, now);
            }
          }
          slot.hats[event.jhat.hat] = event.jhat.value;
        }
        return true;
      }
      default:
        break;
    }
    return false;
  }

  // A short buzz on the pad that pressed GO, when GO was answered (James:
  // rumble on GO, on by default).
  void controllerAnswered(const deckboy::midimap::Message& m, const std::string& command) {
    if (!project_.controllerRumble || m.device < 0) return;
    const auto words = splitWhitespace(command);
    if (words.empty() || toUpper(words[0]) != "GO") return;
    auto it = controllers_.find(static_cast<SDL_JoystickID>(m.device));
    if (it == controllers_.end()) return;
    if (it->second.pad) SDL_RumbleGamepad(it->second.pad, 0x6000, 0x6000, 90);
    else if (it->second.joy) SDL_RumbleJoystick(it->second.joy, 0x6000, 0x6000, 90);
  }

  // ── FLY: a flight stick moves the picture on air (James: "yes") ─────────
  //
  // FLY ON remembers the cue on air's position and turn; FLY X / Y / TURN
  // (-1..1, a stick that springs back to its centre) move it about that home,
  // up to half the output each way and 45 degrees; FLY OFF puts it home, so
  // nothing flown is kept in the show. Off, FLY X / Y / TURN do nothing, so a
  // stick knocked while not flying moves nothing.
  struct FlyHome {
    bool on = false;
    int deck = -1;
    std::string cueId;
    float x = 0.0f, y = 0.0f, turn = 0.0f;
  } fly_;

  Cue* flyCue() {
    if (!fly_.on || fly_.deck < 0 || fly_.deck >= static_cast<int>(project_.decks.size())) return nullptr;
    Deck& deck = project_.decks[static_cast<std::size_t>(fly_.deck)];
    for (Cue& c : deck.cues) {
      if (c.id == fly_.cueId) return &c;
    }
    return nullptr;
  }

  void flyLand() {
    if (Cue* c = flyCue()) {
      c->outputOffsetX = fly_.x;
      c->outputOffsetY = fly_.y;
      c->outputRotationDegrees = fly_.turn;
      markProjectDirty();
    }
    fly_ = FlyHome {};
  }

  void handleFlyCommand(const std::vector<std::string>& parts) {
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
    if (sub == "ON" || (sub == "TOGGLE" && !fly_.on)) {
      if (fly_.on) flyLand();
      const int d = project_.focusedDeckIndex;
      const Deck& deck = focusedDeck();
      if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) {
        failRemoteCommand("FLY: nothing on air in this playlist");
        return;
      }
      const Cue& c = deck.cues[static_cast<std::size_t>(deck.activeIndex)];
      fly_ = FlyHome {true, d, c.id, c.outputOffsetX, c.outputOffsetY, c.outputRotationDegrees};
      triggerToast("fly: the stick moves the picture");
    } else if (sub == "OFF" || sub == "TOGGLE") {
      if (fly_.on) {
        flyLand();
        triggerToast("fly: landed");
      }
    } else if (sub == "X" || sub == "Y" || sub == "TURN") {
      double v = 0.0;
      try {
        v = parts.size() > 2 ? deckboy::core::utils::finiteStod(parts[2]) : 0.0;
      } catch (...) {
        failRemoteCommand("FLY " + sub + ": a number from -1 to 1");
        return;
      }
      Cue* c = flyCue();
      if (!c) {
        remoteCommandDetail_ = "not flying";
        return;
      }
      v = std::clamp(v, -1.0, 1.0);
      const auto size = outputRenderSizeForOutput(
        std::clamp(project_.focusedOutputIndex, 0, std::max(0, static_cast<int>(project_.outputs.size()) - 1)));
      if (sub == "X") c->outputOffsetX = fly_.x + static_cast<float>(v * size.first / 2.0);
      else if (sub == "Y") c->outputOffsetY = fly_.y + static_cast<float>(v * size.second / 2.0);
      else c->outputRotationDegrees = fly_.turn + static_cast<float>(v * 45.0);
      markProjectDirty();
    } else if (sub != "STATUS") {
      failRemoteCommand("FLY: ON | OFF | TOGGLE | X|Y|TURN <-1..1> | STATUS");
      return;
    }
    remoteCommandDetail_ = std::string("fly=") + (fly_.on ? "on" : "off");
  }

  // CONTROLLERS [LIST] | MAP <n> READY|OFF|OWN | RUMBLE ON|OFF
  // | VIRTUAL ADD <vendor hex> <product hex> <buttons> <axes> <hats> [GAMEPAD]
  // | VIRTUAL BUTTON|AXIS|HAT <i> <value> | VIRTUAL REMOVE
  // VIRTUAL is SDL's own virtual controller, through the same events a real
  // one sends: how a check presses buttons with no controller in the room.
  SDL_JoystickID virtualController_ = 0;

  void handleControllersCommand(const std::vector<std::string>& parts) {
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("LIST");
    if (sub == "RUMBLE") {
      if (parts.size() > 2) {
        const std::string v = toUpper(parts[2]);
        if (v != "ON" && v != "OFF") {
          failRemoteCommand("CONTROLLERS RUMBLE: ON or OFF");
          return;
        }
        project_.controllerRumble = v == "ON";
        markProjectDirty();
      }
      remoteCommandDetail_ = std::string("rumble=") + (project_.controllerRumble ? "on" : "off");
      return;
    }
    std::vector<const ControllerSlot*> list;
    for (const auto& [id, slot] : controllers_) {
      (void) id;
      list.push_back(&slot);
    }
    if (sub == "MAP") {
      const int n = parts.size() > 2 ? std::atoi(parts[2].c_str()) : 0;
      const std::string mode = parts.size() > 3 ? toUpper(parts[3]) : std::string();
      if (n < 1 || n > static_cast<int>(list.size()) || (mode != "READY" && mode != "OFF" && mode != "OWN")) {
        failRemoteCommand("CONTROLLERS MAP <n> READY|OFF|OWN");
        return;
      }
      const std::string name = list[static_cast<std::size_t>(n - 1)]->name;
      if (mode == "OWN") makeControllerMapOwn(name);
      else setControllerMapMode(name, mode == "READY" ? "ready" : "off");
    } else if (sub == "VIRTUAL") {
      handleVirtualController(parts);
      return;
    } else if (sub != "LIST") {
      failRemoteCommand("CONTROLLERS: LIST | MAP <n> READY|OFF|OWN | RUMBLE ON|OFF | VIRTUAL ...");
      return;
    }
    std::string out = std::to_string(list.size()) + " connected";
    for (std::size_t i = 0; i < list.size(); ++i) {
      const ControllerSlot& s = *list[i];
      char ids[16];
      std::snprintf(ids, sizeof ids, "%04x:%04x", s.vendor, s.product);
      out += " | " + std::to_string(i + 1) + " " + s.name + " (" + ids + ", " + (s.pad ? "gamepad" : "joystick") +
             ", map " + controllerMapMode(s.name) + (s.pad ? std::string(s.confirmIsEast ? ", A right" : ", A bottom")
                                                           : std::string()) + ")";
    }
    remoteCommandDetail_ = out + " | rumble=" + (project_.controllerRumble ? "on" : "off");
  }

  void handleVirtualController(const std::vector<std::string>& parts) {
    const std::string what = parts.size() > 2 ? toUpper(parts[2]) : std::string();
    if (what == "ADD") {
      if (parts.size() < 8) {
        failRemoteCommand("CONTROLLERS VIRTUAL ADD <vendor> <product> <buttons> <axes> <hats> [GAMEPAD]");
        return;
      }
      SDL_VirtualJoystickDesc desc;
      SDL_INIT_INTERFACE(&desc);
      const bool gamepad = parts.size() > 8 && toUpper(parts[8]) == "GAMEPAD";
      desc.type = gamepad ? SDL_JOYSTICK_TYPE_GAMEPAD : SDL_JOYSTICK_TYPE_FLIGHT_STICK;
      desc.vendor_id = static_cast<Uint16>(std::strtoul(parts[3].c_str(), nullptr, 16));
      desc.product_id = static_cast<Uint16>(std::strtoul(parts[4].c_str(), nullptr, 16));
      desc.nbuttons = static_cast<Uint16>(std::atoi(parts[5].c_str()));
      desc.naxes = static_cast<Uint16>(std::atoi(parts[6].c_str()));
      desc.nhats = static_cast<Uint16>(std::atoi(parts[7].c_str()));
      desc.name = gamepad ? "Deckboy test gamepad" : "Deckboy test stick";
      if (gamepad) {
        desc.button_mask = (1u << 21) - 1;   // every SDL gamepad button
        desc.axis_mask = (1u << 6) - 1;      // and axis
        desc.nbuttons = 21;
        desc.naxes = 6;
      }
      if (virtualController_) SDL_DetachVirtualJoystick(virtualController_);
      virtualController_ = SDL_AttachVirtualJoystick(&desc);
      if (!virtualController_) {
        failRemoteCommand(std::string("CONTROLLERS VIRTUAL: ") + SDL_GetError());
        return;
      }
      remoteCommandDetail_ = "virtual " + std::to_string(virtualController_);
      return;
    }
    if (!virtualController_) {
      failRemoteCommand("CONTROLLERS VIRTUAL: none (ADD one first)");
      return;
    }
    if (what == "REMOVE") {
      SDL_DetachVirtualJoystick(virtualController_);
      virtualController_ = 0;
      return;
    }
    const int index = parts.size() > 3 ? std::atoi(parts[3].c_str()) : 0;
    const int value = parts.size() > 4 ? std::atoi(parts[4].c_str()) : 0;
    SDL_Joystick* j = SDL_GetJoystickFromID(virtualController_);
    bool ok = false;
    if (j && what == "BUTTON") ok = SDL_SetJoystickVirtualButton(j, index, value != 0);
    else if (j && what == "AXIS") ok = SDL_SetJoystickVirtualAxis(j, index, static_cast<Sint16>(value));
    else if (j && what == "HAT") ok = SDL_SetJoystickVirtualHat(j, index, static_cast<Uint8>(value));
    if (!ok) failRemoteCommand(std::string("CONTROLLERS VIRTUAL: ") + (j ? SDL_GetError() : "not open"));
  }
