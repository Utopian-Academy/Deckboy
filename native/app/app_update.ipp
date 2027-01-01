// Part of class App — included inside the class body in main.cpp.
// Do NOT compile this file separately.
//
// ═══════════════════════════════════════════════════════════════════════════════
// app_update.ipp — Per-Frame Update & Event Processing
// ═══════════════════════════════════════════════════════════════════════════════
//
// The main loop in App::run() calls processEvents() → update() → render()
// every frame. This file implements all three, keeping the run-loop body in
// main.cpp minimal.
//
// ─── processEvents() ────────────────────────────────────────────────────────
//   Drains the SDL event queue in a single pass. Each event type is dispatched
//   to the appropriate handler:
//
//     SDL_EVENT_QUIT / WINDOWEVENT_CLOSE — sets gShouldQuit or closes a secondary
//       window (monitors window, output window). Closing the control window
//       always exits the app immediately with no confirmation trap.
//     SDL_EVENT_DROP_FILE       — gathered per drop; flushDropBatch() imports them.
//     SDL_EVENT_MOUSE_WHEEL     — dropdown scroll, cue inspector scroll, overlay
//                          list scroll, or primary cue list scroll (in that
//                          priority order, based on mouse position hit-test).
//     SDL_EVENT_MOUSE_BUTTON_DOWN — inline text editor → dropdown → right-click
//                          (settings click or context menu) → context menu
//                          click → general mouse-down handler. Monitors
//                          window clicks are handled separately.
//     SDL_EVENT_MOUSE_BUTTON_UP  — resets all drag states: cue drag, trim drag,
//                          timeline scrub (resumes playback if scrubbing
//                          interrupted it), warp corner drag, layout drag.
//     SDL_EVENT_MOUSE_MOTION    — updates mouse position and forwards to
//                          handleMouseMotion().
//     SDL_EVENT_KEY_DOWN        — accepted from the control window always; from
//                          an output window only Escape (the output's own
//                          escalation), a presenter's clicker (PgUp/PgDn,
//                          Left/Right, and B for its blank button) and
//                          Ctrl+Shift+Space (stop every deck), which also
//                          comes through from the Monitors window.
//     SDL_EVENT_TEXT_INPUT      — forwarded to the inline text editor.
//     SDL_DISPLAYEVENT   — updates observed display count and triggers
//                          topology refresh on connect/disconnect.
//
// ─── update() ───────────────────────────────────────────────────────────────
//   Per-frame state tick. Runs every frame regardless of whether events
//   arrived. Major subsystems updated (in order):
//
//     1. Project state: flushDirtyProject(), processRemoteCommands()
//     2. Integration runtimes: NMC sync, NDI trigger bridge, LTC capture
//     3. Async futures: media probe results → cue metadata fill-in,
//        waveform analysis results → cache, VU meter sample cleanup
//     4. Waveform & timeline strip: trigger analysis for selected/active cue
//     5. Splash overlay: auto-dismiss after 2.6 seconds
//     6. Delta time: computed from SDL_GetTicks for animation stepping
//     7. Display topology: polled every 1.2s, refresh on change
//     8. Output recovery: polled every 1s per output
//     9. Timecode follower: ensure state arrays are sized, advance run-mode
//        timecode with freewheel timeout, fire cue triggers if chase+trigger
//        enabled
//    10. Master dimmer: smooth ramp toward target (panic or normal speed),
//        triggers finishClearOutput() when dimmer reaches black during
//        fade-to-clear, completes panic profile when faded or timed out
//    11. Playlist opacity: per-deck smooth ramp toward target with
//        configurable fade time
//    12. Media engines: per-deck engine->update(), pattern cue animation
//        rebuild, PiP overlay runtime sync, auto-advance on cue end
//        (handles goto targets, shuffle, playlist loop, transition-to-next)
//    13. NMC sync output: tickNmcSyncOutput()
//    14. Preview engine: next-cue preview for monitors window (currently
//        disabled behind kShowNextPreviewMonitor flag)
//    15. Status snapshot: updateStatusSnapshot() for OSC feedback
//    16. Texture uploads: control preview frame, monitors captured frames,
//        thumbnail decode result, timeline strip decode result
//
// ─── render() ───────────────────────────────────────────────────────────────
//   Dispatches rendering to all visible windows:
//     • renderControlWindow()  — main UI (see app_render_main.ipp)
//     • renderMonitorsWindow() — multi-output monitor view (see app_overlays.ipp)
//     • ensureOutputRuntimesSynced() — creates/destroys output runtimes to
//       match project_.outputs
//     • renderOutputWindow()   — per-output compositor (see app_render_output.ipp)
// ═══════════════════════════════════════════════════════════════════════════════

  void processEvents() {
    SDL_Event event {};
    Uint64 pumpAt = SDL_GetTicks();
    Uint32 lastType = 0;
    for (;;) {
      if (const Uint64 now = SDL_GetTicks(); now - pumpAt > 40 && lastType != 0) std::cerr << "SLOWEVENT type " << lastType << " took " << now - pumpAt << " at " << now << std::endl;
      pumpAt = SDL_GetTicks();
      const bool any = SDL_PollEvent(&event);
      if (const Uint64 now = SDL_GetTicks(); now - pumpAt > 40) std::cerr << "SLOWPOLL took " << now - pumpAt << " at " << now << " got " << (any ? event.type : 0) << std::endl;
      pumpAt = SDL_GetTicks();
      lastType = any ? event.type : 0;
      if (!any) break;
      // NO INPUT WHILE INSTALL & RESTART RUNS. Nothing was live at the press,
      // and a GO in the two seconds before the window closes would start a cue
      // only to drop it. Releases still pass, so nothing is left held down if
      // the install is called off.
      if (updateInstallStage_ != UpdateInstallStage::None) {
        const Uint32 t = event.type;
        if (t == SDL_EVENT_KEY_DOWN || t == SDL_EVENT_TEXT_INPUT ||
            t == SDL_EVENT_MOUSE_BUTTON_DOWN || t == SDL_EVENT_MOUSE_WHEEL ||
            t == SDL_EVENT_DROP_FILE) {
          continue;
        }
      }
      noteDrawPenEvent(event);   // the pen's pressure, for the Draw source
      if (handleControllerEvent(event)) continue;   // a game controller (app_controllers.ipp)
      if (turntableFinger(event)) continue;         // a second hand on a record (app_turntable.ipp)
      switch (event.type) {
        case SDL_EVENT_QUIT:
          // OS/app close request should quit immediately.
          gShouldQuit.store(true);
          break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
          if (controlWindow_ && event.window.windowID == SDL_GetWindowID(controlWindow_)) {
            mouseInControlWindow_ = false;
          }
          break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
          // SDL3 promotes window events to top-level event types.
          Uint32 closingWindowId = event.window.windowID;
          if (closingWindowId == SDL_GetWindowID(controlWindow_)) {
            // Closing the main window should exit immediately (no hidden confirm trap).
            gShouldQuit.store(true);
            break;
          }
          if (monitorsWindow_ && closingWindowId == SDL_GetWindowID(monitorsWindow_)) {
            setMonitorsVisible(false);
            break;
          }
          if (screensWindow_ && closingWindowId == SDL_GetWindowID(screensWindow_)) {
            setScreensVisible(false);
            break;
          }
          if (auto outputIndex = outputIndexForWindowId(closingWindowId); outputIndex) {
            setFocusedOutputIndex(*outputIndex);
            setFocusedOutputEnabled(false, false);
            break;
          }
          break;
        }
        case SDL_EVENT_DROP_BEGIN:
          dropPositionKnown_ = false;
          dropBatchOpen_ = true;
          break;
        case SDL_EVENT_DROP_COMPLETE:
          dropPositionKnown_ = false;
          dropBatchOpen_ = false;
          flushDropBatch();
          break;
        case SDL_EVENT_DROP_POSITION:
          dropPositionKnown_ = true;
          break;
        case SDL_EVENT_DROP_FILE: {
          // event.drop.data is owned by SDL in SDL3 — valid until the next
          // event poll, never freed by the app.
          //
          // Dropped on a playlist, it goes into THAT playlist. It went into the
          // selected one wherever it landed, so dropping onto the second
          // playlist put the file in the first unless you had clicked the
          // second beforehand.
          //
          // Gathered, not imported: the rest of this drop's files follow as
          // events of their own, and the whole drop is imported at COMPLETE.
          if (!event.drop.data) {
            break;
          }
          if (dropBatch_.empty() &&
              event.drop.windowID == SDL_GetWindowID(controlWindow_)) {
            dropBatchAt_ = dropPointInControlWindow(event.drop.x, event.drop.y);
          }
          dropBatch_.emplace_back(event.drop.data);
          dropBatchLastMs_ = SDL_GetTicks();
          break;
        }
        case SDL_EVENT_MOUSE_WHEEL:
          if (event.wheel.windowID == SDL_GetWindowID(controlWindow_)) {
            handleMouseWheel(static_cast<int>(event.wheel.y));
          } else if (screensWindow_ && event.wheel.windowID == SDL_GetWindowID(screensWindow_)) {
            handleScreensWheel(event.wheel.mouse_x, event.wheel.mouse_y, event.wheel.y);
          }
          break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
          // A click is activity, wherever it lands -- including an output
          // window, whose events are otherwise ignored here. Getting the
          // cursor back must not depend on which window it is over.
          notePointerActivity(event.button.windowID);
          // THE SIDE BUTTONS ARE NOT CLICKS. A mouse's back/forward buttons
          // (X1/X2) fell through to the left-button paths, so resting a thumb on
          // one pressed whatever was under the pointer.
          if (event.button.button == SDL_BUTTON_X1 || event.button.button == SDL_BUTTON_X2) {
            break;
          }
          if (event.button.windowID == SDL_GetWindowID(controlWindow_)) {
            notePress(true, static_cast<int>(event.button.x), static_cast<int>(event.button.y));
            if (handleInlineTextEditorMouseDown(static_cast<int>(event.button.x), static_cast<int>(event.button.y))) {
              break;
            }
            if (handleDropdownMouseDown(static_cast<int>(event.button.x), static_cast<int>(event.button.y))) {
              break;
            }
            if (event.button.button == SDL_BUTTON_RIGHT) {
              if (settingsOpen_) {
                handleSettingsClick(static_cast<int>(event.button.x), static_cast<int>(event.button.y));
              } else {
                handleRightClick(static_cast<int>(event.button.x), static_cast<int>(event.button.y));
              }
            } else {
              if (contextMenuOpen_) {
                handleContextMenuClick(static_cast<int>(event.button.x), static_cast<int>(event.button.y));
              } else {
#ifdef DECKBOY_EXPERIMENTAL_MCP_LOOK_APP
                struct McpPointerScope { bool& flag; explicit McpPointerScope(bool& out, bool value):flag(out){flag=value;} ~McpPointerScope(){flag=false;} };
                McpPointerScope mcpPointer(mcpOwnerPointerEvent_,event.button.button==SDL_BUTTON_LEFT);
#endif
                handleMouseDown(static_cast<int>(event.button.x), static_cast<int>(event.button.y), event.button.button);
              }
            }
          } else if (monitorsWindow_ &&
                     event.button.windowID == SDL_GetWindowID(monitorsWindow_)) {
            handleMonitorsMouseDown(static_cast<int>(event.button.x), static_cast<int>(event.button.y));
          } else if (screensWindow_ && event.button.windowID == SDL_GetWindowID(screensWindow_)) {
            handleScreensMouseDown(static_cast<int>(event.button.x), static_cast<int>(event.button.y));
          } else {
            handleTutorialOutputClick(event.button.windowID);
          }
          break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
          endScreensDrag();   // a drag in the Screens window ends wherever it is let go
          endLayoutPress();   // a held BLACK in a desk layout lets go
          liftFromTurntable(0);   // and so does a hand on a record
          if (event.button.windowID == SDL_GetWindowID(controlWindow_)) {
              notePress(false, static_cast<int>(event.button.x), static_cast<int>(event.button.y));
              if (valueScrubPending_ || valueScrubEngaged_) {
                bool wasPlainClick = valueScrubPending_ && !valueScrubEngaged_;
                valueScrubPending_ = false;
                valueScrubEngaged_ = false;
                if (wasPlainClick && activeValueScrub_.hasClickAction) {
                  // Released inside the dead zone — treat as a click and open
                  // the exact-entry editor, anchored to the value cell.
                  lastInlineEditorAnchorRect_ = activeValueScrub_.rect;
                  dispatchQuickAction(activeValueScrub_.clickAction,
                                      activeValueScrub_.param);
                }
              }
              endPatchScrub();
              endMotionZoneDrag();
              // A cue row let go over the monitor goes into the Surf on air.
              if (drag_.active && drag_.moving && drag_.cueIndex >= 0) {
                surfDropRowOnMonitor(drag_.deckIndex, drag_.cueIndex, static_cast<int>(event.button.x),
                                     static_cast<int>(event.button.y));
              }
              drag_.active = false;
              drag_.cueIndex = -1;
              proSliderDragging_ = -1;
              proScrubDragging_ = false;
              endObjectPadDrag();
              masterFaderDragActive_ = false;
              motionDriverScrubActive_ = false;
              lfoDrawActive_ = false;
              timelineDragActive_ = false;
              cueSettingsScrollDragActive_ = false;
              deckListScrollDragDeck_ = -1;
              vjCrossfaderDragActive_ = false;
              deckOpacityDragIndex_ = -1;
              trimDragMode_ = TrimDragMode::None;
              if (timelineScrubActive_ && scrubWasPlaying_) {
                if (MediaEngine* engine = focusedMediaEngine()) {
                  engine->play();
                }
                scrubWasPlaying_ = false;
              }
              timelineScrubActive_ = false;
              warpDragCorner_ = -1;
              warpDragGridPoint_ = -1;
              endMaskEditorDrag();
              endDrawEditorDrag();
              layoutDragMode_ = LayoutDragMode::None;
              endLayoutSplitDrag();
              endPresenterLayoutDrag();
            }
          break;
        case SDL_EVENT_MOUSE_MOTION:
          // ANY motion, in ANY window, wakes the pointer -- including the
          // output windows, whose motion events are otherwise ignored here.
          // Getting the cursor BACK must never depend on which window it
          // happens to be over.
          notePointerActivity(event.motion.windowID);
          if (event.motion.windowID == SDL_GetWindowID(controlWindow_)) {
            mouseX_ = static_cast<int>(event.motion.x);
            mouseY_ = static_cast<int>(event.motion.y);
            mouseInControlWindow_ = true;
            handleMouseMotion(static_cast<int>(event.motion.x), static_cast<int>(event.motion.y));
          } else if (screensWindow_ && event.motion.windowID == SDL_GetWindowID(screensWindow_)) {
            handleScreensMouseMotion(static_cast<int>(event.motion.x), static_cast<int>(event.motion.y));
          }
          break;
        case SDL_EVENT_KEY_DOWN:
          {
            lastKeyScancode_ = event.key.scancode;   // the About page asks the layout for its letter
            Uint32 controlWindowId = controlWindow_ ? SDL_GetWindowID(controlWindow_) : 0;
            bool fromControlWindow = controlWindowId != 0 && event.key.windowID == controlWindowId;
            bool fromOutputWindow = outputIndexForWindowId(event.key.windowID).has_value();
            // A PRESENTER CLICKER STILL WORKS WHEN AN OUTPUT HAS FOCUS. Opening a
            // full-screen output on the control window's monitor hands it the
            // keyboard, and keys from an output were dropped -- so the clicker
            // went dead the moment the show started. Its two keys are let
            // through; everything else stays control-window only, so a stray
            // key on the projector still cannot fire anything else. A clicker's
            // keys are Page Down / Page Up or Right / Left, and its BLANK button
            // sends B (blackout, a toggle) -- a D'San Perfect Cue's defaults.
            // STOP EVERY DECK comes through from any Deckboy window: an
            // output that took the focus, or the Monitors window. Stopping is
            // the one thing a stray press can never make worse.
            const bool stopAllChord = shortcutIs(event.key.key, event.key.mod, "stop_all");
            const bool fromMonitorsWindow =
              monitorsWindow_ && event.key.windowID == SDL_GetWindowID(monitorsWindow_);
            bool allowFromOutputWindow = fromOutputWindow &&
              (event.key.key == SDLK_ESCAPE || shortcutIs(event.key.key, event.key.mod, "take_next") ||
               shortcutIs(event.key.key, event.key.mod, "take_prev") ||
               shortcutIs(event.key.key, event.key.mod, "blackout") || stopAllChord);
            // ...except while the tour's output has eaten the desk: then
            // any key at all gives it back.
            if (fromOutputWindow && event.key.repeat == 0 && tutorial_.active &&
                tutorial_.deskEatenOutput >= 0) {
              tutorialGiveDeskBack();
            } else if (fromOutputWindow && event.key.key == SDLK_ESCAPE) {
              // Esc ON THE OUTPUT is about the output. Through handleKeyDown,
              // whatever was open on the hidden desk took it first: Settings
              // closed behind a full-screen picture that stayed put.
              if (event.key.repeat == 0) {
                escapeEscalation(event.key.windowID);
              }
            } else if (fromControlWindow || allowFromOutputWindow || (fromMonitorsWindow && stopAllChord)) {
              handleKeyDown(event.key.key, event.key.mod, event.key.windowID, event.key.repeat != 0);
            }
          }
          break;
        case SDL_EVENT_KEY_UP:
          {
            // The app had NO key-up handling at all. Nothing needed it until
            // now: a musical keyboard is the first feature where letting go of
            // a key means something.
            Uint32 controlWindowId = controlWindow_ ? SDL_GetWindowID(controlWindow_) : 0;
            if (controlWindowId != 0 && event.key.windowID == controlWindowId) {
              handleKeyUp(event.key.key);
            }
          }
          break;
        case SDL_EVENT_TEXT_INPUT:
          if (event.text.windowID == SDL_GetWindowID(controlWindow_)) {
            if (codeEditorOpen()) {
              handleCodeEditorTextInput(event.text.text);
            } else {
              handleInlineTextEditorTextInput(event.text.text);
            }
          }
          break;
        case SDL_EVENT_RENDER_DEVICE_RESET:
        case SDL_EVENT_RENDER_DEVICE_LOST:
          noteCardLost(event.type == SDL_EVENT_RENDER_DEVICE_RESET ? "SDL made a new device" : "SDL could not make a new device");
          break;
        case SDL_EVENT_AUDIO_DEVICE_ADDED:
        case SDL_EVENT_AUDIO_DEVICE_REMOVED:
          // A deck pinned to a named interface loses its audio for good when
          // that interface goes away: SDL follows the system default for a
          // stream opened as DEFAULT_PLAYBACK, but a stream opened by id is
          // simply dead, and nothing here was listening. The show carries on
          // with no sound and nothing on screen says so, which is the worst
          // shape a fault can take during a show.
          //
          // Debounced like the display burst below, and for the same reason:
          // a driver emits several of these while it settles, and the device
          // list is half-built partway through.
          audioDeviceRecheckAtMs_ = SDL_GetTicks() + 600;
          break;
        case SDL_EVENT_DISPLAY_ADDED:
        case SDL_EVENT_DISPLAY_REMOVED:
        case SDL_EVENT_DISPLAY_MOVED:
        case SDL_EVENT_DISPLAY_ORIENTATION:
        case SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED:
        case SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED:
        // SDL_EVENT_DISPLAY_USABLE_BOUNDS_CHANGED is deliberately absent: it
        // does not exist in SDL 3.2.x, so naming it here breaks the build
        // against the stable release. The 1.2s fingerprint poll catches that
        // case anyway.
          // Windows fires a burst of these while the driver settles a
          // hot-plug (and reports half-built topology partway through).
          // Debounce to a single pass once the burst stops — acting on each
          // event moves outputs to a display that is about to change again.
          displayTopologyRecheckAtMs_ = SDL_GetTicks() + 600;
          break;
        default:
          break;
      }
    }
    // A backend that sends files without BEGIN/COMPLETE still gets its drop
    // imported, and one whose COMPLETE never arrives is not held forever.
    if (!dropBatch_.empty() &&
        (!dropBatchOpen_ || SDL_GetTicks() - dropBatchLastMs_ > 2000)) {
      dropBatchOpen_ = false;
      flushDropBatch();
    }
  }

  // A GENERATED PICTURE MOVES EVERY TICK: an animated pattern, a timer, a
  // video synth, a tone's card, a mic. The playlist's own cue (update()) and
  // every lane's (serviceLanes: one output's own cue, a group's layers) come
  // through here. Lanes used to miss it: a pattern on one output alone or in a
  // MULTI-OUT group froze the moment its dissolve ended (James 12-12).
  // drawnKey keys the Colour cue's last-drawn colour per engine, so a lane and
  // its playlist showing one cue each redraw on an edit.
  void animateGeneratedPicture(int deckIndex, MediaEngine& engine, const Cue* activeCue, Uint64 now,
                               const std::string& drawnKey, bool sourceRoutes = false) {
    if (activeCue && activeCue->kind == CueKind::Pattern) {
      // Only animated patterns need continuous rebuilds -- and only while
      // the deck has a picture up. STOP darkens a deck and leaves its cue
      // racked; rebuilding here regardless relit a stopped pattern on the
      // very next tick, so STOP on an animated pattern did nothing visible.
      // (a still pattern with a number on an oscillator moves too)
      // A Colour cue holds still, but its colour can be changed on air (the
      // inspector, the picker, FILL): redraw it when the colour differs from
      // the one last drawn. Keyed by cue id, not deck number.
      bool colourChanged = false;
      if (normalizePatternTypeId(activeCue->path) == "colour-fill") {
        const auto& c = activeCue->colourFill;
        auto& drawn = colourFillDrawn_[drawnKey];
        colourChanged = drawn[0] != c.hue || drawn[1] != c.saturation || drawn[2] != c.brightness;
        drawn = {c.hue, c.saturation, c.brightness};
      }
      if ((patternTypeIsAnimated(activeCue->path) || deckboy::params::paramLfosOn(*activeCue) || colourChanged) &&
          engine.hasPictureToShow()) {
        engine.rebuildPatternFrame(*activeCue, static_cast<double>(now) / 1000.0, sourceRoutes);
      }
    }
    // Timer cues redraw every tick from the transport clock. Unlike patterns
    // this runs even while PAUSED: a held clock still has to repaint (the
    // hold marker, and the overtime blink the source app requires to keep
    // flashing when stopped).
    if (activeCue && activeCue->kind == CueKind::Timer) {
      // find, not operator[]: this runs every tick on the render path and
      // operator[] would INSERT, quietly mutating the map from a read.
      auto rtIt = timerRuntimes_.find(activeCue->id);
      const double el = rtIt != timerRuntimes_.end() ? rtIt->second.elapsedSeconds : 0.0;
      const bool run = rtIt != timerRuntimes_.end() && rtIt->second.running;
      engine.rebuildTimerFrame(*activeCue, el, run);
    } else if (activeCue && activeCue->kind == CueKind::VideoSynth) {
      // Free-runs when nothing is playing: a visualiser that shows nothing
      // without audio is useless during setup.
      // SECONDS. animationNow_ is SDL_GetTicks(), i.e. MILLISECONDS, and the
      // generator's parameter is wallSeconds -- passing it raw ran the
      // oscillators a thousand times too fast. At 60fps that is ~16 units of
      // phase per frame, which for sin() is not fast motion but complete
      // aliasing: incoherent noise that changes every frame. It also put the
      // usable speed range around 0.001 while the control floor was 0.01,
      // which is why speed appeared to do nothing. rebuildPatternFrame
      // already divides here; this did not.
      engine.rebuildVideoSynthFrame(*activeCue,
                                     static_cast<double>(animationNow_) / 1000.0,
                                     reactiveAudioLevel_);
    } else if (activeCue && activeCue->kind == CueKind::Mic) {
      engine.setMicDefaultDevice(project_.audioInputDeviceName);
      engine.pumpMic();
      if (engine.micReleaseFinished()) {
        engine.stop(true);
      } else if (engine.state() == TransportState::Playing && engine.micRunning() &&
                 !micFeedbackWarned_ && project_.decks[deckIndex].audioOutputDeviceName.empty()) {
        // ONE WARNING, not a block: a mic into the same room's speakers can
        // howl, and the default device is usually those speakers.
        micFeedbackWarned_ = true;
        triggerToast("mic live on the default speakers - watch for feedback",
                     ToastKind::Warning, kToastReadableMs);
      }
      if (!engine.micError().empty() && !engine.micRunning()) {
        // Reported on the cue's status row; nothing to pump.
      }
    } else if (activeCue && activeCue->kind == CueKind::Tone) {
      // Topped up every tick rather than rendered in one block, so a level
      // or frequency change is heard immediately instead of after the old
      // buffer drains. Only while it PLAYS: this used to run whatever the
      // transport said, so STOP and PAUSE left a tone sounding. And the card
      // only while there is one, as a pattern's: a STOP that darkened the
      // deck was relit by the next tick.
      if (engine.state() == TransportState::Playing) {
        // OSCILLATORS ON THE TONE: a copy with the pitch and level moved,
        // filled only a short way ahead so a hand on a Motion zone is
        // heard at once rather than after a fifth of a second.
        if (activeCue->toneLfo[kToneLfoFreq].on || activeCue->toneLfo[kToneLfoLevel].on) {
          Cue moved = *activeCue;
          moved.tone = modulatedTone(*activeCue);
          engine.pumpToneAudio(moved, 0.06);
        } else {
          engine.pumpToneAudio(*activeCue);
        }
      }
      if (engine.hasPictureToShow()) engine.rebuildToneFrame(*activeCue);
    }
  }

  void update() {
    loopSteps_.begin();
#if defined(DECKBOY_EXPERIMENTAL_PROJECTION_CALIBRATION)
    projectionCalibrationTick();
#endif
    serviceAvSync();   // the A/V SYNC analyser (app_scopes.ipp): cheap when nobody is looking
    // The lava lamp draws in the desk theme's own inks.
    {
      const auto packed = [](SDL_Color c) {
        return (static_cast<std::uint32_t>(c.r) << 16) | (static_cast<std::uint32_t>(c.g) << 8) | c.b;
      };
      deckboy::lava::setInks(packed(pal.deep), packed(pal.mid), packed(pal.light));
    }
    serviceSequences();
    loopSteps_.done("sequences");
    // THE LFO CLOCK FIRST, before anything this frame draws with it. It was
    // sampled half-way down, after the generators had been rebuilt, so a
    // Moire oscillator ran a frame behind an effect oscillator set to match
    // it (Codex audit #8). Both consumers of the LFOs read this one sample, so
    // the preview and the output are always at the same moment of the same
    // oscillator.
    sampleLfoClock();
    vuFocusedDeck_.store(project_.focusedDeckIndex, std::memory_order_relaxed);
    serviceWindowFitScale();
    serviceThemeHue();
    serviceSyncLead();
    serviceDeskFollow();
    loopSteps_.done("desk size");
    serviceTestCardExport();
    serviceMicMeters(SDL_GetTicks());
    serviceHdrAuto(SDL_GetTicks());
    loopSteps_.done("HDR");
    serviceTailnetWatch(SDL_GetTicks());
    loopSteps_.done("network watch");
    serviceMediaToolsCheck();
    loopSteps_.done("tools");
    serviceResume();
    serviceScreensForShow();
    loopSteps_.done("screens");
    syncWebMonitorDirectory();
    loopSteps_.done("web monitor");
    serviceAutoScroll(1.0 / 60.0);
    serviceBusyCritters(1.0 / 60.0);
    refreshNormalizingIds();
    servicePendingTakes();
    loopSteps_.done("waiting takes");
#if defined(DECKBOY_EXPERIMENTAL_BEAT_LOOK_MORPH)
    serviceBeatLookMorph();
#endif
    tickTracker();
    loopSteps_.done("tracker");
    tickLowerThirds();
    loopSteps_.done("lower thirds");
    // An overlay told to go stays on screen until its out-move has run,
    // and this is what finally takes it off. Beside the pending takes
    // for the same reason: something the show asked for earlier that
    // has to happen now.
    serviceLeavingOverlays();
    // Fade cues, ticked beside the pending takes: both are things the show
    // asked for earlier that have to happen now.
    serviceFades();
    // The patch: crosspoint levels go to the engines, and a playlist whose
    // interfaces changed is reopened on the new ones.
    servicePatchRouting();
    serviceObjectGlides();
    loopSteps_.done("fades");
    // TCP network cues answer from their own thread; this is where their
    // answers become toasts.
    drainNetworkResults();
    loopSteps_.done("network results");
    // A watched folder's scan runs on a worker; this is where its findings
    // become cues. Beside the network results for exactly that reason.
    serviceWatchFolders();
    loopSteps_.done("watch folders");
    // The media browser's next folder, parked by the dropdown callback so the
    // click that chose it is finished before the new list opens.
    serviceMediaBrowser();
    loopSteps_.done("media browser");
    // The pointer gets out of the way of the picture after a few still
    // seconds, and comes straight back on any movement.
    servicePointerIdle();
    // DMX fades, and the continuous Art-Net refresh a rig expects.
    serviceDmx();
    // The notes in a MIDI file cue, sent from the cue's own transport
    // position -- so it scrubs, pauses and loops like everything else.
    serviceMidiFileCues();
    serviceSealedCheck();
    loopSteps_.done("show check");
    serviceCarolineSong();
    syncDeckPreviewTextures();
    loopSteps_.done("monitor picture");
    if (engineCueSyncPending_) {
      engineCueSyncPending_ = false;
      syncEngineCueSnapshots();
    }
    // Master volume reaches the audio threads through an atomic on each
    // engine. Synced every tick (cheap store) so no set-path — fader drag,
    // remote MASTERVOL, project load, undo — can miss it.
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      if (MediaEngine* engine = mediaEngineForDeck(deckIndex)) {
        // The master volume, and the crossfader when it mixes sound too, and
        // the deck's EQ (DJ decks, app_dj_mix.ipp).
        engine->setMasterGain(deckSoundGain(deckIndex));
        publishDeckEq(*engine, deckIndex);
        engine->setAudioDelayMs(project_.audioDelayMs);
        // The rate, published the same way and for the same reason: it is a
        // project setting the engine has to act on, and this is the one tick
        // that already carries them across. Changing it takes effect when the
        // deck's device is next opened -- an engine mid-cue keeps the rate it
        // started on, because retuning a running chain would click.
        if (engine->audioRate() != project_.audioSampleRate &&
            engine->state() != TransportState::Playing) {
          engine->setAudioRate(project_.audioSampleRate);
        }
      }
    }
    offerProjectRecovery();
    offerComputerQuestion();
    flushDirtyProject();
    loopSteps_.done("autosave");
    // Advance every timer cue clock. Done once per tick for ALL timers, not
    // only the live one: a timer prepared on another deck keeps counting so it
    // is correct the moment it is taken.
    processScheduledStarts();
    loopSteps_.done("scheduled starts");
    advanceTimerRuntimes(SDL_GetTicks());
    // Once a second is plenty: this only matters after a cue is deleted.
    if ((SDL_GetTicks() / 1000) != lastTimerPruneSec_) {
      lastTimerPruneSec_ = SDL_GetTicks() / 1000;
      pruneTimerRuntimes();
    }
    // The hands on the turntables, and what each has on (app_turntable.ipp).
    serviceTurntables();
    serviceControlRecords();
    loopSteps_.done("turntables");
    // The MIDI map first: a knob's frame of values becomes one command here.
    serviceMidiMap();
    processRemoteCommands();
    loopSteps_.done("commands");
    padWatchdog();
    refreshNmcSyncState();
    refreshNdiTriggerBridgeState();
    refreshLtcCaptureState();
    pumpMidiInput();
    loopSteps_.done("MIDI");
    serviceShowOpeningMarker();
    Uint64 now = SDL_GetTicks();
    // Poll async cue probe futures
    for (auto it = probeFutures_.begin(); it != probeFutures_.end(); ) {
      if (it->future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const int deckIndex = probeDeckIndex(it->deckKey);
        try {
          auto probed = it->future.get();
          if (probed && deckIndex >= 0) {
            Deck& deck = project_.decks[deckIndex];
            for (auto& cue : deck.cues) {
              // A MIDI file cue is never a probe's to change: ffmpeg can read
              // a .mid as audio (importFiles says why).
              if (cue.path == it->path && cue.width == 0 && cue.height == 0 &&
                  cue.kind != CueKind::MidiFile) {
                const bool hadSound = cue.hasAudio && cue.audioEnabled;
                const double hadLength = cue.duration;
                // Update placeholder with probed metadata
                cue.duration = probed->duration;
                cue.width = probed->width;
                cue.height = probed->height;
                cue.fps = probed->fps;
                // A trim given while the file was being read lands on a frame now.
                if (cue.duration > 0.0 && cueSupportsTrimPoints(probed->kind)) {
                  cue.inPointSeconds = snapToCueFrame(cue, cue.inPointSeconds);
                  if (cue.outPointSeconds > 0.0) cue.outPointSeconds = snapToCueFrame(cue, cue.outPointSeconds);
                }
                cue.formatName = probed->formatName;
                cue.videoCodec = probed->videoCodec;
                cue.sourceHasAlpha = probed->sourceHasAlpha;
                cue.audioCodec = probed->audioCodec;
                cue.hasAudio = probed->hasAudio;
                cue.audioChannels = probed->audioChannels;
                cue.audioSampleRate = probed->audioSampleRate;
                cue.audioTrackCount = probed->audioTrackCount;
                cue.audioStreamChannels = probed->audioStreamChannels;
                cue.subtitleTrackCount = probed->subtitleTrackCount;
                // ITS OWN SUBTITLES. The probe finds a file's first subtitle
                // track (media_probe), and this copy left it behind, so a file
                // that carried subtitles came in without them -- not the
                // "found automatically" the changes promised in March.
                if (cue.subtitleStreamId.empty()) cue.subtitleStreamId = probed->subtitleStreamId;
                cue.sizeBytes = probed->sizeBytes;
                cue.kind = probed->kind;
                if (cue.hasAudio && !cue.audioEnabled) {
                  const auto& defs = deck;
                  cue.audioEnabled = defs.playlistDefaultAudioEnabled;
                }
                if (isDefaultStillDurationCueKind(cue.kind) && cue.stillDurationSeconds <= 0.0) {
                  cue.stillDurationSeconds = std::clamp(deck.playlistDefaultStillDurationSeconds, 0.0, 3600.0);
                }
                markProjectDirty();
                // TAKEN BEFORE ITS PROBE ANSWERED. The Sound lesson takes its
                // song the moment it imports it, and so can an operator: the
                // engine started with no sound and no length, so the song
                // played silent and only sounded once it looped, 40 s later.
                // Start it again with what the probe found: a sound cue from
                // the top, since all it has played is silence; anything else
                // from where it is.
                if (MediaEngine* engine = mediaEngineForDeck(deckIndex);
                    engine && engine->activeCue() && engine->activeCue()->id == cue.id &&
                    engine->state() != TransportState::Stopped &&
                    ((!hadSound && cue.hasAudio && cue.audioEnabled) || (hadLength <= 0.0 && cue.duration > 0.0))) {
                  if (cue.kind == CueKind::Audio) {
                    engine->loadCue(&cue, engine->state() == TransportState::Playing);
                  } else {
                    engine->refreshActiveCueRuntime(&cue);
                  }
                }
                askPlayTest(cue, true);   // a heavy-looking clip is tried out, and said to be slow only if it is
                break;
              }
              // Audio metadata repair (old saves): the cue is fully probed
              // except audioChannels/audioSampleRate, which the format
              // predates. Backfill just those so the stereo waveform lane
              // and channel badges light up. No break — repair every cue
              // sharing this path.
              if (cue.path == it->path && cue.hasAudio && cue.audioChannels == 0 &&
                  probed->audioChannels > 0) {
                cue.audioChannels = probed->audioChannels;
                if (cue.audioSampleRate == 0) {
                  cue.audioSampleRate = probed->audioSampleRate;
                }
                markProjectDirty();
              }
            }
          }
          // Errors from a removed playlist (or a previous show) are not
          // evidence that a path in the current show is unreadable.
          if (!probed && deckIndex >= 0) {
            unreadablePaths_.insert(it->path);
            if (probeBatchTotal_ > 1) {
              ++probeBatchUnreadableCount_;
            } else {
              triggerToast("can't read media - CONVERT in inspector");
            }
          }
        } catch (...) {
          if (deckIndex >= 0) {
            if (probeBatchTotal_ > 1) {
              ++probeBatchUnreadableCount_;
            } else {
              triggerToast("media probe failed");
            }
          }
        }
        it = probeFutures_.erase(it);
      } else {
        ++it;
      }
    }
    // A probe just finished may have freed a slot; fill it before the frame
    // ends so a long import keeps moving without waiting on the next one.
    pumpProbeQueue();
    pumpNormalizeQueue();
    loopSteps_.done("media checks");

    // Plugins that have opened, or are taking their time (PluginOpener).
    servicePluginOpener();
    loopSteps_.done("plugins");
    // Poll async media conversion jobs
    for (auto it = conversionJobs_.begin(); it != conversionJobs_.end(); ) {
      if (it->state != ConversionState::Running) {
        ++it;   // still queued behind the concurrency cap
        continue;
      }
      if (it->future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        bool ok = false;
        try { ok = it->future.get(); } catch (...) { ok = false; }
        if (it->held) {
          // Held mid-encode: the worker cancelled and removed its partial file,
          // so park the job back in the queue rather than reporting a failure.
          // It restarts from the top when released - ffmpeg has no resume.
          it->state = ConversionState::Queued;
          if (it->cancel) it->cancel->store(false);
          if (it->progress) it->progress->store(-1.0);
          ++it;
          continue;
        }
        if (it->upscale) {
          // AN UPSCALED COPY: a new cue right after the one it was made from,
          // which keeps its own file. Found by id: the playlist may have
          // moved on meanwhile; a cue deleted since gets nothing.
          bool placed = false;
          if (ok) {
            for (int d = 0; d < static_cast<int>(project_.decks.size()) && !placed; ++d) {
              Deck& deck = project_.decks[d];
              for (int c = 0; c < static_cast<int>(deck.cues.size()); ++c) {
                if (deck.cues[c].id != it->upscaleCueId) continue;
                pushUndoSnapshot();
                Cue copy = deck.cues[c];
                copy.id.clear();   // normalizeProject gives it its own
                copy.name = deckboy::core::i18n::format("{1} (upscaled x{2})",
                    {copy.name.empty() ? fs::path(it->sourcePath).stem().string() : copy.name,
                     std::to_string(it->upscaleInput.scale)});
                copy.path = it->destPath;
                copy.width = 0;
                copy.height = 0;   // probed again below
                copy.moshPath.clear();
                copy.directionPath.clear();
                copy.directionKey.clear();
                deck.cues.insert(deck.cues.begin() + c + 1, copy);
                if (deck.activeIndex > c) deck.activeIndex += 1;
                if (deck.selectedIndex > c) deck.selectedIndex += 1;
                deck.selectedIndices.clear();
                normalizeProject(project_);
                std::string probePath = it->destPath;
                PendingProbe pp;
                pp.deckKey = deck.runtimeKey;
                pp.path = probePath;
                pp.future = std::async(std::launch::async, [probePath]() { return probeCue(fs::path(probePath)); });
                probeFutures_.push_back(std::move(pp));
                placed = true;
                break;
              }
            }
          }
          if (placed) {
            triggerToast(deckboy::core::i18n::translate("upscaled copy ready, after the original"));
            markProjectDirty();
          } else if (!ok && !(it->cancel && it->cancel->load())) {
            triggerToast(deckboy::core::i18n::translate("could not make the upscaled copy"), ToastKind::Warning, kToastReadableMs);
          }
          it = conversionJobs_.erase(it);
          continue;
        }
        if (it->direction != 0) {
          // A DIRECTION COPY: every cue on that file whose direction and trim
          // it was made for takes it; a cue that moved on meanwhile does not.
          bool used = false;
          if (ok && it->deckIndex >= 0 && it->deckIndex < static_cast<int>(project_.decks.size())) {
            const double seconds = deckboy::core::planDirectionBake(it->directionInput).seconds;
            for (auto& cue : project_.decks[it->deckIndex].cues) {
              if (cue.path != it->sourcePath || cueDirectionKey(cue) != it->directionKey) continue;
              cue.directionPath = it->destPath;
              cue.directionKey = it->directionKey;
              cue.directionSeconds = seconds;
              used = true;
            }
          }
          if (used) {
            triggerToast(deckboy::core::i18n::format("{1} ready", {deckboy::core::i18n::translate(it->direction == kCueBounce ? "bounce" : "reverse")}));
            markProjectDirty();
            refreshFocusedLiveCueRuntimeIfSelected();
          } else if (!ok) {
            triggerToast(deckboy::core::i18n::translate("could not make the reversed copy"), ToastKind::Warning, kToastReadableMs);
          }
          it = conversionJobs_.erase(it);
          continue;
        }
        const std::size_t index = static_cast<std::size_t>(it - conversionJobs_.begin());
        finishConversion(index);
        it = conversionJobs_.erase(it);
      } else {
        ++it;
      }
    }
    // A slot may have just freed up - pull the next queued job in - and the
    // encoder's other work: cues waiting to change file, trials, watch folders.
    serviceEncoder();
    loopSteps_.done("encoder");
    // DIRECTION COPIES for the cue being looked at and the one on air: once
    // a cue's direction and trim have held still for 1.5 s with no copy that
    // fits, queue one. A trim being dragged makes one copy where it stops, and
    // a show opened where its copies are missing makes them again.
    {
      auto watch = [&](const Cue* cue, int deckIndex, int cueIndex, std::string& lastKey, Uint64& since) {
        if (!cue || cue->playDirection == kCueForward || !cueDirectionApplies(*cue)) { lastKey.clear(); return; }
        const std::string key = cue->path + "|" + cueDirectionKey(*cue);
        if (key != lastKey) { lastKey = key; since = now; return; }
        if (now - since >= 1500) ensureDirectionCopy(deckIndex, cueIndex);
      };
      watch(selectedCuePtr(), project_.focusedDeckIndex, focusedDeck().selectedIndex, directionWatchSelected_, directionWatchSelectedSince_);
      watch(activeCuePtr(), project_.focusedDeckIndex, focusedDeck().activeIndex, directionWatchActive_, directionWatchActiveSince_);
    }
    // Poll waveform analysis futures
    {
      std::lock_guard<std::mutex> lk(waveformMutex_);
      for (auto it = waveformFutures_.begin(); it != waveformFutures_.end(); ) {
        if (it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
          try {
            // Cache EMPTY results too: "analyzed, no usable audio" is a real
            // answer. Discarding empties meant triggerWaveformAnalysis
            // relaunched ffmpeg every cycle for unanalyzable paths (live
            // sources, corrupt files) — an eternal "LOADING" audio lane and
            // an ffmpeg respawn loop.
            waveformCache_[it->first] = it->second.get();
          } catch (...) {
            waveformCache_[it->first] = WaveformPeaks {};  // failed = no waveform, stop retrying
          }
          it = waveformFutures_.erase(it);
        } else ++it;
      }
    }
    // Subtitle tracks read on a worker (takeSelected): into the cache when done.
    for (auto it = subtitleFutures_.begin(); it != subtitleFutures_.end(); ) {
      if (it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
          subtitleCache_[it->first] = it->second.get();
        } catch (...) {
          subtitleCache_[it->first] = deckboy::core::SubtitleTrack {};   // unreadable: none, and no retry
        }
        it = subtitleFutures_.erase(it);
      } else ++it;
    }
    // Clear VU samples when focused deck is not playing (prevents meter sticking)
    {
      const MediaEngine* engine = mediaEngineForDeck(project_.focusedDeckIndex);
      if (!engine || engine->state() != TransportState::Playing) {
        std::lock_guard<std::mutex> lk(vuSamplesMutex_);
        vuSamples_.clear();
        isfPlaylistSpectrum_.clear();
        lfoPlaylistHistory_.clear();
      }
    }
    // Fold in async media-presence scan results (boot / project open).
    pollMediaPresenceScan();
    loopSteps_.done("media presence");
    // Trigger waveform analysis for selected/active cue. Only file-backed
    // kinds: live sources (camera/window/NDI/SRT) have no finite waveform to
    // analyze — ffmpeg either hangs or fails on their pseudo-paths — and
    // stale hasAudio flags on old saved source cues must not start one.
    auto cueIsWaveformAnalyzable = [](const Cue& cue) {
      return cue.hasAudio &&
             (cue.kind == CueKind::Video || cue.kind == CueKind::Audio);
    };
    {
      const Cue* sel = selectedCuePtr();
      if (sel && cueIsWaveformAnalyzable(*sel)) triggerWaveformAnalysis(resolvedCueFilesystemPathString(*sel, currentProjectFile_));
      const Cue* act = activeCuePtr();
      if (act && act != sel && cueIsWaveformAnalyzable(*act)) triggerWaveformAnalysis(resolvedCueFilesystemPathString(*act, currentProjectFile_));
      const Cue* timelineCue = act ? act : sel;
      bool shouldRequestTimelineStrip = timelineCue && timelineCue->kind == CueKind::Video;
      if (shouldRequestTimelineStrip && timelineCue == sel && timelineCue != act) {
        shouldRequestTimelineStrip = now - selectionChangedAt_ >= 140;
      }
      if (shouldRequestTimelineStrip) {
        requestTimelineStrip(*timelineCue);
      } else if (!timelineCue || timelineCue->kind != CueKind::Video) {
        clearTimelineStrip();
      }
    }
    // Long enough for the full boot-console sequence (~24 lines at 170ms)
    // plus a beat on the final line; Enter/Esc/click still skips instantly.
    if (showSplashOverlay_ && splashStartedAt_ > 0 && now - splashStartedAt_ > 5200) {
      showSplashOverlay_ = false;
    }
    // TESTTHROW: an exception nothing catches, as a real one on the main thread
    // would be, so a check can read what deckboy-crash.log makes of it.
    if (testThrowPending_) {
      testThrowPending_ = false;
      throw std::runtime_error("TESTTHROW: a test exception from the main loop");
    }
    double deltaSeconds = lastUpdateTickMs_ == 0 ? 0.0 : static_cast<double>(now - lastUpdateTickMs_) / 1000.0;
    lastUpdateTickMs_ = now;

    serviceAudioUnderruns(now);
    loopSteps_.done("sound watch");
    // Debounced response to the SDL audio-device-event burst.
    if (audioDeviceRecheckAtMs_ != 0 && now >= audioDeviceRecheckAtMs_) {
      audioDeviceRecheckAtMs_ = 0;
      reconcileDeckAudioDevices();
    }
    // A finished update check, announced on the main thread rather than from
    // the worker that did it.
    {
      std::string announce;
      {
        std::lock_guard<std::mutex> lock(updateMutex_);
        if (updateAnnouncePending_) {
          updateAnnouncePending_ = false;
          announce = updateStatus_;
        }
      }
      if (!announce.empty()) {
        triggerToast("update: " + announce);
      }
    }
    serviceUpdateInstall();
    loopSteps_.done("updates");

    // Backstop poll, for the same reason the display topology has one below:
    // a driver that never emits the events leaves the deck silent forever, and
    // that is not a failure mode worth trusting an event for. Every two
    // seconds, and it does nothing at all unless a deck is on the wrong device.
    if (now - lastAudioDevicePollMs_ >= 2000) {
      lastAudioDevicePollMs_ = now;
      reconcileDeckAudioDevices();
    }
    // The same for a control surface that comes back. Slower, because MIDI
    // refuses an absent port outright rather than sitting on a wrong one, so
    // nothing is misrouted while we wait -- there is just no surface yet.
    loopSteps_.done("sound devices");
    if (now - lastMidiDevicePollMs_ >= 4000) {
      lastMidiDevicePollMs_ = now;
      reconcileMidiInput();
    }

    // Debounced response to the SDL display-event burst.
    loopSteps_.done("MIDI devices");
    if (displayTopologyRecheckAtMs_ != 0 && now >= displayTopologyRecheckAtMs_) {
      displayTopologyRecheckAtMs_ = 0;
      std::vector<std::string> entries = currentDisplaySignatureEntries();
      if (!entries.empty() && entries != displaySignatureEntries_) {
        refreshDisplayTopology(true);
      }
    }
    // Fallback poll for drivers/WMs that never emit the display events, and
    // for changes SDL doesn't classify (a panel swapped for another at the
    // same index). Compares the full topology fingerprint, not just the
    // count — an unplug/replug of a different monitor keeps the count equal.
    if (now - lastDisplayPollMs_ >= 1200) {
      lastDisplayPollMs_ = now;
      std::vector<std::string> entries = currentDisplaySignatureEntries();
      if (!entries.empty() && entries != displaySignatureEntries_) {
        refreshDisplayTopology(true);
      }
    }

    tickPendingOutputDisplayTransitions(now);
    loopSteps_.done("displays");

    if (now - lastOutputRecoveryPollMs_ >= 1000) {
      lastOutputRecoveryPollMs_ = now;
      for (int outputIndex = 0; outputIndex < static_cast<int>(project_.outputs.size()); ++outputIndex) {
        recoverWindowOutputIfNeeded(outputIndex, false);
      }
    }

    ensureTimecodeFollowerStateSize();
    ensureDeckOpacityTargetsSize();
    loopSteps_.done("output recovery");

    // Animate master video dimmer toward target.
    if (std::abs(project_.masterDimmer - masterDimmerTarget_) > 0.001) {
      double dimDuration = panicProfilePending_
        ? std::clamp(project_.panicFadeSeconds, 0.1, 5.0)
        : 0.5;
      double dimSpeed = 1.0 / std::max(0.05, dimDuration);
      double step = dimSpeed * std::max(deltaSeconds, 1.0 / 120.0);
      project_.masterDimmer = std::clamp(
        project_.masterDimmer + std::copysign(std::min(step, std::abs(masterDimmerTarget_ - project_.masterDimmer)), masterDimmerTarget_ - project_.masterDimmer),
        0.0, 1.0);
    }
    if (panicProfilePending_) {
      bool faded = project_.masterDimmer <= 0.05;
      Uint64 timeoutMs = static_cast<Uint64>(
        std::llround(std::clamp(project_.panicFadeSeconds, 0.1, 5.0) * 1000.0 + 150.0));
      bool timeout = panicProfileRequestedAt_ > 0 && (now - panicProfileRequestedAt_) >= timeoutMs;
      if (faded || timeout) {
        panicProfilePending_ = false;
        panicProfileRequestedAt_ = 0;
        executePanicDeckAction(pendingPanicProfileToken_);
      }
    }

    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      Deck& deck = project_.decks[deckIndex];
      float target = deckPlaylistOpacityTarget(deckIndex);
      if (std::fabs(deck.playlistOpacity - target) <= 0.001f) {
        deck.playlistOpacity = target;
        continue;
      }
      double fadeTime = std::max(0.05, deck.playlistFadeSeconds);
      double speed = 1.0 / fadeTime;
      double step = speed * std::max(deltaSeconds, 1.0 / 120.0);
      float delta = static_cast<float>(std::copysign(
        std::min(step, static_cast<double>(std::fabs(deck.playlistOpacity - target))),
        static_cast<double>(target - deck.playlistOpacity)));
      deck.playlistOpacity = std::clamp(deck.playlistOpacity + delta, 0.0f, 1.0f);
    }

    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      Deck& deck = project_.decks[deckIndex];
      double fromTc = deck.timecodeCurrentSeconds;
      if (deck.timecodeDirty) {
        fromTc = deck.timecodeLastSeconds;
      }
      bool shouldRunTimecode = deck.timecodeRunEnabled && deltaSeconds > 0.0;
      if (shouldRunTimecode && deck.timecodeChaseEnabled &&
          deckIndex >= 0 && deckIndex < static_cast<int>(deckTimecodeHasExternal_.size())) {
        if (!deckTimecodeHasExternal_[deckIndex]) {
          shouldRunTimecode = false;
        } else {
          Uint64 lastExternalMs = deckTimecodeLastExternalMs_[deckIndex];
          Uint64 ageMs = now >= lastExternalMs ? (now - lastExternalMs) : 0;
          Uint64 freewheelMs = static_cast<Uint64>(
            std::llround(std::max(0.0, deck.timecodeFreewheelSeconds) * 1000.0));
          if (ageMs > freewheelMs) {
            shouldRunTimecode = false;
          }
        }
      }
      if (shouldRunTimecode) {
        if (deck.timecodeDirty) {
          fromTc = deck.timecodeLastSeconds;
        } else {
          fromTc = deck.timecodeCurrentSeconds;
        }
        deck.timecodeCurrentSeconds = std::max(0.0, deck.timecodeCurrentSeconds + deltaSeconds);
      }

      if (deck.timecodeChaseEnabled && deck.timecodeTriggerEnabled) {
        processTimecodeTriggersForDeck(deckIndex, fromTc, deck.timecodeCurrentSeconds);
      }
      deck.timecodeLastSeconds = deck.timecodeCurrentSeconds;
      deck.timecodeDirty = false;
    }

