// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// app_shortcuts.ipp — the desk's keyboard shortcuts, editable (2026-11-30).
//
// ONE TABLE OF ACTIONS (shortcutActions) with the keys each had before keys
// could change: the FACTORY profile. handleKeyDown's own code still tests
// those factory keys. A profile of the operator's own changes which key does
// what by TRANSLATING the key pressed into the factory key of its action,
// once, where the shortcuts begin (shortcutTranslate) -- so not one handler
// changed, and a factory key that a profile moved away does nothing there.
//
// Fixed, whatever a profile says (James 11-28: "Esc unchanged"): Esc, every
// key inside a text field, a dialog, the code editor, the lessons and the
// tracker, the musical keyboard, a cue's own hotkey, and frame stepping
// (Shift / Ctrl / Alt + Left / Right on a paused video).
//
// The profiles are desk settings (project_.keyProfile = the one in use, empty
// = Factory; project_.keyProfiles = the operator's own), so UNDO covers a
// change, and a show never brings keys with it.
//
// James's answers (2026-11-30, board LuU2vQ5ztQK29TXvshZmfN): a change while
// Factory is in use makes "My keys" at once; the panic key (stop every deck)
// can move and keeps working over dialogs; the list is a card on the Control
// tab; a key another action has MOVES (that action is left with none, and a
// cue's hotkey on that key is taken off it), and UNDO puts it back.
// ============================================================================

  struct ShortcutChord {
    SDL_Keycode key = SDLK_UNKNOWN;
    bool ctrl = false;    // Ctrl, or Cmd on a Mac (deckboyShortcutHeld)
    bool shift = false;
    bool alt = false;
    bool empty() const { return key == SDLK_UNKNOWN; }
    bool operator==(const ShortcutChord& o) const {
      return key == o.key && ctrl == o.ctrl && shift == o.shift && alt == o.alt;
    }
    bool operator!=(const ShortcutChord& o) const { return !(*this == o); }
  };

  struct ShortcutAction {
    const char* id;      // stable: profiles, export files and the remote use it
    const char* label;   // what it does, as the Ctrl+/ sheet says it
    int group;           // index into shortcutGroupNames()
    ShortcutChord factory[2];
  };

  static ShortcutChord chordOf(SDL_Keycode key, bool ctrl = false, bool shift = false, bool alt = false) {
    ShortcutChord c;
    c.key = key;
    c.ctrl = ctrl;
    c.shift = shift;
    c.alt = alt;
    return c;
  }

  static ShortcutChord chordFromEvent(SDL_Keycode key, Uint16 mod) {
    return chordOf(key, deckboyShortcutHeld(mod), (mod & SDL_KMOD_SHIFT) != 0, (mod & SDL_KMOD_ALT) != 0);
  }

  static Uint16 modOfChord(const ShortcutChord& c) {
    Uint16 mod = 0;
#ifdef __APPLE__
    if (c.ctrl) mod |= SDL_KMOD_LGUI;
#else
    if (c.ctrl) mod |= SDL_KMOD_LCTRL;
#endif
    if (c.shift) mod |= SDL_KMOD_LSHIFT;
    if (c.alt) mod |= SDL_KMOD_LALT;
    return mod;
  }

  static const std::vector<std::string>& shortcutGroupNames() {
    static const std::vector<std::string> kGroups {"GO", "SELECT", "CUES", "EDIT", "SHOW FILE", "OUTPUT", "DESK"};
    return kGroups;
  }

  // Every desk shortcut, with the keys handleKeyDown tests. Keep this and
  // handleKeyDown in step: a key handled there and missing here cannot be
  // moved, and one here that handleKeyDown does not test does nothing (the
  // Ctrl+/ sheet used to list Home / End, which only work in the tracker).
  static const std::vector<ShortcutAction>& shortcutActions() {
    static const std::vector<ShortcutAction> kActions = [] {
      const ShortcutChord none {};
      std::vector<ShortcutAction> a {
        // GO
        {"go_end_10", "GO TO 10", 0, {chordOf(SDLK_1, false, false, true), none}},
        {"go_end_20", "GO TO 20", 0, {chordOf(SDLK_2, false, false, true), none}},
        {"go_end_30", "GO TO 30", 0, {chordOf(SDLK_3, false, false, true), none}},
        {"take", "Take selected cue live", 0, {chordOf(SDLK_RETURN), chordOf(SDLK_KP_ENTER)}},
        {"cut", "Cut a running transition (else take)", 0, {chordOf(SDLK_RETURN, false, true), none}},
        {"space", "Play / Pause (or take)", 0, {chordOf(SDLK_SPACE), none}},
        {"shift_space", "Play / Pause, when Space takes", 0, {chordOf(SDLK_SPACE, false, true), none}},
        {"take_next", "Take next (the clicker)", 0, {chordOf(SDLK_PAGEDOWN), chordOf(SDLK_RIGHT)}},
        {"take_prev", "Take previous (the clicker)", 0, {chordOf(SDLK_PAGEUP), chordOf(SDLK_LEFT)}},
        {"skip_next", "Skip to next cue", 0, {chordOf(SDLK_PERIOD), none}},
        {"skip_prev", "Skip to previous cue", 0, {chordOf(SDLK_COMMA), none}},
        {"stop", "Stop active cue", 0, {chordOf(SDLK_S), none}},
        {"rerack", "Rerack (rewind to start)", 0, {chordOf(SDLK_R, true), none}},
        {"take_all", "Take on every deck at once", 0, {chordOf(SDLK_RETURN, true), none}},
        {"play_all", "Play / Pause every deck", 0, {chordOf(SDLK_SPACE, true), none}},
        {"stop_all", "Stop every deck", 0, {chordOf(SDLK_SPACE, true, true), none}},
        {"blackout", "Blackout (playback continues)", 0, {chordOf(SDLK_B), none}},
        {"clear", "Clear: stop all, output off", 0, {chordOf(SDLK_C), none}},
        // SELECT
        {"select_up", "Select the cue above", 1, {chordOf(SDLK_UP), none}},
        {"select_down", "Select the cue below", 1, {chordOf(SDLK_DOWN), none}},
        {"move_up", "Move the selected cue up", 1, {chordOf(SDLK_UP, false, true), none}},
        {"move_down", "Move the selected cue down", 1, {chordOf(SDLK_DOWN, false, true), none}},
        {"select_all", "Select every cue", 1, {chordOf(SDLK_A, true), none}},
        {"jump_live", "Jump to the live cue", 1, {chordOf(SDLK_J), none}},
        {"next_playlist", "Next playlist", 1, {chordOf(SDLK_TAB), none}},
        {"prev_playlist", "Previous playlist", 1, {chordOf(SDLK_TAB, false, true), none}},
        {"goto", "GOTO cue number", 1, {chordOf(SDLK_G, true), none}},
        {"find", "Find cue by name/number", 1, {chordOf(SDLK_F, true), none}},
        {"find_next", "Find the next match", 1, {chordOf(SDLK_F, true, true), none}},
        // CUES
        {"loop", "Toggle loop", 2, {chordOf(SDLK_L), none}},
        {"hold", "Toggle hold (pause at end)", 2, {chordOf(SDLK_E), none}},
        {"end_action", "Cycle end action", 2, {chordOf(SDLK_X), none}},
        {"colour_tag", "Cycle color tag", 2, {chordOf(SDLK_K), none}},
        {"fade_in_shorter", "Fade in: shorter", 2, {chordOf(SDLK_LEFTBRACKET), none}},
        {"fade_in_longer", "Fade in: longer", 2, {chordOf(SDLK_RIGHTBRACKET), none}},
        {"fade_out_shorter", "Fade out: shorter", 2, {chordOf(SDLK_LEFTBRACKET, false, true), none}},
        {"fade_out_longer", "Fade out: longer", 2, {chordOf(SDLK_RIGHTBRACKET, false, true), none}},
        {"set_in", "Set in point at playhead", 2, {chordOf(SDLK_I, true), none}},
        {"set_out", "Set out point at playhead", 2, {chordOf(SDLK_O, true), none}},
        {"clear_overlays", "Clear overlays", 2, {chordOf(SDLK_U), none}},
        {"import", "Import media files", 2, {chordOf(SDLK_I), none}},
        {"add_pattern", "Add pattern cue", 2, {chordOf(SDLK_P), none}},
        {"add_browser", "Add browser cue", 2, {chordOf(SDLK_B, false, true), none}},
        {"delete", "Delete selected cue(s)", 2, {chordOf(SDLK_DELETE), chordOf(SDLK_BACKSPACE)}},
        {"renumber", "Renumber cues", 2, {chordOf(SDLK_R, true, true), none}},
        {"group", "Group the selected cues (on a group: ungroup)", 2, {chordOf(SDLK_G, false, false, true), none}},
        // EDIT
        {"undo", "Undo", 3, {chordOf(SDLK_Z, true), none}},
        {"redo", "Redo", 3, {chordOf(SDLK_Z, true, true), none}},
        {"copy", "Copy selected cue settings", 3, {chordOf(SDLK_C, true), none}},
        {"paste", "Paste cue settings to selection", 3, {chordOf(SDLK_V, true), none}},
        {"copy_warp", "Copy focused warp settings", 3, {chordOf(SDLK_C, true, true), none}},
        {"paste_warp", "Paste focused warp settings", 3, {chordOf(SDLK_V, true, true), none}},
        // SHOW FILE
        {"save", "Save project", 4, {chordOf(SDLK_S, true), none}},
        {"save_as", "Save project as...", 4, {chordOf(SDLK_S, true, true), none}},
        {"export_bundle", "Export bundled project", 4, {chordOf(SDLK_E, true, true), none}},
        {"open", "Open project", 4, {chordOf(SDLK_O), none}},
        {"new", "New project", 4, {chordOf(SDLK_N, true), none}},
        {"quit", "Quit (asks first)", 4, {chordOf(SDLK_Q, true), none}},
        // OUTPUT
        {"output_fullscreen", "Toggle fullscreen output", 5, {chordOf(SDLK_F), none}},
        {"ndi", "Toggle NDI send", 5, {chordOf(SDLK_N), none}},
        {"next_display", "Cycle display", 5, {chordOf(SDLK_D), none}},
        {"next_sound_device", "Cycle audio device", 5, {chordOf(SDLK_A), none}},
        {"time_overlay", "Toggle time overlay", 5, {chordOf(SDLK_O, false, true), none}},
        {"timecode_run", "Run timecode", 5, {chordOf(SDLK_T), none}},
        {"timecode_chase", "Timecode chase", 5, {chordOf(SDLK_5), none}},
        {"volume_up", "Volume up", 5, {chordOf(SDLK_EQUALS), chordOf(SDLK_PLUS)}},
        {"volume_down", "Volume down", 5, {chordOf(SDLK_MINUS), none}},
        // DESK
        {"settings", "Preferences", 6, {chordOf(SDLK_COMMA, true), none}},
        {"shortcuts", "This shortcut overlay", 6, {chordOf(SDLK_SLASH, true), none}},
        {"dashboard", "Dashboard and tracker", 6, {chordOf(SDLK_D, true), none}},
        {"desk_fullscreen", "Fullscreen the control window", 6, {chordOf(SDLK_F11), none}},
        {"ui_sounds", "Sound effects on / off", 6, {chordOf(SDLK_1), none}},
        {"ui_transitions", "Interface animations on / off", 6, {chordOf(SDLK_2), none}},
        {"playlist_loop", "Loop the playlist", 6, {chordOf(SDLK_4), none}},
        {"shuffle", "Shuffle", 6, {chordOf(SDLK_6), none}},
        {"info", "Info: picture, outputs and control", 6, {chordOf(SDLK_I, false, true), none}},
      };
      return a;
    }();
    return kActions;
  }

  static int shortcutActionIndex(const std::string& id) {
    const auto& actions = shortcutActions();
    for (std::size_t i = 0; i < actions.size(); ++i) {
      if (id == actions[i].id) return static_cast<int>(i);
    }
    return -1;
  }

  // ── Names ──
  //
  // On screen and in an export file a key is "Ctrl+Shift+Z", "PgDn", "Num
  // Enter"; SDL's own names ("PageDown", "Keypad Enter") are read too.
  static std::string shortcutKeyName(SDL_Keycode key) {
    switch (key) {
      case SDLK_RETURN: return "Enter";
      case SDLK_KP_ENTER: return "Num Enter";
      case SDLK_PAGEDOWN: return "PgDn";
      case SDLK_PAGEUP: return "PgUp";
      case SDLK_ESCAPE: return "Esc";
      case SDLK_BACKSPACE: return "Bksp";
      case SDLK_DELETE: return "Delete";
      case SDLK_SPACE: return "Space";
      default: break;
    }
    const char* name = SDL_GetKeyName(key);
    return name && *name ? std::string(name) : std::string("?");
  }

  static std::string shortcutChordName(const ShortcutChord& c) {
    if (c.empty()) return std::string();
    std::string out;
#ifdef __APPLE__
    if (c.ctrl) out += "Cmd+";
#else
    if (c.ctrl) out += "Ctrl+";
#endif
    if (c.alt) out += "Alt+";
    if (c.shift) out += "Shift+";
    return out + shortcutKeyName(c.key);
  }

  static std::optional<ShortcutChord> parseShortcutChord(std::string text) {
    ShortcutChord c;
    // Modifiers first, in any order; "+" alone (or at the end) is the key.
    for (bool more = true; more;) {
      more = false;
      for (const auto& [prefix, which] : {std::pair<const char*, int> {"CTRL+", 0}, {"CMD+", 0}, {"SHIFT+", 1},
                                          {"ALT+", 2}, {"OPTION+", 2}}) {
        const std::size_t n = std::strlen(prefix);
        if (text.size() > n && toUpper(text.substr(0, n)) == prefix) {
          (which == 0 ? c.ctrl : which == 1 ? c.shift : c.alt) = true;
          text.erase(0, n);
          more = true;
        }
      }
    }
    const std::string up = toUpper(text);
    static const std::vector<std::pair<std::string, SDL_Keycode>> kOwn {
      {"ENTER", SDLK_RETURN}, {"NUM ENTER", SDLK_KP_ENTER}, {"PGDN", SDLK_PAGEDOWN}, {"PGUP", SDLK_PAGEUP},
      {"ESC", SDLK_ESCAPE}, {"BKSP", SDLK_BACKSPACE}, {"DEL", SDLK_DELETE}};
    for (const auto& [name, key] : kOwn) {
      if (up == name) {
        c.key = key;
        return c;
      }
    }
    const SDL_Keycode key = SDL_GetKeyFromName(text.c_str());
    if (key == SDLK_UNKNOWN) return std::nullopt;
    c.key = key;
    return c;
  }

  // In a profile line: "[c][s][a]:<keycode>", empty for no key.
  static std::string chordToStored(const ShortcutChord& c) {
    if (c.empty()) return std::string();
    std::string out;
    if (c.ctrl) out += 'c';
    if (c.shift) out += 's';
    if (c.alt) out += 'a';
    return out + ':' + std::to_string(static_cast<unsigned long>(c.key));
  }

  static ShortcutChord chordFromStored(const std::string& text) {
    ShortcutChord c;
    const std::size_t colon = text.find(':');
    if (colon == std::string::npos) return c;
    for (std::size_t i = 0; i < colon; ++i) {
      if (text[i] == 'c') c.ctrl = true;
      if (text[i] == 's') c.shift = true;
      if (text[i] == 'a') c.alt = true;
    }
    c.key = static_cast<SDL_Keycode>(std::strtoul(text.c_str() + colon + 1, nullptr, 10));
    return c;
  }

  // ── Profiles ──
  //
  // project_.keyProfiles: one line a profile, "name<TAB>id=a,b<TAB>id=a,b...",
  // every action written out (so "id=," is an action left with no key).
  struct ShortcutProfile {
    std::string name;
    std::vector<std::array<ShortcutChord, 2>> keys;   // by shortcutActions() index
  };

  static ShortcutProfile factoryShortcutProfile() {
    ShortcutProfile p;
    p.name = "Factory";
    for (const ShortcutAction& a : shortcutActions()) p.keys.push_back({a.factory[0], a.factory[1]});
    return p;
  }

  std::vector<ShortcutProfile> shortcutProfiles() const {
    std::vector<ShortcutProfile> out;
    for (const std::string& line : splitByChar(project_.keyProfiles, '\n')) {
      const std::vector<std::string> fields = splitByChar(line, '\t');
      if (fields.empty() || fields[0].empty()) continue;
      ShortcutProfile p = factoryShortcutProfile();   // an action added since keeps its factory keys
      p.name = fields[0];
      for (std::size_t f = 1; f < fields.size(); ++f) {
        const std::size_t eq = fields[f].find('=');
        if (eq == std::string::npos) continue;
        const int index = shortcutActionIndex(fields[f].substr(0, eq));
        if (index < 0) continue;
        const std::vector<std::string> chords = splitByChar(fields[f].substr(eq + 1), ',');
        auto& slot = p.keys[static_cast<std::size_t>(index)];
        slot[0] = chords.size() > 0 ? chordFromStored(chords[0]) : ShortcutChord {};
        slot[1] = chords.size() > 1 ? chordFromStored(chords[1]) : ShortcutChord {};
      }
      out.push_back(std::move(p));
    }
    return out;
  }

  void storeShortcutProfiles(const std::vector<ShortcutProfile>& profiles) {
    std::string text;
    for (const ShortcutProfile& p : profiles) {
      if (!text.empty()) text += '\n';
      text += p.name;
      const auto& actions = shortcutActions();
      for (std::size_t i = 0; i < actions.size() && i < p.keys.size(); ++i) {
        text += '\t';
        text += actions[i].id;
        text += '=' + chordToStored(p.keys[i][0]) + ',' + chordToStored(p.keys[i][1]);
      }
    }
    project_.keyProfiles = text;
  }

  // The profile in use (Factory when none of the operator's is chosen, or the
  // chosen one is gone). Read on every key press, so cached by the text.
  const ShortcutProfile& activeShortcutProfile() {
    const std::string signature = project_.keyProfile + '\x1e' + project_.keyProfiles;
    if (signature != shortcutCacheSignature_ || !shortcutCacheValid_) {
      shortcutCacheSignature_ = signature;
      shortcutCacheValid_ = true;
      shortcutCache_ = factoryShortcutProfile();
      if (!project_.keyProfile.empty()) {
        for (ShortcutProfile& p : shortcutProfiles()) {
          if (p.name == project_.keyProfile) {
            shortcutCache_ = std::move(p);
            break;
          }
        }
      }
    }
    return shortcutCache_;
  }

  // The first key an action answers to now, or nothing when it has none.
  std::string shortcutKeyOf(const char* id) {
    const int index = shortcutActionIndex(id);
    if (index < 0) return std::string();
    const auto& slots = activeShortcutProfile().keys[static_cast<std::size_t>(index)];
    return shortcutChordName(slots[0].empty() ? slots[1] : slots[0]);
  }

  bool shortcutProfileIsFactory() { return activeShortcutProfile().name == "Factory" && project_.keyProfile.empty(); }

  // The action a chord does in the profile in use; -1 for none.
  int shortcutActionForChord(const ShortcutChord& c) {
    if (c.empty()) return -1;
    const ShortcutProfile& p = activeShortcutProfile();
    for (std::size_t i = 0; i < p.keys.size(); ++i) {
      if (p.keys[i][0] == c || p.keys[i][1] == c) return static_cast<int>(i);
    }
    return -1;
  }

  // Is this key press the named action, in the profile in use?
  bool shortcutIs(SDL_Keycode key, Uint16 mod, const char* id) {
    const int index = shortcutActionForChord(chordFromEvent(key, mod));
    return index >= 0 && std::strcmp(shortcutActions()[static_cast<std::size_t>(index)].id, id) == 0;
  }

  // A key that types a character: no Ctrl or Alt, and not a function,
  // arrow, page or keypad-control key. Over a text field such a key types;
  // a shortcut on it (the panic key, fullscreen) waits until the field closes.
  static bool shortcutChordTypes(const ShortcutChord& c) {
    if (c.ctrl || c.alt) return false;
    return c.key >= 32 && c.key < 127;
  }

  // WHERE THE SHORTCUTS BEGIN (handleKeyDown, after every dialog and text
  // field): the key pressed becomes its action's factory key. False = the
  // key does nothing here (a factory key this profile moved away).
  bool shortcutTranslate(SDL_Keycode& key, Uint16& mod) {
    const ShortcutChord pressed = chordFromEvent(key, mod);
    const int index = shortcutActionForChord(pressed);
    if (index >= 0) {
      const ShortcutChord& factory = shortcutActions()[static_cast<std::size_t>(index)].factory[0];
      if (factory != pressed) {
        key = factory.key;
        mod = modOfChord(factory);
      }
      return true;
    }
    for (const ShortcutAction& a : shortcutActions()) {
      if (a.factory[0] == pressed || a.factory[1] == pressed) return false;   // moved away
    }
    return true;   // a key no action has: as it always was (type-ahead, frame steps)
  }

  // ── Changing a key ──

  // Make sure a profile of the operator's own is in use: a change while
  // Factory is in use makes "My keys" (James: "Just let me change it").
  void ensureOwnShortcutProfile() {
    if (!project_.keyProfile.empty()) {
      for (const ShortcutProfile& p : shortcutProfiles()) {
        if (p.name == project_.keyProfile) return;
      }
    }
    std::vector<ShortcutProfile> profiles = shortcutProfiles();
    std::string name = "My keys";
    for (int n = 2;; ++n) {
      bool taken = false;
      for (const ShortcutProfile& p : profiles) taken = taken || p.name == name;
      if (!taken) break;
      name = "My keys " + std::to_string(n);
    }
    ShortcutProfile own = factoryShortcutProfile();
    own.name = name;
    profiles.push_back(own);
    storeShortcutProfiles(profiles);
    project_.keyProfile = name;
  }

  // Set one key of one action. A key another action has MOVES here, and a
  // cue whose hotkey it was loses it; one UNDO step puts all of it back.
  // Returns what it says to the operator.
  std::string setShortcutKey(int actionIndex, int slot, const ShortcutChord& chord) {
    const auto& actions = shortcutActions();
    if (actionIndex < 0 || actionIndex >= static_cast<int>(actions.size()) || slot < 0 || slot > 1) return {};
    if (chord.key == SDLK_ESCAPE) return "Esc stays as it is";
    pushUndoSnapshot();
    ensureOwnShortcutProfile();
    std::vector<ShortcutProfile> profiles = shortcutProfiles();
    ShortcutProfile* own = nullptr;
    for (ShortcutProfile& p : profiles) {
      if (p.name == project_.keyProfile) own = &p;
    }
    if (!own) return {};
    std::string moved;
    if (!chord.empty()) {
      for (std::size_t i = 0; i < own->keys.size(); ++i) {
        for (int s = 0; s < 2; ++s) {
          if (static_cast<int>(i) == actionIndex && s == slot) continue;
          if (own->keys[i][static_cast<std::size_t>(s)] == chord) {
            own->keys[i][static_cast<std::size_t>(s)] = ShortcutChord {};
            moved = deckboy::core::i18n::format("{1} moved here from \"{2}\"",
                                                {shortcutChordName(chord),
                                                 deckboy::core::i18n::translate(actions[i].label)});
          }
        }
      }
      // A cue's hotkey (F1-F10, F12, the number pad) on the same key.
      if (!chord.ctrl && !chord.shift && !chord.alt) {
        const std::string hotkey = triggerKeyName(chord.key);
        if (!hotkey.empty()) {
          for (Deck& deck : project_.decks) {
            for (Cue& cue : deck.cues) {
              if (cue.triggerHotkey == hotkey) {
                cue.triggerHotkey.clear();
                moved = deckboy::core::i18n::format("{1} moved here from cue \"{2}\"", {hotkey, cue.name});
              }
            }
          }
        }
      }
    }
    own->keys[static_cast<std::size_t>(actionIndex)][static_cast<std::size_t>(slot)] = chord;
    storeShortcutProfiles(profiles);
    markProjectDirty();
    if (!moved.empty()) return moved;
    return chord.empty() ? deckboy::core::i18n::format("{1}: no key", {deckboy::core::i18n::translate(actions[actionIndex].label)})
                         : deckboy::core::i18n::format("{1}: {2}", {deckboy::core::i18n::translate(actions[actionIndex].label),
                                                                    shortcutChordName(chord)});
  }

  // A cue learning a hotkey takes it off the action that had it (the same
  // MOVE, the other way). Called by handleTriggerKey before it sets the key.
  void takeShortcutKeyForCue(SDL_Keycode key) {
    const int index = shortcutActionForChord(chordOf(key));
    if (index < 0) return;
    ensureOwnShortcutProfile();
    std::vector<ShortcutProfile> profiles = shortcutProfiles();
    for (ShortcutProfile& p : profiles) {
      if (p.name != project_.keyProfile) continue;
      for (auto& slot : p.keys[static_cast<std::size_t>(index)]) {
        if (slot == chordOf(key)) slot = ShortcutChord {};
      }
    }
    storeShortcutProfiles(profiles);
  }

  // ── Listening for a key (the card's key buttons) ──
  //
  // First thing in handleKeyDown: while a key button listens, the next key
  // is its new key (Esc: no change), modifiers alone wait for the key.
  bool handleShortcutListenKey(SDL_Keycode key, Uint16 mod, bool keyRepeat) {
    if (shortcutListenAction_ < 0) return false;
    if (keyRepeat) return true;
    if (key == SDLK_LCTRL || key == SDLK_RCTRL || key == SDLK_LSHIFT || key == SDLK_RSHIFT || key == SDLK_LALT ||
        key == SDLK_RALT || key == SDLK_LGUI || key == SDLK_RGUI) {
      return true;
    }
    const int action = shortcutListenAction_;
    const int slot = shortcutListenSlot_;
    shortcutListenAction_ = -1;
    if (key == SDLK_ESCAPE) {
      triggerToast("key: no change");
      return true;
    }
    const std::string said = setShortcutKey(action, slot, chordFromEvent(key, mod));
    if (!said.empty()) triggerToastTranslated(said);
    return true;
  }

  // ── Profiles: new, rename, delete, export, import, reset ──

  std::string newShortcutProfile(const std::string& wanted) {
    std::string name = trim(wanted);
    if (name.empty() || name == "Factory" || name.find('\t') != std::string::npos ||
        name.find('\n') != std::string::npos) {
      return std::string();
    }
    std::vector<ShortcutProfile> profiles = shortcutProfiles();
    for (const ShortcutProfile& p : profiles) {
      if (p.name == name) return std::string();
    }
    pushUndoSnapshot();
    ShortcutProfile copy = activeShortcutProfile();   // a copy of the keys in use
    copy.name = name;
    profiles.push_back(copy);
    storeShortcutProfiles(profiles);
    project_.keyProfile = name;
    markProjectDirty();
    return name;
  }

  bool renameShortcutProfile(const std::string& wanted) {
    const std::string name = trim(wanted);
    if (project_.keyProfile.empty() || name.empty() || name == "Factory" || name.find('\t') != std::string::npos) return false;
    std::vector<ShortcutProfile> profiles = shortcutProfiles();
    for (const ShortcutProfile& p : profiles) {
      if (p.name == name) return false;
    }
    pushUndoSnapshot();
    for (ShortcutProfile& p : profiles) {
      if (p.name == project_.keyProfile) p.name = name;
    }
    storeShortcutProfiles(profiles);
    project_.keyProfile = name;
    markProjectDirty();
    return true;
  }

  bool deleteShortcutProfile() {
    if (project_.keyProfile.empty()) return false;
    pushUndoSnapshot();
    std::vector<ShortcutProfile> profiles = shortcutProfiles();
    profiles.erase(std::remove_if(profiles.begin(), profiles.end(),
                                  [this](const ShortcutProfile& p) { return p.name == project_.keyProfile; }),
                   profiles.end());
    storeShortcutProfiles(profiles);
    project_.keyProfile.clear();   // back to Factory
    markProjectDirty();
    return true;
  }

  // RESET ALL: the profile in use gets Factory's keys again (Factory itself
  // never changes).
  void resetShortcutProfile() {
    if (project_.keyProfile.empty()) return;
    pushUndoSnapshot();
    std::vector<ShortcutProfile> profiles = shortcutProfiles();
    for (ShortcutProfile& p : profiles) {
      if (p.name == project_.keyProfile) p.keys = factoryShortcutProfile().keys;
    }
    storeShortcutProfiles(profiles);
    markProjectDirty();
  }

  // The export file: text a person can read and change. "# " lines are
  // comments; each other line is "id<TAB>key<TAB>key" (a key can be empty).
  std::string shortcutExportText() {
    const ShortcutProfile& p = activeShortcutProfile();
    std::string out = "# Deckboy keyboard shortcuts: " + p.name + "\n# action\tkey\tsecond key\n";
    const auto& actions = shortcutActions();
    int group = -1;
    for (std::size_t i = 0; i < actions.size(); ++i) {
      if (actions[i].group != group) {
        group = actions[i].group;
        out += "\n# " + shortcutGroupNames()[static_cast<std::size_t>(group)] + "\n";
      }
      out += std::string(actions[i].id) + '\t' + shortcutChordName(p.keys[i][0]) + '\t' +
             shortcutChordName(p.keys[i][1]) + "\t# " + actions[i].label + '\n';
    }
    return out;
  }

  bool exportShortcutProfile(const fs::path& file, std::string& why) {
    std::ofstream out(file, std::ios::binary);
    if (!out) {
      why = deckboy::core::i18n::format("cannot write {1}", {utf8OfPath(file)});
      return false;
    }
    out << shortcutExportText();
    return static_cast<bool>(out);
  }

  // IMPORT adds the file as a profile named after it, and uses it.
  bool importShortcutProfile(const fs::path& file, std::string& why) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
      why = deckboy::core::i18n::format("cannot read {1}", {utf8OfPath(file)});
      return false;
    }
    ShortcutProfile p = factoryShortcutProfile();
    int read = 0;
    for (std::string line; std::getline(in, line);) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.empty() || line[0] == '#') continue;
      const std::vector<std::string> f = splitByChar(line, '\t');
      const int index = shortcutActionIndex(trim(f[0]));
      if (index < 0) continue;
      for (int s = 0; s < 2; ++s) {
        const std::string text = f.size() > static_cast<std::size_t>(s + 1) ? trim(f[static_cast<std::size_t>(s + 1)]) : std::string();
        if (text.empty() || text[0] == '#') {
          p.keys[static_cast<std::size_t>(index)][static_cast<std::size_t>(s)] = ShortcutChord {};
          continue;
        }
        const auto chord = parseShortcutChord(text);
        p.keys[static_cast<std::size_t>(index)][static_cast<std::size_t>(s)] = chord ? *chord : ShortcutChord {};
      }
      ++read;
    }
    if (read == 0) {
      why = "no shortcuts in that file";
      return false;
    }
    std::string name = utf8OfPath(file.stem());
    if (name.empty() || name == "Factory") name = "Imported keys";
    std::vector<ShortcutProfile> profiles = shortcutProfiles();
    const std::string base = name;
    for (int n = 2;; ++n) {
      bool taken = false;
      for (const ShortcutProfile& q : profiles) taken = taken || q.name == name;
      if (!taken) break;
      name = base + " " + std::to_string(n);
    }
    pushUndoSnapshot();
    p.name = name;
    profiles.push_back(p);
    storeShortcutProfiles(profiles);
    project_.keyProfile = name;
    markProjectDirty();
    return true;
  }

  // ── Remote: SHORTCUTS / KEYS ──
  //   SHOW | HIDE | TOGGLE     the Ctrl+/ sheet (as before)
  //   LIST                     every action, its keys in the profile in use
  //   PROFILE [<name>|FACTORY] which profile is in use / use one
  //   SET <action> <1|2> <key|NONE>   e.g. SET blackout 1 F5
  //   NEW <name> | RENAME <name> | DELETE | RESET
  //   EXPORT <file> | IMPORT <file>
  bool handleShortcutsRemote(const std::vector<std::string>& parts) {
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
    auto rest = [&parts](std::size_t from) {
      std::string out;
      for (std::size_t i = from; i < parts.size(); ++i) out += (out.empty() ? "" : " ") + parts[i];
      return out;
    };
    if (sub == "LIST") {
      const ShortcutProfile& p = activeShortcutProfile();
      std::string out = "profile=" + p.name;
      const auto& actions = shortcutActions();
      for (std::size_t i = 0; i < actions.size(); ++i) {
        out += std::string(" | ") + actions[i].id + "=" + shortcutChordName(p.keys[i][0]);
        if (!p.keys[i][1].empty()) out += "," + shortcutChordName(p.keys[i][1]);
      }
      remoteCommandDetail_ = out;
      return true;
    }
    if (sub == "PROFILE") {
      if (parts.size() < 3) {
        std::string names = "Factory";
        for (const ShortcutProfile& p : shortcutProfiles()) names += ", " + p.name;
        remoteCommandDetail_ = "profile=" + activeShortcutProfile().name + " | profiles=" + names;
        return true;
      }
      const std::string name = rest(2);
      if (toUpper(name) == "FACTORY") {
        pushUndoSnapshot();
        project_.keyProfile.clear();
        markProjectDirty();
        remoteCommandDetail_ = "profile=Factory";
        return true;
      }
      for (const ShortcutProfile& p : shortcutProfiles()) {
        if (p.name == name) {
          pushUndoSnapshot();
          project_.keyProfile = name;
          markProjectDirty();
          remoteCommandDetail_ = "profile=" + name;
          return true;
        }
      }
      failRemoteCommand("SHORTCUTS PROFILE: no profile called " + name);
      return true;
    }
    if (sub == "SET") {
      if (parts.size() < 5) {
        failRemoteCommand("SHORTCUTS SET <action> <1|2> <key|NONE>");
        return true;
      }
      const int index = shortcutActionIndex(parts[2]);
      const int slot = std::atoi(parts[3].c_str()) - 1;
      if (index < 0) {
        failRemoteCommand("SHORTCUTS SET: no action called " + parts[2] + " (SHORTCUTS LIST)");
        return true;
      }
      if (slot < 0 || slot > 1) {
        failRemoteCommand("SHORTCUTS SET: the key is 1 or 2");
        return true;
      }
      ShortcutChord chord;
      if (toUpper(parts[4]) != "NONE") {
        const auto parsed = parseShortcutChord(rest(4));
        if (!parsed) {
          failRemoteCommand("SHORTCUTS SET: no key called " + rest(4));
          return true;
        }
        chord = *parsed;
      }
      if (chord.key == SDLK_ESCAPE) {
        failRemoteCommand("SHORTCUTS SET: Esc stays as it is");
        return true;
      }
      remoteCommandDetail_ = setShortcutKey(index, slot, chord);
      return true;
    }
    if (sub == "NEW") {
      const std::string made = newShortcutProfile(rest(2));
      if (made.empty()) {
        failRemoteCommand("SHORTCUTS NEW: a new, unused name, please");
        return true;
      }
      remoteCommandDetail_ = "profile=" + made;
      return true;
    }
    if (sub == "RENAME") {
      if (!renameShortcutProfile(rest(2))) {
        failRemoteCommand(project_.keyProfile.empty() ? "SHORTCUTS RENAME: Factory keeps its name"
                                                      : "SHORTCUTS RENAME: a new, unused name, please");
        return true;
      }
      remoteCommandDetail_ = "profile=" + project_.keyProfile;
      return true;
    }
    if (sub == "DELETE") {
      if (!deleteShortcutProfile()) {
        failRemoteCommand("SHORTCUTS DELETE: Factory cannot be deleted");
        return true;
      }
      remoteCommandDetail_ = "profile=Factory";
      return true;
    }
    if (sub == "RESET") {
      if (project_.keyProfile.empty()) {
        failRemoteCommand("SHORTCUTS RESET: Factory is already Factory");
        return true;
      }
      resetShortcutProfile();
      remoteCommandDetail_ = "profile=" + project_.keyProfile + " (factory keys)";
      return true;
    }
    if (sub == "EXPORT" || sub == "IMPORT") {
      if (parts.size() < 3) {
        failRemoteCommand("SHORTCUTS " + sub + " <file>");
        return true;
      }
      std::string why;
      const fs::path file = fs::u8path(rest(2));
      const bool done = sub == "EXPORT" ? exportShortcutProfile(file, why) : importShortcutProfile(file, why);
      if (!done) {
        failRemoteCommand("SHORTCUTS " + sub + ": " + why);
        return true;
      }
      remoteCommandDetail_ = sub == "EXPORT" ? "exported" : "profile=" + project_.keyProfile;
      return true;
    }
    return false;   // SHOW / HIDE / TOGGLE: the sheet, handled by the caller
  }

  // The actions of one group, in table order (the card shows one group).
  static std::vector<int> shortcutRowsOfGroup(int group) {
    std::vector<int> rows;
    const auto& actions = shortcutActions();
    for (std::size_t i = 0; i < actions.size(); ++i) {
      if (actions[i].group == group) rows.push_back(static_cast<int>(i));
    }
    return rows;
  }

  // Settings > Control > KEYBOARD SHORTCUTS: its buttons.
  bool handleKeysSettingsAction(int action, const SDL_Rect& rect) {
    if (action == kSettingsActionKeysProfile) {
      std::vector<std::pair<std::string, std::string>> choices {{"", "Factory"}};
      for (const ShortcutProfile& p : shortcutProfiles()) choices.push_back({p.name, p.name});
      openDropdown("settings.key_profile", rect, choices, project_.keyProfile, [this](const std::string& value) {
        if (value == project_.keyProfile) return;
        pushUndoSnapshot();   // every change to the keys is its own UNDO step
        project_.keyProfile = value;
        shortcutListenAction_ = -1;
        markProjectDirty();
      });
      return true;
    }
    if (action == kSettingsActionKeysGroup) {
      std::vector<std::pair<std::string, std::string>> choices;
      const auto& groups = shortcutGroupNames();
      for (std::size_t g = 0; g < groups.size(); ++g) choices.push_back({std::to_string(g), groups[g]});
      openDropdown("settings.key_group", rect, choices, std::to_string(shortcutGroupShown_),
                   [this](const std::string& value) {
                     shortcutGroupShown_ = std::atoi(value.c_str());
                     shortcutListenAction_ = -1;
                   });
      return true;
    }
    if (action == kSettingsActionKeysNew) {
      openInlineTextEditor("keys.new", "New key profile", "A name for a copy of the keys in use.", "",
                           [this](const std::string& value) {
                             if (newShortcutProfile(value).empty()) {
                               triggerToast("key profile: a new, unused name, please", ToastKind::Warning);
                             }
                           });
      return true;
    }
    if (action == kSettingsActionKeysRename) {
      if (project_.keyProfile.empty()) {
        triggerToast("Factory keeps its name: NEW makes a copy to name", ToastKind::Warning);
        return true;
      }
      openInlineTextEditor("keys.rename", "Rename key profile", "Its new name.", project_.keyProfile,
                           [this](const std::string& value) {
                             if (!renameShortcutProfile(value)) {
                               triggerToast("key profile: a new, unused name, please", ToastKind::Warning);
                             }
                           });
      return true;
    }
    if (action == kSettingsActionKeysDelete) {
      if (project_.keyProfile.empty()) {
        triggerToast("Factory cannot be deleted", ToastKind::Warning);
        return true;
      }
      const std::string name = project_.keyProfile;
      deleteShortcutProfile();
      triggerToastTranslated(deckboy::core::i18n::format("deleted {1}: Factory keys in use (UNDO brings it back)", {name}));
      return true;
    }
    if (action == kSettingsActionKeysReset) {
      if (project_.keyProfile.empty()) {
        triggerToast("Factory keys are in use already");
        return true;
      }
      resetShortcutProfile();
      triggerToastTranslated(deckboy::core::i18n::format("{1}: the factory keys again", {project_.keyProfile}));
      return true;
    }
    if (action == kSettingsActionKeysExport || action == kSettingsActionKeysImport) {
      // SDL reads the filter list after this returns: static, never a temporary.
      static const std::vector<SDL_DialogFileFilter> kText {{"Keyboard shortcuts", "txt"}};
      const bool exporting = action == kSettingsActionKeysExport;
      auto done = [this, exporting](std::vector<std::string> picked) {
        if (picked.empty()) return;
        finishShortcutFile(exporting, picked[0]);
      };
      if (exporting) showSaveFileDialog(kText, done);
      else showOpenFileDialog(kText, false, done);
      return true;
    }
    if (action >= kSettingsActionKeysChipBase && action < kSettingsActionKeysChipBase + 2 * kKeysRowSlots) {
      const int row = (action - kSettingsActionKeysChipBase) / 2;
      const int slot = (action - kSettingsActionKeysChipBase) % 2;
      const auto rows = shortcutRowsOfGroup(shortcutGroupShown_);
      if (row >= static_cast<int>(rows.size())) return true;
      const int actionIndex = rows[static_cast<std::size_t>(row)];
      if (shortcutListenAction_ == actionIndex && shortcutListenSlot_ == slot) {
        // A second click on the waiting button: this action has no key there.
        shortcutListenAction_ = -1;
        triggerToastTranslated(setShortcutKey(actionIndex, slot, ShortcutChord {}));
        return true;
      }
      shortcutListenAction_ = actionIndex;
      shortcutListenSlot_ = slot;
      triggerToastTranslated(deckboy::core::i18n::format(
                               "press the new key for \"{1}\" (Esc: no change, click again: no key)",
                               {deckboy::core::i18n::translate(shortcutActions()[static_cast<std::size_t>(actionIndex)].label)}),
                             ToastKind::Help, kToastReadableMs);
      return true;
    }
    return false;
  }

  // The file dialog's answer (a member, not the lambda's body: see
  // finishMaskExport).
  void finishShortcutFile(bool exporting, std::string path) {
    if (path.empty()) return;
    fs::path file = fs::u8path(path);
    if (exporting && file.extension().empty()) file += ".txt";
    std::string why;
    if (exporting ? exportShortcutProfile(file, why) : importShortcutProfile(file, why)) {
      triggerToastTranslated(exporting ? deckboy::core::i18n::format("keys saved to {1}", {utf8OfPath(file.filename())})
                                       : deckboy::core::i18n::format("key profile {1} added and in use", {project_.keyProfile}));
    } else {
      triggerToastTranslated(why, ToastKind::Warning, kToastReadableMs);
    }
  }

  ShortcutProfile shortcutCache_ {};
  std::string shortcutCacheSignature_;
  bool shortcutCacheValid_ = false;
  int shortcutListenAction_ = -1;   // the key button waiting for a key, or -1
  int shortcutListenSlot_ = 0;
  int shortcutGroupShown_ = 0;      // the card's group
