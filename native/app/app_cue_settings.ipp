// ============================================================================
// app_cue_settings.ipp — the selected cue's settings, changed one at a time.
//
// End action, geometry, keying and colour, crop and rotation, markers,
// scheduled starts, the countdown timer cue, datamosh and direction, and the
// source of a source or browser cue: the setters the inspector and the remote
// call.
//
// Part of class App — included inside the class body by app_cue_transport.ipp,
// at the place these functions used to stand. Do NOT compile it separately.
// ============================================================================

  // What the end action is now. GOTO WITH NO TARGET ASKS FOR ONE, here and on
  // the goto target row right under it.
  void toastEndAction(const Cue& cue) {
    if (cue.endAction == CueEndAction::Goto && trim(cue.gotoTarget).empty()) {
      triggerToast("end: goto. Now set its goto target", ToastKind::Warning, kToastReadableMs);
      return;
    }
    triggerToast("end: " + cueEndActionLabel(cue.endAction));
  }

  void cycleSelectedEndAction() {
    Cue* cue = firstFocusedSelectedCueMutable([&](const Cue& each) {
      return cueKindHasEndAction(each.kind);
    });
    if (!cue) {
      return;
    }
    CueEndAction next = cue->endAction;
    // Cycle: Inherit → Stop → Loop → PauseOnLast → AutoNext → Goto → Inherit
    switch (next) {
      case CueEndAction::Inherit:     next = CueEndAction::Stop;       break;
      case CueEndAction::Stop:        next = CueEndAction::Loop;       break;
      case CueEndAction::Loop:        next = CueEndAction::PauseOnLast; break;
      case CueEndAction::PauseOnLast: next = CueEndAction::AutoNext;   break;
      case CueEndAction::AutoNext:    next = CueEndAction::Goto;       break;
      case CueEndAction::Goto:        next = CueEndAction::Inherit;    break;
    }
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& each, int) {
      if (!cueKindHasEndAction(each.kind)) {
        return;
      }
      setCueEndActionKeepingSwitches(each, next);
      changed = true;
    });
    if (!changed) {
      return;
    }
    toastEndAction(*cue);
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  void setSelectedEndAction(CueEndAction action) {
    Cue* cue = firstFocusedSelectedCueMutable([&](const Cue& each) {
      return cueKindHasEndAction(each.kind);
    });
    if (!cue || cue->endAction == action) {
      return;
    }
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& each, int) {
      if (!cueKindHasEndAction(each.kind)) {
        return;
      }
      setCueEndActionKeepingSwitches(each, action);
      changed = true;
    });
    if (!changed) {
      return;
    }
    toastEndAction(*cue);
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  bool cueSupportsGeometry(const Cue* cue) const {
    return cue && (cue->kind == CueKind::Video
      || cue->kind == CueKind::Image
      || cue->kind == CueKind::Pattern
      || cue->kind == CueKind::Browser
      || cue->kind == CueKind::Pip
      // A stage clock is placed like any picture (cuePlacementFor does not
      // ask the kind), and with a transparent backdrop it is a layer that
      // wants putting in a corner -- it only lacked the controls.
      || cue->kind == CueKind::Timer
      || isSourceCueKind(cue->kind));
  }

  bool cueSupportsKeying(const Cue* cue) const {
    return cue && (cue->kind == CueKind::Video
      || cue->kind == CueKind::Image
      || cue->kind == CueKind::Pattern
      || cue->kind == CueKind::Browser
      || cue->kind == CueKind::Pip
      || isSourceCueKind(cue->kind));
  }

  // NOT the same list as keying, on purpose. VideoSynth has real pixels --
  // MediaEngine::rebuildVideoSynthFrame writes into displayFrame_, the same
  // held-CPU-buffer path Pattern uses, which uploadFrame() already grades
  // through applyCueVisualEffectsToPixels with zero awareness of what kind
  // of cue produced the frame. So this was a UI gate away from working, not
  // an engine feature away from it. Chroma KEY stays off VideoSynth (keying
  // a generated picture against a colour makes little sense; color grading
  // it does), which is why this isn't just cueSupportsKeying() with one more
  // kind folded in.
  //
  // Composite and LowerThird were also asked for and are NOT here: Composite
  // composites its slots as textures in the output renderer rather than
  // producing a CPU frame, so it never reaches uploadFrame() at all -- adding
  // the row would be a control that visibly does nothing until that path is
  // given its own grading step. Didn't add a control ahead of the plumbing
  // for it.
  bool cueSupportsColorControls(const Cue* cue) const {
    return cueSupportsKeying(cue) || (cue && cue->kind == CueKind::VideoSynth);
  }

  bool setSelectedKeyColor(SDL_Color color) {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& each, int) {
      if (!cueSupportsKeying(&each)) {
        return;
      }
      each.chromaKeyColor = color;
      changed = true;
    });
    if (!changed) {
      return false;
    }
    triggerToast("key color " + colorToHex(color));
    markProjectDirty();
    return true;
  }

  void openInlineNumericExpressionEditor(const std::string& owner,
                                         const std::string& title,
                                         const std::string& prompt,
                                         const std::string& currentValue,
                                         std::function<void(double)> onParsed) {
    openInlineTextEditor(owner, title, prompt, currentValue,
                         [this, onParsed = std::move(onParsed)](const std::string& value) {
      auto parsed = parseNumericExpression(value);
      if (!parsed) {
        triggerToast("invalid number");
        return;
      }
      onParsed(*parsed);
    });
  }

  void openInlineKeyColorEditor() {
    Cue* cue = selectedCueMutable();
    if (!cue || !cueSupportsKeying(cue)) {
      return;
    }
    openInlineTextEditor("cue.key_color", "Key Color",
                         "Hex color (#RRGGBB or #RRGGBBAA):", colorToHex(cue->chromaKeyColor),
                         [this](const std::string& value) {
      auto color = tryParseColor(value);
      if (!color) {
        triggerToast("invalid key color");
        return;
      }
      setSelectedKeyColor(*color);
    });
  }

  void armSelectedKeyColorPicker() {
    Cue* cue = firstFocusedSelectedCueMutable([&](const Cue& each) {
      return cueSupportsKeying(&each);
    });
    if (!cue) {
      return;
    }
    keyColorPickerArmed_ = true;
    triggerToast("click program or preview monitor to sample key color");
  }

  std::optional<SDL_Color> sampleControlWindowColor(int x, int y) {
    if (!controlRenderer_) {
      return std::nullopt;
    }
    // SDL3: SDL_RenderReadPixels returns a freshly allocated surface.
    SDL_Rect sampleRect {x, y, 1, 1};
    SDL_Surface* sampled = SDL_RenderReadPixels(controlRenderer_, &sampleRect);
    if (!sampled) {
      return std::nullopt;
    }
    Uint8 r = 0, g = 0, b = 0, a = 0;
    bool ok = SDL_ReadSurfacePixel(sampled, 0, 0, &r, &g, &b, &a);
    SDL_DestroySurface(sampled);
    if (!ok) {
      return std::nullopt;
    }
    return SDL_Color {r, g, b, a};
  }

  bool handleKeyColorPickerMouseDown(int x, int y) {
    if (!keyColorPickerArmed_) {
      return false;
    }
    bool hitMonitor = pointInRect(x, y, warpMonitorInner_) ||
                      pointInRect(x, y, previewMonitorInner_);
    keyColorPickerArmed_ = false;
    if (!hitMonitor) {
      triggerToast("key color picker canceled");
      return true;
    }
    auto color = sampleControlWindowColor(x, y);
    if (!color) {
      triggerToast("key color sample failed");
      return true;
    }
    setSelectedKeyColor(*color);
    playUiSound(UiSoundEffect::Take);
    return true;
  }

  // Geometry size editing is pixel-first: the operator types the target
  // rendered width/height in output pixels; the stored outputScaleX/Y
  // multiplier is derived per cue from its base rendered size. When the
  // aspect link is on (Project::geometryAspectLinked, the default), the
  // other axis scales by the same relative factor. These two setters are the
  // inspector write path. Remote WIDTH/HEIGHT use the same base-size and
  // aspect-link calculation, validating the whole selection before writing
  // instead of clamping values that the caller would not know had changed.
  bool setSelectedWidthPx(double px) {
    bool link = project_.geometryAspectLinked;
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& each, int) {
      if (!cueSupportsGeometry(&each)) {
        return;
      }
      auto [bw, bh] = cueBaseRenderSize(each);
      if (bw <= 0.0) {
        return;
      }
      float oldX = each.outputScaleX;
      float next = std::clamp(static_cast<float>(px / bw), 0.25f, 4.0f);
      each.outputScaleX = next;
      if (link && oldX > 0.0001f) {
        each.outputScaleY = std::clamp(each.outputScaleY * (next / oldX), 0.25f, 4.0f);
      }
      changed = true;
    });
    if (changed) {
      markProjectDirty();
    }
    return changed;
  }

  bool setSelectedHeightPx(double px) {
    bool link = project_.geometryAspectLinked;
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& each, int) {
      if (!cueSupportsGeometry(&each)) {
        return;
      }
      auto [bw, bh] = cueBaseRenderSize(each);
      if (bh <= 0.0) {
        return;
      }
      float oldY = each.outputScaleY;
      float next = std::clamp(static_cast<float>(px / bh), 0.25f, 4.0f);
      each.outputScaleY = next;
      if (link && oldY > 0.0001f) {
        each.outputScaleX = std::clamp(each.outputScaleX * (next / oldY), 0.25f, 4.0f);
      }
      changed = true;
    });
    if (changed) {
      markProjectDirty();
    }
    return changed;
  }

  void editSelectedScaleX() {
    Cue* cue = selectedCueMutable();
    if (!cue || !cueSupportsGeometry(cue)) {
      return;
    }
    auto [baseW, baseH] = cueBaseRenderSize(*cue);
    if (baseW <= 0.0) {
      return;
    }
    std::string current = std::to_string(
      std::max(1, static_cast<int>(std::lround(baseW * cue->outputScaleX))));
    openInlineNumericExpressionEditor("cue.scale_x", "Width (px)",
                                      "Output width in px - math ok: 1920x2, 3840/2, 960+64", current,
                                      [this](double value) {
      if (!setSelectedWidthPx(value)) {
        return;
      }
      triggerToast("width " + std::to_string(static_cast<int>(std::lround(value))) + "px"
                   + (project_.geometryAspectLinked ? "  (aspect linked)" : ""));
    });
  }

  void editSelectedScaleY() {
    Cue* cue = selectedCueMutable();
    if (!cue || !cueSupportsGeometry(cue)) {
      return;
    }
    auto [baseW, baseH] = cueBaseRenderSize(*cue);
    if (baseH <= 0.0) {
      return;
    }
    std::string current = std::to_string(
      std::max(1, static_cast<int>(std::lround(baseH * cue->outputScaleY))));
    openInlineNumericExpressionEditor("cue.scale_y", "Height (px)",
                                      "Output height in px - math ok: 1080x2, 2160/2, 540+30", current,
                                      [this](double value) {
      if (!setSelectedHeightPx(value)) {
        return;
      }
      triggerToast("height " + std::to_string(static_cast<int>(std::lround(value))) + "px"
                   + (project_.geometryAspectLinked ? "  (aspect linked)" : ""));
    });
  }

  void editSelectedOffsetX() {
    Cue* cue = selectedCueMutable();
    if (!cue || !cueSupportsGeometry(cue)) {
      return;
    }
    int current = static_cast<int>(std::lround(cue->outputOffsetX));
    openInlineNumericExpressionEditor("cue.offset_x", "Offset X",
                                      "Pixels (supports + - * / and ())", std::to_string(current),
                                      [this](double value) {
      float next = static_cast<float>(std::lround(value));
      bool changed = false;
      forEachFocusedSelectedCueMutable([&](Cue& each, int) {
        if (!cueSupportsGeometry(&each)) {
          return;
        }
        each.outputOffsetX = next;
        changed = true;
      });
      if (!changed) {
        return;
      }
      triggerToast("off X " + std::to_string(static_cast<int>(std::lround(next))) + "px");
      markProjectDirty();
    });
  }

  void editSelectedOffsetY() {
    Cue* cue = selectedCueMutable();
    if (!cue || !cueSupportsGeometry(cue)) {
      return;
    }
    int current = static_cast<int>(std::lround(cue->outputOffsetY));
    openInlineNumericExpressionEditor("cue.offset_y", "Offset Y",
                                      "Pixels (supports + - * / and ())", std::to_string(current),
                                      [this](double value) {
      float next = static_cast<float>(std::lround(value));
      bool changed = false;
      forEachFocusedSelectedCueMutable([&](Cue& each, int) {
        if (!cueSupportsGeometry(&each)) {
          return;
        }
        each.outputOffsetY = next;
        changed = true;
      });
      if (!changed) {
        return;
      }
      triggerToast("off Y " + std::to_string(static_cast<int>(std::lround(next))) + "px");
      markProjectDirty();
    });
  }

  void editSelectedRotation() {
    Cue* cue = selectedCueMutable();
    if (!cue || !cueSupportsGeometry(cue)) {
      return;
    }
    std::ostringstream current;
    current << std::fixed << std::setprecision(1) << cue->outputRotationDegrees;
    openInlineNumericExpressionEditor("cue.rotation", "Rotation",
                                      "Degrees -180..180 (supports + - * / and ())", current.str(),
                                      [this](double value) {
      float next = std::clamp(static_cast<float>(value), -180.0f, 180.0f);
      bool changed = false;
      forEachFocusedSelectedCueMutable([&](Cue& each, int) {
        if (!cueSupportsGeometry(&each)) {
          return;
        }
        each.outputRotationDegrees = next;
        changed = true;
      });
      if (!changed) {
        return;
      }
      std::ostringstream ss;
      ss << std::fixed << std::setprecision(1) << next;
      triggerToast("rot " + ss.str() + " deg");
      markProjectDirty();
    });
  }

  void normalizeCueCrop(Cue& cue) {
    cue.cropLeft = std::clamp(cue.cropLeft, 0.0f, 0.90f);
    cue.cropRight = std::clamp(cue.cropRight, 0.0f, 0.90f);
    cue.cropTop = std::clamp(cue.cropTop, 0.0f, 0.90f);
    cue.cropBottom = std::clamp(cue.cropBottom, 0.0f, 0.90f);
    cue.cropRight = std::min(cue.cropRight, std::max(0.0f, 0.95f - cue.cropLeft));
    cue.cropBottom = std::min(cue.cropBottom, std::max(0.0f, 0.95f - cue.cropTop));
  }

  void adjustSelectedRotation(float deltaDegrees) {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsGeometry(&cue)) {
        return;
      }
      cue.outputRotationDegrees = std::clamp(cue.outputRotationDegrees + deltaDegrees, -180.0f, 180.0f);
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void adjustSelectedCrop(char edge, float delta) {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsGeometry(&cue)) {
        return;
      }
      switch (edge) {
        case 'L': cue.cropLeft += delta; break;
        case 'R': cue.cropRight += delta; break;
        case 'T': cue.cropTop += delta; break;
        case 'B': cue.cropBottom += delta; break;
        default: return;
      }
      normalizeCueCrop(cue);
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void setSelectedChromaKeyEnabled(bool enabled) {
    Cue* cue = firstFocusedSelectedCueMutable([&](const Cue& each) {
      return cueSupportsKeying(&each);
    });
    if (!cue) {
      return;
    }
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& each, int) {
      if (!cueSupportsKeying(&each)) {
        return;
      }
      if (each.chromaKeyEnabled == enabled) {
        return;
      }
      each.chromaKeyEnabled = enabled;
      changed = true;
    });
    if (!changed) {
      return;
    }
    triggerToast(enabled ? "key on" : "key off");
    markProjectDirty();
  }

  // Datamosh needs a PREPARED copy (Encoder tab -> Datamosh preset): a normal
  // H.264 file with B-frames smears badly and an all-intra one cannot smear at
  // all. Rather than silently doing nothing, say which state the cue is in.
  // Toggling ON prepares the cue automatically (the owner, 2026-08-20). It does NOT
  // block: datamoshEnabled is set immediately, and datamoshActiveForCue()
  // additionally requires the prepared file to exist -- so the cue keeps playing
  // the original until the transcode lands, then picks up the moshed copy on the
  // next load. No half-written file is ever taken.
  // ---- Cue markers ---------------------------------------------------------
  // Named jump marks inside a clip. Distinct from pause points, which stop
  // playback; a marker is somewhere you jump TO. For a long clip an operator
  // wants "verse 2", not a scrub bar.

  // Drop a marker at the live position. Named by index unless the operator
  // renames it, because being made to type mid-show is worse than a dull name.
  void addMarkerAtPlayhead() {
    Cue* cue = selectedCueMutable();
    MediaEngine* engine = focusedMediaEngine();
    if (!cue || !engine) {
      failRemoteCommand("marker: select a cue");
      return;
    }
    const double at = std::max(0.0, engine->position());
    // Keep sorted on insert so nextMarker/prevMarker stay a linear scan.
    auto it = std::lower_bound(cue->markerSeconds.begin(), cue->markerSeconds.end(), at);
    const std::size_t idx = static_cast<std::size_t>(it - cue->markerSeconds.begin());
    cue->markerSeconds.insert(it, at);
    cue->markerNames.insert(cue->markerNames.begin() + static_cast<std::ptrdiff_t>(idx),
                            "mark " + std::to_string(cue->markerSeconds.size()));
    triggerToast("marker at " + formatSeconds(at));
    playUiSound(UiSoundEffect::Toggle);
    showLog("MARKER-ADD", showLogCueRef(project_.focusedDeckIndex,
                                        focusedDeck().selectedIndex) +
                          " @" + formatSeconds(at));
    markProjectDirty();
  }

  void clearMarkers() {
    Cue* cue = selectedCueMutable();
    if (!cue) { failRemoteCommand("marker: select a cue"); return; }
    cue->markerSeconds.clear();
    cue->markerNames.clear();
    triggerToast("markers cleared");
    markProjectDirty();
  }

  // Jump to the next/previous marker on the LIVE cue. Seeks rather than takes,
  // so the cue stays on air and the picture does not blink.
  void jumpToMarker(int direction) {
    Deck& deck = focusedDeckMutable();
    MediaEngine* engine = focusedMediaEngine();
    if (!engine || deck.activeIndex < 0 ||
        deck.activeIndex >= static_cast<int>(deck.cues.size())) {
      failRemoteCommand("marker: nothing live");
      return;
    }
    const Cue& cue = deck.cues[deck.activeIndex];
    if (cue.markerSeconds.empty()) {
      failRemoteCommand("marker: none on this cue");
      return;
    }
    const double now = engine->position();
    // 0.75s of slack going backwards, so pressing prev just after a marker
    // returns to THAT marker rather than skipping to the one before it -- the
    // same convention as track-skip on a CD player, and what a hand expects.
    double target = -1.0;
    if (direction > 0) {
      for (double m : cue.markerSeconds) {
        if (m > now + 0.05) { target = m; break; }
      }
    } else {
      for (auto it = cue.markerSeconds.rbegin(); it != cue.markerSeconds.rend(); ++it) {
        if (*it < now - 0.75) { target = *it; break; }
      }
      if (target < 0.0 && !cue.markerSeconds.empty()) {
        target = cue.markerSeconds.front();
      }
    }
    if (target < 0.0) {
      triggerToast(direction > 0 ? "no marker ahead" : "no marker behind");
      return;
    }
    engine->seek(target);
    triggerToast("marker " + formatSeconds(target));
    playUiSound(UiSoundEffect::Navigate);
  }

  // ---- Scheduled start -----------------------------------------------------
  // Fires a cue at a wall-clock time, with no external timecode source. That
  // is the difference from the existing trigger-timecode path and the whole
  // point: it makes unattended playback possible.
  void processScheduledStarts() {
    const std::time_t now = std::time(nullptr);
    std::tm lt {};
#ifdef _WIN32
    localtime_s(&lt, &now);
#else
    localtime_r(&now, &lt);
#endif
    const double secondsToday = lt.tm_hour * 3600.0 + lt.tm_min * 60.0 + lt.tm_sec;
    const long long day = deckboy::schedule::daysFromCivil(lt.tm_year + 1900, static_cast<unsigned>(lt.tm_mon + 1),
                                                           static_cast<unsigned>(lt.tm_mday));
    // A CLOCK THAT JUMPS (core/schedule_clock.hpp). ARM FROM NOW, never from
    // the beginning of time: the first look only reads the clock (opening a
    // show at 2pm must not send the morning's schedule straight to air). A new
    // DAY re-arms; the same day stepping back re-arms nothing (daylight saving
    // ending, a time sync) -- reading every backward step as midnight fired a
    // 1:30 cue twice in the hour that repeats; a jump forward takes only each
    // playlist's latest cue that came due, never the backlog one after another.
    const deckboy::schedule::ScheduleTick tick = deckboy::schedule::scheduleTick(scheduleClock_, day, secondsToday);
    if (tick.rearm) {
      for (Deck& deck : project_.decks) {
        for (Cue& cue : deck.cues) {
          cue.scheduledStartFired = false;
        }
      }
      showLog("SCHEDULE", "a new day, the daily schedule re-armed");
    }
    if (tick.steppedBack) {
      showLog("SCHEDULE", "the clock went back " + std::to_string(static_cast<long long>(-tick.stepSeconds)) +
                            " s; nothing re-armed, nothing fires twice");
      return;
    }
    if (tick.jumped) {
      showLog("SCHEDULE", "the clock jumped forward " + std::to_string(static_cast<long long>(tick.stepSeconds)) +
                            " s; only each playlist's latest cue that came due is taken");
    }

    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      Deck& deck = project_.decks[d];
      // Edge-triggered on crossing the time, not "is it now": a tick can be
      // late, and a schedule that only fires on an exact match would be
      // skipped entirely by one long frame.
      std::vector<int> due;
      for (int c = 0; c < static_cast<int>(deck.cues.size()); ++c) {
        const Cue& cue = deck.cues[c];
        if (cue.scheduledStartSeconds < 0.0 || cue.scheduledStartFired) continue;
        if (tick.from < cue.scheduledStartSeconds && cue.scheduledStartSeconds <= tick.to) due.push_back(c);
      }
      if (due.empty()) continue;
      if (tick.jumped && due.size() > 1) {
        // The latest only; the rest are marked done and said.
        std::sort(due.begin(), due.end(), [&](int x, int y) {
          return deck.cues[x].scheduledStartSeconds < deck.cues[y].scheduledStartSeconds;
        });
        for (std::size_t k = 0; k + 1 < due.size(); ++k) {
          deck.cues[due[k]].scheduledStartFired = true;
          showLog("SCHEDULE-MISSED", showLogCueRef(d, due[k]) + " (passed while the clock jumped)");
        }
        due.erase(due.begin(), due.end() - 1);
      }
      for (int c : due) {
        deck.cues[c].scheduledStartFired = true;
        showLog("SCHEDULED-TAKE", showLogCueRef(d, c));
        const int savedDeck = project_.focusedDeckIndex;
        project_.focusedDeckIndex = d;
        selectOnlyCue(deck, c);
        takeSelected(true);
        project_.focusedDeckIndex = savedDeck;
      }
    }
  }

  // ---- Stage timer controls -----------------------------------------------
  // These drive the timer WITHOUT touching transport, so the clock can be
  // started, held, reset or nudged while the cue stays live on the stage
  // screen. Anything that takes the cue off air to change the time is wrong.

  TimerRuntime& timerRuntimeFor(const Cue& cue) {
    return timerRuntimes_[cue.id];
  }

  // Runtimes are keyed by cue id, so anything driven off a runtime needs the
  // reverse lookup. Linear over the show: cue counts are in the hundreds and
  // this runs once per running timer per frame.
  const Cue* findCueById(const std::string& cueId) const {
    if (cueId.empty()) return nullptr;
    for (const Deck& deck : project_.decks) {
      for (const Cue& cue : deck.cues) {
        if (cue.id == cueId) return &cue;
      }
    }
    return nullptr;
  }

  // The timer the operator means: the LIVE one if a timer is on air, otherwise
  // the selected one. Mid-show the live clock is almost always the intent.
  Cue* activeTimerCue() {
    Deck& deck = focusedDeckMutable();
    if (deck.activeIndex >= 0 && deck.activeIndex < static_cast<int>(deck.cues.size()) &&
        deck.cues[deck.activeIndex].kind == CueKind::Timer) {
      return &deck.cues[deck.activeIndex];
    }
    Cue* sel = selectedCueMutable();
    return (sel && sel->kind == CueKind::Timer) ? sel : nullptr;
  }

  // Drop runtime state for timer cues that no longer exist. Without this the
  // map grows for the life of the session as cues are added and deleted, and a
  // recreated cue could inherit a dead clock. Cheap: only runs when the count
  // looks stale, and shows have tens of cues, not thousands.
  void pruneTimerRuntimes() {
    if (timerRuntimes_.empty()) {
      return;
    }
    std::set<std::string> live;
    for (const Deck& deck : project_.decks) {
      for (const Cue& cue : deck.cues) {
        if (cue.kind == CueKind::Timer) {
          live.insert(cue.id);
        }
      }
    }
    for (auto it = timerRuntimes_.begin(); it != timerRuntimes_.end();) {
      it = live.count(it->first) ? std::next(it) : timerRuntimes_.erase(it);
    }
  }

  void advanceTimerRuntimes(Uint64 nowMs) {
    for (auto& [id, rt] : timerRuntimes_) {
      if (!rt.running) {
        rt.lastTickMs = nowMs;
        continue;
      }
      if (rt.lastTickMs == 0) {
        rt.lastTickMs = nowMs;
        continue;
      }
      // Wall-clock delta, not a fixed per-frame increment: a dropped frame or a
      // busy render loop must not make the countdown drift slow.
      rt.elapsedSeconds += static_cast<double>(nowMs - rt.lastTickMs) / 1000.0;
      rt.lastTickMs = nowMs;
      fireTimerChimes(id, rt);
    }
  }

  // A speaker looking at the audience is not looking at the clock, which is
  // the whole reason stage timers chime. Latched per stage so a crossing
  // sounds ONCE, and wound back if the clock is reset or nudged forward again.
  void fireTimerChimes(const std::string& cueId, TimerRuntime& rt) {
    const Cue* cue = findCueById(cueId);
    if (!cue || cue->kind != CueKind::Timer) return;
    const TimerSettings& t = cue->timer;
    if (t.mode == TimerMode::TimeOfDay || t.durationSeconds <= 0) return;
    const double remaining = static_cast<double>(t.durationSeconds) - rt.elapsedSeconds;
    int stage = 0;
    if (remaining <= 0.0)                                    stage = 3;
    else if (remaining <= static_cast<double>(t.redSeconds))   stage = 2;
    else if (remaining <= static_cast<double>(t.amberSeconds)) stage = 1;
    if (stage < rt.chimedStage) {
      rt.chimedStage = stage;   // wound back: re-arm the chimes above it
      return;
    }
    if (stage == rt.chimedStage) return;
    rt.chimedStage = stage;
    const bool wanted = (stage == 1 && t.chimeAtAmber)
                     || (stage == 2 && t.chimeAtRed)
                     || (stage == 3 && t.chimeAtZero);
    if (!wanted) return;
    playTimerChime(t.chimeSound, stage);
    showLog("TIMER CHIME", cue->name + (stage == 3 ? " time up" :
                                        stage == 2 ? " red" : " amber"));
  }

  // Edit a timer setting on the SELECTED cue (not the live one): these are
  // authoring changes, unlike the run/reset/nudge controls which target
  // whatever clock is on air.
  void toggleTimerFlag(bool TimerSettings::*field, const char* label) {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Timer) return;
    bool& v = cue->timer.*field;
    v = !v;
    markProjectDirty();
    triggerToast(std::string(label) + (v ? ": on" : ": off"));
    playUiSound(UiSoundEffect::Toggle);
  }

  void pickTimerLogo() {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Timer) {
      failRemoteCommand("logo: select a timer cue");
      return;
    }
    // Static so the filter list outlives the call: SDL requires it stay valid
    // until the callback fires, which is on another thread and later.
    // Static: SDL requires the filter array stay valid until the callback
    // fires, which happens later and on another thread.
    static const std::vector<SDL_DialogFileFilter> kLogoFilters {
      {"Images", "png;jpg;jpeg;bmp;gif;webp"},
      {"All files", "*"},
    };
    showOpenFileDialog(kLogoFilters, /*allowMany=*/false,
                       [this](std::vector<std::string> chosen) {
      if (chosen.empty() || chosen.front().empty()) return;
      Cue* c = selectedCueMutable();
      if (!c || c->kind != CueKind::Timer) return;
      c->timer.logoPath = chosen.front();
      markProjectDirty();
      triggerToast("timer logo set");
    });
  }

  void nudgeTimerLogoSize(int delta) {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Timer) return;
    cue->timer.logoHeightPercent = std::clamp(cue->timer.logoHeightPercent + delta, 2, 40);
    markProjectDirty();
  }

  void clearTimerLogo() {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Timer) return;
    if (cue->timer.logoPath.empty()) return;
    cue->timer.logoPath.clear();
    markProjectDirty();
    triggerToast("timer logo cleared");
    playUiSound(UiSoundEffect::Toggle);
  }

  void cycleTimerChimeSound() {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Timer) return;
    cue->timer.chimeSound = (cue->timer.chimeSound + 1) % 6;
    markProjectDirty();
    triggerToast(std::string("chime: ") + timerChimeName(cue->timer.chimeSound));
    // PLAY it. Choosing a chime by name is guesswork; the operator needs to
    // hear the one that will fire in the room.
    playTimerChime(cue->timer.chimeSound, 1);
  }

  // Named swatches rather than a colour picker: a stage clock wants a handful
  // of high-contrast choices, and cycling is faster than a picker mid-show.
  static const std::array<std::pair<int, const char*>, 8>& timerColorSwatches() {
    static const std::array<std::pair<int, const char*>, 8> kSwatches {{
      {-1,       "default"},
      {0xFFFFFF, "white"},
      {0x00FF66, "green"},
      {0xFFC400, "amber"},
      {0xFF4040, "red"},
      {0x40A0FF, "blue"},
      {0xFF40C0, "pink"},
      {0x000000, "black"},
    }};
    return kSwatches;
  }

  std::string timerColorLabel(int packed) const {
    if (packed == kTimerBackdropTransparent) return "transparent";
    for (const auto& s : timerColorSwatches()) {
      if (s.first == packed) return s.second;
    }
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%06X", packed & 0xFFFFFF);
    return buf;
  }

  void cycleTimerColor(int TimerSettings::*field, const char* label) {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Timer) return;
    // The BACKDROP alone can also be nothing, so the clock can be layered over
    // the programme. Last in its cycle, after black.
    std::vector<std::pair<int, const char*>> sw(timerColorSwatches().begin(),
                                                timerColorSwatches().end());
    if (field == &TimerSettings::colorBackground) {
      sw.push_back({kTimerBackdropTransparent, "transparent"});
    }
    int idx = 0;
    for (std::size_t i = 0; i < sw.size(); ++i) {
      if (sw[i].first == cue->timer.*field) { idx = static_cast<int>(i); break; }
    }
    idx = (idx + 1) % static_cast<int>(sw.size());
    cue->timer.*field = sw[idx].first;
    markProjectDirty();
    triggerToast(std::string(label) + ": " + sw[idx].second);
    playUiSound(UiSoundEffect::Toggle);
  }

  void adjustTimerField(int TimerSettings::*field, int delta) {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Timer) {
      return;
    }
    int& v = cue->timer.*field;
    v = std::clamp(v + delta, 0, 24 * 3600);
    // Thresholds must stay ordered or the colour logic silently never fires.
    cue->timer.amberSeconds = std::min(cue->timer.amberSeconds, cue->timer.durationSeconds);
    cue->timer.redSeconds = std::min(cue->timer.redSeconds, cue->timer.amberSeconds);
    markProjectDirty();
  }

  void cycleTimerMode() {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Timer) return;
    cue->timer.mode = cue->timer.mode == TimerMode::Countdown ? TimerMode::CountUp
                    : cue->timer.mode == TimerMode::CountUp   ? TimerMode::TimeOfDay
                                                              : TimerMode::Countdown;
    triggerToast(cue->timer.mode == TimerMode::CountUp ? "timer: count up"
                 : cue->timer.mode == TimerMode::TimeOfDay ? "timer: time of day"
                                                           : "timer: countdown");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  // The clock's face, from anywhere on the machine. Clearing it goes back to
  // the app's own bundled sans, which is what makes the typeface mode work
  // before anybody has picked anything -- and keeps a show looking the same on
  // all three platforms, the same argument that had Liberation bundled at all.
  // The computer's fonts, read once a session (core/system_fonts.hpp).
  const std::vector<deckboy::fonts::SystemFont>& systemFonts() {
    if (!systemFontsRead_) {
      systemFontsRead_ = true;
      const auto started = SDL_GetTicks();
      systemFonts_ = deckboy::fonts::listSystemFonts(deckboy::fonts::systemFontFolders());
      showLog("FONTS", std::to_string(systemFonts_.size()) + " families read in " +
                         std::to_string(SDL_GetTicks() - started) + " ms");
    }
    return systemFonts_;
  }

  // The family a saved path belongs to, for the inspector row; the file's
  // name when it is not one of this computer's (a font file picked by hand,
  // or a show from another machine).
  std::string timerFontLabel(const std::string& path) {
    if (path.empty()) return "Deckboy (built in)";
    for (const auto& font : systemFonts()) {
      if (font.path == path) return font.family;
    }
    return fs::path(path).filename().string();
  }

  // The font list (board H856G24w): Deckboy's own face first, the same on
  // every machine; then every family on this computer, each drawn in itself
  // with the clock's own digits; then a font file, for one not installed.
  void pickTimerFont() {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Timer) return;
    static const std::string kFromFile = "\x01" "file";
    const std::string builtIn = (Paths::dataDir() / "fonts" / "LiberationSans-Regular.ttf").string();
    std::vector<std::pair<std::string, std::string>> choices;
    choices.emplace_back(std::string(), "Deckboy (built in)");
    for (const auto& font : systemFonts()) choices.emplace_back(font.path, font.family);
    choices.emplace_back(kFromFile, "From a font file...");
    SDL_Rect anchor {};
    for (const auto& button : quickButtons_) {
      if (button.action == QuickAction::TimerPickFont) anchor = button.rect;
    }
    const std::string cueId = cue->id;
    openDropdown("timer.font", anchor, choices, cue->timer.fontPath, [this, cueId](const std::string& chosen) {
      Cue* target = selectedCueMutable();
      if (!target || target->id != cueId || target->kind != CueKind::Timer) return;
      if (chosen == kFromFile) {
        pickTimerFontFile();
        return;
      }
      pushUndoSnapshot();
      target->timer.fontPath = chosen;
      // Picking a font is asking for it to be USED. Leaving the face on
      // seven-segment would store the choice and show none of it.
      target->timer.face = TimerFace::Typeface;
      markProjectDirty();
      triggerToast("timer font: " + timerFontLabel(chosen));
    });
    if (!dropdown_.open || dropdown_.owner != "timer.font") return;
    dropdown_.searchHint = "type to search " + std::to_string(systemFonts().size()) + " fonts  -  End: a font file";
    dropdown_.sample = "4:32  -0:15";
    dropdown_.rowHeight = uiScaled(40);
    dropdown_.maxVisibleRows = 9;
    dropdown_.fixedWidth = uiScaled(460);
    for (auto& option : dropdown_.options) {
      if (option.id == kFromFile) continue;
      option.fontPath = option.id.empty() ? builtIn : option.id;
    }
    rebuildDropdownFilteredIndices();
    refreshDropdownPopoverRect();
  }

  void pickTimerFontFile() {
    // Static, because SDL needs the filter array to outlive the callback --
    // the trap the file-dialog notes warn about.
    static const std::vector<SDL_DialogFileFilter> kTimerFontFilters {
      {"Fonts", "ttf;otf;ttc;otc"},
      {"All files", "*"},
    };
    showOpenFileDialog(kTimerFontFilters, /*allowMany=*/false,
                       [this](std::vector<std::string> picked) {
      if (picked.empty()) return;
      Cue* target = selectedCueMutable();
      if (!target || target->kind != CueKind::Timer) return;
      pushUndoSnapshot();
      target->timer.fontPath = picked.front();
      target->timer.face = TimerFace::Typeface;
      markProjectDirty();
      triggerToast("timer font: " + fs::path(picked.front()).filename().string());
    });
  }

  void cycleTimerFace() {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Timer) return;
    cue->timer.face = cue->timer.face == TimerFace::SevenSegment ? TimerFace::Blocky
                    : cue->timer.face == TimerFace::Blocky        ? TimerFace::Typeface
                                                                  : TimerFace::SevenSegment;
    triggerToast(cue->timer.face == TimerFace::Blocky ? "timer face: blocky"
                 : cue->timer.face == TimerFace::Typeface
                     ? ("timer face: " + (cue->timer.fontPath.empty()
                          ? std::string("typeface (the app's own)")
                          : fs::path(cue->timer.fontPath).filename().string()))
                     : std::string("timer face: 7-segment"));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  void toggleTimerCountUp() {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Timer) return;
    cue->timer.countUpAfterZero = !cue->timer.countUpAfterZero;
    triggerToast(cue->timer.countUpAfterZero ? "overtime: counts up" : "overtime: stops at 0");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  void timerToggleRun() {
    Cue* cue = activeTimerCue();
    if (!cue) { failRemoteCommand("timer: no timer cue"); return; }
    TimerRuntime& rt = timerRuntimeFor(*cue);
    rt.running = !rt.running;
    rt.lastTickMs = SDL_GetTicks();
    triggerToast(rt.running ? "timer running" : "timer held");
    playUiSound(UiSoundEffect::Toggle);
  }

  void timerReset() {
    Cue* cue = activeTimerCue();
    if (!cue) { failRemoteCommand("timer: no timer cue"); return; }
    TimerRuntime& rt = timerRuntimeFor(*cue);
    rt.elapsedSeconds = 0.0;
    rt.lastTickMs = SDL_GetTicks();
    rt.chimedStage = 0;   // re-arm: a restarted talk must chime again
    triggerToast("timer reset");
    playUiSound(UiSoundEffect::Stop);
  }

  // Nudge the clock. Positive adds TIME REMAINING (so it counts elapsed DOWN),
  // which is what an operator means by "+1 minute" -- they are giving the
  // speaker another minute, not aging the clock.
  void timerNudge(double seconds) {
    Cue* cue = activeTimerCue();
    if (!cue) { failRemoteCommand("timer: no timer cue"); return; }
    TimerRuntime& rt = timerRuntimeFor(*cue);
    rt.elapsedSeconds = std::max(0.0, rt.elapsedSeconds - seconds);
    const int mins = static_cast<int>(std::abs(seconds)) / 60;
    triggerToast(std::string(seconds >= 0 ? "+" : "-") +
                 (mins > 0 ? std::to_string(mins) + " min" : std::to_string(static_cast<int>(std::abs(seconds))) + " sec"));
    playUiSound(UiSoundEffect::Navigate);
  }

  // Jump to a specific REMAINING time.
  void timerSetRemaining(double remainingSeconds) {
    Cue* cue = activeTimerCue();
    if (!cue) { failRemoteCommand("timer: no timer cue"); return; }
    TimerRuntime& rt = timerRuntimeFor(*cue);
    rt.elapsedSeconds =
      std::max(0.0, static_cast<double>(cue->timer.durationSeconds) - remainingSeconds);
    rt.lastTickMs = SDL_GetTicks();
    triggerToast("timer set");
    playUiSound(UiSoundEffect::Navigate);
  }

  void toggleSelectedDatamosh() {
    Cue* cue = selectedCueMutable();
    if (!cue) {
      failRemoteCommand("datamosh: select a cue");
      return;
    }
    if (cue->kind != CueKind::Video || cue->path.empty()) {
      failRemoteCommand("datamosh: file-backed video cues only");
      playUiSound(UiSoundEffect::Error);
      return;
    }
    if (cue->datamoshEnabled) {
      cue->datamoshEnabled = false;
      triggerToast("datamosh off");
      playUiSound(UiSoundEffect::Toggle);
      refreshFocusedLiveCueRuntimeIfSelected();  // swaps back to the original
      markProjectDirty();
      return;
    }

    std::error_code ec;
    const bool prepared =
      !cue->moshPath.empty() && fs::exists(fs::path(cue->moshPath), ec);
    cue->datamoshEnabled = true;
    markProjectDirty();

    if (prepared) {
      triggerToast("DATAMOSH on");
      playUiSound(UiSoundEffect::Toggle);
      refreshFocusedLiveCueRuntimeIfSelected();
      return;
    }
    if (datamoshPrepInFlight(cue->path)) {
      triggerToast("datamosh: already preparing");
      return;
    }
    // A long source is minutes of encoding. Say so rather than appear to hang;
    // the operator can watch it in Settings > Encoder.
    const int deckIndex = project_.focusedDeckIndex;
    const int cueIndex = focusedDeck().selectedIndex;
    queueDatamoshPrepForCue(deckIndex, cueIndex);
    triggerToast(cue->duration > 120.0
                   ? "DATAMOSH on - preparing (long clip, watch Encoder tab)"
                   : "DATAMOSH on - preparing...");
    playUiSound(UiSoundEffect::Toggle);
  }
  // DIRECTION. The arrows step forward -> reverse -> bounce. A copy that
  // fits the new direction and trim is used at once; otherwise one is queued
  // and the cue plays forwards until it lands (the row says so).
  void stepSelectedDirection(int delta) {
    Cue* cue = selectedCueMutable();
    if (!cue || !cueDirectionApplies(*cue)) {
      failRemoteCommand("direction: video file cues only");
      return;
    }
    setSelectedDirection(((cue->playDirection + delta) % 3 + 3) % 3);
  }

  void setSelectedDirection(int direction) {
    Cue* cue = selectedCueMutable();
    if (!cue || !cueDirectionApplies(*cue)) return;
    if (cue->playDirection == direction) return;
    cue->playDirection = direction;
    markProjectDirty();
    playUiSound(UiSoundEffect::Toggle);
    ensureDirectionCopy(project_.focusedDeckIndex, focusedDeck().selectedIndex);
    refreshFocusedLiveCueRuntimeIfSelected();
    // THE HEADS-UP: say that a copy is being made, and why, before the
    // operator wonders why the cue still plays forwards.
    if (direction != kCueForward && !directionCopyReady(*cue) && codecFramesStandAlone(cue->videoCodec)) {
      triggerToast(deckboy::core::i18n::format(
                     "{1}: making a lossless copy ({2} frames stand alone), ready in seconds.",
                     {deckboy::core::i18n::translate(direction == kCueBounce ? "bounce" : "reverse"), toUpper(cue->videoCodec)}));
    } else if (direction != kCueForward && !directionCopyReady(*cue)) {
      const std::string codec = cue->videoCodec.empty() ? std::string("this file") : toUpper(cue->videoCodec);
      const double seconds = cueDirectionOut(*cue) - cueDirectionIn(*cue);
      triggerToast(deckboy::core::i18n::format(
                     "{1}: making a copy first ({2} decodes only forwards). It plays forwards until the copy is ready.",
                     {deckboy::core::i18n::translate(direction == kCueBounce ? "bounce" : "reverse"), codec}) +
                     (seconds > 120.0 ? " " + deckboy::core::i18n::translate("A long clip: watch the Encoder tab.") : std::string()),
                   ToastKind::Warning, kToastReadableMs);
    }
  }

  // Queue the copy a cue needs now, if it has none that fits. Called when the
  // direction changes and when the trim moves (a copy is of the trimmed range).
  void ensureDirectionCopy(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    const Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) return;
    const Cue& cue = deck.cues[cueIndex];
    if (cue.playDirection == kCueForward || !cueDirectionApplies(cue)) return;
    if (directionCopyReady(cue) || directionCopyInFlight(cue)) return;
    queueDirectionCopyForCue(deckIndex, cueIndex);
  }

  bool directionCopyReady(const Cue& cue) const {
    if (!cueDirectionCopyFits(cue)) return false;
    std::error_code ec;
    return fs::exists(fs::u8path(cue.directionPath), ec);
  }

  // LIVE UPSCALE (Cue::liveUpscale). What an output found the last time it
  // drew the cue, per playlist: the inspector row and LIVEUPSCALE STATUS read
  // it, so the row says what is happening, not only what was asked for.
  struct LiveUpscaleSeen {
    enum State { None, Upscaling, NotNeeded, NoUpscaler, Effects, NotEightBit, NotOnCard, Failed, TooSlow };
    std::string cueId;
    State state = None;
    double factor = 1.0;
    deckboy::gpu::LiveUpscaleEngine engine = deckboy::gpu::LiveUpscaleEngine::None;
    Uint64 at = 0;
    double gpuMs = 0.0;      // what upscaling costs on the card, ms a frame (0: not measured)
    double frameMs = 0.0;    // the output's frame, for comparison
  };
  std::unordered_map<int, LiveUpscaleSeen> liveUpscaleSeen_;

  void noteLiveUpscale(int deckIndex, const Cue& cue, LiveUpscaleSeen::State state, double factor = 1.0,
                       deckboy::gpu::LiveUpscaleEngine engine = deckboy::gpu::LiveUpscaleEngine::None,
                       double gpuMs = 0.0, double frameMs = 0.0) {
    LiveUpscaleSeen& seen = liveUpscaleSeen_[deckIndex];
    seen.cueId = cue.id;
    seen.state = state;
    seen.factor = factor;
    seen.engine = engine;
    seen.at = SDL_GetTicks();
    seen.gpuMs = gpuMs;
    seen.frameMs = frameMs;
  }

  // What an output last found for this cue; None when no output drew it in
  // the last second and a half (not on air, or no output armed).
  LiveUpscaleSeen liveUpscaleSeenFor(const Cue& cue) const {
    for (const auto& [deck, seen] : liveUpscaleSeen_) {
      (void) deck;
      if (seen.cueId == cue.id && SDL_GetTicks() - seen.at < 1500) return seen;
    }
    return {};
  }

  // The card's upscaler, as the first output with one found it.
  deckboy::gpu::LiveUpscaleReport liveUpscaleReport(bool again) {
    deckboy::gpu::LiveUpscaleReport report;
    report.problem = "no output is open to ask its graphics card";
    for (auto& runtime : outputRuntimes_) {
      if (!runtime.outputRenderer || !ensureGpuEffects(runtime)) continue;
      report = deckboy::gpu::liveUpscaleProbe(runtime.gpuEffects, again);
      if (report.works) break;
    }
    return report;
  }

  void setSelectedLiveUpscale(bool on) {
    Cue* cue = selectedCueMutable();
    if (!cue || !cueDirectionApplies(*cue)) {
      failRemoteCommand("live upscale: video file cues only");
      return;
    }
    if (cue->liveUpscale == on) return;
    cue->liveUpscale = on;
    markProjectDirty();
    playUiSound(UiSoundEffect::Toggle);
    if (!on) return;
    // Switched on by hand: an output that found it too slow measures again.
    for (auto& runtime : outputRuntimes_) {
      for (auto& [deck, off] : runtime.liveUpscaleOff) {
        const auto seen = liveUpscaleSeen_.find(deck);
        if (seen != liveUpscaleSeen_.end() && seen->second.cueId == cue->id) off.take = {};
      }
    }
    // Asked afresh, so a setting turned on since (the NVIDIA app's) counts.
    const deckboy::gpu::LiveUpscaleReport report = liveUpscaleReport(true);
    if (!report.works && !outputRuntimes_.empty()) {
      triggerToast(deckboy::core::i18n::format("Live upscale: {1}", {liveUpscaleProblemText(report)}),
                   ToastKind::Warning, kToastReadableMs);
    }
  }

  // Why the card's upscaler is not working, in the operator's language.
  std::string liveUpscaleProblemText(const deckboy::gpu::LiveUpscaleReport& report) const {
    namespace i18n = deckboy::core::i18n;
    using deckboy::gpu::LiveUpscaleEngine;
#ifndef _WIN32
    (void) report;
    return i18n::translate("not offered on this computer: Deckboy asks NVIDIA and Intel graphics cards on Windows");
#else
    if (report.works) return std::string();
    if (report.engine == LiveUpscaleEngine::None && report.adapter.empty()) {
      return report.problem == "needs the Direct3D 11 renderer"
               ? i18n::translate("needs the Direct3D 11 renderer")
               : i18n::translate("no output is open to ask its graphics card");
    }
    if (report.engine == LiveUpscaleEngine::None) {
      return i18n::translate("this graphics card offers no upscaler Deckboy can ask for (it asks NVIDIA and Intel cards)");
    }
    if (!report.accepted) {
      return i18n::format("the driver refused {1}", {deckboy::gpu::liveUpscaleEngineName(report.engine)});
    }
    if (report.engine == LiveUpscaleEngine::Nvidia) {
      return i18n::translate("the picture did not change: turn on Video Super Resolution in the NVIDIA app "
                             "(System > Video). It needs an RTX graphics card");
    }
    return i18n::translate("the picture did not change: Intel's upscaler needs Xe graphics or later");
#endif
  }

  // The row's value: off, or on and what the output is doing with it.
  std::string cueLiveUpscaleStateText(const Cue& cue) const {
    namespace i18n = deckboy::core::i18n;
    if (!cue.liveUpscale) return i18n::translate("off");
#ifndef _WIN32
    return i18n::translate("on: not offered");   // no upscaler to ask outside Windows (see the manual)
#else
    const LiveUpscaleSeen seen = liveUpscaleSeenFor(cue);
    char factor[16];
    std::snprintf(factor, sizeof(factor), "%.1f", seen.factor);
    switch (seen.state) {
      case LiveUpscaleSeen::Upscaling:
        return i18n::format("on: {1} x{2}", {seen.engine == deckboy::gpu::LiveUpscaleEngine::Nvidia ? "RTX" : "Intel",
                                             factor});
      case LiveUpscaleSeen::NotNeeded: return i18n::translate("on: not needed");
      case LiveUpscaleSeen::NoUpscaler:
        return seen.engine == deckboy::gpu::LiveUpscaleEngine::Nvidia ? i18n::translate("on: see NVIDIA app")
                                                                       : i18n::translate("on: not offered");
      case LiveUpscaleSeen::Effects: return i18n::translate("on: not with effects");
      case LiveUpscaleSeen::NotEightBit: return i18n::translate("on: 8-bit SDR only");
      case LiveUpscaleSeen::NotOnCard: return i18n::translate("on: not offered");
      case LiveUpscaleSeen::Failed: return i18n::translate("on: failed");
      case LiveUpscaleSeen::TooSlow: return i18n::translate("on: too slow here");
      default: return i18n::translate("on");
    }
#endif
  }

  // The row's value: the direction, and while its copy is not ready, what is
  // happening instead.
  std::string cueDirectionStateText(const Cue& cue) const {
    const std::string name = deckboy::core::i18n::translate(cue.playDirection == kCueReverse ? "reverse"
                                             : cue.playDirection == kCueBounce ? "bounce" : "forward");
    if (cue.playDirection == kCueForward || directionCopyReady(cue)) return name;
    for (const auto& job : conversionJobs_) {
      if (job.direction == 0 || job.sourcePath != cue.path || job.directionKey != cueDirectionKey(cue)) continue;
      const double p = job.progress ? job.progress->load() : -1.0;
      if (job.state == ConversionState::Running && p >= 0.0) {
        return deckboy::core::i18n::format("{1}: making {2}%", {name, std::to_string(static_cast<int>(p * 100.0))});
      }
      return deckboy::core::i18n::format("{1}: queued", {name});
    }
    return deckboy::core::i18n::format("{1}: not made", {name});
  }

  // Change which mosh recipe this cue uses. The prepared file was encoded with
  // the OLD recipe, so it is stale the moment the look changes: drop it and
  // re-prepare, otherwise the label would claim EXTREME while the cue kept
  // playing the gentle version -- a control that reads as wired but is not.
  void cycleSelectedDatamoshLook(int delta) {
    Cue* cue = selectedCueMutable();
    if (!cue) {
      failRemoteCommand("datamosh look: select a cue");
      return;
    }
    if (cue->kind != CueKind::Video || cue->path.empty()) {
      failRemoteCommand("datamosh look: file-backed video cues only");
      playUiSound(UiSoundEffect::Error);
      return;
    }
    const int previous = cue->datamoshLook;
    int next = previous + delta;
    while (next < 0) next += kDatamoshLookCount;
    next %= kDatamoshLookCount;
    if (next == previous) return;
    cue->datamoshLook = next;
    cue->moshPath.clear();
    markProjectDirty();
    playUiSound(UiSoundEffect::Toggle);

    if (!cue->datamoshEnabled) {
      // Not on yet, so nothing to re-encode: the new look is simply what the
      // toggle will prepare when it is switched on.
      triggerToast(std::string("datamosh look: ") + moshLookLabelFor(next));
      return;
    }
    // Live cue is now playing the original again until the new prep lands.
    refreshFocusedLiveCueRuntimeIfSelected();
    if (datamoshPrepInFlight(cue->path)) {
      triggerToast(std::string("datamosh look: ") + moshLookLabelFor(next) +
                   " - already preparing");
      return;
    }
    queueDatamoshPrepForCue(project_.focusedDeckIndex, focusedDeck().selectedIndex);
    triggerToast(std::string("datamosh look: ") + moshLookLabelFor(next) +
                 " - re-preparing...");
  }

  void toggleSelectedChromaKey() {
    Cue* cue = firstFocusedSelectedCueMutable([&](const Cue& each) {
      return cueSupportsKeying(&each);
    });
    if (!cue) {
      return;
    }
    setSelectedChromaKeyEnabled(!cue->chromaKeyEnabled);
  }

  void adjustSelectedKeyTolerance(float delta) {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsKeying(&cue)) {
        return;
      }
      cue.chromaKeyTolerance = std::clamp(cue.chromaKeyTolerance + delta, 0.0f, 441.0f);
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void adjustSelectedKeySoftness(float delta) {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsKeying(&cue)) {
        return;
      }
      cue.chromaKeySoftness = std::clamp(cue.chromaKeySoftness + delta, 0.0f, 200.0f);
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void editSelectedKeyColor() {
    openInlineKeyColorEditor();
  }

  void adjustSelectedBrightness(float delta) {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsColorControls(&cue)) {
        return;
      }
      cue.brightness = std::clamp(cue.brightness + delta, 0.0f, 2.0f);
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void adjustSelectedContrast(float delta) {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsColorControls(&cue)) {
        return;
      }
      cue.contrast = std::clamp(cue.contrast + delta, 0.0f, 2.0f);
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void adjustSelectedSaturation(float delta) {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsColorControls(&cue)) {
        return;
      }
      cue.saturation = std::clamp(cue.saturation + delta, 0.0f, 2.0f);
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void adjustSelectedHueShift(float deltaDegrees) {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsColorControls(&cue)) {
        return;
      }
      cue.hueShift = std::clamp(cue.hueShift + deltaDegrees, -180.0f, 180.0f);
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void adjustSelectedScaleX(float delta) {
    bool link = project_.geometryAspectLinked;
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsGeometry(&cue)) {
        return;
      }
      float oldX = cue.outputScaleX;
      cue.outputScaleX = std::clamp(oldX + delta, 0.25f, 4.0f);
      if (link && oldX > 0.0001f) {
        cue.outputScaleY = std::clamp(cue.outputScaleY * (cue.outputScaleX / oldX), 0.25f, 4.0f);
      }
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void adjustSelectedScaleY(float delta) {
    bool link = project_.geometryAspectLinked;
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsGeometry(&cue)) {
        return;
      }
      float oldY = cue.outputScaleY;
      cue.outputScaleY = std::clamp(oldY + delta, 0.25f, 4.0f);
      if (link && oldY > 0.0001f) {
        cue.outputScaleX = std::clamp(cue.outputScaleX * (cue.outputScaleY / oldY), 0.25f, 4.0f);
      }
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void adjustSelectedOffsetX(float delta) {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsGeometry(&cue)) {
        return;
      }
      cue.outputOffsetX += delta;
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void adjustSelectedOffsetY(float delta) {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsGeometry(&cue)) {
        return;
      }
      cue.outputOffsetY += delta;
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void cycleSelectedScaleMode(int direction = 1) {
    Cue* cue = firstFocusedSelectedCueMutable([&](const Cue& each) {
      return cueSupportsGeometry(&each);
    });
    if (!cue) {
      return;
    }
    ScaleMode next = static_cast<ScaleMode>((static_cast<int>(cue->scaleMode) + (direction < 0 ? 3 : 1)) % 4);
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& each, int) {
      if (!cueSupportsGeometry(&each)) {
        return;
      }
      each.scaleMode = next;
      changed = true;
    });
    if (!changed) {
      return;
    }
    markProjectDirty();
  }

  void setSelectedSourceCueRef(const std::string& rawRef) {
    Cue* selected = selectedCueMutable();
    if (!selected || !isSourceCueKind(selected->kind)) {
      return;
    }
    std::string typedRef = trim(rawRef);
    std::string selectedSourceRef = sourceCueRefFromAlias(selected->kind, typedRef);
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!isSourceCueKind(cue.kind)) {
        return;
      }
      std::string sourceRef = sourceCueRefFromAlias(cue.kind, typedRef);
      cue.path = "source://" + sourceCueTokenForKind(cue.kind) + "/" + sourceRef;
      std::string prefix = cueKindLabel(cue.kind) + " · ";
      if (cue.name.empty() || cue.name.rfind(prefix, 0) == 0) {
        cue.name = prefix + sourceRef;
      }
      changed = true;
    });
    if (!changed) {
      return;
    }
    Deck& deck = focusedDeckMutable();
    if (deck.activeIndex >= 0 && deck.activeIndex == deck.selectedIndex) {
      if (MediaEngine* engine = focusedMediaEngine()) {
        bool autoplay = engine->state() == TransportState::Playing;
        Cue& activeCue = deck.cues[deck.activeIndex];
        engine->loadCue(&activeCue, autoplay);
      }
    }
    triggerToast("source: " + sourceCueRefFriendlyLabel(selected->kind, selectedSourceRef));
    markProjectDirty();
  }

  void setSelectedSourceCueKind(CueKind nextKind) {
    Cue* selected = selectedCueMutable();
    if (!selected || !isSourceCueKind(selected->kind) || !isSourceCueKind(nextKind)) {
      return;
    }
    CueKind previousKind = selected->kind;
    if (previousKind == nextKind) {
      return;
    }
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!isSourceCueKind(cue.kind)) {
        return;
      }
      std::string currentRef = sourceCueRefFromCue(cue);
      std::string nextRef = sourceCueRefFromAlias(nextKind,
        currentRef.empty() ? defaultSourceRefForKind(nextKind) : currentRef);
      std::string oldPrefix = cueKindLabel(cue.kind) + " · ";
      cue.kind = nextKind;
      cue.path = "source://" + sourceCueTokenForKind(nextKind) + "/" + nextRef;
      cue.videoCodec = sourceCueTokenForKind(nextKind);
      if (cue.name.empty() || cue.name.rfind(oldPrefix, 0) == 0) {
        cue.name = cueKindLabel(nextKind) + " · " + nextRef;
      }
      changed = true;
    });
    if (!changed) {
      return;
    }
    Deck& deck = focusedDeckMutable();
    if (deck.activeIndex >= 0 && deck.activeIndex == deck.selectedIndex) {
      if (MediaEngine* engine = focusedMediaEngine()) {
        bool autoplay = engine->state() == TransportState::Playing;
        Cue& activeCue = deck.cues[deck.activeIndex];
        engine->loadCue(&activeCue, autoplay);
      }
    }
    triggerToast("source type: " + sourceCueLabelForType(sourceCueTokenForKind(nextKind)));
    markProjectDirty();
  }

  void setSelectedBrowserCueUrl(const std::string& rawUrl) {
    Cue* selected = selectedCueMutable();
    if (!selected || selected->kind != CueKind::Browser) {
      return;
    }
    std::string normalizedUrl = normalizeBrowserUrl(rawUrl);
    if (normalizedUrl.empty()) {
      triggerToast("browser url required");
      return;
    }
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (cue.kind != CueKind::Browser) {
        return;
      }
      cue.path = normalizedUrl;
      if (cue.name.empty() || cue.name == "Browser Cue" || cue.name.rfind("Browser:", 0) == 0) {
        cue.name = browserCueNameForUrl(normalizedUrl);
      }
      changed = true;
    });
    if (!changed) {
      return;
    }

    Deck& deck = focusedDeckMutable();
    bool selectedIsActiveBrowser =
      deck.activeIndex >= 0 &&
      deck.activeIndex == deck.selectedIndex &&
      deck.activeIndex < static_cast<int>(deck.cues.size()) &&
      deck.cues[deck.activeIndex].kind == CueKind::Browser;
    if (selectedIsActiveBrowser) {
      bool shouldAutoplay = false;
      if (const DeckRuntime* runtime = focusedRuntime()) {
        shouldAutoplay = runtime->browserCueLive;
      }
      if (const MediaEngine* engine = focusedMediaEngine()) {
        shouldAutoplay = shouldAutoplay || engine->state() == TransportState::Playing;
      }
      takeSelected(shouldAutoplay);
    }
    triggerToast("browser url updated");
    markProjectDirty();
  }