#if DECKBOY_INPROC_DECODE
    // Output topology changed since last tick — re-point zero-copy decode.
    reconcileDecodeDevices();
    loopSteps_.done("decoders");
#endif
    // Apply any finished loudness-normalize analyses.
    drainNormalizeResults();
    // Who was turned away from the control ports, and the current trust rules.
    reportRefusedControllers();
    serviceLiveCaptions();
    serviceSpokenCountdown();
    serviceMusicTracker();   // the tracker's music mode: nothing unless it is in use
    loopSteps_.done("music");
    serviceTempoDetection();   // a track's tempo, found on a worker (app_dj_tempo.ipp)
    serviceDeskSettings();
    loopSteps_.done("desk settings");
    serviceLanes();   // per-cue output: each lane's engine and tail (app_lanes.ipp)
    loopSteps_.done("lanes");
    serviceRowSnapshots();   // a live source's row picture (app_thumbnails.ipp)
    loopSteps_.done("row pictures");
    // A full-screen output stays over the macOS menu bar whatever has focus;
    // SDL lowers it on every focus change, so it is put back every tick.
    for (auto& runtime : outputRuntimes_) {
      if (!runtime.outputWindow) continue;
      const SDL_WindowFlags flags = SDL_GetWindowFlags(runtime.outputWindow);
      deckboy::platform::keepWindowAboveMenuBar(
        runtime.outputWindow, (flags & SDL_WINDOW_FULLSCREEN) && !(flags & SDL_WINDOW_MINIMIZED) &&
                                !(flags & SDL_WINDOW_HIDDEN));
    }
    collectCaptionJob();
    // Keep the LTC carrier topped up. Cheap when disabled (one bool test), and
    // it must run every tick so the emitted code never develops a gap.
    pumpLtcOutput();
    // Keep the NMOS node in step with the project and drain any IS-05 patches
    // a controller staged since the last tick. Early-outs when NMOS is off.
    syncNmosNode();
    loopSteps_.done("NMOS");

