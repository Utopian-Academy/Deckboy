// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// app_info_panel.ipp — INFO over the program monitor (competitor gap #12).
//
// James 2026-12-02 (board GAe3ugZAC6WKU2P7y3BreA): everything the show
// depends on, on one screen, OVER THE MONITOR (the picture keeps playing,
// dimmed); three columns, PICTURE, OUTPUTS and CONTROL; a light and a short
// reading a line; a click on a line opens its settings. The INFO button in the
// monitor's header turns red when a line is red with the panel closed.
// Shift+I (KEYBOARD SHORTCUTS: "info") opens and closes it. Remote: INFO.
//
// ONLY REAL READINGS: every line comes from what the desk already measures
// for STATUS (output health and its reason, measured and target refresh,
// missed presents, the decode label, the sound device asked for and the one
// in use, the MIDI port, the remote clients...). A line with no reading says
// so rather than guessing.
// ============================================================================

  enum InfoLevel { InfoOk = 0, InfoWarn = 1, InfoBad = 2, InfoOff = 3 };

  struct InfoLine {
    int column = 0;          // 0 PICTURE, 1 OUTPUTS, 2 CONTROL
    std::string label;
    std::string value;
    int level = InfoOk;
    std::string why;         // amber and red say why (the hover tip and the remote)
    int settingsTab = -1;    // where a click goes; -1 nowhere
  };

  // GAPS IN THE SOUND, per playlist: each tick, how many more the deck's
  // engine has counted (MediaEngine::audioUnderruns), kept as a total for
  // STATUS and as times for INFO's last minute. A new engine starts again
  // from its own zero.
  void serviceAudioUnderruns(Uint64 now) {
    for (DeckRuntime& rt : deckRuntimes_) {
      // Every engine this playlist plays through now (Codex's review: the
      // first version read only the deck's own, so a gap in a lane or in a
      // transition's outgoing clip was never counted).
      std::vector<const MediaEngine*> engines;
      if (rt.mediaEngine) engines.push_back(rt.mediaEngine.get());
      if (rt.outgoingTail.engine) engines.push_back(rt.outgoingTail.engine.get());
      for (const auto& entry : rt.lanes) {
        if (entry.second.rt && entry.second.rt->mediaEngine) engines.push_back(entry.second.rt->mediaEngine.get());
      }
      std::map<const MediaEngine*, std::uint64_t> seen;
      for (const MediaEngine* engine : engines) {
        const std::uint64_t count = engine->audioUnderruns();
        const auto before = rt.underrunSeenBy.find(engine);
        const std::uint64_t last = before == rt.underrunSeenBy.end() ? 0 : before->second;   // new: from its zero
        if (count > last) {
          const std::uint64_t added = count - last;
          rt.underrunTotal += added;
          for (std::uint64_t i = 0; i < std::min<std::uint64_t>(added, 64); ++i) rt.underrunTimes.push_back(now);
        }
        seen[engine] = count;
      }
      rt.underrunSeenBy.swap(seen);   // engines gone are forgotten, so a new one at the same address starts at zero
      while (!rt.underrunTimes.empty() && now - rt.underrunTimes.front() > 60000) rt.underrunTimes.pop_front();
    }
  }
  int deckUnderrunsLastMinute(int deckIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size())) return 0;
    return static_cast<int>(deckRuntimes_[static_cast<std::size_t>(deckIndex)].underrunTimes.size());
  }
  std::uint64_t deckUnderrunTotal(int deckIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size())) return 0;
    return deckRuntimes_[static_cast<std::size_t>(deckIndex)].underrunTotal;
  }

  std::vector<InfoLine> infoLines() {
    using deckboy::core::i18n::format;
    std::vector<InfoLine> out;
    // addInfoLine, not add: tools/audit_i18n.py lists it as a drawing helper, so
    // every label, value and reason written into a call is checked for a
    // translation (INFO shipped untranslated in 432's build until 12-10).
    auto addInfoLine = [&](int column, std::string label, std::string value, int level, int tab, std::string why = {}) {
      out.push_back({column, std::move(label), std::move(value), level, std::move(why), tab});
    };

    // ── PICTURE ──
    {
      const char* name = controlRenderer_ ? SDL_GetRendererName(controlRenderer_) : nullptr;
      addInfoLine(0, "Renderer", name ? name : "none", name ? InfoOk : InfoBad, 3);
    }
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const std::string decode = programMonitorDecodeTelemetryLabel(d);   // "DECODE <what>"
      const std::size_t space = decode.find(' ');
      const std::string what = space == std::string::npos ? std::string() : decode.substr(space + 1);
      const bool cpu = what.find("CPU") != std::string::npos;
      const std::string label = format("Decode, playlist {1}", {std::to_string(d + 1)});
      if (what == "OFF" || what.empty()) {   // nothing on air from a file: nothing to decode
        addInfoLine(0, label, "nothing to decode", InfoOff, 3);
        continue;
      }
      addInfoLine(0, label, what, cpu ? InfoWarn : InfoOk, 3, cpu ? "decoded on the processor, not the graphics card" : "");
    }
    {
      std::error_code ec;
      const fs::path folder = fs::u8path(recordingDirLabel());
      fs::path probe = folder;
      while (!probe.empty() && !fs::exists(probe, ec)) probe = probe.parent_path();
      auto space = fs::space(probe.empty() ? Paths::stateDir() : probe, ec);
      // FOR TESTS: DECKBOY_TEST_DISK_FREE_GB stands in for the disk's free
      // space, so a check can make this line red without filling a disk.
      if (const char* fake = std::getenv("DECKBOY_TEST_DISK_FREE_GB"); fake && *fake) {
        space.available = static_cast<std::uintmax_t>(std::max(0.0, deckboy::core::utils::finiteAtofD(fake)) * 1e9);
        ec.clear();
      }
      if (ec) {
        addInfoLine(0, "Disk free", "no reading", InfoWarn, 5, "the recordings folder could not be read");
      } else {
        const double gb = static_cast<double>(space.available) / 1e9;
        char text[32];
        std::snprintf(text, sizeof(text), gb >= 100 ? "%.0f GB" : "%.1f GB", gb);
        addInfoLine(0, "Disk free", text, gb < 2.0 ? InfoBad : gb < 20.0 ? InfoWarn : InfoOk, 5,
            gb < 2.0 ? "a recording will stop when the disk is full" : gb < 20.0 ? "little room for recordings" : "");
      }
    }

    // ── OUTPUTS ──
    for (int o = 0; o < static_cast<int>(project_.outputs.size()); ++o) {
      const OutputTarget& output = project_.outputs[static_cast<std::size_t>(o)];
      const std::string name = std::to_string(o + 1) + " " + output.name;
      const OutputHealthState state = outputHealthStateForDisplay(o);
      if (state == OutputHealthState::Off) {
        addInfoLine(1, name, "off", InfoOff, 3);
        continue;
      }
      const std::string reason = outputHealthReason(o);
      if (state == OutputHealthState::Error) {
        addInfoLine(1, name, "fault", InfoBad, 3, reason.empty() ? "output fault" : reason);
        continue;
      }
      if (state == OutputHealthState::Recovering) {
        addInfoLine(1, name, "recovering", InfoWarn, 3, reason);
        continue;
      }
      const OutputRuntime* rt = runtimeForOutput(o);
      char text[48] = "armed";
      int level = InfoOk;
      std::string why;
      if (rt && rt->presentTargetHz > 0.0 && rt->fpsMeasured > 0.0) {
        std::snprintf(text, sizeof(text), "%.2f / %.0f Hz", rt->fpsMeasured, rt->presentTargetHz);
        if (rt->missedInWindow >= 3) {
          level = InfoBad;
          why = "frames missed in the last seconds";
        } else if (rt->missedInWindow > 0 || rt->fpsMeasured < rt->presentTargetHz * 0.97) {
          level = InfoWarn;
          why = rt->missedInWindow > 0 ? "a frame missed in the last seconds" : "slower than its screen";
        }
        if (level != InfoOk && !cardInTheWay_.empty() && SDL_GetTicks() - cardInTheWayMs_ < 60000) {
          why = cardInTheWay_;
        }
      } else if (state == OutputHealthState::Live) {
        std::snprintf(text, sizeof(text), "live");
      }
      if (!reason.empty() && level == InfoOk) {
        level = InfoWarn;
        why = reason;
      }
      addInfoLine(1, name, text, level, 3, why);
    }
    {
      const bool rec = recordingActive();
      addInfoLine(1, "Recording", rec ? "on" : "off", rec ? InfoOk : InfoOff, 5);
    }
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
      const DeckRuntime* rt = runtimeForDeck(d);
      const std::string asked = deck.audioOutputDeviceName;
      const std::string inUse = rt ? rt->audioDeviceInUse : std::string();
      const std::string label = format("Sound, playlist {1}", {std::to_string(d + 1)});
      const int gaps = deckUnderrunsLastMinute(d);
      if (!asked.empty() && !inUse.empty() && inUse != asked) {
        addInfoLine(1, label, format("{1} (asked: {2})", {inUse, asked}), InfoWarn, 1, "the device asked for is not connected");
      } else if (gaps > 0) {
        // The sound ran out: the device asked and there was nothing queued.
        addInfoLine(1, label, inUse.empty() ? (asked.empty() ? std::string("system default") : asked) : inUse, InfoWarn, 1,
            gaps == 1 ? std::string("a gap in the sound in the last minute")
                      : format("{1} gaps in the sound in the last minute", {std::to_string(gaps)}));
      } else {
        addInfoLine(1, label, inUse.empty() ? (asked.empty() ? std::string("system default") : asked) : inUse, InfoOk, 1);
      }
    }

    // ── CONTROL ──
    if (project_.midiDeviceName.empty()) {
      addInfoLine(2, "MIDI", "none chosen", InfoOff, 6);
    } else {
#if !defined(DECKBOY_HAS_ALSA) && defined(DECKBOY_HAS_MIDI)
      const bool open = midiRt_.isOpen();
#elif defined(DECKBOY_HAS_ALSA)
      const bool open = midiSeq_ != nullptr && midiSeqPort_ >= 0;   // the ALSA sequencer, subscribed
#else
      const bool open = false;   // a build without MIDI input
#endif
      addInfoLine(2, "MIDI", open ? project_.midiDeviceName : format("{1} (not connected)", {project_.midiDeviceName}),
          open ? InfoOk : InfoWarn, 6, open ? "" : "the MIDI port is not connected");
    }
    addInfoLine(2, "Controllers", controllers_.empty() ? std::string("none") : std::to_string(controllers_.size()),
        controllers_.empty() ? InfoOff : InfoOk, 6);
    {
      std::size_t clients = 0;
      {
        std::lock_guard<std::mutex> lock(companionClientsMutex_);
        clients = companionClients_.size();
      }
      addInfoLine(2, "Remote clients", clients == 0 ? std::string("none") : std::to_string(clients),
          clients == 0 ? InfoOff : InfoOk, 6);
    }
    addInfoLine(2, "Phone control", project_.webRemoteEnabled ? "on" : "off", project_.webRemoteEnabled ? InfoOk : InfoOff, 2);
    addInfoLine(2, "OSC", project_.oscQueryEnabled ? "on" : "off", project_.oscQueryEnabled ? InfoOk : InfoOff, 6);
    {
      const Deck& deck = focusedDeck();
      addInfoLine(2, "Timecode chase", deck.timecodeChaseEnabled ? "on" : "off", deck.timecodeChaseEnabled ? InfoOk : InfoOff, 6);
    }
    addInfoLine(2, "Followers", syncFollowers_.empty() ? std::string("none") : std::to_string(syncFollowers_.size()),
        syncFollowers_.empty() ? InfoOff : InfoOk, 2);
    // Only while a show has a scoreboard. Its last values stay on air when it
    // stops answering, so this is where the operator learns that it has.
    if (!project_.scoreFeedSource.empty()) {
      addInfoLine(2, "Scoreboard", scoreFeedState_, scoreFeedState_ == "ok" ? InfoOk : InfoWarn, -1);
    }
    return out;
  }

  static int infoWorstLevel(const std::vector<InfoLine>& lines) {
    int worst = InfoOk;
    for (const InfoLine& l : lines) {
      if (l.level == InfoBad) return InfoBad;
      if (l.level == InfoWarn) worst = InfoWarn;
    }
    return worst;
  }

  static SDL_Color infoLevelColour(int level) {
    switch (level) {
      case InfoOk: return SDL_Color {63, 174, 74, 255};
      case InfoWarn: return SDL_Color {224, 163, 33, 255};
      case InfoBad: return SDL_Color {208, 65, 58, 255};
      default: return SDL_Color {138, 145, 124, 255};
    }
  }

  // Over the monitor: the picture dimmed, three columns, a light a line.
  void drawInfoPanel(const SDL_Rect& area) {
    if (!infoPanelOpen_ || area.w <= 0 || area.h <= 0) return;
    const auto lines = infoLines();
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    // Through fillRect, which remembers what is behind the words: they were
    // inked for the face's bright eyes under the panel, dark on dark.
    Primitives::fillRect(controlRenderer_, area, SDL_Color {8, 12, 6, 228});
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
    const int pad = uiScaled(8);
    const int colW = (area.w - pad * 4) / 3;
    const int lineH = std::max(uiScaled(16), textLineHeight(fontSmall_) + uiScaled(4));
    static const char* kHeads[3] = {"PICTURE", "OUTPUTS", "CONTROL"};
    const SDL_Color head {201, 227, 106, 255};
    const SDL_Color ink {232, 240, 208, 255};
    const SDL_Color soft {190, 200, 170, 255};
    // One line of the list: its lamp, its name, its value.
    const auto drawLine = [&](const InfoLine& l, int x, int y, int w, int valueW) {
      const SDL_Rect row {x, y, w, lineH};
      const int dot = std::max(4, lineH / 3);
      Primitives::fillRect(controlRenderer_, SDL_Rect {x + uiScaled(2), y + (lineH - dot) / 2, dot, dot},
                           infoLevelColour(l.level));
      const int labelX = x + dot + uiScaled(8);
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {labelX, y, x + w - valueW - labelX, lineH}, l.label, ink);
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {x + w - valueW, y, valueW, lineH}, l.value,
                   l.level == InfoBad || l.level == InfoWarn ? infoLevelColour(l.level) : soft);
      if (l.settingsTab >= 0) {
        quickButtons_.push_back({row, QuickAction::InfoOpenSettings,
                                 l.why.empty() ? std::string("Open its settings") : l.why + " -- open its settings",
                                 l.settingsTab});
      }
    };
    // A laptop's monitor has no room for three columns ("R...  op..." said
    // nothing): there it is one list, the worst first and what is off last.
    if (colW < uiScaled(210)) {
      std::vector<InfoLine> worstFirst(lines.begin(), lines.end());
      const auto rank = [](int level) { return level == InfoBad ? 0 : level == InfoWarn ? 1 : level == InfoOk ? 2 : 3; };
      std::stable_sort(worstFirst.begin(), worstFirst.end(),
                       [&](const InfoLine& a, const InfoLine& b) { return rank(a.level) < rank(b.level); });
      const int w = area.w - pad * 2;
      int y = area.y + pad;
      for (const InfoLine& l : worstFirst) {
        if (y + lineH > area.y + area.h - pad) break;
        drawLine(l, area.x + pad, y, w, w * 45 / 100);
        y += lineH;
      }
      return;
    }
    for (int c = 0; c < 3; ++c) {
      const int x = area.x + pad + c * (colW + pad);
      int y = area.y + pad;
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {x, y, colW, lineH}, kHeads[c], head);
      y += lineH + uiScaled(2);
      for (const InfoLine& l : lines) {
        if (l.column != c) continue;
        if (y + lineH > area.y + area.h - lineH) break;   // the closing line keeps its room
        drawLine(l, x, y, colW, colW * 45 / 100);
        y += lineH;
      }
    }
    drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {area.x + pad, area.y + area.h - lineH - uiScaled(2),
                                                         area.w - pad * 2, lineH},
                 "Click a line to open its settings. Shift+I or Esc closes.", head);
  }

  void openSettingsOnTab(int tab) {
    infoPanelOpen_ = false;
    settingsOpen_ = true;
    settingsTab_ = std::clamp(tab, 0, 6);
    uiWatchdogPopupEvent("settings_modal", true);
  }

  // Remote: INFO [OPEN | CLOSE | TOGGLE]: every line as text, worst first in
  // its column's order: "level label=value (why)".
  void handleInfoCommand(const std::vector<std::string>& parts) {
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
    if (sub == "OPEN") infoPanelOpen_ = true;
    else if (sub == "CLOSE") infoPanelOpen_ = false;
    else if (sub == "TOGGLE") infoPanelOpen_ = !infoPanelOpen_;
    else if (!sub.empty()) {
      failRemoteCommand("INFO: OPEN, CLOSE, TOGGLE or nothing");
      return;
    }
    static const char* kLevels[4] = {"ok", "warn", "bad", "off"};
    static const char* kColumns[3] = {"picture", "outputs", "control"};
    const auto lines = infoLines();
    const int worst = infoWorstLevel(lines);
    std::string text = std::string("open=") + (infoPanelOpen_ ? "1" : "0") + " worst=" + kLevels[worst] +
                       " button=" + std::to_string(infoButtonRect_.x) + "," + std::to_string(infoButtonRect_.y) + "," +
                       std::to_string(infoButtonRect_.w) + "," + std::to_string(infoButtonRect_.h) +
                       " red=" + (!infoPanelOpen_ && worst == InfoBad ? "1" : "0");
    for (const InfoLine& l : lines) {
      text += std::string(" | ") + kColumns[l.column] + " " + kLevels[l.level] + " " + l.label + "=" + l.value;
      if (!l.why.empty()) text += " (" + l.why + ")";
    }
    remoteCommandDetail_ = text;
  }

  bool infoPanelOpen_ = false;
  SDL_Rect infoButtonRect_ {};