#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
    {
      namespace music = deckboy::experimental::musical;
      music::Source source;
      if (audioInputRunning()) {
        source = {music::Feed::Live, 1, kAudioRate};
      } else if (auto* rt = runtimeForDeck(project_.focusedDeckIndex);
                 rt && rt->mediaEngine && rt->mediaEngine->state() == TransportState::Playing &&
                 music::programMusicalAdmission(deckIsOnAir(project_.focusedDeckIndex),
                                                deckIsHeldOffOutput(project_.focusedDeckIndex))) {
        source = {music::Feed::Playlist, reinterpret_cast<std::uintptr_t>(rt->slot.get()),
                  static_cast<unsigned>(rt->mediaEngine->audioRate())};
      }
      musicalRuntime_.selectChladni(now, source);
    }
#endif
    // Demand is sampled once on the desk, before any audio input is pumped.
    const bool isfSpectrumWanted = deckboy::isf::spectrumHub().begin(now);
    const bool isfSpectrumWasWanted = isfSpectrumCaptureWanted_.exchange(isfSpectrumWanted, std::memory_order_relaxed);
    if (isfSpectrumWasWanted && !isfSpectrumWanted) {
      std::lock_guard<std::mutex> lock(vuSamplesMutex_);
      isfPlaylistSpectrum_.clear();
      isfLiveSpectrum_.clear();
    }
    prepareShowShaders(now);   // what the show's cues need compiled, ahead of their TAKE
    loopSteps_.done("shaders");
    syncOutputTransitionFloors();   // each output's own transition: how long the outgoing picture stays
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      // Advance browser cue Xvfb startup state machine.
      tickBrowserStartup(deckIndex);

      MediaEngine* engine = mediaEngineForDeck(deckIndex);
      if (!engine) {
        continue;
      }
      // Effects on the GPU from the decoded picture, when they can be (see
      // deckEffectsCanStayOnGpu): the decode then stays NV12, zero-copy.
      const bool effectsOnGpu = deckEffectsCanStayOnGpu(deckIndex);
      if (effectsOnGpu != engine->effectsOnGpu()) {
        std::cerr << "gpu-effects: playlist " << (deckIndex + 1) << " effects from the decoded picture "
                  << (effectsOnGpu ? "on" : "off") << std::endl;
      }
      engine->setEffectsOnGpu(effectsOnGpu);
      // An HDR clip decoded on the CPU keeps its highlights for an HDR output.
      engine->setHdrLinearWanted(anyOutputRunsHdr());
      engine->setEveryOutputHdr(everyOutputRunsHdr());
      engine->setShownRate(shownOutputRateHz());
      // A source with a GPU version (Lumia) is made on the card when every
      // live output can draw it there (deckSourcesCanStayOnGpu).
      const bool sourcesOnGpu = deckSourcesCanStayOnGpu(deckIndex);
      if (sourcesOnGpu != engine->sourcesOnGpu()) {
        std::cerr << "gpu-sources: playlist " << (deckIndex + 1) << " sources made on the card "
                  << (sourcesOnGpu ? "on" : "off") << std::endl;
      }
      engine->setSourcesOnGpu(sourcesOnGpu);
      const Uint64 engineT0 = uiProfileEnabled_ ? SDL_GetTicksNS() : 0;
      loopSteps_.done("before the clips");
      engine->update();
      loopSteps_.done("the clip");
      // A playlist's engine that held the frame up, named, under DECKBOY_UI_PROFILE.
      if (uiProfileEnabled_) {
        const double ms = static_cast<double>(SDL_GetTicksNS() - engineT0) / 1e6;
        if (ms > 3.0) {
          std::ostringstream line;
          line << std::fixed << std::setprecision(2) << "engine " << (deckIndex + 1) << " update=" << ms << "ms";
          uiProfileLog(line.str());
        }
      }
      // The cue this deck was playing when the current one was taken, if it
      // is still playing out under the transition (handOffToOutgoingTail).
      serviceOutgoingTail(deckIndex);

      // EVERY transport change goes in the show log, whoever caused it. A
      // channel found sitting paused for two hours left only "stopped
      // drawing" behind; TAKE was the only transport event ever written.
      if (loggedTransport_.size() != project_.decks.size()) {
        loggedTransport_.assign(project_.decks.size(), -1);
      }
      if (const int nowState = static_cast<int>(engine->state());
          nowState != loggedTransport_[static_cast<std::size_t>(deckIndex)]) {
        const bool first = loggedTransport_[static_cast<std::size_t>(deckIndex)] < 0;
        loggedTransport_[static_cast<std::size_t>(deckIndex)] = nowState;
        if (!first) {
          const Cue* cue = activeCuePtr(deckIndex);
          char at[32];
          std::snprintf(at, sizeof(at), "%.1fs", engine->position());
          static const char* const kNames[] = {"stopped", "paused", "playing"};
          showLog("TRANSPORT", "deck" + std::to_string(deckIndex + 1) + " " +
                  kNames[std::clamp(nowState, 0, 2)] + " \"" + (cue ? cue->name : std::string()) +
                  "\" at " + at);
        }
      }

      // Decode watchdog: a wedged in-process decoder reracks the deck dark
      // instead of hanging it mid-show, and the operator gets told. A stall
      // whose file is GONE (drive pulled, share dropped) is reported as lost
      // media and raises the RELINK state, not as a decoder fault.
      // Live input first, then fall back to the programme mix. Input wins
      // because when an operator has plugged a mic in to drive a visualiser,
      // that is plainly what they want it reacting to.
      pumpAudioInput();
      {
        double vu = 0.0;
        {
          std::lock_guard<std::mutex> lock(vuSamplesMutex_);
          for (std::int16_t s : vuSamples_) {
            const double v = std::abs(s / 32768.0);
            if (v > vu) vu = v;
          }
          // The waveform itself, for the generators that draw the sound.
          deckboy::effects::publishProgramWave(vuSamples_.data(), vuSamples_.size() / 2, 2);
        }
        // Same asymmetric ballistics as the input meter.
        playlistLevel_ = (vu > playlistLevel_) ? vu : playlistLevel_ + (vu - playlistLevel_) * 0.08;
      }
      reactiveAudioLevel_ = audioInputRunning() ? audioInputPeak_ : playlistLevel_;
      // The ~ audio shapes' ears: each source's level and three bands, and
      // the live input for a ~ that listens to it.
      serviceLfoAudio();
      serviceAudioPitch();
      // A camera's motion, for the Motion oscillator shapes (app_motion.ipp).
      serviceMotion();
      serviceBugSwat();
      maybeSuggestHapConversion();
      // A CUE THAT SHOULD HAVE SOUND AND GOT NONE SAYS SO.
      //
      // Silence is the one fault an operator cannot see: the cue racks, the
      // clock runs, the waveform is drawn from a peaks file, and nothing on
      // screen is wrong. It used to fail into a bare "run silent" comment.
      if (std::string why = engine->consumeAudioStartFailure(); !why.empty()) {
        noteIncident(deckboy::incident::Kind::AudioStartFailure, deckIndex + 1,
                     project_.decks[deckIndex].activeIndex + 1);
        const std::string msg = "no audio: " + why;
        triggerToast(msg);
        showLog("AUDIO", msg);
      }
      if (engine->consumeDecodeStall()) {
        handleDecodeStall(deckIndex, *engine);
      }
      if (!stalledLoops_.empty()) retryStalledLoop(deckIndex, *engine, now);

      // A still image that produced no frame — unsupported format (e.g. HEIC on
      // an ffmpeg without HEIF support) or a corrupt file. Without this the cue
      // just sat blank with no explanation.
      if (engine->consumeStillDecodeFailure()) {
        noteIncident(deckboy::incident::Kind::StillDecodeFailure, deckIndex + 1,
                     project_.decks[deckIndex].activeIndex + 1);
        const Cue* failedCue = activeCuePtr(deckIndex);
        std::string cueName = failedCue ? failedCue->name : std::string();
        triggerToast(cueName.empty()
          ? "couldn't decode still image — unsupported format or corrupt file"
          : "couldn't decode \"" + cueName + "\" — unsupported format or corrupt file");
      }

      // A window capture that had to drop back to the older screen-grab
      // backend. The picture is there, but on a scaled display it can come
      // through at the wrong size, so say so rather than let it be discovered
      // on the output.
      if (std::string note = engine->consumeSourceCaptureNote(); !note.empty()) {
        renderDiagnosticLog("deck " + std::to_string(deckIndex + 1) + " " + note);
      }
      if (engine->consumeSourceCaptureFallback()) {
        noteIncident(deckboy::incident::Kind::CaptureBackendFallback, deckIndex + 1,
                     project_.decks[deckIndex].activeIndex + 1);
        triggerToast("window capture fell back to screen grab — update ffmpeg for exact window capture");
      }

      // A plugin a cue asked for that this machine has not got. The show still
      // opens, the slot keeps the id and the settings, and it makes no sound
      // -- which on a strange machine is worth being told once by name rather
      // than discovering during the cue.
      if (std::string missing = engine->consumeMissingAudioPlugin(); !missing.empty()) {
        noteIncident(deckboy::incident::Kind::MissingAudioPlugin, deckIndex + 1,
                     project_.decks[deckIndex].activeIndex + 1);
        const std::size_t slash = missing.find_last_of("/\\");
        if (slash != std::string::npos) {
          missing = missing.substr(slash + 1);
        }
        triggerToast("plugin not installed here: " + missing);
      }

      // A plugin that could not keep up. It has taken itself out of the chain
      // rather than click through the PA, and the operator is the only one who
      // can decide what to do about it.
      if (engine->consumeAudioPluginOverrun()) {
        noteIncident(deckboy::incident::Kind::AudioPluginOverrun, deckIndex + 1,
                     project_.decks[deckIndex].activeIndex + 1);
        triggerToast("a plugin overran the audio thread and was bypassed — "
                     "take it out of the chain");
      }

      // Animate pattern cues: rebuild frame every tick using wall-clock time.
      const Cue* activeCue = activeCuePtr(deckIndex);
#if defined(DECKBOY_EXPERIMENTAL_PICKUP_TUBE)
      const auto* pickupStack=activeCue?&activeCue->effects:nullptr;
      if(auto it=effectStateBuffers_.find(deckIndex);it!=effectStateBuffers_.end())deckboy::effects::prunePickupTubeSlots(it->second,pickupStack);
      if(auto it=hdrEffectStateBuffers_.find(deckIndex);it!=hdrEffectStateBuffers_.end())deckboy::effects::prunePickupTubeSlots(it->second,pickupStack);
      if(auto it=previewEffectStateBuffers_.find(deckIndex);it!=previewEffectStateBuffers_.end())deckboy::effects::prunePickupTubeSlots(it->second,pickupStack);
#endif
      animateGeneratedPicture(deckIndex, *engine, activeCue, now, activeCue ? activeCue->id : std::string(),
                              deckIsOnAir(deckIndex)&&!deckIsHeldOffOutput(deckIndex));
      noteAvSyncFrame(deckIndex);   // the A/V SYNC analyser: the moment this playlist's frame goes up (made, or decoded)
      syncPipOverlayRuntimesForDeck(deckIndex, now);
      if (serviceStopFade(deckIndex, *engine)) {
        // STOP is fading it out: its end action does not play.
      } else if (engine->reachedEnd()) {
        Deck& deck = project_.decks[deckIndex];
        bool keepEndedFrameVisible = false;
        if (deck.activeIndex >= 0 && !deck.cues.empty()) {
          const Cue& endedCue = deck.cues[deck.activeIndex];

          // Cue end behavior follows the cue itself: hold = hold, hold off = next.
          //
          // AUTO-FOLLOW is the same advance with a delay in front of it, and it
          // OVERRIDES the end action: a continue is an explicit instruction
          // about the next cue, so it wins over a cue that would otherwise
          // hold. With no continue set this is byte-identical to before, which
          // is what keeps every existing show behaving as it did.
          // A SEQUENCE GROUP (app_groups.ipp): a child goes on to the next
          // child whatever its own end action; after the last, the GROUP's
          // end action, continue, post-wait and transition decide (`rule`),
          // and the next cue is the one after the group.
          const int nextChild = sequenceNextChild(deck, deck.activeIndex);
          const Cue* rule = &endedCue;
          if (nextChild < 0 && !endedCue.groupId.empty()) {
            const int group = groupIndexOf(deck, endedCue.groupId);
            if (group >= 0 && deck.cues[static_cast<std::size_t>(group)].groupMode == "sequence") {
              rule = &deck.cues[static_cast<std::size_t>(group)];
            }
          }
          const bool autoFollow = rule->continueMode == CueContinueMode::AutoFollow;
          bool shouldAdvance = cueAdvancesWhenFinished(*rule) || autoFollow ||
                               (rule == &endedCue && cueAdvancesWhenLoopEnds(endedCue));
          if (nextChild >= 0) shouldAdvance = true;

          // End action GOTO whose cue cannot be found: hold here and say so.
          const bool gotoMissed = nextChild < 0 && cueGoesToTargetAtEnd(*rule) && !gotoTargetIndex(deck, *rule);
          if (gotoMissed) {
            keepEndedFrameVisible = true;
            warnGotoHasNoCue(deckIndex, deck.activeIndex, *rule);
          }

          // Goto target / shuffle / adjacent + missing-media walk — shared
          // with the manual SKIP action (resolveAutoAdvanceIndex).
          int nextIndex = nextChild >= 0 ? nextChild
                        : gotoMissed     ? -1
                                         : resolveAutoAdvanceIndex(deck, *rule, shouldAdvance);

          // A sequence's next child is taken without moving the operator's
          // selection, which TAKE already put after the group.
          const int keepSelected = deck.selectedIndex;
          const std::vector<int> keepSelection = deck.selectedIndices;
          if (nextIndex >= 0) {
            if (deck.selectedIndex != nextIndex) {
              selectOnlyCue(deck, nextIndex);
              if (deckIndex == project_.focusedDeckIndex) {
                onSelectionChanged();
              }
            }
            markProjectDirty();
            if (shouldAdvance && autoFollow && rule->postWaitSeconds > 0.0) {
              // Hold the ended frame while the post-wait runs, so the screen
              // shows the last frame rather than going black between two cues
              // that the operator asked to run together.
              keepEndedFrameVisible = true;
              schedulePendingTake(deckIndex, nextIndex, rule->postWaitSeconds,
                                  rule->transitionToNext, "continue");
            } else if (shouldAdvance) {
              keepEndedFrameVisible = true;
              int previousFocus = project_.focusedDeckIndex;
              project_.focusedDeckIndex = deckIndex;
              // Honor the incoming cue's fadeInSeconds: the per-cue fade ramp
              // is the visible transition on the output path (the legacy
              // crossfade inside MediaEngine::render() is not visible on
              // output — see v0.76.4 / v0.76.7 DEVNOTES).
              const bool transitionToNext = rule->transitionToNext;   // a take may move the list
              takeSelected(true, transitionToNext, false);
              if (nextChild >= 0) markSequenceChildOnAir(deckIndex);
              project_.focusedDeckIndex = previousFocus;
            }
            if (nextChild >= 0 && keepSelected >= 0 && keepSelected < static_cast<int>(deck.cues.size())) {
              deck.selectedIndex = keepSelected;
              deck.selectedIndices = keepSelection;
              if (deckIndex == project_.focusedDeckIndex) onSelectionChanged();
            }
          }
        }
        engine->finalizeReachedEnd(keepEndedFrameVisible);
      }
    }
    // One shared FFT per changed PCM history, outside the audio/VU lock.
    // Existing listening convention: explicit live input wins, otherwise the
    // focused playlist. A quiet/stale source never replays old audio.
    if (isfSpectrumWanted) {
      deckboy::isf::SpectrumPcm pcm;
      const bool live = audioInputRunning();
      const int source = live ? std::numeric_limits<int>::max() : project_.focusedDeckIndex;
      const Uint64 at = SDL_GetTicks();
      if (live) {
        pcm = isfLiveSpectrum_.read(0, at);
      } else {
        std::lock_guard<std::mutex> lock(vuSamplesMutex_);
        pcm = isfPlaylistSpectrum_.read(source, at);
      }
      deckboy::isf::spectrumHub().publish(pcm, source);
    }
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
    musicalRuntime_.poll(SDL_GetTicks());
#endif
    // Auto-follow: reveal the focused deck's live cue in the playlist when it
    // changes (take / auto-advance / shuffle), only if it scrolled off-screen.
    followLiveCueIfChanged();
    loopSteps_.done("live cue");
    tickNmcSyncOutput();
    serviceProPreview();
    loopSteps_.done("preview");
    ++motionDriverFrameCounter_;
    serviceVjLink();
    serviceVjQuantisedTake();
    serviceScoreFeed();
    loopSteps_.done("scores");
    // A and B preview textures, from each deck's own decoded frame.
    //
    // This is the only picture of an individual deck the control window can
    // get: the output tap is the finished COMPOSITE, which in VJ mode is the
    // mix rather than either source. A frame that lives only on the GPU has no
    // pixels to upload and is left showing whatever it last had, rather than
    // paying for a full-raster download twice a frame to fill a thumbnail.
    if (project_.vjModeEnabled && project_.decks.size() > 1) {
      const int deckCount = static_cast<int>(project_.decks.size());
      const int wanted[2] = {std::clamp(project_.vjDeckA, 0, deckCount - 1),
                             std::clamp(project_.vjDeckB, 0, deckCount - 1)};
      for (int side = 0; side < 2; ++side) {
        const DeckRuntime* runtime = runtimeForDeck(wanted[side]);
        const DecodedFrame* frame =
          (runtime && runtime->mediaEngine) ? runtime->mediaEngine->currentFrame() : nullptr;
        // Any pixel format will do: syncFrameTexture picks the SDL format from
        // the frame and handles NV12 as well as RGBA. Insisting on RGBA here
        // left both previews permanently empty, because the decoder hands back
        // NV12 for ordinary video -- the pixels were there all along.
        if (!frame || frame->width <= 0 || frame->height <= 0 ||
            frame->pixels.empty()) {
          continue;
        }
        if (frame->index == vjPreviewFrameIdx_[side]) {
          continue;
        }
        vjPreviewFrameIdx_[side] = frame->index;
        syncFrameTexture(controlRenderer_, vjPreviewTex_[side],
                         vjPreviewTexW_[side], vjPreviewTexH_[side],
                         vjPreviewTexFormat_[side], *frame);
      }
    }
    applyPendingInspectorScroll();
    loopSteps_.done("VJ");
    updateStatusSnapshot();
    loopSteps_.done("status");
    // Update control window preview texture from focused engine's current frame.
    {
      const MediaEngine* eng = focusedMediaEngine();
      const DecodedFrame* frame = eng ? eng->currentFrame() : nullptr;
      bool haveLiveFrame = frame && frame->width > 0 && frame->height > 0;
      // The heightfield for a displacement-mesh cue.
      //
      // From the decoded frame when it has CPU pixels, and from the output
      // tap otherwise. On the zero-copy GPU path frame->pixels is EMPTY --
      // the whole point of that path is that the picture never comes back
      // to the CPU -- so sampling only there left the field empty and the
      // mesh silently fell back to a flat quad on exactly the cues most
      // likely to use it. The tap is the finished composite and is
      // populated on both paths.
      if (haveLiveFrame && !frame->pixels.empty()) {
        updateMeshLumaField(*frame);
      } else if (std::optional<int> meshTapIdx = previewTapOutputIndex();
                 meshTapIdx.has_value()) {
        if (const OutputRuntime* meshTap = runtimeForOutput(*meshTapIdx);
            // The flat picture: a warped tap (warp editor open) is not
            // the cue's heightfield.
            meshTap && !meshTap->previewTapWarped && !meshTap->previewTapPixels.empty() &&
            meshTap->previewTapW > 0 && meshTap->previewTapH > 0) {
          DecodedFrame tapFrame;
          tapFrame.width = meshTap->previewTapW;
          tapFrame.height = meshTap->previewTapH;
          tapFrame.pixels = meshTap->previewTapPixels;
          updateMeshLumaField(tapFrame);
        }
      }

      // Preferred source: the program-monitor tap taken on the output's own
      // render pass (see captureOutputPreviewTap). It is already the finished
      // composite at preview resolution, it arrives once per presented output
      // frame, and it costs no hwframe download — which is what kept the old
      // decoder-frame preview pinned at ~10fps and visibly behind the output.
      //
      // NOT GATED ON THE FOCUSED DECK HAVING A FRAME. The programme is the
      // output's composite, shared by every deck routed into it; it does not
      // stop existing because the deck you clicked is idle, or is a layer of
      // text cues with no decoded picture. Gating it that way made focusing a
      // second deck layered over the first read "NO PROGRAMME" in the
      // multiview while that very output was on air.
      const OutputRuntime* tapRuntime = nullptr;
      {
        if (auto tapIndex = previewTapOutputIndex()) {
          if (*tapIndex >= 0 && *tapIndex < static_cast<int>(outputRuntimes_.size())) {
            const OutputRuntime& candidate = outputRuntimes_[*tapIndex];
            if (candidate.previewTapSerial != 0 && candidate.previewTapW > 0 &&
                candidate.previewTapH > 0 && !candidate.previewTapPixels.empty()) {
              tapRuntime = &candidate;
            }
          }
        }
      }
      if (tapRuntime) {
        if (!controlPreviewIsComposite_) {
          // Source changed shape and pixel format — drop the old texture
          // rather than letting syncTexture write RGBA into an NV12 surface.
          clearControlPreviewTexture();
          controlPreviewIsComposite_ = true;
        }
        if (tapRuntime->previewTapSerial != controlPreviewTapSerial_) {
          controlPreviewTapSerial_ = tapRuntime->previewTapSerial;
          if (syncTexture(controlRenderer_, controlPreviewTex_,
                          controlPreviewTexW_, controlPreviewTexH_,
                          tapRuntime->previewTapW, tapRuntime->previewTapH,
                          tapRuntime->previewTapPixels.data(),
                          tapRuntime->previewTapW * 4)) {
            controlPreviewTexFormat_ = SDL_PIXELFORMAT_RGBA32;
            // Already minified once on the GPU; smooth the monitor's own
            // scaling rather than re-blocking it with nearest.
            SDL_SetTextureScaleMode(controlPreviewTex_, SDL_SCALEMODE_LINEAR);
          }
        }
      } else {
      if (controlPreviewIsComposite_) {
        clearControlPreviewTexture();
        controlPreviewIsComposite_ = false;
      }
#if DECKBOY_INPROC_DECODE
      if (frame && frame->isGpu()) {
        // GPU-resident frame: previewing it on the control renderer needs a
        // CPU download, so throttle to ~10 fps — the preview is a monitor
        // thumbnail, not worth a full-rate GPU readback.
        Uint64 nowMs = SDL_GetTicks();
        if (frame->index != controlPreviewFrameIdx_ &&
            nowMs - controlPreviewGpuLastMs_ >= 100 &&
            deckboy::libav::downloadGpuFrameNV12(*frame, controlPreviewGpuScratch_)) {
          controlPreviewGpuLastMs_ = nowMs;
          frame = &controlPreviewGpuScratch_;
        } else {
          frame = controlPreviewGpuScratch_.pixels.empty() ? nullptr
                                                           : &controlPreviewGpuScratch_;
        }
      }
#endif
      // The same still-cue gate the output has, and the same exception: an
      // effect that advances with time gets nothing to advance ON when the cue
      // decodes one frame and this test never passes again. Kept in step with
      // the output deliberately -- a preview that animates while the programme
      // freezes is worse than both of them freezing.
      const Cue* gateCue = activeCuePtr(project_.focusedDeckIndex);
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
      const bool previewMusicalAdmitted=deckboy::experimental::musical::programMusicalAdmission(
        deckIsOnAir(project_.focusedDeckIndex),deckIsHeldOffOutput(project_.focusedDeckIndex));
      // Even a single decoded still must return to its dry look when held
      // off program, not wait forever for another input frame.
      if(previewMusicalAdmitted!=controlPreviewMusicalAdmitted_){
        controlPreviewMusicalAdmitted_=previewMusicalAdmitted;
        controlPreviewFrameIdx_=static_cast<std::uint64_t>(-1);
      }
#else
      constexpr bool previewMusicalAdmitted=false;
#endif
      // WHETHER to re-run, and WHAT CLOCK to run against, are two questions.
      //
      // Re-running is not restricted by cue kind, because it must match the
      // output, which never was. It got a kind restriction here by mistake and
      // the two then disagreed on a paused CLIP: the output kept evolving and
      // the preview did not. Worse for a stateful effect, whose first call only
      // seeds its memory -- "renders once" becomes "never renders at all",
      // which is exactly how scotopic came out as no change.
      const bool previewStackAnimates =
        gateCue && (deckboy::effects::cueEffectStackAnimates(gateCue->effects) ||
                    deckboy::effects::cueEffectStackHasLfo(gateCue->effects, previewMusicalAdmitted, gateCue->id));
      // The CLOCK is kind-restricted, and stays that way. A still has no frame
      // progression of its own to offer so the app's counter stands in; a video
      // keeps following its source frame, so a given frame of a clip always
      // grades the same way and a recording stays reproducible.
      const bool previewUseFrameCounter =
        previewStackAnimates && gateCue &&
        isDefaultStillDurationCueKind(gateCue->kind);
      if (frame && frame->width > 0 && frame->height > 0 &&
          (frame->index != controlPreviewFrameIdx_ || previewStackAnimates)) {
        controlPreviewFrameIdx_ = frame->index;
        // Run the cue's LOOK on the preview too.
        //
        // This path is the fallback used when no output window is armed, and
        // it uploaded the raw decoded frame -- so with no output up, the
        // preview showed the cue ungraded and with none of its effects, and
        // arming an output made them all appear at once. Reported as "the
        // effects didn't show up in preview until output was activated", which
        // is exactly what it was.
        //
        // The composite tap above already carries the look, because it is
        // sampled from the output's finished picture. This makes the fallback
        // agree with it.
        //
        // It costs a full-raster copy and grade per preview frame, which is why
        // it is gated on the cue actually HAVING a look. It only ever runs with
        // no output armed -- the moment one is, the tap takes over and this
        // path stops being reached at all.
        const Cue* previewCue = activeCuePtr(project_.focusedDeckIndex);
        const bool wantsLook =
          previewCue && frame->format == FramePixelFormat::RGBA32 &&
          !frame->pixels.empty() &&
          (cueHasPixelEffects(*previewCue) ||
           deckboy::effects::cueEffectStackActive(previewCue->effects));
        if (wantsLook) {
          controlPreviewLookFrame_ = *frame;
          applyCueVisualEffectsToPixels(controlPreviewLookFrame_.pixels, *previewCue);
          deckboy::effects::CueEffectContext fxCtx;
          fxCtx.width = controlPreviewLookFrame_.width;
          fxCtx.height = controlPreviewLookFrame_.height;
          fxCtx.frameIndex = previewUseFrameCounter
            ? motionDriverFrameCounter_
            : controlPreviewLookFrame_.index;
          fxCtx.seconds = lfoSeconds_;
          fxCtx.pickupLive=true;fxCtx.pickupOwner=std::hash<std::string>{}(previewCue->id);
          if(previewCue->kind==CueKind::Video){const auto* rt=runtimeForDeck(project_.focusedDeckIndex);if(rt&&rt->mediaEngine)fxCtx.pickupSourceSeconds=rt->mediaEngine->position();}
          // The driver, same as the output composite does it. Without this a
          // motion puppet was the one effect the preview still could not show
          // -- and the driver was never opened at all, so the inspector had
          // nothing to preview or scrub either.
          if (!previewCue->motionDriverPath.empty()) {
            fxCtx.motion =
              advanceMotionDriver(project_.focusedDeckIndex, *previewCue);
          }
          // A SEPARATE buffer from the output's. Sharing one would advance the
          // loop twice on any frame where both ran, and the preview would then
          // disagree with what is going out.
          fxCtx.effectState = previewEffectStateForDeck(
            project_.focusedDeckIndex, previewCue->effects.size());
          // The same binding the output uses, so the monitor and the
          // programme agree about what the cue looks like.
          fxCtx.textMode =
            textModeRendererFor(project_.focusedDeckIndex, *previewCue);
          // The same played sound the output draws with, so audioprint on the
          // monitor shows what the programme is doing.
          std::vector<float>& previewTrace =
            deckAudioTraceScratch(project_.focusedDeckIndex);
          if (const DeckRuntime* traceRuntime = runtimeForDeck(project_.focusedDeckIndex);
              traceRuntime && traceRuntime->mediaEngine &&
              deckboy::effects::cueEffectStackDrawsWithAudio(previewCue->effects)) {
            traceRuntime->mediaEngine->copyRecentProgramAudio(previewTrace);
            fxCtx.audioSamples = previewTrace.empty() ? nullptr : previewTrace.data();
            fxCtx.audioSampleCount = previewTrace.size();
          }
          // The same clock the output used this frame, so the monitor shows the
          // oscillator where the audience sees it.
          std::vector<deckboy::effects::CueEffect> previewModulated;
          // And the same sound for an Audio LFO, for the same reason.
          const DeckRuntime* previewRuntime = runtimeForDeck(project_.focusedDeckIndex);
          const double previewAudio =
            (previewRuntime && previewRuntime->mediaEngine)
              ? previewRuntime->mediaEngine->programAudioLevel01() : 0.0;
          const deckboy::effects::LfoTakeScope onceFrom(previewCue->id);
          const bool previewMoving = deckboy::effects::modulateCueEffectStack(
            previewCue->effects, lfoSeconds_, lfoBeats_, previewModulated,
            previewAudio, previewMusicalAdmitted, previewCue->id);
          deckboy::effects::applyCueEffectStack(
            controlPreviewLookFrame_.pixels,
            previewMoving ? previewModulated : previewCue->effects, fxCtx);
          syncFrameTexture(controlRenderer_, controlPreviewTex_,
                           controlPreviewTexW_, controlPreviewTexH_,
                           controlPreviewTexFormat_, controlPreviewLookFrame_);
        } else {
          syncFrameTexture(controlRenderer_, controlPreviewTex_,
                           controlPreviewTexW_, controlPreviewTexH_,
                           controlPreviewTexFormat_, *frame);
        }
      } else if (!frame) {
        // Clear preview when nothing is loaded
        clearControlPreviewTexture();
#if DECKBOY_INPROC_DECODE
        // Drop the stale GPU-download scratch too, or the next GPU cue could
        // flash the previous cue's frame while the throttle blocks a download.
        controlPreviewGpuScratch_ = DecodedFrame{};
        controlPreviewGpuLastMs_ = 0;
#endif
      }
      }
    }
    // Upload output captured frames to monitors window textures
    if (monitorsRenderer_ && monitorsVisible()) {
      int rCount = static_cast<int>(outputRuntimes_.size());
      if (static_cast<int>(monitorsOutputTextures_.size()) < rCount) {
        monitorsOutputTextures_.resize(rCount, nullptr);
        monitorsOutputTexW_.resize(rCount, 0);
        monitorsOutputTexH_.resize(rCount, 0);
      }
      for (int oi = 0; oi < rCount; ++oi) {
        const auto& cf = outputRuntimes_[oi].latestCapturedFrame;
        if (cf.empty()) continue;
        syncTexture(monitorsRenderer_, monitorsOutputTextures_[oi],
                    monitorsOutputTexW_[oi], monitorsOutputTexH_[oi],
                    cf.width, cf.height,
                    cf.data(), cf.width * 4);
      }
    }
    // Upload thumbnail if one finished decoding
    if (thumbnailPending_.exchange(false)) {
      std::lock_guard<std::mutex> lk(thumbnailMutex_);
      if (pendingThumbnail_) {
        const auto& f = *pendingThumbnail_;
        syncTexture(controlRenderer_, selectedThumbnailTex_,
                    selectedThumbnailTexW_, selectedThumbnailTexH_,
                    f.width, f.height,
                    f.pixels.data(), f.width * 4);
        pendingThumbnail_.reset();
      }
    }
    if (timelineStripPending_.exchange(false)) {
      std::lock_guard<std::mutex> lk(timelineStripMutex_);
      if (pendingTimelineStrip_) {
        const auto& f = *pendingTimelineStrip_;
        syncTexture(controlRenderer_, timelineStripTex_,
                    timelineStripTexW_, timelineStripTexH_,
                    f.width, f.height,
                    f.pixels.data(), f.width * 4);
        timelineStripTexReadyTiles_ = std::clamp(pendingTimelineStripReadyTiles_, 0, kTimelineStripThumbCount);
        pendingTimelineStrip_.reset();
        pendingTimelineStripReadyTiles_ = 0;
      }
    }
    loopSteps_.done("end of update");
  }

  // ── ONE PLAYLIST'S PICTURE PER TICK ───────────────────────────────────
  //
  // Round-robin rather than all of them: a GPU-resident frame has to be
  // downloaded to be shown on the control renderer, and doing that for every
  // deck every frame is the readback cost that used to pin the old preview at
  // 10fps -- multiplied by the number of playlists. One per tick means five
  // playlists cost what one does and each tile refreshes about twelve times a
  // second, which for a thumbnail is indistinguishable from live.
  // A tone's settings with its oscillators applied: pitch in octaves over
  // 20 Hz - 20 kHz, level in dB over -60 - -1 dBFS, each through lfoApply's
  // own rule on that 0-1 range.
  ToneSettings modulatedTone(const Cue& cue) const {
    ToneSettings tone = cue.tone;
    const auto& f = cue.toneLfo[kToneLfoFreq];
    if (f.on) {
      const double lo = std::log2(20.0), hi = std::log2(20000.0);
      const double at = (std::log2(std::clamp(tone.frequencyHz, 20.0, 20000.0)) - lo) / (hi - lo);
      const float out = deckboy::effects::lfoApply(f, static_cast<float>(at), lfoSeconds_, lfoBeats_,
                                                   reactiveAudioLevel_);
      tone.frequencyHz = std::pow(2.0, lo + static_cast<double>(out) * (hi - lo));
    }
    const auto& l = cue.toneLfo[kToneLfoLevel];
    if (l.on) {
      const double at = (std::clamp(tone.levelDbfs, -60.0, -1.0) + 60.0) / 59.0;
      const float out = deckboy::effects::lfoApply(l, static_cast<float>(at), lfoSeconds_, lfoBeats_,
                                                   reactiveAudioLevel_);
      tone.levelDbfs = -60.0 + static_cast<double>(out) * 59.0;
    }
    return tone;
  }

  void syncDeckPreviewTextures() {
    const int deckCount = static_cast<int>(project_.decks.size());
    // The multiview, and the desk layouts that show each playlist's own
    // picture (Console, Rundown, Clip Grid): they said "no picture" on a
    // live deck, because only the multiview asked for these.
    const bool layoutWants = deskLayoutIs("pro-player") || deskLayoutIs("console") || deskLayoutIs("rundown") || deskLayoutIs("clipgrid");
    if ((project_.multiviewMode == 0 && !layoutWants) || deckCount <= 0) {
      return;
    }
    if (static_cast<int>(deckPreviewTex_.size()) != deckCount) {
      // Grown or shrunk with the show. Textures beyond the new end are
      // destroyed rather than leaked -- a removed playlist must not keep a
      // texture alive for the rest of the session.
      for (int i = deckCount; i < static_cast<int>(deckPreviewTex_.size()); ++i) {
        if (deckPreviewTex_[i].tex) {
          SDL_DestroyTexture(deckPreviewTex_[i].tex);
        }
      }
      deckPreviewTex_.resize(deckCount);
    }
    deckPreviewCursor_ = (deckPreviewCursor_ + 1) % deckCount;
    const int deckIndex = deckPreviewCursor_;
    MediaEngine* engine = mediaEngineForDeck(deckIndex);
    if (!engine) {
      return;
    }
    const DecodedFrame* frame = engine->currentFrame();
    if (!frame) {
      // STOP clears the engine's picture. A monitor must clear its cached
      // copy too, rather than claiming the last frame is still on air.
      DeckPreviewTex& slot = deckPreviewTex_[deckIndex];
      if (slot.tex) SDL_DestroyTexture(slot.tex);
      slot = {};
      return;
    }
#if DECKBOY_INPROC_DECODE
    if (frame->isGpu()) {
      DeckPreviewTex& have = deckPreviewTex_[deckIndex];
      // The small picture the clip's own decoder made for the desk: nothing to
      // wait for. (Paused, the frame on screen itself, below.)
      if (frame->deskPicture && engine->state() == TransportState::Playing) {
        if (have.tex && have.frameIdx == frame->deskPicture->index) return;
        if (syncFrameTexture(controlRenderer_, have.tex, have.w, have.h, have.fmt, *frame->deskPicture)) {
          have.frameIdx = frame->deskPicture->index;
          SDL_SetTextureScaleMode(have.tex, SDL_SCALEMODE_LINEAR);
        }
        return;
      }
      // The whole picture off the card, which the main loop waits for: when it
      // is a new one, and no more than five times a second while it plays.
      const Uint64 now = SDL_GetTicks();
      if (have.tex && (have.frameIdx == frame->index ||
                       (engine->state() == TransportState::Playing && now - have.broughtMs < 200))) return;
      have.broughtMs = now;
      // The download scratch is SHARED across decks on purpose: only one deck
      // is converted per tick, so one buffer is all that is ever in flight.
      if (!deckboy::libav::downloadGpuFrameNV12(*frame, controlPreviewGpuScratch_)) {
        return;
      }
      frame = &controlPreviewGpuScratch_;
    }
#endif
    DeckPreviewTex& slot = deckPreviewTex_[deckIndex];
    if (frame->index == slot.frameIdx && slot.tex) {
      return;   // nothing new decoded since this tile was last refreshed
    }
    if (syncFrameTexture(controlRenderer_, slot.tex, slot.w, slot.h, slot.fmt, *frame)) {
      slot.frameIdx = frame->index;
      SDL_SetTextureScaleMode(slot.tex, SDL_SCALEMODE_LINEAR);
    }
  }

  void clearDeckPreviewTextures() {
    for (DeckPreviewTex& slot : deckPreviewTex_) {
      if (slot.tex) {
        SDL_DestroyTexture(slot.tex);
      }
    }
    deckPreviewTex_.clear();
    clearOutputTileTextures();
  }

  // THE PACING WAIT, once a pass, right BEFORE the present of the window
  // whose screen paces the loop -- not at the top of the loop. Waiting first
  // and presenting after the pass's work put each present anywhere from 2 to
  // 15 ms past the vblank: a late one could miss the screen outright, and two
  // neighbours could sit 25 ms apart and count as a miss when neither was.
  // MEASURED on the M4 that way: 37 "missed" in ten seconds, where the same
  // wait in a bare SDL program, right before its present, missed none. Mac
  // only (platform/mac_vblank.hpp); a no-op elsewhere.
  void paceBeforePresent(SDL_Window* window) {
#ifdef __APPLE__
    if (pacedThisPass_ || !window || window != pacingWindow_) return;
    pacedThisPass_ = true;
    deckboy::platform::waitForWindowVblank(window, 34);
#else
    (void) window;
#endif
  }

  // PRESENT WHEN READY (Windows, Direct3D 11), for an output FLIPPED
  // STRAIGHT TO ITS SCREEN. Every renderer keeps one frame in flight, so a
  // present waits until the frame before has been taken, and while it waits
  // the whole loop waits. An output flipped to a 59.94 Hz screen and a desk
  // composed by DWM at 60 then take turns waiting on two clocks, and the
  // output misses a refresh every ~17 s (2026-11-01, the README's known
  // issue). So such an output draws only once its last frame is ON its
  // screen -- the swap chain's frame statistics, which are fresh at every
  // vblank of a flipped window, show its present count -- and otherwise
  // skips the pass; the loop sleeps to its next predicted vblank
  // (waitForReadyOutputs). It no longer waits in its present, and keeps its
  // screen's own clock.
  //
  // NOT FOR A COMPOSED WINDOW (measured on Windy, 2026-12-23, where every
  // output is composed): DWM keeps more frames than the swap chain admits,
  // its statistics go stale for several frames at a time, and no rule tried
  // (the present count, the vblank stamps, DWM's own vblank, the moment a
  // waiting present returns) told when a present would not wait. Each gave
  // the desk 46-50 fps instead of 39 but the output 33-73 missed frames in
  // 40 s instead of 11. A composed window keeps the plain present: every
  // composed window is on DWM's one clock anyway.
  // DECKBOY_PRESENT_WHEN_READY=0 turns it off (the A/B).
  static bool presentWhenReadyOn() {
    static const bool on = [] {
      const char* e = std::getenv("DECKBOY_PRESENT_WHEN_READY");
      return !(e && *e == '0');
    }();
    return on;
  }

  void* outputSwapChainForGate(const OutputRuntime& rt) const {
    if (!rt.outputRenderer || !rt.outputWindow || SDL_GetRenderWindow(rt.outputRenderer) != rt.outputWindow ||
        (SDL_GetWindowFlags(rt.outputWindow) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) != 0) {
      return nullptr;
    }
    return SDL_GetPointerProperty(SDL_GetRendererProperties(rt.outputRenderer),
                                  SDL_PROP_RENDERER_D3D11_SWAPCHAIN_POINTER, nullptr);
  }

  // Whether output `outputIndex` may draw this pass. True whenever the gate
  // does not apply or cannot tell: no swap chain, a composed or unknown
  // presentation mode, no statistics, turned off. The output then presents
  // as it always has.
  bool outputReadyForFrame(int outputIndex) {
#ifdef _WIN32
    if (!presentWhenReadyOn()) return true;
    OutputRuntime* rt = runtimeForOutput(outputIndex);
    if (!rt || !rt->readyGateKnown) return true;
    // Flipped to its screen: overlay or no composition at all (1, 2). Composed
    // (0), a composition failure (3) and unknown (-1) keep the plain present.
    const int mode = rt->presentPath.dxgiMode;
    if (mode != 1 && mode != 2) return true;
    void* swapChain = outputSwapChainForGate(*rt);
    if (!swapChain) return true;
    const deckboy::platform::PresentStats stats = deckboy::platform::queryPresentStats(swapChain);
    if (!stats.valid) return true;
    // Its last frame is on the screen: the present count shown has reached
    // the number of its last present.
    if (static_cast<std::int32_t>(stats.presentCount - rt->readyGatePresentNumber) >= 0) return true;
    // Never starve an output: a present every 50 ms whatever the statistics say.
    if (SDL_GetTicksNS() - rt->readyGatePresentNs > 50000000ULL) return true;
    // Look again just after its next vblank, from the swap chain's stamp.
    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
    const double hz = rt->presentTargetHz > 1.0 ? rt->presentTargetHz : 60.0;
    const double period = freq / hz;
    const std::int64_t nowQpc = static_cast<std::int64_t>(SDL_GetPerformanceCounter());
    std::int64_t wake = nowQpc + static_cast<std::int64_t>(freq * 0.001);
    if (stats.syncQpcTime > 0 && stats.syncQpcTime <= nowQpc) {
      const double since = static_cast<double>(nowQpc - stats.syncQpcTime);
      wake = stats.syncQpcTime + static_cast<std::int64_t>((std::floor(since / period) + 1.0) * period + freq * 0.0005);
    }
    rt->readyGateWakeQpc = wake;
    ++rt->readyGateSkips;
    return false;
#else
    (void) outputIndex;
    return true;
#endif
  }

  // After an output's present: the number of that present, which the screen's
  // present count must reach before the next.
  void noteOutputPresentForGate(OutputRuntime& rt) {
#ifdef _WIN32
    rt.readyGateKnown = false;
    rt.readyGateWakeQpc = 0;
    if (!presentWhenReadyOn()) return;
    void* swapChain = outputSwapChainForGate(rt);
    if (!swapChain) return;
    const deckboy::platform::PresentStats stats = deckboy::platform::queryPresentStats(swapChain);
    if (stats.lastPresentCount == 0) return;
    rt.readyGateKnown = true;
    rt.readyGatePresentNumber = stats.lastPresentCount;
    rt.readyGatePresentNs = SDL_GetTicksNS();
#else
    (void) rt;
#endif
  }

  // The loop's sleep when an output skipped its pass: to the earliest time a
  // skipped output should be looked at again, at most 20 ms. Nothing waits
  // when every output drew (a present that blocked has done the waiting).
  void waitForReadyOutputs(bool anySkipped) {
#ifdef _WIN32
    if (!anySkipped) return;
    std::int64_t wake = 0;
    for (const OutputRuntime& rt : outputRuntimes_) {
      if (rt.readyGateWakeQpc != 0 && (wake == 0 || rt.readyGateWakeQpc < wake)) wake = rt.readyGateWakeQpc;
    }
    if (wake == 0) return;
    const std::int64_t nowQpc = static_cast<std::int64_t>(SDL_GetPerformanceCounter());
    if (wake <= nowQpc) return;
    const double ns = static_cast<double>(wake - nowQpc) * 1.0e9 / static_cast<double>(SDL_GetPerformanceFrequency());
    SDL_DelayPrecise(static_cast<Uint64>(std::min(ns, 20.0e6)));
#else
    (void) anySkipped;
#endif
  }

  // The first output window that is up paces the loop, else the desk.
  void choosePacingWindow() {
    pacedThisPass_ = false;
    pacingWindow_ = controlWindow_;
#ifdef __APPLE__
    for (std::size_t i = 0; i < project_.outputs.size() && i < outputRuntimes_.size(); ++i) {
      const OutputRuntime& runtime = outputRuntimes_[i];
      if (project_.outputs[i].enabled && runtime.outputWindow && runtime.outputRenderer &&
          SDL_GetRenderWindow(runtime.outputRenderer) == runtime.outputWindow &&
          (SDL_GetWindowFlags(runtime.outputWindow) & SDL_WINDOW_HIDDEN) == 0) {
        pacingWindow_ = runtime.outputWindow;
        break;
      }
    }
#endif
  }

  void render() {
    animationNow_ = SDL_GetTicks();
    choosePacingWindow();
    tracePassStart();

    // ── Decouple the UI from the programme clock ───────────────────────────
    // The control window and the programme output were BOTH presenting with
    // vsync, so every pass through this loop waited on two vblanks: 30fps on a
    // 60Hz display, whatever the machine was capable of. Capture happens inside
    // this loop, so that was a hard ceiling on the recording rate -- 50 and
    // 59.94 were unreachable by construction, and no amount of encoder or
    // readback work could have fixed it. MEASURED: the loop sat at 30-34fps
    // with the readback costing 0.01ms.
    //
    // While anything is being recorded or streamed, the UI gives up its vsync
    // lock and is capped to 60Hz by the clock instead. The PROGRAMME output
    // keeps its vsync -- a torn programme is never acceptable -- so the loop is
    // now gated by one vblank rather than two.
    //
    // The same is true of an output WINDOW on another screen (2026-10-22):
    // the programme's own vsync paces the loop and the desk, capped to 60 by
    // the clock below, never makes the programme wait for the desk's screen.
    // The desk does not tear for it: Windows and macOS compose windows.
    const bool egressActive = anyOutputEgressActive();
    const int wantControlVsync = (egressActive || anyOutputWindowPresenting()) ? 0 : 1;
    if (wantControlVsync != controlVsyncApplied_) {
      SDL_SetRenderVSync(controlRenderer_, wantControlVsync);
      controlVsyncApplied_ = wantControlVsync;
    }
    // With vsync off the UI would otherwise redraw at whatever the loop runs
    // at, which is pure waste: nothing in this interface benefits from more
    // than 60 redraws a second.
    bool drawControl = true;
    if (!wantControlVsync) {
      // Where the processor draws, every desk drawn is a part of a picture not
      // recorded: fifteen a second while a take or a stream runs, thirty under
      // the operator's hand.
      const Uint64 kControlFrameMs = !(processorDraws_ && egressActive && !std::getenv("DECKBOY_TEST_NO_DESK")) ? 16
                                   : lastPointerMoveMs_ != 0 && SDL_GetTicks() - lastPointerMoveMs_ < 1000 ? 33 : 66;
      if (animationNow_ - lastControlDrawMs_ < kControlFrameMs) {
        drawControl = false;
      } else {
        lastControlDrawMs_ = animationNow_;
      }
    }
    if (drawControl) {
      const Uint64 deskT0 = SDL_GetTicksNS();
      drawWatch_.mark("the desk");
      loopSteps_.begin();
      renderControlWindow();
      loopSteps_.done("the desk");
      drawWatch_.mark("the Monitors window");
      renderMonitorsWindow();
      renderScreensWindow();
      loopSteps_.done("the Monitors window");
      drawWatch_.clear();
      loopDeskNs_ += SDL_GetTicksNS() - deskT0;
    }

    ensureOutputRuntimesSynced();

    // THE MONITOR WITH EVERY OUTPUT OFF. The monitor is the programme, taken
    // from an output's finished composite -- but only while that output is
    // on, and a lesson, a show being built, or anyone checking a cue before
    // the doors open has every output off. The monitor then drew only the
    // focused playlist, on the CPU: a Lower Third over the weather map showed
    // as a Lower Third over nothing, and its look cost 7-10 ms of the desk's
    // frame at p95 (2026-11-14). Now the output's own compositor still runs,
    // small and with nothing sent anywhere, and the monitor is taken from it.
    const int monitorOnly = drawControl ? monitorOnlyOutputIndex() : monitorOnlyOutput_;
    monitorOnlyOutput_ = monitorOnly;
    if (monitorOnly != monitorOnlyLogged_) {
      monitorOnlyLogged_ = monitorOnly;
      std::cerr << "monitor: " << (monitorOnly >= 0 ? "drawn by output " + std::to_string(monitorOnly + 1) +
                                                        "'s compositor (the output is off)"
                                                    : std::string("from an output that is on, or the playlist alone"))
                << std::endl;
    }
    bool anyOutputWaiting = false;
    for (int outputIndex = 0; outputIndex < static_cast<int>(project_.outputs.size()); ++outputIndex) {
      if (!project_.outputs[outputIndex].enabled) {
        // Disabling an output must also stop its EGRESS, not just black its
        // window — this is the path STOP RECORDING takes.
        stopEgressForDisabledOutput(outputIndex);
        clearDisabledOutputWindow(outputIndex);
        if (OutputRuntime* off = runtimeForOutput(outputIndex)) outputNotShowing(*off);
        if (OutputRuntime* off = runtimeForOutput(outputIndex); off && off->fillsScreen) serviceOutputOnTop(outputIndex, *off);
        if (outputIndex == monitorOnly) {
          renderOutputWindow(outputIndex, /*monitorOnly=*/true);
        } else if (OutputRuntime* idle = runtimeForOutput(outputIndex); idle && idle->previewTapSerial != 0) {
          releaseOutputPreviewTap(*idle);
        }
        continue;
      }
      // NO SCREEN: no display's refresh to pace it, so it is paced by its own
      // rate. It draws (and sends) only when its next frame is due, and the
      // due time steps by exactly one period, so 59.94 is 59.94 on average
      // whatever the desk ticks at (it must tick at least as fast). A few ms
      // early counts as due, or a desk ticking at the same rate would miss
      // every other frame on jitter. Before this, a windowless output sent
      // NDI at the desk's tick (46-52/s measured) while declaring 30.
      if (project_.outputs[outputIndex].noScreen &&
          normalizeOutputType(project_.outputs[outputIndex].outputType) != "stream") {
        if (OutputRuntime* rt = runtimeForOutput(outputIndex)) {
          const Uint64 now = SDL_GetTicksNS();
          const Uint64 period = static_cast<Uint64>(1.0e9 / noScreenRateHz(outputIndex));
          constexpr Uint64 kEarlyNs = 4000000;
          if (rt->noScreenDueNs != 0 && now + kEarlyNs < rt->noScreenDueNs) continue;
          rt->noScreenDueNs = (rt->noScreenDueNs == 0 || now > rt->noScreenDueNs + period)
            ? now + period            // first frame, or fell a frame behind: start again from now
            : rt->noScreenDueNs + period;
          ++rt->noScreenFramesDrawn;
        }
      }
      // PRESENT WHEN READY: a window whose last frame is not on its screen yet
      // sits this pass out instead of blocking the loop in its present.
      if (!outputReadyForFrame(outputIndex)) {
        anyOutputWaiting = true;
        continue;
      }
      drawWatch_.mark("an output");
      drawWedgeForTest();
      renderOutputWindow(outputIndex);
      drawWatch_.clear();
    }
    waitForReadyOutputs(anyOutputWaiting);

    renderDisplayIdentify();
    // A pass in which the pacing window drew nothing (the desk skipping a
    // frame under its 60 Hz cap, with no output window up) still waits.
    paceBeforePresent(pacingWindow_);
  }
