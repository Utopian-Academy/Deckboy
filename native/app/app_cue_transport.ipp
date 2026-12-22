// ============================================================================
// app_cue_transport.ipp — Cue playback transport operations.
//
// Implements the core transport controls for cue playback:
//
//   triggerButton()      — dispatches UI button presses (IMPORT, TAKE, STOP, etc.)
//   goNextCue()          — advance to the next cue and start playback
//   jumpSelectedCue()    — TAKE: load and play the selected cue immediately
//   stopTransport()      — stop all playback with optional fade-out
//   rerackTransport()    — rewind to the beginning of the current cue
//   clearOutput()        — stop playback and clear the output to black
//   playTransport()      — start/resume playback of the active cue
//   pauseTransport()     — pause playback at the current position
//   togglePlayPause()    — toggle between play and pause states
//   fadeOutAndStop()     — fade audio and/or video, then stop
//
// Also handles:
//   - Auto-advance: chain cues with configurable end actions
//   - Crossfade transitions between cues
//   - Still timer management for image/pattern cues
//   - In/out point trimming for seek operations
//   - NMC sync transport broadcasting
//
// Three parts live in their own files and are included at the place their
// code used to stand:
//   app_control_cues.ipp — MIDI, timecode, script, DMX, network cues, the
//                          matrix, MIDI files, presets, lower thirds
//   app_cue_triggers.ipp — triggers, timecode chase, integration events
//   app_cue_settings.ipp — the selected cue's setters
//
// Part of class App — included inside the class body in main.cpp.
// Do NOT compile this file separately.
// ============================================================================

  // Dispatch a UI button press by its label string.
  // Maps button labels to transport and management operations.
  void triggerButton(const std::string& label) {
    if (label == "IMPORT") {
      importWithPicker();
    } else if (label == "BROWSER") {
      addBrowserCueFromPrompt();
    } else if (label == "SOURCE") {
      openSourceTypeMenu();
    } else if (label == "PATTERN") {
      addKawaiiPatternCue();
    } else if (label == "TAKE") {
      operatorTake();
    } else if (label == "TAKE ALL") {
      takeAllDecks(true);
    } else if (label == "RERACK") {
      rerackTransport();
    } else if (label == "STOP") {
      stopTransport();
    } else if (label == "CLEAR") {
      // Stops every deck and disarms the outputs, and sits beside BLACK: while
      // live it takes a second press, the same as the C key.
      if (confirmLiveKey(SDLK_C, "press CLEAR again to stop everything and clear the output")) {
        clearOutput();
      }
    } else if (label == "BLACK" || label == "BLACKOUT") {   // old label still accepted
      // Instant and reversible: kills the picture without touching playback,
      // so the show keeps running underneath and one press brings it back.
      const bool dark = masterDimmerTarget_ < 0.5;
      masterDimmerTarget_ = dark ? 1.0 : 0.0;
      triggerToast(dark ? "blackout off" : "BLACKOUT");
      playUiSound(dark ? UiSoundEffect::Toggle : UiSoundEffect::Clear);
    } else if (label == "RECORD") {
      toggleRecording();
    } else if (label == "DASH" || label == "DASHBOARD") {
      // IT HAD NO DOOR. The dashboard could only be opened with Ctrl+D, so an
      // operator who has not read the shortcuts page has no way to know it
      // exists at all -- and no way in if they cannot reach the keyboard,
      // which on a touch panel is most of them.
      if (showStartupDialog_ || showSplashOverlay_) {
        triggerToast("choose a show first");
        return;
      }
      dashboardOverlayOpen_ = !dashboardOverlayOpen_;
    } else if (label == "MENU" || label == "SETUP" || label == "SETTINGS") {   // old labels still accepted
      settingsOpen_ = true;
      // SYSTEM, which is what the tab strip starts on and what the field
      // defaults to. This forced tab 3 (Video Outputs), so the button always
      // opened on the fourth tab regardless of what the operator last used or
      // what they pressed the button to do.
      settingsTab_ = 0;
      uiWatchdogPopupEvent("settings_modal", true);
    }
  }

  // Resolve where a deck's playback naturally goes after activeCue: goto
  // target first, then shuffle (when advancing), then the adjacent playable
  // cue; finally a bounded walk past missing-media cues so one dead drive
  // doesn't stop the show. Shared by end-of-cue auto-advance and manual SKIP.
  int resolveAutoAdvanceIndex(Deck& deck, const Cue& activeCue, bool shouldAdvance) {
    int nextIndex = -1;
    if (!trim(activeCue.gotoTarget).empty()) {
      if (auto resolved = cueIndexByTokenInOverlayRole(deck, activeCue.gotoTarget, false); resolved) {
        if (!cueIsOverlayOnly(deck.cues[*resolved])) {
          nextIndex = *resolved;
        }
      }
    }
    if (nextIndex < 0) {
      auto playableIndices = cueIndicesForOverlayRole(deck, false);
      // A heading is never shuffled to (cueIsSeparator).
      playableIndices.erase(std::remove_if(playableIndices.begin(), playableIndices.end(),
                                           [&deck](int i) { return cueIsSeparator(deck.cues[static_cast<std::size_t>(i)]); }),
                            playableIndices.end());
      if (deck.shuffle && shouldAdvance && !playableIndices.empty()) {
        std::vector<int> shuffleChoices;
        shuffleChoices.reserve(playableIndices.size());
        for (int cueIndex : playableIndices) {
          if (cueIndex != deck.activeIndex) {
            shuffleChoices.push_back(cueIndex);
          }
        }
        if (!shuffleChoices.empty()) {
          std::uniform_int_distribution<std::size_t> pick(0, shuffleChoices.size() - 1);
          nextIndex = shuffleChoices[pick(shuffleRng_)];
        } else if (deck.playlistLoop && playableIndices.size() == 1) {
          nextIndex = playableIndices.front();
        }
      } else {
        // From the last cue taken on any output (runningOrderIndex: a lane's).
        nextIndex = adjacentCueIndexForOverlayRole(deck, runningOrderIndex(deck), 1, false, deck.playlistLoop);
      }
    }
    if (nextIndex >= 0 && shouldAdvance) {
      int hops = 0;
      const int hopLimit = static_cast<int>(deck.cues.size());
      while (nextIndex >= 0 && hops < hopLimit &&
             !cueMediaAvailableForTake(deck.cues[nextIndex])) {
        triggerToast("skipped missing: " + deck.cues[nextIndex].name);
        int following = adjacentCueIndexForOverlayRole(deck, nextIndex, 1, false, deck.playlistLoop);
        nextIndex = (following == nextIndex) ? -1 : following;
        ++hops;
      }
    }
    return nextIndex;
  }

  // Manual SKIP: jump the focused deck to whatever it would naturally play
  // next (honors goto targets, shuffle, playlist loop, and the missing-media
  // walk) without waiting for the current cue to end. "." key / SKIP button /
  // remote SKIP.
  // asTake: the presenter clicker's Page Down. It takes the next cue the way
  // TAKE does, WITH the deck's transition -- a clicker is how a presenter runs
  // the show, not a quick skip. "." and the remote SKIP keep the cut.
  void skipToNextCue(bool asTake = false) {
    int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    Deck& deck = project_.decks[deckIndex];
    if (deck.cues.empty()) {
      triggerToast("skip: playlist is empty");
      return;
    }
    // THE CLICKER SPENDS THE BUILDS FIRST. A presenter set up this way expects
    // the same thing every other deck gives them: one press reveals the next
    // part of what they are saying, and only the press after the last part
    // changes the slide. Off unless a presenter view asked for it, so a show
    // that does not use notes sees no change at all.
    if (presenterAdvanceSpendsBuild(deckIndex)) {
      presenterNoteStepAdvance(deckIndex, 1);
      return;
    }
    int nextIndex = -1;
    bool useTransition = false;
    if (deck.activeIndex >= 0 && deck.activeIndex < static_cast<int>(deck.cues.size())) {
      const Cue& activeCue = deck.cues[deck.activeIndex];
      nextIndex = resolveAutoAdvanceIndex(deck, activeCue, true);
      useTransition = asTake || activeCue.transitionToNext;
    } else {
      // Nothing live: skip just takes whatever is queued next.
      nextIndex = nextCueIndexForDeck(deckIndex);
    }
    if (nextIndex < 0 || nextIndex >= static_cast<int>(deck.cues.size())) {
      triggerToast("skip: nothing queued");
      return;
    }
    if (deck.selectedIndex != nextIndex) {
      selectOnlyCue(deck, nextIndex);
      onSelectionChanged();
    }
    markProjectDirty();
    takeSelected(true, asTake || useTransition, false);
    triggerToast((asTake ? "take: " : "skip: ") + deck.cues[nextIndex].name);
  }

  // Manual SKIP BACK: take the previous playable cue (playlist-loop aware,
  // walks past missing media). Deliberately ignores goto/shuffle — "back"
  // means the cue physically above this one. "," key / <| button / remote
  // SKIPBACK.
  void skipToPrevCue(bool asTake = false) {
    int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    Deck& deck = project_.decks[deckIndex];
    if (deck.cues.empty()) {
      triggerToast("skip back: playlist is empty");
      return;
    }
    // Back through the builds before going back a slide, so the two directions
    // are each other's opposite. Tested on the step rather than on
    // presenterAdvanceSpendsBuild, which asks whether there is anything left
    // to REVEAL -- here the question is whether there is anything to take back.
    if (presenterNoteStepFor(deckIndex) > 0 &&
        presenterAdvanceSpendsBuildBackwards(deckIndex)) {
      presenterNoteStepAdvance(deckIndex, -1);
      return;
    }
    int fromIndex = deck.activeIndex >= 0 ? deck.activeIndex : deck.selectedIndex;
    int prevIndex = adjacentCueIndexForOverlayRole(deck, fromIndex, -1, false, deck.playlistLoop);
    int hops = 0;
    const int hopLimit = static_cast<int>(deck.cues.size());
    while (prevIndex >= 0 && hops < hopLimit &&
           !cueMediaAvailableForTake(deck.cues[prevIndex])) {
      triggerToast("skipped missing: " + deck.cues[prevIndex].name);
      int preceding = adjacentCueIndexForOverlayRole(deck, prevIndex, -1, false, deck.playlistLoop);
      prevIndex = (preceding == prevIndex) ? -1 : preceding;
      ++hops;
    }
    if (prevIndex < 0 || prevIndex >= static_cast<int>(deck.cues.size())) {
      triggerToast("skip back: nothing previous");
      return;
    }
    bool useTransition = false;
    if (deck.activeIndex >= 0 && deck.activeIndex < static_cast<int>(deck.cues.size())) {
      useTransition = asTake || deck.cues[deck.activeIndex].transitionToNext;
    }
    if (deck.selectedIndex != prevIndex) {
      selectOnlyCue(deck, prevIndex);
      onSelectionChanged();
    }
    markProjectDirty();
    takeSelected(true, asTake || useTransition, false);
    triggerToast((asTake ? "take: " : "skip back: ") + deck.cues[prevIndex].name);
  }

  std::string transportStatusLabel(int deckIndex) const {
    const Cue* activeCue = activeCuePtr(deckIndex);
    const DeckRuntime* runtime = runtimeForDeck(deckIndex);
    if (activeCue && activeCue->kind == CueKind::Browser) {
      return runtime && runtime->browserCueLive ? "Live Browser" : "Browser Ready";
    }
    if (activeCue && isSourceCueKind(activeCue->kind)) {
      const MediaEngine* engine = mediaEngineForDeck(deckIndex);
      return (engine && engine->isSourceCapturing()) ? "Live Source" : "Source Ready";
    }
    const MediaEngine* engine = mediaEngineForDeck(deckIndex);
    return engine ? transportLabel(engine->state()) : transportLabel(TransportState::Stopped);
  }

  std::string browserCueStatusLabel(int deckIndex) const {
    const DeckRuntime* runtime = runtimeForDeck(deckIndex);
    if (!runtime) {
      return "offline";
    }
    BrowserStartPhase phase = BrowserStartPhase::None;
    std::string lastError;
    bool live = runtime->browserCueLive;
    if (runtime->browserRenderer) {
      phase = runtime->browserRenderer->phase();
      lastError = runtime->browserRenderer->lastError();
      live = live || runtime->browserRenderer->isLive();
    }
    return browserCueStatusSummary(phase, live, lastError);
  }

  std::string transportStatusLabel() const {
    return transportStatusLabel(project_.focusedDeckIndex);
  }

  void playTransport() {
    if (deckIsPhone(project_.focusedDeckIndex)) {
      if (focusedDeck().activeIndex < 0) takeSelected(true);
      else sendToPhoneDeck(project_.focusedDeckIndex, "PLAY");
      return;
    }
    MediaEngine* engine = focusedMediaEngine();
    DeckRuntime* runtime = focusedRuntime();
    const Cue* activeCue = activeCuePtr();
    if (!activeCue && layersOnAir(project_.focusedDeckIndex)) {   // a group's layers (app_groups.ipp)
      pauseLanesOfDeck(project_.focusedDeckIndex, false);
      triggerToast("rolling");
      playUiSound(UiSoundEffect::Toggle);
      return;
    }
    if (!activeCue && selectedCuePtr()) {
      takeSelected(true);
      return;
    }
    if (!activeCue || !engine || !runtime) {
      return;
    }
    if (activeCue->kind == CueKind::Browser) {
      // Don't restart if already loading/running — let initialization finish.
      if (runtime->browserRenderer && runtime->browserRenderer->isRunning()) {
        return;
      }
      if (startBrowserCue(project_.focusedDeckIndex, *activeCue)) {
        playUiSound(UiSoundEffect::Toggle);
      }
      return;
    }
    engine->play();
    pauseLanesOfDeck(project_.focusedDeckIndex, false);   // every output of the playlist
    triggerToast("rolling");
    playUiSound(UiSoundEffect::Toggle);
  }

  void pauseTransport() {
    if (deckIsPhone(project_.focusedDeckIndex)) {
      sendToPhoneDeck(project_.focusedDeckIndex, "PAUSE");
      return;
    }
    MediaEngine* engine = focusedMediaEngine();
    DeckRuntime* runtime = focusedRuntime();
    const Cue* activeCue = activeCuePtr();
    if (activeCue && runtime && activeCue->kind == CueKind::Browser) {
      stopBrowserCue();
      triggerToast("browser parked");
      playUiSound(UiSoundEffect::Toggle);
      return;
    }
    if (!engine) {
      return;
    }
    engine->pause();
    pauseLanesOfDeck(project_.focusedDeckIndex, true);   // every output of the playlist
    triggerToast("paused");
    playUiSound(UiSoundEffect::Toggle);
  }

  void stopTransport() {
    if (deckIsPhone(project_.focusedDeckIndex)) {
      sendToPhoneDeck(project_.focusedDeckIndex, "STOP");
      return;
    }
    showLog("STOP", showLogCueRef(project_.focusedDeckIndex, focusedDeck().activeIndex));
    endLanesOfDeck(project_.focusedDeckIndex);   // STOP is every output of the playlist
    // STOP is a decision. Anything this deck was about to take -- a pre-wait
    // counting down, a continue waiting -- dies with it, or it fires seconds
    // later on top of an operator who thought they had stopped the show.
    cancelPendingTake(project_.focusedDeckIndex);
    // And anything this deck was fading. A fade that lands seconds after the
    // operator stopped the show is the same fault as a pending take that
    // fires after it -- see cancelPendingTake, directly above.
    cancelFadesForDeck(project_.focusedDeckIndex);
    // And the audition, if this was the deck being auditioned. Stopping is how
    // an operator finishes looking at something; leaving the deck held off the
    // outputs after it would silently black their screen for the next cue.
    if (deckIsAuditioning(project_.focusedDeckIndex)) {
      endAudition(false);
    }
    clearPreload();
    MediaEngine* engine = focusedMediaEngine();
    DeckRuntime* runtime = focusedRuntime();
    const Cue* activeCue = activeCuePtr();
    if (!engine) {
      return;
    }
    if (activeCue && runtime && activeCue->kind == CueKind::Browser) {
      stopBrowserCue();
      engine->stop(true);
      triggerToast("browser stopped - deck dark");
      playUiSound(UiSoundEffect::Stop);
      return;
    }
    // A LIVE MIC FADES OUT over its fade-out time and then stops; a second
    // STOP while it fades cuts it at once.
    if (activeCue && activeCue->kind == CueKind::Mic && engine->micRunning() &&
        engine->state() == TransportState::Playing && !engine->micReleasing()) {
      const double fadeOut = activeCue->audioFadeOutSeconds >= 0.0f
        ? static_cast<double>(activeCue->audioFadeOutSeconds) : activeCue->fadeOutSeconds;
      if (fadeOut > 0.01) {
        engine->releaseMic(fadeOut);
        triggerToast("mic fading out");
        playUiSound(UiSoundEffect::Stop);
        return;
      }
    }
    // STOP darkens the deck and reracks; RERACK holds the first frame;
    // PAUSE freezes in place. Three distinct verbs (STOP used to be a
    // duplicate of RERACK).
    engine->stop(true);
    triggerToast("stopped - deck dark, reracked");
    playUiSound(UiSoundEffect::Stop);
  }

  // ── STANDBY ───────────────────────────────────────────────────────────
  //
  // The cue GO will fire, kept apart from the selection. See Deck::standbyIndex
  // for why the two are different things.

  // Clamp to something real. A standby can be orphaned by a delete, a reorder
  // or a show that arrived with a stale index, and a pointer into nothing is
  // worse than none -- GO would silently do nothing on a show day.
  int standbyIndexFor(int deckIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return -1;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (deck.standbyIndex < 0 ||
        deck.standbyIndex >= static_cast<int>(deck.cues.size())) {
      return -1;
    }
    return deck.standbyIndex;
  }

  void setStandbyIndex(int deckIndex, int cueIndex, bool announce = true) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      deck.standbyIndex = -1;
      if (announce) {
        triggerToast("standby cleared");
      }
      markProjectDirty();
      return;
    }
    deck.standbyIndex = cueIndex;
    scrollDeckToCueIndex(deckIndex, cueIndex, true);
    if (announce) {
      triggerToast("standby: " + cueDisplayToken(deck.cues[cueIndex], cueIndex) +
                   "  " + deck.cues[cueIndex].name);
    }
    markProjectDirty();
  }

  // Arm the cue the operator is looking at.
  void setStandbyToSelected() {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (deck.selectedIndex < 0) {
      triggerToast("standby: select a cue first");
      return;
    }
    setStandbyIndex(deckIndex, deck.selectedIndex);
  }

  // After firing, the standby steps to the next cue -- that is the whole point
  // of a running order. Off the end it clears rather than wrapping: a list that
  // silently returns to the top is how a show restarts itself on the last GO.
  void advanceStandby(int deckIndex) {
    const int current = standbyIndexFor(deckIndex);
    if (current < 0) {
      return;
    }
    Deck& deck = project_.decks[deckIndex];
    // A DISARMED CUE IS STEPPED OVER, not stood by. That is the whole reason
    // the flag exists: an operator disarms a cue so the running order flows
    // past it without them having to remember it is there. Standing by on one
    // would make every GO need a second GO.
    int next = current + 1;
    while (next < static_cast<int>(deck.cues.size()) && !deck.cues[next].armed) {
      ++next;
    }
    deck.standbyIndex = (next < static_cast<int>(deck.cues.size())) ? next : -1;
    if (deck.standbyIndex >= 0) {
      scrollDeckToCueIndex(deckIndex, deck.standbyIndex, true);
    }
    markProjectDirty();
  }

  // ── GO IS NOT PAUSE, AND THEY WERE THE SAME FUNCTION ──────────────────
  //
  // GO walks the standby down the running order; TOGGLE is play/pause. Both
  // were toggleTransport(), and the standby check sat at the top of it -- so
  // the moment a standby was armed, SPACEBAR STOPPED PAUSING and started
  // firing cues instead. James: "spacebar also does not seem to pause".
  //
  // Two verbs, two jobs. Spacebar and TOGGLE take the second one.
  // True when this GO is the second half of an accidental double press on the
  // same deck. Every GO path -- key, button, clicker, phone, OSC, MIDI --
  // comes through goTransport, so it is guarded once, here.
  bool goGuarded(int deckIndex) {
    if (project_.goGuardMs <= 0 || deckIndex < 0) return false;
    if (static_cast<int>(lastGoMsByDeck_.size()) <= deckIndex) lastGoMsByDeck_.resize(static_cast<std::size_t>(deckIndex) + 1, 0);
    const Uint64 now = SDL_GetTicks();
    Uint64& last = lastGoMsByDeck_[static_cast<std::size_t>(deckIndex)];
    if (last != 0 && now - last < static_cast<Uint64>(project_.goGuardMs)) {
      return true;   // the caller says so, once (failRemoteCommand toasts too)
    }
    last = now;
    return false;
  }

  void goTransport() {
    const int deckIndex = project_.focusedDeckIndex;
    if (goGuarded(deckIndex)) {
      failRemoteCommand("GO ignored: pressed again within " + std::to_string(project_.goGuardMs) +
                        " ms (double-GO guard)");
      return;
    }
    const int standby = standbyIndexFor(deckIndex);
    if (standby >= 0) {
      selectCueInDeck(deckIndex, standby, false, false);
      takeSelected(true);
      advanceStandby(deckIndex);
      return;
    }
    if (!activeCuePtr() && selectedCuePtr()) {
      takeSelected(true);
      return;
    }
    // Nothing standing by and something already live: GO means play.
    toggleTransport();
  }

  void toggleTransport() {
    MediaEngine* engine = focusedMediaEngine();
    DeckRuntime* runtime = focusedRuntime();
    const Cue* activeCue = activeCuePtr();
    if (!activeCue && layersOnAir(project_.focusedDeckIndex)) {   // a group's layers (app_groups.ipp)
      const bool pause = !lanesPaused(project_.focusedDeckIndex);
      pauseLanesOfDeck(project_.focusedDeckIndex, pause);
      triggerToast(pause ? "paused" : "playing");
      playUiSound(UiSoundEffect::Toggle);
      return;
    }
    if (!activeCue && selectedCuePtr()) {
      takeSelected(true);
      return;
    }
    if (!activeCue || !engine || !runtime) {
      return;
    }
    if (activeCue->kind == CueKind::Browser) {
      if (runtime->browserCueLive) {
        pauseTransport();
      } else if (!runtime->browserRenderer || !runtime->browserRenderer->isRunning()) {
        // Only (re)start if not already loading — don't interrupt initialization.
        playTransport();
      }
      return;
    }
    engine->toggle();
    pauseLanesOfDeck(project_.focusedDeckIndex, engine->state() != TransportState::Playing);
    triggerToast(engine->state() == TransportState::Playing ? "playing" : "paused");
    playUiSound(UiSoundEffect::Toggle);
  }

  void clearOutput() {
    finishClearOutput();
    triggerToast("cleared: all decks stopped, outputs off");
    playUiSound(UiSoundEffect::Clear);
  }

  void finishClearOutput() {
    endAllLanes();   // CLEAR stops everything, every output's own cue included
    runPanicOutputsOff(false, 0, false);
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      Deck& deck = project_.decks[deckIndex];
      deck.overlayActiveIndices.clear();
      syncPipOverlayRuntimesForDeck(deckIndex, SDL_GetTicks());
      deck.activeIndex = -1;
      if (MediaEngine* engine = mediaEngineForDeck(deckIndex)) engine->clear();
    }
    // All sources have gone; the next deliberately armed cue can start normally.
    masterDimmerTarget_ = 1.0;
    project_.masterDimmer = 1.0;
    notifyTallyStateChange();
    markProjectDirty();
  }

  void rerackTransport() {
    showLog("RERACK", showLogCueRef(project_.focusedDeckIndex, focusedDeck().activeIndex));
    MediaEngine* engine = focusedMediaEngine();
    if (!engine) return;
    engine->seek(0.0);
    engine->pause();
    triggerToast("reracked - holding first frame");
    playUiSound(UiSoundEffect::Stop);
  }

  bool activateOverlayCueIndex(Deck& deck, int deckIndex, int cueIndex) {
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return false;
    }
    const Cue& overlayCue = deck.cues[cueIndex];
    if (!cueIsOverlayOnly(overlayCue)) {
      return false;
    }
    auto& liveOverlays = deck.overlayActiveIndices;
    liveOverlays.erase(
      std::remove_if(liveOverlays.begin(), liveOverlays.end(),
                     [&](int liveIndex) {
                       if (liveIndex < 0 || liveIndex >= static_cast<int>(deck.cues.size())) {
                         return true;
                       }
                       return deck.cues[liveIndex].kind == overlayCue.kind || liveIndex == cueIndex;
                     }),
      liveOverlays.end());
    if (liveOverlays.size() >= 4) {
      liveOverlays.erase(liveOverlays.begin());
    }
    liveOverlays.push_back(cueIndex);
    // STAMPED AS IT GOES UP, so the renderer can ask how far through its
    // arrival it is. Any earlier departure for this slot is forgotten --
    // re-firing a lower third on its way out brings it back rather than
    // leaving it half gone.
    overlayShownAtMs_[std::make_pair(deckIndex, cueIndex)] = SDL_GetTicks();
    overlayLeavingAtMs_.erase(std::make_pair(deckIndex, cueIndex));
    return true;
  }

  void activateAttachedOverlaysForCue(Deck& deck, int deckIndex, const Cue& cue) {
    auto activateAttachedOverlay = [&](CueKind overlayKind, const std::string& token) {
      std::string trimmedToken = trim(token);
      if (trimmedToken.empty()) {
        return;
      }
      auto overlayIndex = cueIndexByTokenInOverlayRole(deck, trimmedToken, true);
      if (!overlayIndex || *overlayIndex < 0 || *overlayIndex >= static_cast<int>(deck.cues.size())) {
        return;
      }
      if (deck.cues[*overlayIndex].kind != overlayKind) {
        return;
      }
      activateOverlayCueIndex(deck, deckIndex, *overlayIndex);
    };

    activateAttachedOverlay(CueKind::LowerThird, cue.attachedLowerThirdCue);
    activateAttachedOverlay(CueKind::Pip, cue.attachedPipCue);
    syncPipOverlayRuntimesForDeck(deckIndex, SDL_GetTicks());
  }

  // Fresh disk check at take/advance time. Updates the cue's missing flag and
  // the toolbar RELINK count in BOTH directions: a re-mounted drive clears the
  // badge on the next take, a vanished one raises it without waiting for a
  // project reload. Non-file cues (patterns, browsers, streams) always pass.
  bool cueMediaAvailableForTake(Cue& cue) {
    if (!cueUsesFilesystemMedia(cue)) {
      return true;
    }
    auto resolved = resolveCueFilesystemPath(cue, currentProjectFile_);
    if (!resolved || resolved->empty()) {
      return true;  // nothing checkable (URI etc.) — let the engine try
    }
    std::error_code ec;
    bool available = fs::exists(*resolved, ec);
    if (cue.mediaMissing == available) {
      cue.mediaMissing = !available;
      missingMediaCount_ = std::max(0, missingMediaCount_ + (available ? -1 : 1));
    }
    return available;
  }

  // Scroll the focused deck's playlist so a cue is centred (or, when
  // onlyIfOffscreen, only if it isn't already fully visible). Coordinates
  // mirror the render loop: each primary row is (kRowHeight + 8) tall and the
  // visible height is the list clip rect inset by 8 on each side.
  void scrollDeckToCueIndex(int deckIndex, int cueIndex, bool onlyIfOffscreen) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    if (deckIndex >= static_cast<int>(deckScrolls_.size())) return;
    const Deck& deck = project_.decks[deckIndex];
    auto primary = cueIndicesForOverlayRole(deck, false);
    int pos = -1;
    for (int i = 0; i < static_cast<int>(primary.size()); ++i) {
      if (primary[i] == cueIndex) { pos = i; break; }
    }
    if (pos < 0) return;
    int clipH = (deckIndex < static_cast<int>(deckListClipRects_.size()))
      ? std::max(0, deckListClipRects_[deckIndex].h - 16) : 0;
    if (clipH <= 0) return;  // list not laid out yet
    int cueY = pos * (kRowHeight + 8);
    int cur = deckScrolls_[deckIndex];
    if (onlyIfOffscreen) {
      int top = cueY - cur;
      if (top >= 0 && top + kRowHeight <= clipH) return;  // already fully visible
    }
    int scrollMax = (deckIndex < static_cast<int>(deckScrollMax_.size())) ? deckScrollMax_[deckIndex] : 0;
    deckScrolls_[deckIndex] = std::clamp(cueY - (clipH - kRowHeight) / 2, 0, scrollMax);
  }

  // Snap the playlist to the live cue (or the selection if nothing is live) and
  // select it — the "where's the show right now?" action for long playlists.
  void jumpToCurrentCue() {
    int deckIndex = std::clamp(project_.focusedDeckIndex, 0,
                               std::max(0, static_cast<int>(project_.decks.size()) - 1));
    Deck& deck = focusedDeckMutable();
    int target = deck.activeIndex >= 0 ? deck.activeIndex : deck.selectedIndex;
    if (target < 0 || target >= static_cast<int>(deck.cues.size())) {
      triggerToast("no cue to jump to");
      return;
    }
    bool wasLive = deck.activeIndex >= 0;
    if (deck.selectedIndex != target) {
      selectOnlyCue(deck, target);
      onSelectionChanged();
    }
    scrollDeckToCueIndex(deckIndex, target, false);
    triggerToast(wasLive ? "jumped to live cue" : "jumped to selected cue");
  }

  // Auto-follow: when the focused deck's live cue changes (take, auto-advance,
  // shuffle), reveal it — but only if it scrolled out of view, so the list
  // never yanks while the operator is looking right at it.
  void followLiveCueIfChanged() {
    int deckIndex = std::clamp(project_.focusedDeckIndex, 0,
                               std::max(0, static_cast<int>(project_.decks.size()) - 1));
    if (deckIndex >= static_cast<int>(deckFollowedActive_.size())) {
      deckFollowedActive_.resize(deckIndex + 1, -1);
    }
    int active = project_.decks[deckIndex].activeIndex;
    if (active != deckFollowedActive_[deckIndex]) {
      deckFollowedActive_[deckIndex] = active;
      if (active >= 0) {
        scrollDeckToCueIndex(deckIndex, active, /*onlyIfOffscreen=*/true);
      }
    }
  }

  // The next cue in the running order, by the same rules a manual skip uses --
  // goto targets, shuffle, and walking past cues whose media has vanished.
  int continueTargetIndex(Deck& deck, const Cue& from) {
    return resolveAutoAdvanceIndex(deck, from, true);
  }

  // Arm the continue that counts from a cue STARTING. Does nothing unless the
  // cue asked for AutoContinue, so a show with no continues behaves exactly as
  // it always has.
  void scheduleContinueAfterStart(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return;
    }
    const Cue cue = deck.cues[cueIndex];   // copied: resolve may reorder nothing,
                                           // but the reference outliving a take
                                           // is not worth risking
    if (cue.continueMode != CueContinueMode::AutoContinue) {
      return;
    }
    int next = continueTargetIndex(deck, cue);
    // A CUE THAT NEVER GOES ON AIR (a memo, a WAIT, MIDI, DMX...) continues
    // to the cue after ITSELF. Resolved from the cue on air, a WAIT taken
    // below it found itself as "next" and its continue never fired.
    if (cueKindNeverOnAir(cue.kind) && trim(cue.gotoTarget).empty() && !deck.shuffle &&
        deck.activeIndex != cueIndex) {
      next = adjacentCueIndexForOverlayRole(deck, cueIndex, 1, false, deck.playlistLoop);
    }
    if (next < 0 || next == cueIndex) {
      return;                            // nowhere to go, or it would re-fire itself
    }
    schedulePendingTake(deckIndex, next, cue.postWaitSeconds,
                        cue.transitionToNext, "continue");
  }

  // Nudge a wait on the selected cue. Clamped at zero: a negative pre-wait
  // would ask for a cue to start before its own GO.
  void nudgeSelectedWait(bool preWait, double delta) {
    Cue* cue = selectedCueMutable();
    if (!cue) {
      triggerToast("select a cue first");
      return;
    }
    double& field = preWait ? cue->preWaitSeconds : cue->postWaitSeconds;
    field = std::max(0.0, field + delta);
    markProjectDirty();
    triggerToast(std::string(preWait ? "pre-wait " : "post-wait ") +
                 formatSeconds(field));
  }

  void cycleSelectedContinueMode() {
    Cue* cue = selectedCueMutable();
    if (!cue) {
      triggerToast("select a cue first");
      return;
    }
    switch (cue->continueMode) {
      case CueContinueMode::DoNotContinue:
        cue->continueMode = CueContinueMode::AutoContinue; break;
      case CueContinueMode::AutoContinue:
        cue->continueMode = CueContinueMode::AutoFollow; break;
      case CueContinueMode::AutoFollow:
      default:
        cue->continueMode = CueContinueMode::DoNotContinue; break;
    }
    markProjectDirty();
    triggerToast(std::string("continue: ") + cueContinueModeToken(cue->continueMode));
  }

  // ── THE SEQUENCING SPINE'S ONE PIECE OF RUNTIME STATE ──────────────────
  //
  // A cue that has been fired but has not started yet: a pre-wait counting
  // down, or a continue waiting on its post-wait. One per deck, because a deck
  // can only be about to play one thing.
  //
  // NOT saved. A show reopened must never come back mid-countdown with a cue
  // about to fire on its own -- the operator did not press anything.
  //
  // Declared here rather than beside the other members because this file is
  // included into the class body ABOVE them, and the type has to exist before
  // the functions below name it.
  struct PendingTake {
    bool armed = false;
    int cueIndex = -1;         // where the cue was when it was asked for
    // WHICH cue was asked for. The row number alone is not enough: Undo puts
    // back a whole cue list without re-mapping it, and a cue restored above
    // the waiting one moved it down a row -- so a pre-wait asked for blue and
    // the timer fired green, the cue now sitting in blue's old row.
    std::string cueId;
    double dueAtSeconds = 0.0;
    bool useTransition = true;
    std::string reason;        // "pre-wait" / "continue", for the toast
  };

  // ── PENDING TAKES: pre-waits and continues ────────────────────────────
  //
  // Everything in the sequencing spine that does not happen immediately goes
  // through here. A cue with a pre-wait is fired, then waits. A cue with a
  // continue schedules the NEXT one. Both are "a deck is about to take
  // something", which is one fact per deck.
  //
  // ANY MANUAL ACTION ON A DECK CANCELS ITS PENDING TAKE. An operator who hits
  // STOP has decided; a cue that fires two seconds later because a countdown
  // nobody could see was still running is the exact failure that makes people
  // distrust an auto-follow.
  double nowSeconds() const {
    return static_cast<double>(SDL_GetTicks()) / 1000.0;
  }

  PendingTake& pendingTakeFor(int deckIndex) {
    if (static_cast<int>(deckPendingTakes_.size()) <= deckIndex) {
      deckPendingTakes_.resize(deckIndex + 1);
    }
    return deckPendingTakes_[deckIndex];
  }

  void cancelPendingTake(int deckIndex, const char* why = nullptr) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckPendingTakes_.size())) {
      return;
    }
    PendingTake& p = deckPendingTakes_[deckIndex];
    if (!p.armed) {
      return;
    }
    p = PendingTake {};
    if (why) {
      triggerToast(std::string("cancelled: ") + why);
    }
  }

  void cancelAllPendingTakes() {
    for (auto& p : deckPendingTakes_) {
      p = PendingTake {};
    }
  }

  void schedulePendingTake(int deckIndex, int cueIndex, double delaySeconds,
                           bool useTransition, const char* reason) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    if (cueIndex < 0 || cueIndex >= static_cast<int>(project_.decks[deckIndex].cues.size())) {
      return;
    }
    PendingTake& p = pendingTakeFor(deckIndex);
    p.armed = true;
    p.cueIndex = cueIndex;
    p.cueId = project_.decks[deckIndex].cues[cueIndex].id;
    p.dueAtSeconds = nowSeconds() + std::max(0.0, delaySeconds);
    p.useTransition = useTransition;
    p.reason = reason ? reason : "";
  }

  // How long until a deck's pending take fires, or -1 when nothing is pending.
  // The UI wants this for a countdown; the remote wants it to report.
  double pendingTakeRemaining(int deckIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckPendingTakes_.size())) {
      return -1.0;
    }
    const PendingTake& p = deckPendingTakes_[deckIndex];
    return p.armed ? std::max(0.0, p.dueAtSeconds - nowSeconds()) : -1.0;
  }

  void servicePendingTakes() {
    const double now = nowSeconds();
    for (int deckIndex = 0; deckIndex < static_cast<int>(deckPendingTakes_.size()); ++deckIndex) {
      PendingTake& p = deckPendingTakes_[deckIndex];
      if (!p.armed || now < p.dueAtSeconds) {
        continue;
      }
      if (deckIndex >= static_cast<int>(project_.decks.size())) {
        p = PendingTake {};
        continue;
      }
      // Find the cue it was asked for by identity, wherever it is now. If
      // it has gone, nothing fires: never the neighbour that took its row.
      const int cueIndex = p.cueId.empty() ? p.cueIndex
                                           : findCueIndexById(deckIndex, p.cueId);
      const bool useTransition = p.useTransition;
      // Disarm BEFORE taking: takeSelected can schedule the next continue, and
      // an armed slot underneath it would be overwritten or, worse, re-fire.
      p = PendingTake {};
      Deck& deck = project_.decks[deckIndex];
      if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
        triggerToast("cancelled: the waiting cue is no longer in the playlist",
                     ToastKind::Warning, kToastReadableMs);
        continue;
      }
      const int savedFocus = project_.focusedDeckIndex;
      project_.focusedDeckIndex = deckIndex;
      // THE OPERATOR'S SELECTION SURVIVES. Firing selects the waiting cue to
      // take it; afterwards whatever was selected before (the next cue, after a
      // TAKE that selects next, or anything picked during the wait) is put
      // back -- or the next TAKE would take the waiting cue a second time.
      const int before = deck.selectedIndex;
      const std::string beforeId =
        before >= 0 && before < static_cast<int>(deck.cues.size()) ? deck.cues[static_cast<std::size_t>(before)].id : std::string();
      selectCueInDeck(deckIndex, cueIndex, false, false);
      // honourPreWait=false: the wait has already been served.
      takeSelected(true, useTransition, false, false);
      if (!beforeId.empty() && before != cueIndex) {
        const int back = findCueIndexById(deckIndex, beforeId);
        if (back >= 0) {
          selectOnlyCue(project_.decks[static_cast<std::size_t>(deckIndex)], back);
          onSelectionChanged();
        }
      }
      project_.focusedDeckIndex = savedFocus;
    }
  }

  // ── MASTER CUES ───────────────────────────────────────────────────────
  //
  // A master cue is an Analog Way LiveCore MASTER MEMORY: it recalls one cue on
  // each of several decks at once. It carries no media and is never taken on
  // its own deck's engine -- firing it means taking OTHER decks.
  //
  // It stores assignments and nothing else. Whether a master "is live" is
  // DERIVED by asking the decks it names, never remembered here: two sources of
  // truth drift the first time somebody takes a cue on a target deck by hand,
  // and then nothing can say which is right.
  int findCueIndexById(int deckIndex, const std::string& cueId) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return -1;
    }
    const Deck& deck = project_.decks[deckIndex];
    for (int i = 0; i < static_cast<int>(deck.cues.size()); ++i) {
      if (deck.cues[i].id == cueId) {
        return i;
      }
    }
    return -1;
  }

  // Is every deck this master names currently holding the cue it assigned?
  // Asked at render time; nothing caches it.
  bool masterCueIsLive(const Cue& master) const {
    bool any = false;
    for (const auto& a : master.masterAssignments) {
      if (a.bypassed) {
        continue;
      }
      const int idx = findCueIndexById(a.deckIndex, a.cueId);
      if (idx < 0) {
        return false;                       // dangling: cannot be live
      }
      if (project_.decks[a.deckIndex].activeIndex != idx) {
        return false;
      }
      any = true;
    }
    return any;
  }

  // Which cue of `targetDeck` this master currently assigns, or -1 for none.
  int masterAssignedIndex(const Cue& master, int targetDeck) const {
    for (const auto& a : master.masterAssignments) {
      if (a.deckIndex == targetDeck) {
        return findCueIndexById(targetDeck, a.cueId);
      }
    }
    return -1;
  }

  // Does this master name that deck at all? Distinct from whether the cue it
  // names still exists -- "none" and "UNRESOLVED" are different problems and
  // the operator has to be able to tell them apart.
  bool hasMasterAssignmentFor(const Cue& master, int targetDeck) const {
    for (const auto& a : master.masterAssignments) {
      if (a.deckIndex == targetDeck) {
        return true;
      }
    }
    return false;
  }

  bool masterAssignmentBypassed(const Cue& master, int targetDeck) const {
    for (const auto& a : master.masterAssignments) {
      if (a.deckIndex == targetDeck) {
        return a.bypassed;
      }
    }
    return false;
  }

  // Step which cue of a deck this master assigns. Walking off either end
  // CLEARS the assignment rather than wrapping: "this master does not touch
  // deck 3" has to be reachable with the same control that set it, or the only
  // way to undo an assignment is to know a remote verb exists.
  void stepMasterAssignment(int targetDeck, int delta) {
    Cue* master = selectedCueMutable();
    if (!master || master->kind != CueKind::Master) {
      return;
    }
    if (targetDeck < 0 || targetDeck >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const Deck& target = project_.decks[targetDeck];
    if (target.cues.empty()) {
      triggerToast("deck " + std::to_string(targetDeck + 1) + " has no cues");
      return;
    }
    const int current = masterAssignedIndex(*master, targetDeck);
    const int next = current + delta;      // -1 + 1 == 0, so "none" steps to the first
    if (next < 0 || next >= static_cast<int>(target.cues.size())) {
      clearMasterAssignment(targetDeck);
      return;
    }
    const std::string id = target.cues[next].id;
    for (auto& a : master->masterAssignments) {
      if (a.deckIndex == targetDeck) {
        a.cueId = id;
        markProjectDirty();
        return;
      }
    }
    MasterAssignment added;
    added.deckIndex = targetDeck;
    added.cueId = id;
    master->masterAssignments.push_back(added);
    markProjectDirty();
  }

  void clearMasterAssignment(int targetDeck) {
    Cue* master = selectedCueMutable();
    if (!master || master->kind != CueKind::Master) {
      return;
    }
    auto& list = master->masterAssignments;
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const MasterAssignment& a) {
                                return a.deckIndex == targetDeck;
                              }),
               list.end());
    markProjectDirty();
  }

  void toggleMasterBypass(int targetDeck) {
    Cue* master = selectedCueMutable();
    if (!master || master->kind != CueKind::Master) {
      return;
    }
    for (auto& a : master->masterAssignments) {
      if (a.deckIndex == targetDeck) {
        a.bypassed = !a.bypassed;
        markProjectDirty();
        triggerToast("deck " + std::to_string(targetDeck + 1) +
                     (a.bypassed ? ": bypassed" : ": active"));
        return;
      }
    }
    triggerToast("deck " + std::to_string(targetDeck + 1) + " is not assigned");
  }

  // A tracker column fires unless it is muted, or another column is soloed.
  bool trackerColumnLive(int deckIndex) const {
    if (deckIndex < 0 || deckIndex >= 32) return true;
    const std::uint32_t bit = 1u << deckIndex;
    if (project_.trackerSoloDecks != 0u) return (project_.trackerSoloDecks & bit) != 0u;
    return (project_.trackerMutedDecks & bit) == 0u;
  }

  // S / F / V / O from a tracker cell, on the whole deck. The fade rides the
  // fade engine the FADE cue uses, so it shows up and stops like one.
  void fireTrackerDeckAction(int deckIndex, char action, int value) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    if (action == 'S') {
      cancelFadesForDeck(deckIndex);
      finishFadeStop(deckIndex);
      return;
    }
    if (action == 'V' || action == 'O') {
      const CueFadeWhat what = action == 'V' ? CueFadeWhat::DeckVolume : CueFadeWhat::DeckOpacity;
      cancelFadesFor(deckIndex, what);
      applyFadeValue(deckIndex, what, std::clamp(value, 0, 100) / 100.0);
      return;
    }
    if (action == 'F') {
      // Picture and sound out together over `value` tenths of a second, the
      // deck stopped, and both put back for whatever it plays next.
      const double seconds = std::max(0, value) / 10.0;
      // Opacity first: the fades are walked backwards, so the volume run
      // (added second) lands and restores BEFORE the opacity run stops the
      // deck -- stopping cancels whatever is still fading on it.
      for (const CueFadeWhat what : {CueFadeWhat::DeckOpacity, CueFadeWhat::DeckVolume}) {
        cancelFadesFor(deckIndex, what);
        FadeRun run;
        run.deckIndex = deckIndex;
        run.what = what;
        run.from = currentFadeValue(deckIndex, what);
        run.to = 0.0;
        run.durationSeconds = seconds;
        run.startMs = SDL_GetTicks();
        run.stopWhenDone = what == CueFadeWhat::DeckOpacity;
        run.restoreAtEnd = true;
        run.label = "tracker fade";
        if (seconds <= 0.0) {
          applyFadeValue(deckIndex, what, 0.0);
          if (run.stopWhenDone) finishFadeStop(deckIndex);
          applyFadeValue(deckIndex, what, run.from);
        } else {
          fadeRuns_.push_back(run);
        }
      }
    }
  }

  void fireMasterCue(int masterDeckIndex, int masterCueIndex) {
    // A tracker step or a master cue in a playlist; both are the same thing
    // to fire. Only the playlist one has a deck whose pointer moves.
    const Cue* masterCue = masterTrackerCue(masterDeckIndex, masterCueIndex);
    if (!masterCue) {
      return;
    }
    const bool inPlaylist = masterDeckIndex != kTrackerStepsDeck;
    // Copied, not referenced: taking on the target decks can reallocate any
    // deck's cue vector, and a reference into it would dangle mid-loop.
    const std::vector<MasterAssignment> plan = masterCue->masterAssignments;
    const std::string masterName = masterCue->name;
    const std::string masterId = masterCue->id;

    const int savedFocus = project_.focusedDeckIndex;
    int fired = 0;
    int dangling = 0;
    for (const auto& a : plan) {
      if (a.bypassed) {
        continue;
      }
      if (a.deckIndex == masterDeckIndex) {
        continue;                           // a master deck does not fire itself
      }
      if (!trackerColumnLive(a.deckIndex)) {
        continue;                           // muted, or another column is soloed
      }
      if (a.action != 'G') {
        // The tracker's other actions act on the DECK, not on a cue.
        fireTrackerDeckAction(a.deckIndex, a.action, a.value);
        ++fired;
        continue;
      }
      const int idx = findCueIndexById(a.deckIndex, a.cueId);
      if (idx < 0) {
        ++dangling;                         // deleted or reordered away
        continue;
      }
      // A master may not fire another master. Nesting is not the model here,
      // and without this a pair of masters pointing at each other recurses
      // until the stack gives out.
      if (project_.decks[a.deckIndex].cues[idx].kind == CueKind::Master) {
        ++dangling;
        continue;
      }
      // takeSelected acts on the FOCUSED deck, which is how every take in the
      // app reaches its guards -- media checks, the motion driver, the
      // feedback-loop reset. Borrowing focus per assignment runs the real take
      // path rather than a parallel one that would drift from it.
      project_.focusedDeckIndex = a.deckIndex;
      selectCueInDeck(a.deckIndex, idx, false, false);
      takeSelected(true);
      ++fired;
    }
    project_.focusedDeckIndex = savedFocus;

    // The master deck's own pointer, so the list shows which master was last
    // fired. This is the master deck's state, not a copy of the targets'.
    if (inPlaylist) {
      project_.decks[masterDeckIndex].activeIndex = masterCueIndex;
    }
    // And the tracker's playhead, however this master was fired -- the
    // tracker, its playlist, a dashboard tile, Companion. By id, so a step
    // moved or inserted above it does not move the playhead with it.
    trackerPlayheadDeck_ = masterDeckIndex;
    trackerPlayheadCueId_ = masterId;
    trackerCurrentStepId_ = masterId;

    std::string msg = "master: " + masterName + " — " + std::to_string(fired) +
                      (fired == 1 ? " deck" : " decks");
    if (dangling > 0) {
      msg += ", " + std::to_string(dangling) + " unresolved";
    }
    triggerToast(msg);
    if (dangling > 0) {
      playUiSound(UiSoundEffect::Error);
    }
    markProjectDirty();
  }

  // -- THE TRACKER'S TRANSPORT ---------------------------------------------
  //
  // A sequence of master cues, played. The steps are the tracker's rows, and
  // a step's LENGTH is the sequencing spine every cue already carries:
  // AUTO-CONTINUE with a post-wait is "hold this long, then the next step",
  // AUTO-FOLLOW is "when the cues it fired have ended", and no continue is
  // "wait for GO". So a step means the same thing in the tracker as it does
  // fired from its own playlist, and nothing new is saved to say it.
  //
  // The tracker keeps its OWN clock rather than borrowing the deck's
  // continue, because a sequence crosses playlists when masters live on more
  // than one, and because STOP and LOOP belong to the sequence, not to a deck.
  //
  // GO and BACK step by hand and leave PLAY as it was; a slide clicker is
  // GO and BACK. PLAY resumes from wherever the sequence is standing.

  int trackerPlayheadRow() const {
    if (trackerPlayheadDeck_ < 0 || trackerPlayheadCueId_.empty()) {
      return -1;
    }
    const auto rows = masterTrackerRows();
    for (int r = 0; r < static_cast<int>(rows.size()); ++r) {
      const Cue* master = masterTrackerCue(rows[r].first, rows[r].second);
      if (rows[r].first == trackerPlayheadDeck_ && master &&
          master->id == trackerPlayheadCueId_) {
        return r;
      }
    }
    return -1;
  }

  // Whether a cue has an end a step can wait for. A loop, a live source or a
  // still with no duration does not, and a "when its cues end" step ignores
  // it rather than holding forever.
  static bool trackerCueHasEnd(const Cue& cue) {
    // What it WILL do: an explicit Loop end action with the flag off still
    // loops, and a step waiting on it would wait for ever.
    if (cueLoopsAtEnd(cue)) {
      return false;
    }
    return cue.duration > 0.0 || cue.stillDurationSeconds > 0.0;
  }

  // -- "WHEN ITS CUES END" -------------------------------------------------
  //
  // A step set to follow its cues waits on the cues it actually fired, not
  // on a clock. Predicting the end from the media's length was wrong as soon
  // as anything else happened: a cue at half speed was cut off halfway, a
  // paused one was cut off while it was paused. Watching the decks gets
  // speed, live speed changes, pauses, trims and pre-waits right without
  // knowing about any of them.
  //
  // A watched cue has ended when, having been seen live, it played to its
  // end (held or stopped there), was stopped, or is no longer the deck's
  // cue. One that never went live -- missing media, a take refused -- is
  // let go after a moment, unless a pre-wait is still counting down for it.
  struct TrackerWatch {
    int deckIndex = -1;
    std::string cueId;
    bool seenLive = false;
    double sinceSeconds = 0.0;   // when it was fired, or last seen pending
  };

  // The cues a "when its cues end" step waits for: the same ones
  // fireMasterCue takes, less those with no end.
  std::vector<TrackerWatch> trackerWatchesForRow(int row) const {
    std::vector<TrackerWatch> out;
    const auto rows = masterTrackerRows();
    if (row < 0 || row >= static_cast<int>(rows.size())) {
      return out;
    }
    const int masterDeck = rows[row].first;
    const Cue* master = masterTrackerCue(masterDeck, rows[row].second);
    if (!master) {
      return out;
    }
    for (const MasterAssignment& a : master->masterAssignments) {
      if (a.bypassed || a.action != 'G' || a.deckIndex == masterDeck ||
          !trackerColumnLive(a.deckIndex)) {
        continue;
      }
      const int idx = findCueIndexById(a.deckIndex, a.cueId);
      if (idx < 0) {
        continue;
      }
      const Cue& cue = project_.decks[a.deckIndex].cues[idx];
      if (cue.kind == CueKind::Master || !trackerCueHasEnd(cue)) {
        continue;
      }
      TrackerWatch w;
      w.deckIndex = a.deckIndex;
      w.cueId = a.cueId;
      w.sinceSeconds = nowSeconds();
      out.push_back(w);
    }
    return out;
  }

  bool trackerWatchEnded(TrackerWatch& w) const {
    const double now = nowSeconds();
    if (w.deckIndex >= 0 && w.deckIndex < static_cast<int>(deckPendingTakes_.size()) &&
        deckPendingTakes_[w.deckIndex].armed) {
      w.sinceSeconds = now;      // a pre-wait still counting down
      return false;
    }
    const MediaEngine* engine = mediaEngineForDeck(w.deckIndex);
    const Cue* live = engine ? engine->activeCue() : nullptr;
    const bool isOurs = live && live->id == w.cueId;
    if (isOurs && engine->state() != TransportState::Stopped && !engine->playedToEnd()) {
      w.seenLive = true;
      return false;              // playing, or paused part-way
    }
    if (w.seenLive || (isOurs && engine->playedToEnd())) {
      return true;
    }
    // Never seen live: give a slow start a moment before letting it go.
    constexpr double kNeverStartedSeconds = 1.5;
    return now - w.sinceSeconds >= kNeverStartedSeconds;
  }

  // Start the post-wait once every watched cue has ended.
  void serviceTrackerWatches() {
    if (!trackerWaitingForEnd_) {
      return;
    }
    bool allEnded = true;
    for (TrackerWatch& w : trackerWatches_) {
      if (!trackerWatchEnded(w)) {
        allEnded = false;      // keep going: every watch updates its state
      }
    }
    if (!allEnded) {
      return;
    }
    const double post = trackerWaitPostSeconds_;
    trackerWaitingForEnd_ = false;
    trackerWatches_.clear();
    trackerArmCountdown(post);
  }

  void trackerArmCountdown(double seconds) {
    trackerNextDueSeconds_ = nowSeconds() + seconds;
    trackerCountdownSpan_ = seconds;
  }

  void trackerClearCountdown() {
    trackerNextDueSeconds_ = -1.0;
    trackerCountdownSpan_ = -1.0;
    trackerWaitingForEnd_ = false;
    trackerWatches_.clear();
  }

  // Start a step's clock when the sequence is playing. False when the step
  // waits for GO (or follows cues of which none has an end).
  bool trackerArmStep(int row) {
    trackerClearCountdown();
    const auto rows = masterTrackerRows();
    const Cue* master = row >= 0 && row < static_cast<int>(rows.size())
      ? masterTrackerCue(rows[row].first, rows[row].second) : nullptr;
    if (master && master->continueMode == CueContinueMode::AutoFollow) {
      trackerWatches_ = trackerWatchesForRow(row);
      if (trackerWatches_.empty()) {
        // Nothing it fires has an end -- a loop, a camera -- so there is no
        // "when they end" to wait for. Holding is the honest answer.
        return false;
      }
      trackerWaitingForEnd_ = true;
      trackerWaitPostSeconds_ = std::max(0.0, master->postWaitSeconds);
      return true;
    }
    const double hold = trackerStepSeconds(row);
    if (hold < 0.0) {
      return false;
    }
    trackerArmCountdown(hold);
    return true;
  }

  // How long a fixed-length step holds before PLAY moves on, or -1 for "wait
  // for GO". A "when its cues end" step has no length: see trackerArmStep.
  double trackerStepSeconds(int row) const {
    const auto rows = masterTrackerRows();
    if (row < 0 || row >= static_cast<int>(rows.size())) {
      return -1.0;
    }
    const Cue* master = masterTrackerCue(rows[row].first, rows[row].second);
    if (!master) {
      return -1.0;
    }
    switch (master->continueMode) {
      case CueContinueMode::AutoContinue:
        return std::max(0.0, master->postWaitSeconds);
      case CueContinueMode::AutoFollow:
      case CueContinueMode::DoNotContinue:
        break;
    }
    return -1.0;
  }

  // Short enough for a narrow cell: 4s, 0.5s, 1:30.
  static std::string trackerSecondsLabel(double seconds) {
    char out[32];
    if (seconds >= 60.0) {
      const int whole = static_cast<int>(std::lround(seconds));
      std::snprintf(out, sizeof(out), "%d:%02d", whole / 60, whole % 60);
    } else if (std::abs(seconds - std::round(seconds)) < 0.05) {
      std::snprintf(out, sizeof(out), "%ds", static_cast<int>(std::lround(seconds)));
    } else {
      std::snprintf(out, sizeof(out), "%.1fs", seconds);
    }
    return out;
  }

  // What the LEN cell says: GO, a time, or END for "when the cues end".
  std::string trackerStepLengthLabel(int row) const {
    const auto rows = masterTrackerRows();
    if (row < 0 || row >= static_cast<int>(rows.size())) {
      return std::string();
    }
    const Cue* master = masterTrackerCue(rows[row].first, rows[row].second);
    if (!master) {
      return std::string();
    }
    if (master->continueMode == CueContinueMode::AutoFollow) {
      return master->postWaitSeconds > 0.0
        ? "END+" + trackerSecondsLabel(master->postWaitSeconds) : std::string("END");
    }
    if (master->continueMode == CueContinueMode::AutoContinue) {
      return trackerSecondsLabel(master->postWaitSeconds);
    }
    return std::string("GO");
  }

  // Fire one step. When the sequence is playing, arm the clock for the next.
  void fireTrackerRow(int row) {
    const auto rows = masterTrackerRows();
    if (row < 0 || row >= static_cast<int>(rows.size())) {
      return;
    }
    const int masterDeck = rows[row].first;
    // A continue armed on the master deck by an earlier GO from its playlist
    // would fire a step of its own on top of the tracker's clock.
    if (masterDeck != kTrackerStepsDeck) {
      cancelPendingTake(masterDeck);
    }
    fireMasterCue(masterDeck, rows[row].second);
    trackerSquishRow_ = row;
    trackerSquishAtMs_ = SDL_GetTicks();
    if (!trackerPlaying_) {
      trackerClearCountdown();
      return;
    }
    if (!trackerArmStep(row)) {
      trackerPlaying_ = false;
      triggerToast("holding at step " + std::to_string(row + 1) + " - GO to continue");
    }
  }

  // The step after (or before) the playhead, walking past disarmed ones --
  // a disarmed cue does nothing at all, however it is reached. -1 when the
  // sequence has run out and is not looping.
  int trackerNeighbourRow(int direction) const {
    const auto rows = masterTrackerRows();
    const int count = static_cast<int>(rows.size());
    if (count == 0) {
      return -1;
    }
    const int from = trackerPlayheadRow();
    // BACK before anything has fired has nowhere to go back TO -- unless the
    // sequence loops, where the step before the first is the last.
    if (from < 0 && direction < 0 && !project_.trackerLoop) {
      return -1;
    }
    // A step with a JUMP sends GO to that row instead of the next one.
    if (direction > 0 && from >= 0) {
      const Cue* here = masterTrackerCue(rows[from].first, rows[from].second);
      const int to = here ? trackerRowOfStepId(here->trackerJumpStepId) : -1;
      if (to >= 0) {
        const Cue* there = masterTrackerCue(rows[to].first, rows[to].second);
        if (there && there->armed) return to;
      }
    }
    int row = from < 0 ? (direction > 0 ? 0 : count - 1) : from + direction;
    for (int walked = 0; walked < count; ++walked) {
      if (row >= count || row < 0) {
        if (!project_.trackerLoop) {
          return -1;
        }
        row = row >= count ? 0 : count - 1;
      }
      const Cue* master = masterTrackerCue(rows[row].first, rows[row].second);
      if (master && master->armed) {
        return row;
      }
      row += direction;
    }
    return -1;
  }

  void trackerGo() {
    const int next = trackerNeighbourRow(+1);
    if (next < 0) {
      trackerPlaying_ = false;
      trackerClearCountdown();
      triggerToast(masterTrackerRows().empty() ? "the tracker has no steps"
                                               : "end of the sequence");
      return;
    }
    fireTrackerRow(next);
  }

  void trackerBack() {
    const int previous = trackerNeighbourRow(-1);
    if (previous < 0) {
      triggerToast(masterTrackerRows().empty() ? "the tracker has no steps"
                                               : "at the first step");
      return;
    }
    fireTrackerRow(previous);
  }

  // Resume the sequence from where it stands: the current step's length is
  // counted from now, and a step that waits for GO is treated as GO.
  void trackerPlay() {
    if (masterTrackerRows().empty()) {
      triggerToast("the tracker has no steps");
      return;
    }
    trackerPlaying_ = true;
    const int current = trackerPlayheadRow();
    if (current < 0 || !trackerArmStep(current)) {
      trackerGo();
      return;
    }
    triggerToast("playing from step " + std::to_string(current + 1));
  }

  void trackerStop() {
    const bool was = trackerPlaying_;
    trackerPlaying_ = false;
    trackerClearCountdown();
    if (was) {
      triggerToast("sequence stopped");
    }
  }

  // Once a frame, from update().
  void tickTracker() {
    if (trackerPlaying_) {
      serviceTrackerWatches();
    }
    if (!trackerPlaying_ || trackerNextDueSeconds_ < 0.0 ||
        nowSeconds() < trackerNextDueSeconds_) {
      return;
    }
    // The step that was playing has been deleted. "Next" from nowhere is
    // step 1, and jumping back to the top of a show is not what anybody
    // deleting one step meant -- so the sequence stops and says so.
    if (trackerPlayheadRow() < 0) {
      trackerPlaying_ = false;
      trackerClearCountdown();
      triggerToast("the playing step was removed - sequence stopped");
      return;
    }
    const int next = trackerNeighbourRow(+1);
    if (next < 0) {
      trackerPlaying_ = false;
      trackerClearCountdown();
      triggerToast("sequence ended");
      return;
    }
    fireTrackerRow(next);
  }

  // Seconds until PLAY fires the next step, or -1 when it is not counting.
  double trackerRemainingSeconds() const {
    if (!trackerPlaying_ || trackerNextDueSeconds_ < 0.0) {
      return -1.0;
    }
    return std::max(0.0, trackerNextDueSeconds_ - nowSeconds());
  }

  // ---------------------------------------------------------------------
  // Target cues: a cue that acts on another cue.
  //
  // Every verb here borrows focus and calls the ordinary operator path, for
  // the same reason fireMasterCue does. A Target cue must not be a second way
  // of stopping a deck -- it must be the SAME way, reached from the cue list.
  // ---------------------------------------------------------------------------

  // The deck index on a Target cue is a HINT, not the truth. Cue ids are unique
  // across the show, so a victim that was dragged to another deck is still
  // found rather than reported broken. The hint is only there to make the
  // common case a two-element scan instead of a whole-show one.
  bool resolveTargetCue(const Cue& target, int& outDeck, int& outIndex) const {
    if (target.targetCueId.empty()) {
      return false;
    }
    const int hinted = findCueIndexById(target.targetDeckIndex, target.targetCueId);
    if (hinted >= 0) {
      outDeck = target.targetDeckIndex;
      outIndex = hinted;
      return true;
    }
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const int idx = findCueIndexById(d, target.targetCueId);
      if (idx >= 0) {
        outDeck = d;
        outIndex = idx;
        return true;
      }
    }
    return false;
  }

  // A PANEL MAP IS A STATIC PATTERN, built once when the cue is taken. So a
  // tile-size edit has to ask for the rebuild itself: without this the control
  // moves a number in the inspector and the wall carries on showing the old
  // grid, which is the "control that does nothing" bug in its purest form.
  // Asks about the deck's ACTIVE cue, not the selected one: with several cues
  // selected the edit reaches them all, and the one on air may be any of them.
  void redrawLivePanelMap() {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    Deck& deck = project_.decks[deckIndex];
    if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) {
      return;
    }
    const Cue& live = deck.cues[deck.activeIndex];
    if (live.kind != CueKind::Pattern || stripPatternMotionSuffix(normalizePatternTypeId(live.path)) != "panel-map") {
      return;
    }
    MediaEngine* engine = mediaEngineForDeck(deckIndex);
    if (engine && engine->hasPictureToShow()) {   // editing must not relight a STOPped deck
      engine->rebuildPatternFrame(live, static_cast<double>(SDL_GetTicks()) / 1000.0);
    }
  }

  // ── Fade cue edits ────────────────────────────────────────────────────
  //
  // Every one of these guards on the KIND. A fade control that quietly edited
  // a video cue's fields would be invisible until the show file came back
  // carrying a ramp nobody put there.
  Cue* selectedFadeCue() {
    Cue* cue = selectedCueMutable();
    return (cue && cue->kind == CueKind::Fade) ? cue : nullptr;
  }

  void cycleFadeWhat() {
    Cue* cue = selectedFadeCue();
    if (!cue) {
      return;
    }
    // The original three, then the four per-cue color targets added
    // alongside CueFadeWhat::CueHue -- same cycle shape as cycleFadeCurve
    // just below, extended rather than replaced with a picker, so a fade
    // cue's row still behaves like every other cycled row in this file.
    switch (cue->fadeWhat) {
      case CueFadeWhat::DeckOpacity:   cue->fadeWhat = CueFadeWhat::DeckVolume; break;
      case CueFadeWhat::DeckVolume:    cue->fadeWhat = CueFadeWhat::MasterDimmer; break;
      case CueFadeWhat::MasterDimmer:  cue->fadeWhat = CueFadeWhat::CueBrightness; break;
      case CueFadeWhat::CueBrightness: cue->fadeWhat = CueFadeWhat::CueContrast; break;
      case CueFadeWhat::CueContrast:   cue->fadeWhat = CueFadeWhat::CueSaturation; break;
      case CueFadeWhat::CueSaturation: cue->fadeWhat = CueFadeWhat::CueHue; break;
      case CueFadeWhat::CueHue:        cue->fadeWhat = CueFadeWhat::CueEffectKnob; break;
      case CueFadeWhat::CueEffectKnob: cue->fadeWhat = CueFadeWhat::CueAudioEffectKnob; break;
      case CueFadeWhat::CueAudioEffectKnob: cue->fadeWhat = CueFadeWhat::CueSpeed; break;
      case CueFadeWhat::CueSpeed:      cue->fadeWhat = CueFadeWhat::DeckOpacity; break;
    }
    markProjectDirty();
    triggerToast(cueFadeWhatLabel(cue->fadeWhat));
  }

  // Which effect a knob fade moves, by its place in the stack (1 = first), and
  // which of its knobs. Kept to the numbers a stack can hold; what is there is
  // only known when the fade fires, on whatever cue the deck is playing.
  void stepFadeEffectSlot(int delta) {
    Cue* cue = selectedFadeCue();
    if (!cue) return;
    cue->fadeEffectSlot = std::clamp(cue->fadeEffectSlot + delta, 1, cueFadeEffectSlotMax(cue->fadeWhat));
    markProjectDirty();
  }
  void cycleFadeEffectKnob() {
    Cue* cue = selectedFadeCue();
    if (!cue) return;
    cue->fadeEffectKnob = (std::clamp(cue->fadeEffectKnob, 0, 4) + 1) % 5;
    markProjectDirty();
    triggerToast(std::string("knob ") + cueFadeKnobName(cue->fadeEffectKnob));
  }

  void cycleFadeCurve() {
    Cue* cue = selectedFadeCue();
    if (!cue) {
      return;
    }
    cue->fadeCurve = cue->fadeCurve == CueFadeCurve::Linear  ? CueFadeCurve::EaseIn
                   : cue->fadeCurve == CueFadeCurve::EaseIn  ? CueFadeCurve::EaseOut
                   : cue->fadeCurve == CueFadeCurve::EaseOut ? CueFadeCurve::SCurve
                                                             : CueFadeCurve::Linear;
    markProjectDirty();
    triggerToast(cueFadeCurveLabel(cue->fadeCurve));
  }

  void nudgeFadeTo(double delta) {
    Cue* cue = selectedFadeCue();
    if (!cue) {
      return;
    }
    cue->fadeToValue = std::clamp(cue->fadeToValue + delta, 0.0, 1.0);
    markProjectDirty();
  }

  void nudgeFadeOver(double delta) {
    Cue* cue = selectedFadeCue();
    if (!cue) {
      return;
    }
    // Floored at zero, not at some minimum: a zero-length fade is a SET, and
    // turning the duration all the way down is how an operator asks for one.
    cue->fadeOverSeconds = std::max(0.0, cue->fadeOverSeconds + delta);
    markProjectDirty();
  }

  void stepFadeDeck(int delta) {
    Cue* cue = selectedFadeCue();
    if (!cue) {
      return;
    }
    const int count = static_cast<int>(project_.decks.size());
    const int next = cue->targetDeckIndex + delta;
    // Off either end means "the deck this cue lives on", which is what a
    // single-deck show wants and should never have to set.
    cue->targetDeckIndex = (next < 0 || next >= count) ? -1 : next;
    markProjectDirty();
  }

  void toggleFadeRestoreAtEnd() {
    Cue* cue = selectedFadeCue();
    if (!cue) {
      return;
    }
    cue->fadeRestoreAtEnd = !cue->fadeRestoreAtEnd;
    markProjectDirty();
    triggerToast(cue->fadeRestoreAtEnd ? "put it back when the ramp lands" : "leave it where it lands");
  }

  void toggleFadeStopWhenDone() {
    Cue* cue = selectedFadeCue();
    if (!cue) {
      return;
    }
    cue->fadeStopWhenDone = !cue->fadeStopWhenDone;
    markProjectDirty();
    triggerToast(cue->fadeStopWhenDone ? "stop when done" : "leave it running");
  }

  void fireSelectedFadeCue() {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size()) ||
        deck.cues[deck.selectedIndex].kind != CueKind::Fade) {
      return;
    }
    (void)fireFadeCue(deckIndex, deck.selectedIndex);
  }

  // ── AUDITION ──────────────────────────────────────────────────────────
  //
  // Play a cue to the operator without sending it anywhere. Deckboy already
  // had the two worlds it needs -- the output's composite and the control
  // window's own preview -- so this is a ROUTE, not a renderer: the deck is
  // skipped by the output compositor, and the preview stops tapping the
  // output and draws the decoder frame instead.
  bool deckIsAuditioning(int deckIndex) const {
    return auditionDeckIndex_ >= 0 && auditionDeckIndex_ == deckIndex;
  }

  bool anyDeckAuditioning() const { return auditionDeckIndex_ >= 0; }

  bool deckIsPreloading(int deckIndex) const {
    return preloadDeckIndex_ >= 0 && preloadDeckIndex_ == deckIndex;
  }

  // The two reasons a deck's picture is deliberately not on its output. One
  // predicate, because the compositor and the preview tap must never disagree
  // about which of them is in force.
  bool deckIsHeldOffOutput(int deckIndex) const {
    return deckIsAuditioning(deckIndex) || deckIsPreloading(deckIndex);
  }

  void clearPreload(bool announce = false) {
    if (preloadDeckIndex_ < 0) {
      return;
    }
    preloadDeckIndex_ = -1;
    preloadCueIndex_ = -1;
    if (announce) {
      triggerToast("preload cleared");
    }
  }

  // Rack a cue paused at a position, decode warm, without the room seeing it.
  //
  // Deckboy could already load a cue paused -- takeSelected(false) does it --
  // but that puts the paused frame straight on the output, so preparing the
  // next cue meant showing it. Held off the output it becomes what it is for:
  // the spin-up paid early so GO is instant.
  std::string preloadSelected(double atSeconds) {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return "no deck";
    }
    Deck& deck = project_.decks[deckIndex];
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
      return "select a cue first";
    }
    // Held off the output BEFORE the rack, for the same reason audition is:
    // set afterwards, one frame of it reaches the output first.
    preloadDeckIndex_ = deckIndex;
    preloadCueIndex_ = deck.selectedIndex;
    preloadStarting_ = true;
    // No transition and no autoplay: this is a rack, not a take. A transition
    // here would animate a picture nobody can see and leave the outgoing cue
    // mid-dissolve.
    takeSelected(false, false);
    preloadStarting_ = false;

    const std::string name = deck.cues[deck.selectedIndex].name;
    if (atSeconds > 0.0) {
      if (MediaEngine* engine = mediaEngineForDeck(deckIndex)) {
        engine->seek(atSeconds, false);
      }
      const std::string did = "preloaded " + name + " at " + formatSeconds(atSeconds);
      triggerToast(did);
      return did;
    }
    const std::string did = "preloaded " + name;
    triggerToast(did);
    return did;
  }

  // Let go of a preloaded cue: it is already racked and already at its
  // position, so this is a play rather than a load. That is the whole point --
  // no decoder spin-up between GO and the first frame.
  bool releasePreloadIfTaking(int deckIndex, int cueIndex) {
    if (!deckIsPreloading(deckIndex) || preloadCueIndex_ != cueIndex) {
      return false;
    }
    clearPreload();
    if (MediaEngine* engine = mediaEngineForDeck(deckIndex)) {
      engine->play();
    }
    return true;
  }


  void endAudition(bool announce = true) {
    if (auditionDeckIndex_ < 0) {
      return;
    }
    const int was = auditionDeckIndex_;
    auditionDeckIndex_ = -1;
    if (announce) {
      triggerToast("audition ended - deck " + std::to_string(was + 1) +
                   " is live again");
    }
  }

  // Take the selected cue with this deck held off the outputs.
  std::string auditionSelected() {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return "no deck";
    }
    Deck& deck = project_.decks[deckIndex];
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
      return "select a cue first";
    }
    // ONE AUDITION AT A TIME. Auditioning a second deck while the first is
    // still held off would black two screens for one look, and the operator
    // cannot see both anyway -- the preview shows the focused deck.
    if (auditionDeckIndex_ >= 0 && auditionDeckIndex_ != deckIndex) {
      endAudition(false);
    }
    // Set BEFORE the take, so the first composited frame is already
    // suppressed. Setting it after let one frame of the cue reach the output,
    // which on a show is the entire thing you were trying to avoid.
    auditionDeckIndex_ = deckIndex;
    auditionStarting_ = true;
    takeSelected(true);
    auditionStarting_ = false;
    const std::string name = deck.cues[deck.selectedIndex].name;
    triggerToast("audition: " + name);
    return name;
  }

#include "app_control_cues.ipp"

  void toggleSelectedCueArmed() {
    Cue* cue = selectedCueMutable();
    if (!cue) {
      return;
    }
    cue->armed = !cue->armed;
    markProjectDirty();
    triggerToast((cue->armed ? "armed: " : "disarmed: ") + cue->name);
  }

  // Step which DECK a target points at. Walking off either end clears the
  // target, the same way stepping a master assignment off the end does -- the
  // control that sets a thing has to be able to unset it.
  void stepTargetDeck(int delta) {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Target) {
      return;
    }
    const int count = static_cast<int>(project_.decks.size());
    const int next = cue->targetDeckIndex + delta;
    if (next < 0 || next >= count) {
      cue->targetDeckIndex = -1;
      cue->targetCueId.clear();
      markProjectDirty();
      return;
    }
    cue->targetDeckIndex = next;
    // Changing deck invalidates the cue: an id from the old deck would resolve
    // through the whole-show fallback and point back where it came from, so
    // the row would read as if the deck had not changed at all.
    cue->targetCueId.clear();
    if (!project_.decks[next].cues.empty()) {
      cue->targetCueId = project_.decks[next].cues[0].id;
    }
    markProjectDirty();
  }

  void stepTargetCue(int delta) {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Target) {
      return;
    }
    const int d = cue->targetDeckIndex;
    if (d < 0 || d >= static_cast<int>(project_.decks.size())) {
      triggerToast("pick a deck first");
      return;
    }
    const Deck& deck = project_.decks[d];
    if (deck.cues.empty()) {
      triggerToast("deck " + std::to_string(d + 1) + " has no cues");
      return;
    }
    const int current = findCueIndexById(d, cue->targetCueId);
    const int next = current + delta;        // -1 + 1 == 0, so "none" steps to the first
    if (next < 0 || next >= static_cast<int>(deck.cues.size())) {
      cue->targetCueId.clear();
      markProjectDirty();
      return;
    }
    cue->targetCueId = deck.cues[next].id;
    markProjectDirty();
  }

  void cycleTargetVerb() {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Target) {
      return;
    }
    static const CueTargetVerb kOrder[] = {
      CueTargetVerb::Start, CueTargetVerb::Stop, CueTargetVerb::Pause,
      CueTargetVerb::Resume, CueTargetVerb::Load, CueTargetVerb::Arm,
      CueTargetVerb::Disarm, CueTargetVerb::Devamp,
      CueTargetVerb::StopAll, CueTargetVerb::PauseAll, CueTargetVerb::ResumeAll,
      CueTargetVerb::Surf,
    };
    const int count = static_cast<int>(sizeof(kOrder) / sizeof(kOrder[0]));
    int at = 0;
    for (int i = 0; i < count; ++i) {
      if (kOrder[i] == cue->targetVerb) {
        at = i;
        break;
      }
    }
    cue->targetVerb = kOrder[(at + 1) % count];
    markProjectDirty();
  }

  void fireSelectedTargetCue() {
    const int deckIndex = project_.focusedDeckIndex;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
      return;
    }
    if (deck.cues[deck.selectedIndex].kind != CueKind::Target) {
      return;
    }
    (void)fireTargetCue(deckIndex, deck.selectedIndex);
  }

  // ── FADE CUES ─────────────────────────────────────────────────────────
  //
  // A fade is a RUN, not a setting: it has a start, a shape and an end, and it
  // has to be able to be interrupted by the next one without either of them
  // getting stuck halfway. So each firing pushes one of these and the update
  // loop walks them, rather than a per-deck "currently fading" flag that two
  // cues would fight over.
  //
  // What a fade moves is deliberately never a field the show file keeps. Deck
  // opacity has a target the app already ramps toward, and deck volume is the
  // engine's runtime level -- so a fade can never leave a saved show quieter
  // or darker than the operator left it.
  struct FadeRun {
    int deckIndex = -1;                     // -1 for master-scope fades
    CueFadeWhat what = CueFadeWhat::DeckOpacity;
    CueFadeCurve curve = CueFadeCurve::Linear;
    double from = 0.0;
    double to = 0.0;
    double durationSeconds = 0.0;
    Uint64 startMs = 0;
    bool stopWhenDone = false;
    // Put the value back to `from` once it has landed (and stopped): a
    // tracker FADE takes a deck out without leaving it silent and invisible
    // for the next cue it plays.
    bool restoreAtEnd = false;
    std::string label;                      // for the toast when it lands
    int effectSlot = 1;                     // knob targets: which effect (1 = first)...
    int effectKnob = 0;                     // ...and which knob (0 amount, 1-4 A-D)
  };
  std::vector<FadeRun> fadeRuns_;

  // THE KNOB a knob fade moves, on the deck's ACTIVE cue: the effect at that
  // position in its picture or audio stack, its amount or A-D. Null when the
  // deck plays nothing or the cue has no effect there -- the fade then says
  // so and does nothing, rather than guessing at another effect.
  float* activeCueEffectKnob(int deckIndex, CueFadeWhat what, int slot, int knob) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return nullptr;
    Deck& deck = project_.decks[deckIndex];
    if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) return nullptr;
    Cue& cue = deck.cues[deck.activeIndex];
    const auto pick = [knob](auto& fx) -> float* {
      return knob == 1 ? &fx.paramA : knob == 2 ? &fx.paramB : knob == 3 ? &fx.paramC
           : knob == 4 ? &fx.paramD : &fx.amount;
    };
    const auto index = static_cast<std::size_t>(slot - 1);
    if (slot < 1) return nullptr;
    if (what == CueFadeWhat::CueEffectKnob) {
      return index < cue.effects.size() ? pick(cue.effects[index]) : nullptr;
    }
    if (what == CueFadeWhat::CueAudioEffectKnob) {
      return index < cue.audioEffects.size() ? pick(cue.audioEffects[index]) : nullptr;
    }
    return nullptr;
  }
  // The same knob, read: a const pair rather than one const_cast, as with
  // activeCueColorField.
  std::optional<double> activeCueEffectKnobValue(int deckIndex, CueFadeWhat what, int slot, int knob) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size()) || slot < 1) return std::nullopt;
    const Deck& deck = project_.decks[deckIndex];
    if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) return std::nullopt;
    const Cue& cue = deck.cues[deck.activeIndex];
    const auto read = [knob](const auto& fx) {
      return static_cast<double>(knob == 1 ? fx.paramA : knob == 2 ? fx.paramB : knob == 3 ? fx.paramC
                                 : knob == 4 ? fx.paramD : fx.amount);
    };
    const auto index = static_cast<std::size_t>(slot - 1);
    if (what == CueFadeWhat::CueEffectKnob && index < cue.effects.size()) return read(cue.effects[index]);
    if (what == CueFadeWhat::CueAudioEffectKnob && index < cue.audioEffects.size()) {
      return read(cue.audioEffects[index]);
    }
    return std::nullopt;
  }

  // The real-world span a per-cue color fade target moves across. Shared by
  // both directions below (normalize on read, denormalize on write) so they
  // cannot drift into disagreeing about what "0.5" means.
  static std::pair<double, double> cueFadeColorRange(CueFadeWhat what) {
    if (what == CueFadeWhat::CueHue) {
      return {-180.0, 180.0};
    }
    return {0.0, 2.0};  // brightness, contrast, saturation all share this one
  }

  // The deck's ACTIVE cue's color field a fade target writes -- there is no
  // live engine setter for these the way DeckVolume has engine->setVolume();
  // syncPixelEffectsFromCue() re-reads the cue every tick and pushes it into
  // the engine, the same path the inspector's own +/- buttons ride, so
  // writing here is enough. Null when the deck has no active cue (nothing to
  // fade) or isn't a valid index. Const/non-const pair rather than one
  // const_cast: each body is three lines, which is not worth the idiom.
  const float* activeCueColorField(int deckIndex, CueFadeWhat what) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return nullptr;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) {
      return nullptr;
    }
    const Cue& cue = deck.cues[deck.activeIndex];
    switch (what) {
      case CueFadeWhat::CueBrightness: return &cue.brightness;
      case CueFadeWhat::CueContrast:   return &cue.contrast;
      case CueFadeWhat::CueSaturation: return &cue.saturation;
      case CueFadeWhat::CueHue:        return &cue.hueShift;
      default: return nullptr;
    }
  }
  float* activeCueColorField(int deckIndex, CueFadeWhat what) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return nullptr;
    }
    Deck& deck = project_.decks[deckIndex];
    if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) {
      return nullptr;
    }
    Cue& cue = deck.cues[deck.activeIndex];
    switch (what) {
      case CueFadeWhat::CueBrightness: return &cue.brightness;
      case CueFadeWhat::CueContrast:   return &cue.contrast;
      case CueFadeWhat::CueSaturation: return &cue.saturation;
      case CueFadeWhat::CueHue:        return &cue.hueShift;
      default: return nullptr;
    }
  }

  // Where a fade would start from RIGHT NOW. Read at fire time rather than
  // stored on the cue: a fade that always started from 100% would jump the
  // level up before taking it down, which is the single most visible way to
  // get a fade wrong.
  double currentFadeValue(int deckIndex, CueFadeWhat what, int slot = 1, int knob = 0) const {
    switch (what) {
      case CueFadeWhat::CueSpeed: {
        const MediaEngine* engine = mediaEngineForDeck(deckIndex);
        return fadeValueFromSpeed(engine ? engine->tapeSpeed() : 1.0);
      }
      case CueFadeWhat::CueEffectKnob:
      case CueFadeWhat::CueAudioEffectKnob:
        return std::clamp(activeCueEffectKnobValue(deckIndex, what, slot, knob).value_or(0.0), 0.0, 1.0);
      case CueFadeWhat::MasterDimmer:
        return std::clamp(project_.masterDimmer, 0.0, 1.0);
      case CueFadeWhat::DeckVolume: {
        const MediaEngine* engine = mediaEngineForDeck(deckIndex);
        return engine ? std::clamp(static_cast<double>(engine->volume()), 0.0, 1.0) : 0.0;
      }
      case CueFadeWhat::CueBrightness:
      case CueFadeWhat::CueContrast:
      case CueFadeWhat::CueSaturation:
      case CueFadeWhat::CueHue: {
        const auto [lo, hi] = cueFadeColorRange(what);
        const float* field = activeCueColorField(deckIndex, what);
        // No active cue to read from: the default every one of these fields
        // already arrives at (1.0 for the first three, 0.0 for hue), not 0 —
        // a fade with nothing to act on should not report black/no-grade.
        const double v = field ? static_cast<double>(*field)
                               : (what == CueFadeWhat::CueHue ? 0.0 : 1.0);
        return std::clamp((v - lo) / (hi - lo), 0.0, 1.0);
      }
      case CueFadeWhat::DeckOpacity:
        break;
    }
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return 0.0;
    }
    return std::clamp(static_cast<double>(project_.decks[deckIndex].playlistOpacity), 0.0, 1.0);
  }

  // SPEED's normalized value and the speed itself: 0.25x at 0, 1x at the
  // middle, 4x at 1, an octave a quarter of the way.
  static double fadeSpeedFromValue(double value) {
    return std::pow(2.0, 4.0 * std::clamp(value, 0.0, 1.0) - 2.0);
  }
  static double fadeValueFromSpeed(double speed) {
    return std::clamp((std::log2(std::clamp(speed, 0.25, 4.0)) + 2.0) / 4.0, 0.0, 1.0);
  }

  void applyFadeValue(int deckIndex, CueFadeWhat what, double value, int slot = 1, int knob = 0) {
    value = std::clamp(value, 0.0, 1.0);
    switch (what) {
      case CueFadeWhat::CueSpeed:
        if (MediaEngine* engine = mediaEngineForDeck(deckIndex)) {
          engine->setTapeSpeed(fadeSpeedFromValue(value));
        }
        return;
      case CueFadeWhat::CueEffectKnob:
      case CueFadeWhat::CueAudioEffectKnob:
        // The cue's own field, as the inspector's knob writes it: the picture
        // path and the audio thread both pick it up from the next sync.
        if (float* field = activeCueEffectKnob(deckIndex, what, slot, knob)) {
          *field = static_cast<float>(value);
          markProjectDirty();
        }
        return;
      case CueFadeWhat::MasterDimmer:
        project_.masterDimmer = value;
        return;
      case CueFadeWhat::DeckVolume:
        if (MediaEngine* engine = mediaEngineForDeck(deckIndex)) {
          engine->setVolume(static_cast<float>(value));
        }
        return;
      case CueFadeWhat::CueBrightness:
      case CueFadeWhat::CueContrast:
      case CueFadeWhat::CueSaturation:
      case CueFadeWhat::CueHue: {
        const auto [lo, hi] = cueFadeColorRange(what);
        if (float* field = activeCueColorField(deckIndex, what)) {
          *field = static_cast<float>(lo + value * (hi - lo));
          markProjectDirty();
        }
        return;
      }
      case CueFadeWhat::DeckOpacity:
        break;
    }
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    project_.decks[deckIndex].playlistOpacity = static_cast<float>(value);
    // AND THE TARGET, every tick. The app already ramps playlistOpacity toward
    // deckPlaylistOpacityTargets_ at the DECK's fade rate; leaving that target
    // where it was would have the two pulling in opposite directions and the
    // fade would never arrive. Writing both means the old ramp sees no error
    // and stands down while this one owns the value.
    setDeckPlaylistOpacityTarget(deckIndex, static_cast<float>(value));
  }

  // One fade per deck per thing. A new fade on the same pair replaces the old
  // one from wherever it had got to, which is what an operator means when they
  // fire a fade up in the middle of a fade down.
  // A knob is its own thing: a fade on effect 1's amount leaves one on
  // effect 2's A running.
  void cancelFadesFor(int deckIndex, CueFadeWhat what, int slot = 1, int knob = 0) {
    fadeRuns_.erase(std::remove_if(fadeRuns_.begin(), fadeRuns_.end(),
                                   [&](const FadeRun& f) {
                                     return f.deckIndex == deckIndex && f.what == what &&
                                            (!cueFadeWhatIsKnob(what) ||
                                             (f.effectSlot == slot && f.effectKnob == knob));
                                   }),
                    fadeRuns_.end());
  }

  // STOP means stop. Anything this deck was fading dies with it, for the same
  // reason a pending take does -- otherwise a fade lands seconds later on an
  // operator who thought they had stopped the show.
  void cancelFadesForDeck(int deckIndex) {
    fadeRuns_.erase(std::remove_if(fadeRuns_.begin(), fadeRuns_.end(),
                                   [&](const FadeRun& f) {
                                     return f.deckIndex == deckIndex;
                                   }),
                    fadeRuns_.end());
  }

  // Returns what it did, or why it did nothing (and sets *refused, so the
  // wire can answer ERR rather than OK).
  std::string fireFadeCue(int deckIndex, int cueIndex, bool* refused = nullptr) {
    if (refused) *refused = true;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return "no deck";
    }
    Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return "no cue";
    }
    const Cue fading = deck.cues[cueIndex];

    // A fade with no deck named acts on the deck it lives on, which is what a
    // single-deck show wants and never has to be set.
    int victimDeck = fading.targetDeckIndex;
    if (victimDeck < 0 || victimDeck >= static_cast<int>(project_.decks.size())) {
      victimDeck = deckIndex;
    }
    if (fading.fadeWhat == CueFadeWhat::MasterDimmer) {
      victimDeck = -1;                      // master scope: no deck owns it
    }

    FadeRun run;
    run.deckIndex = victimDeck;
    run.what = fading.fadeWhat;
    run.curve = fading.fadeCurve;
    run.effectSlot = std::max(1, fading.fadeEffectSlot);
    run.effectKnob = std::clamp(fading.fadeEffectKnob, 0, 4);
    // A KNOB NOBODY HAS. The effect is looked for on the cue that deck is
    // playing NOW; if there is none at that position the fade says so and
    // does nothing, rather than moving some other effect's knob.
    if (cueFadeWhatIsKnob(run.what) &&
        !activeCueEffectKnob(victimDeck, run.what, run.effectSlot, run.effectKnob)) {
      const std::string why = std::string("nothing to fade: the cue deck ") + std::to_string(victimDeck + 1) +
                              " is playing has no " +
                              (run.what == CueFadeWhat::CueAudioEffectKnob ? "audio effect " : "effect ") +
                              std::to_string(run.effectSlot);
      triggerToast(why, ToastKind::Warning, kToastReadableMs);
      return why;
    }
    if (refused) *refused = false;
    run.from = currentFadeValue(victimDeck, fading.fadeWhat, run.effectSlot, run.effectKnob);
    run.to = std::clamp(fading.fadeToValue, 0.0, 1.0);
    run.durationSeconds = std::max(0.0, fading.fadeOverSeconds);
    run.startMs = SDL_GetTicks();
    run.stopWhenDone = fading.fadeStopWhenDone;
    run.restoreAtEnd = fading.fadeRestoreAtEnd;
    run.label = fading.name;

    cancelFadesFor(victimDeck, fading.fadeWhat, run.effectSlot, run.effectKnob);

    char pct[16];
    if (run.what == CueFadeWhat::CueSpeed) {
      std::snprintf(pct, sizeof(pct), "%.2fx", fadeSpeedFromValue(run.to));
    } else {
      std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(std::lround(run.to * 100.0)));
    }
    std::string target = run.what == CueFadeWhat::CueSpeed ? std::string("speed") : cueFadeWhatLabel(run.what);
    if (cueFadeWhatIsKnob(run.what)) {
      target = std::string(run.what == CueFadeWhat::CueAudioEffectKnob ? "audio effect " : "effect ") +
               std::to_string(run.effectSlot) + " " + cueFadeKnobName(run.effectKnob);
    }
    const std::string did = target + " -> " + pct + " over " + formatSeconds(run.durationSeconds);

    // A ZERO-LENGTH FADE IS A SET, and must land on this tick rather than
    // waiting for the next one -- a fade cue with the duration turned all the
    // way down is how an operator asks for a snap.
    if (run.durationSeconds <= 0.0) {
      applyFadeValue(run.deckIndex, run.what, run.to, run.effectSlot, run.effectKnob);
      if (run.stopWhenDone) {
        finishFadeStop(run.deckIndex);
      }
      // A snap that restores is a stop that leaves the deck ready, as the
      // tracker's FADE with no time.
      if (run.restoreAtEnd) {
        applyFadeValue(run.deckIndex, run.what, run.from, run.effectSlot, run.effectKnob);
      }
      triggerToast(did);
      return did;
    }
    fadeRuns_.push_back(run);
    triggerToast(did);
    return did;
  }

  void finishFadeStop(int deckIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const int savedFocus = project_.focusedDeckIndex;
    project_.focusedDeckIndex = deckIndex;
    stopTransport();
    project_.focusedDeckIndex = savedFocus;
  }

  // Called once a tick. Walks backwards so a run can be erased in place.
  void serviceFades() {
    if (fadeRuns_.empty()) {
      return;
    }
    const Uint64 now = SDL_GetTicks();
    for (int i = static_cast<int>(fadeRuns_.size()) - 1; i >= 0; --i) {
      FadeRun& run = fadeRuns_[static_cast<std::size_t>(i)];
      const double elapsed = static_cast<double>(now - run.startMs) / 1000.0;
      const double raw = run.durationSeconds > 0.0 ? elapsed / run.durationSeconds : 1.0;
      if (raw >= 1.0) {
        // LANDS EXACTLY ON THE TARGET. Interpolating one last time would leave
        // it a fraction short, and "the fade ends at 0.3% instead of black" is
        // the kind of thing nobody sees in rehearsal and everybody sees on the
        // night.
        applyFadeValue(run.deckIndex, run.what, run.to, run.effectSlot, run.effectKnob);
        const bool stop = run.stopWhenDone;
        const int deckIndex = run.deckIndex;
        const std::string label = run.label;
        const bool restore = run.restoreAtEnd;
        const CueFadeWhat what = run.what;
        const double from = run.from;
        const int slot = run.effectSlot, knob = run.effectKnob;
        fadeRuns_.erase(fadeRuns_.begin() + i);
        if (stop) {
          finishFadeStop(deckIndex);
        }
        if (restore) {
          applyFadeValue(deckIndex, what, from, slot, knob);
        }
        // Stopping a deck cancels its other fades (cancelFadesForDeck), so
        // the list can be shorter than where this backwards walk stands.
        // Without this the next pass read past its end: a heap corruption the
        // tracker's FADE found, the first thing to run two fades on one deck
        // that end together.
        i = std::min(i, static_cast<int>(fadeRuns_.size()));
        showLog("FADE DONE", label);
        continue;
      }
      const double shaped = applyCueFadeCurve(run.curve, raw);
      applyFadeValue(run.deckIndex, run.what, run.from + (run.to - run.from) * shaped,
                     run.effectSlot, run.effectKnob);
    }
  }

  // What is fading, for the operator and for a remote caller. Derived, like
  // everything else that answers a question about now.
  std::string fadeRunSummary() const {
    if (fadeRuns_.empty()) {
      return "nothing fading";
    }
    const Uint64 now = SDL_GetTicks();
    std::ostringstream out;
    bool first = true;
    for (const FadeRun& run : fadeRuns_) {
      if (!first) {
        out << " | ";
      }
      first = false;
      const double elapsed = static_cast<double>(now - run.startMs) / 1000.0;
      const double left = std::max(0.0, run.durationSeconds - elapsed);
      if (run.deckIndex >= 0) {
        out << "deck " << (run.deckIndex + 1) << " ";
      }
      out << cueFadeWhatLabel(run.what) << " " << formatSeconds(left) << " left";
    }
    return out.str();
  }

  // STOP / PAUSE / RESUME EVERY DECK. Each deck is stopped the way its own
  // STOP stops it (a cue with a fade-out fades), so "all" is nothing more
  // than the per-deck action applied to every deck that has something on.
  // Returns how many decks it acted on.
  int transportAllDecks(CueTargetVerb verb) {
    const int savedFocus = project_.focusedDeckIndex;
    int acted = 0;
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const MediaEngine* engine = mediaEngineForDeck(d);
      if (!engine || project_.decks[static_cast<std::size_t>(d)].activeIndex < 0) continue;
      const TransportState state = engine->state();
      const bool playing = state == TransportState::Playing;
      const bool paused = state == TransportState::Paused;
      if (verb == CueTargetVerb::PauseAll && !playing) continue;
      if (verb == CueTargetVerb::ResumeAll && !paused) continue;
      if (verb == CueTargetVerb::StopAll && !playing && !paused) continue;
      project_.focusedDeckIndex = d;
      if (verb == CueTargetVerb::StopAll) stopTransport();
      else if (verb == CueTargetVerb::PauseAll) pauseTransport();
      else playTransport();
      ++acted;
    }
    project_.focusedDeckIndex = savedFocus;
    return acted;
  }

  std::string fireTargetCue(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return "no deck";
    }
    Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return "no cue";
    }
    // Copied for the same reason a master copies its plan: acting on the
    // victim's deck can reallocate any cue vector under a reference.
    const Cue targeting = deck.cues[cueIndex];

    if (cueTargetVerbIsAll(targeting.targetVerb)) {
      const int acted = transportAllDecks(targeting.targetVerb);
      const std::string did = std::string(cueTargetVerbLabel(targeting.targetVerb)) + ": " +
                              std::to_string(acted) + (acted == 1 ? " deck" : " decks");
      triggerToast(did);
      return did;
    }

    int victimDeck = -1;
    int victimIndex = -1;
    if (!resolveTargetCue(targeting, victimDeck, victimIndex)) {
      const std::string why = targeting.targetCueId.empty()
                                ? "targets nothing"
                                : "target cue is gone";
      triggerToast(targeting.name + ": " + why);
      return why;
    }
    // A TARGET MAY NOT TARGET A TARGET. Two pointing at each other would
    // recurse until the stack gave out, which is the same reason a master
    // refuses to fire a master.
    if (project_.decks[victimDeck].cues[victimIndex].kind == CueKind::Target) {
      const std::string why = "a target cannot target another target";
      triggerToast(targeting.name + ": " + why);
      return why;
    }
    const std::string victimName = project_.decks[victimDeck].cues[victimIndex].name;
    const char* verbLabel = cueTargetVerbLabel(targeting.targetVerb);

    // Into the Surf on air: the cue's picture, words or first frame goes in the water.
    if (targeting.targetVerb == CueTargetVerb::Surf) {
      if (surfOnAirCount() == 0) {
        const std::string why = std::string(verbLabel) + ": no Surf is on air";
        triggerToast(why);
        return why;
      }
      std::string why;
      if (!surfThrowCue(project_.decks[victimDeck].cues[victimIndex], -1.0f, why)) {
        why = std::string(verbLabel) + ": " + victimName + ": " + why;
        triggerToast(why);
        return why;
      }
      const std::string did = std::string(verbLabel) + ": " + victimName;
      triggerToast(did);
      return did;
    }

    // Arm and disarm are edits, not transport: they change the victim and stop.
    if (targeting.targetVerb == CueTargetVerb::Arm ||
        targeting.targetVerb == CueTargetVerb::Disarm) {
      const bool arm = targeting.targetVerb == CueTargetVerb::Arm;
      project_.decks[victimDeck].cues[victimIndex].armed = arm;
      markProjectDirty();
      const std::string did = std::string(verbLabel) + ": " + victimName;
      triggerToast(did);
      return did;
    }

    // STOP, PAUSE AND RESUME ACT ON A DECK, and the named cue is the only
    // thing that makes them mean anything. If something else has since been
    // taken on that deck, a Stop target would stop THAT -- a cue labelled
    // "stop the walk-in music" killing the keynote. Refuse instead: a target
    // whose victim is not on air has nothing to do.
    const bool needsVictimLive = targeting.targetVerb == CueTargetVerb::Stop ||
                                 targeting.targetVerb == CueTargetVerb::Pause ||
                                 targeting.targetVerb == CueTargetVerb::Resume;
    if (needsVictimLive && project_.decks[victimDeck].activeIndex != victimIndex) {
      const std::string why = std::string(verbLabel) + ": " + victimName +
                              " is not on air";
      triggerToast(why);
      return why;
    }

    const int savedFocus = project_.focusedDeckIndex;
    project_.focusedDeckIndex = victimDeck;
    switch (targeting.targetVerb) {
      case CueTargetVerb::Start:
        selectCueInDeck(victimDeck, victimIndex, false, false);
        takeSelected(true);
        break;
      case CueTargetVerb::Load:
        // Selects and stands by without taking: the next GO on that deck
        // fires it. This is the verb that lets one list drive another's
        // running order without also firing it.
        selectCueInDeck(victimDeck, victimIndex, false, false);
        setStandbyIndex(victimDeck, victimIndex, false);
        break;
      case CueTargetVerb::Stop:
        stopTransport();
        break;
      case CueTargetVerb::Pause:
        pauseTransport();
        break;
      case CueTargetVerb::Resume:
        playTransport();
        break;
      case CueTargetVerb::Devamp:
        // Only the cue that is playing can be let out of its loop; devamping
        // one that is merely in the list would arm a surprise for later.
        if (project_.decks[victimDeck].activeIndex == victimIndex) {
          devampDeck(victimDeck);
        }
        break;
      case CueTargetVerb::Arm:
      case CueTargetVerb::Disarm:
      case CueTargetVerb::StopAll:
      case CueTargetVerb::PauseAll:
      case CueTargetVerb::ResumeAll:
      case CueTargetVerb::Surf:
        break;                                // handled above
    }
    project_.focusedDeckIndex = savedFocus;
    const std::string did = std::string(verbLabel) + ": " + victimName;
    triggerToast(did);
    return did;
  }

  // ── THE OUTGOING TAIL: A PLAYING CUE KEEPS PLAYING THROUGH THE TRANSITION ─
  //
  // A cue that is PLAYING when the next one is taken with a transition keeps
  // playing under it, picture and sound, and its sound fades out over the
  // transition. A cue that has already ended, or is paused, holds its last
  // picture as it always has -- that is the hold, not a freeze. (James,
  // 2026-10-21. Before this, every crossfade out of a playing video froze it
  // and cut its sound at GO.) See DeckRuntime::OutgoingTail and
  // MediaEngine::beginLiveOutgoing for the mechanism.
  //
  // Only where the hand-off is clean, and the old hold everywhere else:
  //   - video and audio FILES. A camera, capture card or stream would stay
  //     open under the tail while the incoming cue may want the same device,
  //     port or source;
  //   - an outgoing cue with no grade or picture effects. The deck's own layer
  //     applies a cue's look to every frame; the transition draws the tail's
  //     picture as it was decoded, which would drop the look mid-fade;
  //   (ASIO is fine: each engine has its own source in the ASIO mix, so the
  //   tail keeps its own and fades in it -- see makeAsioSink.)
  //   - not while the deck's named device is missing, where opening a second
  //     set of streams would announce the fallback again at every take.
  bool outgoingCueShouldKeepPlaying(int deckIndex, double transitionSeconds,
                                    TransitionStyle style) {
    if (transitionSeconds <= 0.0001 || style == TransitionStyle::Cut) {
      return false;
    }
    DeckRuntime* rt = runtimeForDeck(deckIndex);
    if (!rt || !rt->mediaEngine ||
        rt->audioDeviceInUse != trim(project_.decks[deckIndex].audioOutputDeviceName)) {
      return false;
    }
    const MediaEngine& engine = *rt->mediaEngine;
    const Cue* cue = engine.activeCue();
    if (!cue) return false;
    // A FILE plays on (video, sound, a still whose look moves). So does a
    // picture Deckboy MAKES (a moving pattern, a video synth, a timer): until
    // 12-12 those, and every cue with effects or a grade, froze for the
    // length of the transition out of them -- the pause before every take
    // away from Super Ripple. Live inputs (camera, capture, NDI, streams, a
    // browser) still freeze: their device cannot be opened twice.
    const bool file = (cue->kind == CueKind::Video || cue->kind == CueKind::Audio || cue->kind == CueKind::Image) &&
                      cue->path.find("://") == std::string::npos;
    const bool made = cue->kind == CueKind::VideoSynth || cue->kind == CueKind::Timer ||
                      (cue->kind == CueKind::Pattern && normalizePatternTypeId(cue->path) != "isf" &&   // ISF draws on the card only
                       (patternTypeIsAnimated(cue->path) || deckboy::params::paramLfosOn(*cue)));
    if (!file && !made) return false;
    if (cue->kind == CueKind::Video || cue->kind == CueKind::Audio) {
      if (engine.state() != TransportState::Playing || engine.reachedEndPending()) return false;
    } else if (!engine.hasPictureToShow()) {
      return false;
    }
    if (!tailNeedsLook(*cue)) {
      return cue->kind != CueKind::Image;   // a still with no look: the frozen hold is the same picture
    }
    if (cue->kind == CueKind::Image && !tailLookAnimates(*cue)) return false;
    // The look is made from the tail's own frames (tailLookFrame): not for a
    // driver puppet or text mode, which belong to the playlist, nor for a
    // frame that cannot become RGBA here.
    if (!cue->motionDriverPath.empty()) return false;
    for (const auto& fx : cue->effects) {
      if (fx.kind == deckboy::effects::CueEffectKind::TextMode && !fx.bypassed) return false;
    }
    const DecodedFrame* frame = engine.currentFrame();
    if (!frame) return false;
    if (frame->format == FramePixelFormat::RGBA32) return frame->isGpu() || !frame->pixels.empty();
#if DECKBOY_INPROC_DECODE
    if (frame->format == FramePixelFormat::NV12 && frame->isGpu()) return true;
#endif
    return frame->format == FramePixelFormat::NV12 && !frame->pixels.empty() && !frame->isGpu();
  }

  // ── THE OUTGOING CUE'S LOOK, LIVE ─────────────────────────────────────
  //
  // A tail with a grade or effects is handed to the transition already
  // finished: each new frame is graded and run through its effect stack here,
  // at the size the output drew it (layerFxShrink_), with the effects'
  // memory it had on air (moved at the take, see takeSelected). Every
  // transition style then draws it as it draws any held picture.
  std::vector<std::vector<std::uint8_t>> pendingTailEffectState_;   // the outgoing cue's, between the take's reset and the hand-off
  static constexpr int kTailIndexBase = 1 << 19;   // clear of playlists, lanes and kGpuTransitionSlotBase
  static int tailIndexFor(int ownerIndex) { return kTailIndexBase + ownerIndex; }
  // The runtime a take in this playlist is taking for: the playlist, or the
  // lane swapped into it (takeIntoLane).
  int takeOwnerIndex(int deckIndex) {
    const DeckRuntime* rt = runtimeForDeck(deckIndex);
    const int slot = rt && rt->slot ? rt->slot->load(std::memory_order_relaxed) : -1;
    return slot >= 0 ? slot : deckIndex;
  }
  static bool tailNeedsLook(const Cue& cue) {
    return cueHasPixelEffects(cue) || deckboy::effects::cueEffectStackActive(cue.effects);
  }
  static bool tailLookAnimates(const Cue& cue) {
    return deckboy::effects::cueEffectStackAnimates(cue.effects) ||
           deckboy::effects::cueEffectStackHasLfo(cue.effects);
  }

  bool tailLookFrame(int ownerIndex, MediaEngine& tailEngine, const Cue& cue, const DecodedFrame& frame,
                     DecodedFrame& out, bool runStack) {
    // RGBA first: a decode on the card comes down, NV12 is converted.
    const DecodedFrame* src = &frame;
    DecodedFrame cpu;
#if DECKBOY_INPROC_DECODE
    if (src->isGpu()) {
      if (src->format != FramePixelFormat::NV12 || !deckboy::libav::downloadGpuFrameNV12(*src, cpu)) return false;
      cpu.index = src->index;
      src = &cpu;
    }
#else
    if (src->isGpu()) return false;
#endif
    DecodedFrame rgba;
    if (src->format == FramePixelFormat::NV12) {
      if (src->pixels.size() < static_cast<std::size_t>(src->width) * src->height * 3 / 2) return false;
      rgba.width = src->width;
      rgba.height = src->height;
      rgba.pixels.resize(static_cast<std::size_t>(src->width) * src->height * 4);
      if (!SDL_ConvertPixelsAndColorspace(src->width, src->height, SDL_PIXELFORMAT_NV12, frameColorspace(*src), 0,
                                          src->pixels.data(), src->width, SDL_PIXELFORMAT_RGBA32,
                                          SDL_COLORSPACE_SRGB, 0, rgba.pixels.data(), src->width * 4)) {
        return false;
      }
      src = &rgba;
    } else if (src->format != FramePixelFormat::RGBA32 || src->pixels.empty()) {
      return false;
    }
    // At the size the output drew this cue: its effects were tuned to it.
    int shrink = 1;
    if (auto it = layerFxShrink_.find(ownerIndex); it != layerFxShrink_.end()) shrink = std::clamp(it->second, 1, 8);
    int w = src->width, h = src->height;
    if (shrink > 1 && w >= 16 * shrink && h >= 16 * shrink) {
      deckboy::effects::shrinkRgbaBox(src->pixels.data(), src->width, src->height, shrink, out.pixels, w, h);
    } else {
      shrink = 1;
      out.pixels = src->pixels;
    }
    applyCueVisualEffectsToPixels(out.pixels, cue);
    if (runStack && deckboy::effects::cueEffectStackActive(cue.effects)) {
      deckboy::effects::CueEffectContext fxCtx;
      fxCtx.width = w;
      fxCtx.height = h;
      fxCtx.pixelScale = 1.0 / shrink;
      fxCtx.frameIndex = (tailLookAnimates(cue) && isDefaultStillDurationCueKind(cue.kind))
                           ? motionDriverFrameCounter_ : frame.index;
      fxCtx.seconds = lfoSeconds_;
      fxCtx.effectState = effectStateForDeck(tailIndexFor(ownerIndex), cue.effects.size());
      fxCtx.stateHold = false;   // the tail's one consumer
      std::vector<float>& trace = deckAudioTraceScratch(tailIndexFor(ownerIndex));
      if (deckboy::effects::cueEffectStackDrawsWithAudio(cue.effects)) {
        tailEngine.copyRecentProgramAudio(trace);
        fxCtx.audioSamples = trace.empty() ? nullptr : trace.data();
        fxCtx.audioSampleCount = trace.size();
      }
      std::vector<deckboy::effects::CueEffect> modulated;
      const deckboy::effects::LfoTakeScope onceFrom(cue.id);
      const bool moving = deckboy::effects::modulateCueEffectStack(cue.effects, lfoSeconds_, lfoBeats_, modulated,
                                                                   tailEngine.programAudioLevel01());
      deckboy::effects::applyCueEffectStack(out.pixels, moving ? modulated : cue.effects, fxCtx);
    }
    out.width = w;
    out.height = h;
    out.logicalWidth = shrink > 1 ? src->width : 0;
    out.logicalHeight = shrink > 1 ? src->height : 0;
    out.format = FramePixelFormat::RGBA32;
    out.colorspace = SDL_COLORSPACE_SRGB;
    return true;
  }

  // ── SEQUENCES ─────────────────────────────────────────────────────────
  //
  // One button, several commands, with waits between them:
  //
  //   SEQ DMXCUE FIRE wash ; DECK 1 TAKE 1 ; WAIT 2.5 ; DECK 3 TAKE 1 ; WAIT GO ; DECK 2 TAKE 2
  //
  // Each step is any command the remote takes. WAIT <seconds> pauses; WAIT GO
  // holds until the same button is pressed again. On a DASH tile the tile
  // shows which step it is on and fills as it goes; pressing it while it runs
  // stops it, and pressing it while it waits for GO carries on. A step that is
  // itself a SEQ is refused, so a sequence cannot start itself forever.
  // One run per owner: a DASH tile index, or -1 for one started directly.
  struct SequenceRun {
    int owner = -1;
    std::vector<std::string> steps;
    std::size_t next = 0;        // the step to run next
    double dueAtSeconds = 0.0;   // nowSeconds() when the next step may run
    bool waitingForGo = false;   // held at a WAIT GO until pressed again
  };

  static std::vector<std::string> splitSequenceSteps(const std::string& text) {
    std::vector<std::string> steps;
    std::size_t from = 0;
    for (;;) {
      const std::size_t semi = text.find(';', from);
      std::string step = trim(text.substr(from, semi == std::string::npos ? std::string::npos : semi - from));
      if (!step.empty()) steps.push_back(step);
      if (semi == std::string::npos) break;
      from = semi + 1;
    }
    return steps;
  }

  static std::string sequenceStepVerb(const std::string& step) {
    return toUpper(step.substr(0, step.find(' ')));
  }

  static std::string sequenceWaitArg(const std::string& step) {
    return toUpper(trim(step.substr(std::min(step.size(), std::size_t {4}))));
  }

  const SequenceRun* sequenceRunFor(int owner) const {
    if (owner < 0) return nullptr;
    for (const SequenceRun& run : sequenceRuns_) {
      if (run.owner == owner) return &run;
    }
    return nullptr;
  }

  // Start a sequence, or -- pressed again on the button that owns one --
  // carry on from a WAIT GO, or stop it.
  bool startSequence(int owner, const std::string& text, std::string& reply) {
    for (std::size_t r = 0; owner >= 0 && r < sequenceRuns_.size(); ++r) {
      SequenceRun& running = sequenceRuns_[r];
      if (running.owner != owner) continue;
      if (running.waitingForGo) {
        running.waitingForGo = false;
        running.dueAtSeconds = nowSeconds();
        reply = "GO";
        serviceSequences();
        return true;
      }
      sequenceRuns_.erase(sequenceRuns_.begin() + static_cast<std::ptrdiff_t>(r));
      triggerToast("sequence stopped");
      reply = "stopped";
      return true;
    }
    std::vector<std::string> steps = splitSequenceSteps(text);
    if (steps.empty()) {
      reply = "a sequence needs at least one step";
      return false;
    }
    for (const std::string& step : steps) {
      const std::string verb = sequenceStepVerb(step);
      if (verb == "SEQ" || verb == "SEQUENCE") {
        reply = "a sequence cannot start another sequence";
        return false;
      }
      if (verb == "WAIT") {
        const std::string arg = sequenceWaitArg(step);
        if (arg != "GO" && (arg.empty() || arg.find_first_not_of("0123456789.") != std::string::npos)) {
          reply = "WAIT takes seconds or GO: " + step;
          return false;
        }
      }
    }
    SequenceRun run;
    run.owner = owner;
    run.steps = std::move(steps);
    run.dueAtSeconds = nowSeconds();
    reply = std::to_string(run.steps.size()) + " steps";
    sequenceRuns_.push_back(std::move(run));
    serviceSequences();            // the first steps go now, not next frame
    return true;
  }

  void stopAllSequences() {
    sequenceRuns_.clear();
  }

  // Once a frame, from update(). Indices, not references: a step can start
  // or stop sequences while it runs.
  void serviceSequences() {
    const double now = nowSeconds();
    std::size_t r = 0;
    while (r < sequenceRuns_.size()) {
      bool done = false;
      for (int guard = 0; guard < 64 && r < sequenceRuns_.size(); ++guard) {
        SequenceRun& run = sequenceRuns_[r];
        if (run.waitingForGo || now < run.dueAtSeconds) break;
        if (run.next >= run.steps.size()) {
          done = true;
          break;
        }
        const std::string step = run.steps[run.next++];
        if (sequenceStepVerb(step) == "WAIT") {
          const std::string arg = sequenceWaitArg(step);
          if (arg == "GO") {
            run.waitingForGo = true;
            triggerToast("sequence waiting - press it again for GO");
          } else {
            run.dueAtSeconds = now + std::atof(arg.c_str());
          }
          continue;
        }
        const int keepOwner = sequenceOwnerHint_;
        sequenceOwnerHint_ = -1;
        const std::size_t before = sequenceRuns_.size();
        handleRemoteCommand(step);
        sequenceOwnerHint_ = keepOwner;
        if (sequenceRuns_.size() != before) break;   // the step changed the list
      }
      if (done && r < sequenceRuns_.size()) {
        sequenceRuns_.erase(sequenceRuns_.begin() + static_cast<std::ptrdiff_t>(r));
        continue;
      }
      ++r;
    }
  }

  // ── A TAKE DURING A TRANSITION STARTS FROM WHAT IS ON SCREEN ───────────
  //
  // Each deck blends two pictures: the one it is leaving and the one it is
  // taking. A take that lands while A is still dissolving into B used to end
  // A's fade on the spot and start B -> C, so the picture snapped to B before
  // fading to C (edges audit F11). Instead the deck's mix, A and B as they
  // stand, is drawn once off-screen by the same compositor the output uses,
  // read back, and the new transition starts from exactly that picture.
  //
  // Only where that copy is the picture the audience sees: a deck that is an
  // output's host at full opacity. Elsewhere (a pinned layer, a faded deck),
  // the old behaviour holds rather than a copy that would be warped or faded
  // twice. The picture freezes for the length of the new fade; B's sound
  // still fades out live.
  bool captureDeckMixFrame(int deckIndex, DecodedFrame& out) {
    DeckRuntime* rt = runtimeForDeck(deckIndex);
    if (!rt || !rt->mediaEngine) return false;
    const MediaEngine& engine = *rt->mediaEngine;
    if (engine.outgoingSeconds() <= 0.0001 || !engine.outgoingFrame() ||
        engine.outgoingProgress01() >= 1.0) {
      return false;
    }
    if (project_.decks[static_cast<std::size_t>(deckIndex)].playlistOpacity < 0.999f) {
      return false;
    }
    for (int o = 0; o < static_cast<int>(project_.outputs.size()); ++o) {
      if (project_.outputs[static_cast<std::size_t>(o)].hostDeckIndex != deckIndex) continue;
      OutputRuntime* output = runtimeForOutput(o);
      if (!output || !output->outputRenderer) continue;
      const int w = output->compositorWidth, h = output->compositorHeight;
      if (w <= 0 || h <= 0) continue;
      SDL_Renderer* renderer = output->outputRenderer;
      SDL_Texture* canvas = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                              SDL_TEXTUREACCESS_TARGET, w, h);
      if (!canvas) continue;
      SDL_Texture* previous = SDL_GetRenderTarget(renderer);
      SDL_Rect previousClip {};
      const bool hadClip = SDL_RenderClipEnabled(renderer);
      if (hadClip) SDL_GetRenderClipRect(renderer, &previousClip);
      SDL_SetRenderTarget(renderer, canvas);
      SDL_SetRenderClipRect(renderer, nullptr);
      SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
      SDL_RenderClear(renderer);
      renderDeckWithTransitionIntoOutput(o, deckIndex, SDL_Rect {0, 0, w, h});
      SDL_Surface* read = SDL_RenderReadPixels(renderer, nullptr);
      SDL_SetRenderTarget(renderer, previous);
      SDL_SetRenderClipRect(renderer, hadClip ? &previousClip : nullptr);
      SDL_DestroyTexture(canvas);
      if (!read) return false;
      SDL_Surface* rgba = SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32);
      SDL_DestroySurface(read);
      if (!rgba) return false;
      out = DecodedFrame {};
      out.width = rgba->w;
      out.height = rgba->h;
      out.format = FramePixelFormat::RGBA32;
      out.colorspace = SDL_COLORSPACE_SRGB;
      static std::uint64_t frozenSerial = 0;
      out.index = (std::uint64_t {1} << 62) + ++frozenSerial;
      out.pixels.resize(static_cast<std::size_t>(rgba->w) * static_cast<std::size_t>(rgba->h) * 4u);
      for (int y = 0; y < rgba->h; ++y) {
        std::memcpy(out.pixels.data() + static_cast<std::size_t>(y) * rgba->w * 4u,
                    static_cast<const std::uint8_t*>(rgba->pixels) + static_cast<std::size_t>(y) * rgba->pitch,
                    static_cast<std::size_t>(rgba->w) * 4u);
      }
      SDL_DestroySurface(rgba);
      return true;
    }
    return false;
  }

  // Called by takeSelected just before the incoming cue is loaded. When the
  // cue on air should keep playing, its engine and the streams it writes to
  // become the deck's outgoing tail, the deck gets a fresh engine on fresh
  // streams, and the tail is returned; otherwise nullptr and nothing changed.
  // Any tail still fading from an earlier take ends here either way.
  MediaEngine* handOffToOutgoingTail(int deckIndex, double transitionSeconds,
                                     TransitionStyle style, double ownFloor = 0.0) {
    finishOutgoingTail(deckIndex);
    // The cue's transition, for the SOUND; the picture lives as long as the
    // slowest output's own transition too.
    const bool cueBlends = transitionSeconds > 0.0001 && style != TransitionStyle::Cut;
    const double soundSeconds = cueBlends ? transitionSeconds : 0.02;   // a cut's sound: gone at once, no click
    const double pictureSeconds = std::max(cueBlends ? transitionSeconds : 0.0, ownFloor);
    if (!outgoingCueShouldKeepPlaying(deckIndex, pictureSeconds,
                                      cueBlends ? style : TransitionStyle::Crossfade)) {
      pendingTailEffectState_.clear();
      return nullptr;
    }
    // Its effects' memory, held aside at the take (takeSelected), goes with it.
    const int owner = takeOwnerIndex(deckIndex);
    effectStateBuffers_[tailIndexFor(owner)] = std::move(pendingTailEffectState_);
    pendingTailEffectState_.clear();

    DeckRuntime* rt = runtimeForDeck(deckIndex);
    DeckRuntime::OutgoingTail& tail = rt->outgoingTail;
    tail.engine = std::move(rt->mediaEngine);
    tail.audioStream = std::exchange(rt->audioStream, nullptr);
    tail.extraAudioStreams.swap(rt->extraAudioStreams);
    tail.monitorAudioStream = std::exchange(rt->monitorAudioStream, nullptr);
    // The fresh engine and its streams come from the one function that builds
    // a deck's audio, which with the old streams handed over above has nothing
    // of the tail's to close.
    reopenDeckAudioOutput(deckIndex, project_.decks[deckIndex].audioOutputDeviceName);
    if (!rt->mediaEngine) {
      // Cannot happen -- that function always leaves an engine -- but a deck
      // must never be left without one, so put the old one back.
      rt->mediaEngine = std::move(tail.engine);
      finishOutgoingTail(*rt);
      return nullptr;
    }
    MediaEngine& fresh = *rt->mediaEngine;
    fresh.inheritDeckSettingsFrom(*tail.engine);
    // Building an engine hands it the main stream only; the extras and the
    // monitor are installed by the hot-swap path, which a fresh engine skips.
    fresh.setExtraAudioStreams(rt->extraAudioStreams);
    fresh.setMonitorStream(rt->monitorAudioStream);
    applyAudioMonitorSelection();
    tail.engine->beginTailFade(soundSeconds);
    // A little past the end of the fade (and of the picture's last use), so
    // its last chunk has played out.
    tail.endsAtMs = SDL_GetTicks() + static_cast<Uint64>(pictureSeconds * 1000.0) + 100;
    tail.lastFedIndex = ~std::uint64_t{0};
    // A LOOK DRAWN ON THE CARD goes on there: its slot -- Melt's kept
    // picture, the last result -- moves to the tail on every output that drew
    // it, and the playlist's slot starts clean for the incoming cue. The tail
    // then runs the same stack in the same place (serviceOutgoingTail), so
    // nothing about the picture changes at the take. Only when no output drew
    // it on the CPU; then the CPU makes it for all (tailLookFrame).
    tail.gpuOutputs.clear();
    tail.gpuSource = false;
    if (const Cue* outCue = tail.engine->activeCue(); outCue && tailNeedsLook(*outCue)) {
      bool cpuSomewhere = false;
      for (const auto& output : outputRuntimes_) cpuSomewhere = cpuSomewhere || output.layerLookFrames.count(owner) != 0;
      for (int o = 0; !cpuSomewhere && o < static_cast<int>(outputRuntimes_.size()); ++o) {
        OutputRuntime& output = outputRuntimes_[static_cast<std::size_t>(o)];
        if (output.layerGpuLooks.count(owner) == 0 || !output.gpuEffects) continue;
        if (!deckboy::gpu::moveGpuEffectsSlot(output.gpuEffects, owner, tailIndexFor(owner))) continue;
        output.layerGpuLooks.erase(owner);   // the held look is the tail's now, not a copy of the slot's last
        tail.gpuOutputs.push_back(o);
      }
    } else if (const DecodedFrame* made = tail.engine->currentFrame(); made && made->gpuSource) {
      // A SOURCE MADE ON THE CARD (Lumia, Illusion) goes on being made there,
      // in the tail's own slot: on the CPU at 4K it costs ~48 ms a frame.
      for (int o = 0; o < static_cast<int>(outputRuntimes_.size()); ++o) {
        OutputRuntime& output = outputRuntimes_[static_cast<std::size_t>(o)];
        if (output.layerGpuLooks.count(owner) == 0 || !output.gpuEffects) continue;
        output.layerGpuLooks.erase(owner);
        tail.gpuOutputs.push_back(o);
      }
      tail.gpuSource = !tail.gpuOutputs.empty();
    }
    return tail.engine.get();
  }

  // Every tick, after the deck's own engine: keep the tail decoding, hand its
  // newest picture to the transition, and end it when its time is up or the
  // deck was stopped under it.
  // The longest transition of its own that any output showing this playlist
  // has: how long the outgoing picture must stay (MediaEngine::setOutgoingKeepFloor).
  double outputTransitionFloor(int deckIndex) const {
    double floor = 0.0;
    const int parent = laneParentDeck(deckIndex);
    for (int o = 0; o < static_cast<int>(project_.outputs.size()); ++o) {
      if (!outputShowsDeck(o, parent)) continue;
      TransitionStyle style = TransitionStyle::Cut;
      double seconds = 0.0;
      if (!outputOwnTransition(project_.outputs[static_cast<std::size_t>(o)], deckIndex, style, seconds)) continue;
      if (style != TransitionStyle::Cut) floor = std::max(floor, seconds);
    }
    return floor;
  }
  // An output's transition of its own (CUT, or a style and time). False for
  // PLAYLIST'S: the take's transition, the playlist's or the cue's own when
  // the cue has one (James 2026-12-10, "1").
  bool outputOwnTransition(const OutputTarget& out, int /*deckIndex*/, TransitionStyle& style,
                           double& seconds) const {
    if (outputFollowsPlaylist(out)) return false;
    style = parseTransitionStyleToken(out.transitionMode);
    seconds = std::clamp(out.transitionSeconds, 0.0, 10.0);
    return true;
  }
  // Every tick, before anything is taken: each engine knows its floor.
  void syncOutputTransitionFloors() {
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      if (DeckRuntime* rt = runtimeForDeck(d); rt && rt->mediaEngine) {
        rt->mediaEngine->setOutgoingKeepFloor(outputTransitionFloor(d));
      }
      // A lane plays on its one output: that output's own time.
      if (d >= static_cast<int>(deckRuntimes_.size())) continue;
      for (auto& [key, lane] : deckRuntimes_[static_cast<std::size_t>(d)].lanes) {
        if (!lane.rt || !lane.rt->mediaEngine) continue;
        double floor = 0.0;
        if (key >= 0 && key < static_cast<int>(project_.outputs.size())) {
          TransitionStyle style = TransitionStyle::Cut;
          double seconds = 0.0;
          if (outputOwnTransition(project_.outputs[static_cast<std::size_t>(key)], d, style, seconds) &&
              style != TransitionStyle::Cut) {
            floor = seconds;
          }
        }
        lane.rt->mediaEngine->setOutgoingKeepFloor(floor);
      }
    }
  }

  // ownerIndex names the tail's runtime for its look (a lane's index in a
  // lane); deckIndex finds it, and is the same number but at a take into a
  // lane, where the lane is swapped into its playlist (takeIntoLane).
  void serviceOutgoingTail(int ownerIndex, int deckIndex) {
    DeckRuntime* rt = runtimeForDeck(deckIndex);
    if (!rt || !rt->outgoingTail.engine) {
      return;
    }
    DeckRuntime::OutgoingTail& tail = rt->outgoingTail;
    MediaEngine* deckEngine = rt->mediaEngine.get();
    // THE TAIL FOLLOWS THE TRANSITION (HOLD / RUN / CUT on the desk): its
    // sound holds while the transition is held, and it lives until the
    // transition ends, not only for the time it was given at the take.
    if (deckEngine && deckEngine->outgoingInProgress()) {
      if (deckEngine->transitionHeld()) {
        tail.engine->holdTailFade();
      } else {
        tail.engine->releaseTailFade();
      }
      const double left = (1.0 - deckEngine->outgoingProgress01()) * deckEngine->outgoingSeconds();
      tail.endsAtMs = std::max(tail.endsAtMs, SDL_GetTicks() + static_cast<Uint64>(left * 1000.0) + 100);
    }
    // An output's own, longer transition still draws the tail's picture.
    if (deckEngine && deckEngine->outgoingKept()) {
      const double left = deckEngine->outgoingKeepSeconds() - deckEngine->outgoingElapsed();
      tail.endsAtMs = std::max(tail.endsAtMs, SDL_GetTicks() + static_cast<Uint64>(std::max(0.0, left) * 1000.0) + 100);
    }
    if (!deckEngine || SDL_GetTicks() >= tail.endsAtMs ||
        deckEngine->state() == TransportState::Stopped) {
      finishOutgoingTail(*rt);
      return;
    }
    // The tail is still this deck's sound, so it follows the deck's own
    // settings every tick, not just the copy taken at the hand-off: VOLUME 0
    // or a deck fade during a long crossfade silenced only the incoming cue,
    // and a monitor/room mute change left the tail on its old routing (Codex
    // audit 2026-10-22, #2). One place covers every control that sets them.
    tail.engine->setMasterGain(syncHoldsOutputsDark() ? 0.0f : static_cast<float>(project_.masterVolume));
    tail.engine->setVolume(deckEngine->volume());
    tail.engine->setMonitorMuted(deckEngine->monitorMuted());
    tail.engine->setMainDeviceMuted(deckEngine->mainDeviceMuted());
    tail.engine->update();
    const Cue* cue = tail.engine->activeCue();
    if (cue) {
      // Its pattern, synth or timer moves as it did on air; drawn in memory
      // at full size, since the transition draws the held picture from there
      // -- or on the card, when it was made there (tailGpuSource).
      tail.engine->setSourcesOnGpu(tail.gpuSource);
      animateGeneratedPicture(laneParentDeck(deckIndex), *tail.engine, cue, SDL_GetTicks(),
                              cue->id + "@tail" + std::to_string(ownerIndex));
    }
    const DecodedFrame* frame = tail.engine->currentFrame();
    // Nothing to draw it into once the transition is over, or when a take
    // during a transition started from the frozen mix instead (beginFrozenOutgoing).
    if (!frame || !deckEngine->liveOutgoingActive()) return;
    const bool look = cue && tailNeedsLook(*cue);
    const bool lookMoves = look && tailLookAnimates(*cue);
    if (frame->index == tail.lastFedIndex && !lookMoves) return;
    tail.lastFedIndex = frame->index;
    // A new serial each time: the transition re-uploads on a change of index.
    static std::uint64_t tailLookSerial = 0;
    if (tail.gpuSource) {
      if (frame->gpuSource && tailGpuSource(ownerIndex, *deckEngine, tail, *frame, (std::uint64_t {1} << 61) + ++tailLookSerial)) {
        return;
      }
      tail.gpuSource = false;   // made on the CPU from the next frame on
      tail.gpuOutputs.clear();
      tail.engine->setSourcesOnGpu(false);
      return;
    }
    if (!look) {
      deckEngine->feedLiveOutgoingFrame(*frame);
      return;
    }
    if (!tail.gpuOutputs.empty()) {
      if (tailGpuLook(ownerIndex, *deckEngine, tail, *cue, *frame, (std::uint64_t {1} << 61) + ++tailLookSerial)) return;
      // The card failed: the CPU from here on, for every output.
      for (const int o : tail.gpuOutputs) {
        if (OutputRuntime* output = runtimeForOutput(o)) {
          if (output->gpuEffects) deckboy::gpu::releaseGpuEffectsSlot(output->gpuEffects, tailIndexFor(ownerIndex));
        }
      }
      tail.gpuOutputs.clear();
    }
    if (tailLookFrame(ownerIndex, *tail.engine, *cue, *frame, tail.look, true)) {
      tail.look.index = (std::uint64_t {1} << 61) + ++tailLookSerial;
      deckEngine->feedLiveOutgoingFrame(tail.look);
    }
  }

  // The tail's source made on the card, as the layer path makes it
  // (renderDeckLayerIntoOutput), into each output's held look.
  bool tailGpuSource(int ownerIndex, MediaEngine& deckEngine, DeckRuntime::OutgoingTail& tail,
                     const DecodedFrame& frame, std::uint64_t index) {
    const std::string key = cuePreviewCacheKey(deckEngine.outgoingGeometryCue());
    bool any = false;
    for (const int o : tail.gpuOutputs) {
      OutputRuntime* output = runtimeForOutput(o);
      if (!output || !output->gpuEffects) continue;
      if (!deckboy::gpu::runGpuSource(output->gpuEffects, tailIndexFor(ownerIndex), *frame.gpuSource)) continue;
      SDL_Texture* kept = deckboy::gpu::copyGpuEffectsResult(output->gpuEffects, tailIndexFor(ownerIndex));
      if (!kept) continue;
      releaseHeldGpuLook(*output, ownerIndex);
      output->heldGpuLookTextures[ownerIndex] = kept;
      float kw = 0.0f, kh = 0.0f;
      SDL_GetTextureSize(kept, &kw, &kh);
      DecodedFrame look;
      look.width = static_cast<int>(kw);
      look.height = static_cast<int>(kh);
      look.logicalWidth = frame.width;     // matched against the held frame's own size
      look.logicalHeight = frame.height;   // (the desk copy's; the same shape)
      look.index = index;
      look.format = FramePixelFormat::RGBA32;
      look.colorspace = SDL_COLORSPACE_SRGB;
      output->heldLookFrames[ownerIndex] = {key, std::move(look)};
      any = true;
    }
    if (!any) return false;
    DecodedFrame held = frame;
    held.index = index;
    deckEngine.feedLiveOutgoingFrame(held);
    return true;
  }

  // The tail's look on the card, on each output that drew it there: the
  // frame graded on the CPU as the layer path does, the stack run in the
  // tail's slot, and the result kept as that output's held look for the
  // frame handed to the transition (cpuFrameForTransition finds it by index).
  bool tailGpuLook(int ownerIndex, MediaEngine& deckEngine, DeckRuntime::OutgoingTail& tail, const Cue& cue,
                   const DecodedFrame& frame, std::uint64_t index) {
    if (!tailLookFrame(ownerIndex, *tail.engine, cue, frame, tail.look, false)) return false;
    const auto& graded = tail.look;
    deckboy::effects::CueEffectContext fxCtx;
    fxCtx.width = graded.width;
    fxCtx.height = graded.height;
    fxCtx.pixelScale = graded.logicalWidth > 0 ? static_cast<double>(graded.width) / graded.logicalWidth : 1.0;
    fxCtx.frameIndex = (tailLookAnimates(cue) && isDefaultStillDurationCueKind(cue.kind))
                         ? motionDriverFrameCounter_ : frame.index;
    fxCtx.seconds = lfoSeconds_;
    fxCtx.effectState = effectStateForDeck(tailIndexFor(ownerIndex), cue.effects.size());
    std::vector<deckboy::effects::CueEffect> modulated;
    const deckboy::effects::LfoTakeScope onceFrom(cue.id);
    const bool moving = deckboy::effects::modulateCueEffectStack(cue.effects, lfoSeconds_, lfoBeats_, modulated,
                                                                 tail.engine->programAudioLevel01());
    const auto& stack = moving ? modulated : cue.effects;
    const std::string key = cuePreviewCacheKey(deckEngine.outgoingGeometryCue());
    bool first = true, any = false;
    for (const int o : tail.gpuOutputs) {
      OutputRuntime* output = runtimeForOutput(o);
      if (!output || !output->gpuEffects) continue;
      fxCtx.stateHold = !first;   // stepped once a frame, as two outputs of one deck are
      if (!deckboy::gpu::runGpuEffects(output->gpuEffects, tailIndexFor(ownerIndex), graded.pixels.data(),
                                       graded.width, graded.height, stack, fxCtx)) {
        continue;
      }
      first = false;
      SDL_Texture* kept = deckboy::gpu::copyGpuEffectsResult(output->gpuEffects, tailIndexFor(ownerIndex));
      if (!kept) continue;
      releaseHeldGpuLook(*output, ownerIndex);
      output->heldGpuLookTextures[ownerIndex] = kept;
      float kw = 0.0f, kh = 0.0f;
      SDL_GetTextureSize(kept, &kw, &kh);
      DecodedFrame look;
      look.width = static_cast<int>(kw);
      look.height = static_cast<int>(kh);
      look.logicalWidth = frame.placedWidth();
      look.logicalHeight = frame.placedHeight();
      look.index = index;
      look.format = FramePixelFormat::RGBA32;
      look.colorspace = SDL_COLORSPACE_SRGB;
      output->heldLookFrames[ownerIndex] = {key, std::move(look)};
      any = true;
    }
    if (!any) return false;
    DecodedFrame held = frame;   // the transition finds each output's look by this index
    held.index = index;
    deckEngine.feedLiveOutgoingFrame(held);
    return true;
  }
  void serviceOutgoingTail(int deckIndex) { serviceOutgoingTail(deckIndex, deckIndex); }

  void finishOutgoingTail(int deckIndex) {
    if (DeckRuntime* rt = runtimeForDeck(deckIndex)) {
      finishOutgoingTail(*rt);
    }
  }

  // ── HOLD, RUN AND CUT A RUNNING TRANSITION (competitor gap #10) ────────
  //
  // The desk's half of Pocket's T-bar, on the focused playlist, where TAKE
  // acts. HOLD stops the transition with the two pictures mixed (a playing
  // outgoing clip keeps playing at that mix, its sound held with it); RUN
  // lets it go on from there; CUT finishes it now. The strip on the program
  // monitor shows them while a transition runs (James 2026-11-28, option 1).
  // The engine does the work on the blend the output draws (holdOutgoing /
  // letTransitionRun / cutOutgoing); serviceOutgoingTail makes the tail
  // follow it.
  static constexpr double kCutTailSoundSeconds = 0.03;   // the tail's sound out on a CUT: short, no click

  MediaEngine* transitionEngine(int deckIndex) {
    DeckRuntime* rt = runtimeForDeck(deckIndex);
    return rt ? rt->mediaEngine.get() : nullptr;
  }

  bool transitionCanBeCut(int deckIndex) {
    MediaEngine* engine = transitionEngine(deckIndex);
    return engine && engine->outgoingInProgress();
  }

  bool holdRunningTransition(int deckIndex) {
    MediaEngine* engine = transitionEngine(deckIndex);
    if (!engine || !engine->outgoingInProgress() || engine->transitionHeld()) return false;
    engine->holdOutgoing();
    showLog("TRANSITION", "held at " + std::to_string(static_cast<int>(engine->outgoingProgress01() * 100.0)) + "%");
    return true;
  }

  bool runHeldTransition(int deckIndex) {
    MediaEngine* engine = transitionEngine(deckIndex);
    if (!engine || !engine->transitionHeld()) return false;
    engine->letTransitionRun();
    showLog("TRANSITION", "run on");
    return true;
  }

  bool cutRunningTransition(int deckIndex) {
    MediaEngine* engine = transitionEngine(deckIndex);
    if (!transitionCanBeCut(deckIndex)) return false;
    engine->cutOutgoing();
    if (DeckRuntime* rt = runtimeForDeck(deckIndex); rt && rt->outgoingTail.engine) {
      rt->outgoingTail.engine->cutTailFade(kCutTailSoundSeconds);
      rt->outgoingTail.endsAtMs = SDL_GetTicks() + 100;   // after its sound is out
    }
    showLog("TRANSITION", "cut");
    return true;
  }

  void finishOutgoingTail(DeckRuntime& rt) {
    DeckRuntime::OutgoingTail& tail = rt.outgoingTail;
    if (tail.engine) {
      // The device back BEFORE the engine goes, for the reason
      // destroyDeckRuntime gives: no audio thread may still hold a stream
      // that is about to be freed.
      tail.engine->detachAudioDevice();
      tail.engine->stopAll();
      tail.engine.reset();
    }
    for (SDL_AudioStream* stream : tail.extraAudioStreams) {
      if (stream) SDL_DestroyAudioStream(stream);
    }
    tail.extraAudioStreams.clear();
    if (tail.monitorAudioStream) {
      SDL_DestroyAudioStream(tail.monitorAudioStream);
      tail.monitorAudioStream = nullptr;
    }
    if (tail.audioStream) {
      SDL_DestroyAudioStream(tail.audioStream);
      tail.audioStream = nullptr;
    }
    tail.endsAtMs = 0;
    tail.lastFedIndex = ~std::uint64_t{0};
    tail.look = DecodedFrame {};
    if (rt.slot) {
      const int owner = rt.slot->load(std::memory_order_relaxed);
      if (owner >= 0) {
        effectStateBuffers_.erase(tailIndexFor(owner));
        deckAudioTraceBuffers_.erase(tailIndexFor(owner));
        for (const int o : tail.gpuOutputs) {
          if (OutputRuntime* output = runtimeForOutput(o); output && output->gpuEffects) {
            deckboy::gpu::releaseGpuEffectsSlot(output->gpuEffects, tailIndexFor(owner));
          }
        }
      }
    }
    tail.gpuOutputs.clear();
    tail.gpuSource = false;
  }

  void takeSelected(bool autoplay, bool useTransition = true, bool suppressIncomingFadeIn = false,
                    bool honourPreWait = true) {
    Deck& deck = focusedDeckMutable();
    int deckIndex = std::clamp(project_.focusedDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1);
    MediaEngine* engine = focusedMediaEngine();
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
      return;
    }
    ++takesMade_;
    // A SEPARATOR IS NEVER TAKEN: the first real cue after it is.
    if (cueIsSeparator(deck.cues[deck.selectedIndex])) {
      const int next = adjacentCueIndexForOverlayRole(deck, deck.selectedIndex, 1, false, false);
      if (next < 0 || next == deck.selectedIndex) return;
      selectOnlyCue(deck, next);
    }
    // ONE OUTPUT PER CUE (app_lanes.ipp): a cue set to one output plays in
    // that output's lane; a cue for ALL ends every lane of its playlist, so
    // those outputs follow this take again.
    if (!inLaneTake_) {
      const Cue& picked = deck.cues[static_cast<std::size_t>(deck.selectedIndex)];
      if (cueCanTargetOneOutput(picked)) {
        const int toOutput = effectiveCueOutput(picked);
        if (toOutput >= 0) {
          takeIntoLane(deckIndex, toOutput, autoplay, useTransition, suppressIncomingFadeIn, honourPreWait);
          return;
        }
        // When the cue starts, not when its pre-wait begins: the pending take
        // comes back through here with the wait already honoured.
        if (!(honourPreWait && picked.preWaitSeconds > 0.0)) {
          // A group's layers dissolve away over this cue's own transition.
          double leaveSecs = 0.0;
          if (useTransition) {
            const std::string style = !picked.cueTransitionStyle.empty() ? picked.cueTransitionStyle : deck.transitionStyle;
            if (parseTransitionStyleToken(style) != TransitionStyle::Cut) {
              leaveSecs = picked.cueTransitionSeconds >= 0.0 ? picked.cueTransitionSeconds : deck.transitionSeconds;
            }
          }
          endLanesOfDeck(deckIndex, leaveSecs);
          deckRuntimes_[static_cast<std::size_t>(deckIndex)].orderIndex = -1;   // the order is this cue's again
        }
      }
    }
    // A PHONE'S OWN LIST: the phone takes its own cue and plays its own media.
    if (deckIsPhone(deckIndex)) {
      takeOnPhone(deckIndex);
      return;
    }
    // Taking anything cancels whatever this deck was about to take. The
    // operator has just made a decision; an older countdown must not survive
    // it and fire on top.
    cancelPendingTake(deckIndex);

    // AN ORDINARY TAKE ENDS AN AUDITION. auditionSelected sets the flag and
    // then calls straight through to here, so this must not undo its own take
    // -- the check is for a take arriving from anywhere else, which is the
    // operator deciding to put something on air.
    if (deckIsAuditioning(deckIndex) && !auditionStarting_) {
      endAudition(false);
    }
    // TAKING THE PRELOADED CUE IS A PLAY, NOT A LOAD. The cue is already
    // racked at its position, so re-loading it here would throw away the very
    // spin-up the preload paid for and put a decoder stall between GO and the
    // first frame -- the opposite of the feature.
    // Not into a lane: a preload is the PLAYLIST's engine with the cue racked,
    // and the lane's engine is the one swapped in here (takeIntoLane).
    if (!preloadStarting_ && !inLaneTake_ && releasePreloadIfTaking(deckIndex, deck.selectedIndex)) {
      return;
    }
    // Taking anything ELSE abandons the preload; it is no longer what is next.
    if (!preloadStarting_ && deckIsPreloading(deckIndex)) {
      clearPreload();
    }

    // A DISARMED CUE DOES NOTHING AT ALL -- not its pre-wait, not its media,
    // not its continue. Checked first so that is true however it was fired:
    // by hand, by a continue, or by a master.
    if (!deck.cues[deck.selectedIndex].armed) {
      triggerToast("disarmed: " + deck.cues[deck.selectedIndex].name);
      return;
    }

    // PRE-WAIT: fired now, starts later. Applies however the cue was fired --
    // by GO, by a continue, or by a master -- because the wait belongs to the
    // cue, not to whoever pressed something. honourPreWait is false only when
    // the pending service is calling back, having already served it.
    if (honourPreWait && deck.cues[deck.selectedIndex].preWaitSeconds > 0.0) {
      const Cue& waiting = deck.cues[deck.selectedIndex];
      schedulePendingTake(deckIndex, deck.selectedIndex, waiting.preWaitSeconds,
                          useTransition, "pre-wait");
      triggerToast("pre-wait " + formatSeconds(waiting.preWaitSeconds) + ": " +
                   waiting.name);
      return;
    }

    // A GROUP plays its cues (app_groups.ipp), after its own pre-wait above.
    if (deck.cues[static_cast<std::size_t>(deck.selectedIndex)].kind == CueKind::Group) {
      takeGroup(deckIndex, deck.selectedIndex, autoplay, useTransition, suppressIncomingFadeIn);
      return;
    }

    // A MASTER FIRES OTHER DECKS and is never handed to this deck's engine --
    // it has no media. Intercepted before the engine check below, because a
    // master deck legitimately has no engine of its own to speak of.
    if (deck.cues[deck.selectedIndex].kind == CueKind::Master) {
      fireMasterCue(deckIndex, deck.selectedIndex);
      scheduleContinueAfterStart(deckIndex, deck.selectedIndex);
      return;
    }
    // A TARGET acts on another cue and is likewise never handed to an engine.
    if (deck.cues[deck.selectedIndex].kind == CueKind::Target) {
      (void)fireTargetCue(deckIndex, deck.selectedIndex);
      scheduleContinueAfterStart(deckIndex, deck.selectedIndex);
      return;
    }
    // A DMX CUE SETS LEVELS AND IS DONE; the fade outlives the take.
    if (deck.cues[deck.selectedIndex].kind == CueKind::Dmx) {
      (void)fireDmxCue(deckIndex, deck.selectedIndex);
      scheduleContinueAfterStart(deckIndex, deck.selectedIndex);
      return;
    }
    // A SCRIPT CUE RUNS ITS LINES AND IS DONE.
    if (deck.cues[deck.selectedIndex].kind == CueKind::Script) {
      (void)runScriptCue(deckIndex, deck.selectedIndex);
      scheduleContinueAfterStart(deckIndex, deck.selectedIndex);
      return;
    }
    // A TIMECODE CUE ACTS ON THE GENERATOR AND IS DONE.
    if (deck.cues[deck.selectedIndex].kind == CueKind::Timecode) {
      (void)fireTimecodeCue(deckIndex, deck.selectedIndex);
      scheduleContinueAfterStart(deckIndex, deck.selectedIndex);
      return;
    }
    // A NETWORK CUE SENDS AND IS DONE, for the same reasons as a MIDI one.
    if (deck.cues[deck.selectedIndex].kind == CueKind::Network) {
      (void)fireNetworkCue(deckIndex, deck.selectedIndex);
      scheduleContinueAfterStart(deckIndex, deck.selectedIndex);
      return;
    }
    // A MIDI CUE SENDS AND IS DONE. Never handed to an engine: it has no
    // media, and it must not disturb whatever picture the deck is carrying.
    if (deck.cues[deck.selectedIndex].kind == CueKind::Midi) {
      (void)fireMidiCue(deckIndex, deck.selectedIndex);
      scheduleContinueAfterStart(deckIndex, deck.selectedIndex);
      return;
    }
    // A MEMO DOES NOTHING TO THE SHOW. It says its piece -- the notes, or its
    // name when there are none -- and lets a continue carry on past it. The
    // picture and sound stay exactly as they were.
    if (deck.cues[deck.selectedIndex].kind == CueKind::Memo) {
      const Cue& memo = deck.cues[deck.selectedIndex];
      const std::string said = trim(memo.notes).empty() ? memo.name : trim(memo.notes);
      triggerToast("MEMO: " + said, ToastKind::Help, kToastReadableMs);
      showLog("MEMO", showLogCueRef(deckIndex, deck.selectedIndex) + " " + said);
      scheduleContinueAfterStart(deckIndex, deck.selectedIndex);
      return;
    }
    // A FADE starts a ramp and is done; the ramp outlives the take.
    if (deck.cues[deck.selectedIndex].kind == CueKind::Fade) {
      (void)fireFadeCue(deckIndex, deck.selectedIndex);
      scheduleContinueAfterStart(deckIndex, deck.selectedIndex);
      return;
    }
    if (!engine) {
      return;
    }
    // A cue whose file has vanished must not be taken: the decode would fail
    // to black in ~100 ms and (on auto-advance) cascade through the playlist.
    // Flag it, tell the operator, keep whatever is on the output.
    // The motion driver is not a cue and does not get taken, so it needs
    // telling. Without this a rehearsed puppet look depended on how long the
    // app had been open, which is not something a show can rely on.
    if (deck.cues[deck.selectedIndex].motionDriverRestartOnTake &&
        !deck.cues[deck.selectedIndex].motionDriverPath.empty()) {
      restartMotionDriver(deckIndex);
    }
    if (!cueMediaAvailableForTake(deck.cues[deck.selectedIndex])) {
      showLog("TAKE-BLOCKED", showLogCueRef(deckIndex, deck.selectedIndex) + " media missing");
      triggerToast("MEDIA MISSING: " + deck.cues[deck.selectedIndex].name + " — take blocked");
      playUiSound(UiSoundEffect::Error);
      return;
    }
    // The feedback loop belongs to what was on this deck, not to the deck. Left
    // alone, the first frame of a new cue would echo the last frame of the old
    // one -- a ghost of the previous clip, on the output, at the take.
    // The memory moves to the outgoing tail first: a cue that plays on
    // through the transition (serviceOutgoingTail) keeps its ripple, echo or
    // melt going instead of starting again from a still picture. Keyed by
    // the runtime taking, which in a lane's take is the lane, not the
    // playlist whose own cue carries on.
    {
      const int owner = takeOwnerIndex(deckIndex);
      pendingTailEffectState_.clear();
      if (auto it = effectStateBuffers_.find(owner); it != effectStateBuffers_.end()) {
        pendingTailEffectState_ = std::move(it->second);
      }
      resetDeckFeedback(owner);
    }
    const Cue& cue = deck.cues[deck.selectedIndex];
    // Overlay cues go to the overlay slot, not the main slot.
    if (cue.kind == CueKind::LowerThird || cue.kind == CueKind::Pip) {
      activateOverlayCueIndex(deck, deckIndex, deck.selectedIndex);
      syncPipOverlayRuntimesForDeck(deckIndex, SDL_GetTicks());
      triggerToast(cue.kind == CueKind::Pip ? ("pip live: " + cue.name) : ("overlay live: " + cue.name));
      playUiSound(UiSoundEffect::Take);
      markProjectDirty();
      return;
    }

    bool cueProducesAudio = (cue.kind == CueKind::Video || cue.kind == CueKind::Audio)
                         && cue.hasAudio
                         && cue.audioEnabled;
    if (!cueProducesAudio) {
      clearVuMeterState(false);
    }

    showLog("TAKE", showLogCueRef(deckIndex, deck.selectedIndex));
    // Before it moves: the cue leaving the screen is what the presenter view
    // shows as PREVIOUS, and the incoming one starts at the top of its notes.
    presenterOnCueTaken(deckIndex, deck.activeIndex);
    deck.activeIndex = deck.selectedIndex;
    // If refreshOnTake is set and a browser renderer is already running for this
    // cue, reload the page instead of tearing down and restarting.
    DeckRuntime* browserRuntime = runtimeForDeck(deckIndex);
    bool browserRefreshInstead = (cue.kind == CueKind::Browser)
      && cue.refreshOnTake
      && browserRuntime && browserRuntime->browserRenderer
      && browserRuntime->browserRenderer->isRunning();
    // Same deck as everything else in this function. The no-argument overload
    // stops the FOCUSED deck, so taking a cue on deck 2 tore down deck 1's
    // browser and left deck 2's running -- one deck went dark, the other
    // kept a page nobody asked for.
    if (!browserRefreshInstead) stopBrowserCue(deckIndex);
    bool effectiveAutoplay = autoplay && !cue.pauseAtBeginning;
    if (deck.playlistAutoFade && autoplay) {
      deck.playlistOpacity = 0.0f;
      setDeckPlaylistOpacityTarget(deckIndex, 1.0f);
    }
    // Use per-cue transition override if set, else deck default
    double transSecs = 0.0;
    std::string transStyleStr = "cut";
    if (useTransition) {
      transSecs = (cue.cueTransitionSeconds >= 0.0)
        ? cue.cueTransitionSeconds : deck.transitionSeconds;
      transStyleStr = !cue.cueTransitionStyle.empty()
        ? cue.cueTransitionStyle : deck.transitionStyle;
    }
    const TransitionStyle transStyle = parseTransitionStyleToken(transStyleStr);
    // A cue that is PLAYING keeps playing through the transition out of it;
    // see handOffToOutgoingTail. When it does, this deck's engine is a fresh
    // one from here on.
    // Taken before the hand-off ends the fade that is running: see
    // captureDeckMixFrame.
    DecodedFrame frozenMix;
    const bool interrupted = transSecs > 0.0001 && transStyle != TransitionStyle::Cut &&
                             captureDeckMixFrame(deckIndex, frozenMix);
    // An output with a transition of its own needs the outgoing picture (and
    // a playing clip to keep moving) for ITS time too, even when the cue's
    // is a cut. The sound still follows the cue (handOffToOutgoingTail).
    if (DeckRuntime* takeRt = runtimeForDeck(deckIndex)) takeRt->lastTakeCut = !useTransition;
    const double ownFloor = useTransition ? outputTransitionFloor(deckIndex) : 0.0;
    MediaEngine* outgoingTail = handOffToOutgoingTail(deckIndex, transSecs, transStyle, ownFloor);
    if (outgoingTail) {
      engine = runtimeForDeck(deckIndex)->mediaEngine.get();
    }
    engine->loadCue(
      &cue,
      effectiveAutoplay,
      transSecs,
      transStyle,
      suppressIncomingFadeIn
    );
    if (interrupted) {
      engine->beginFrozenOutgoing(std::move(frozenMix), transSecs, transStyle);
    } else if (outgoingTail) {
      engine->beginLiveOutgoing(*outgoingTail, transSecs, transStyle);
      serviceOutgoingTail(takeOwnerIndex(deckIndex), deckIndex);   // its look from the first frame
    }
    // Load subtitle track if the cue has one
    if (cue.subtitleEnabled && (!cue.subtitlePath.empty() || !cue.subtitleStreamId.empty())) {
      std::string subtitleKey = cue.subtitlePath.empty() ? (cue.path + "::" + cue.subtitleStreamId) : cue.subtitlePath;
      // On a worker: the cue starts now and its subtitles appear when they
      // have been read (subtitleFutures_, polled in the update loop).
      if (subtitleCache_.find(subtitleKey) == subtitleCache_.end() &&
          subtitleFutures_.find(subtitleKey) == subtitleFutures_.end()) {
        subtitleFutures_[subtitleKey] = std::async(std::launch::async,
          [copy = cue]() { return loadSubtitleTrack(copy); });
      }
    }
    if (cue.kind == CueKind::Browser) {
      if (browserRefreshInstead) {
        browserRuntime->browserRenderer->reload();
        triggerToast("browser refreshed");
      } else {
        // THE DECK THIS CUE IS ON, not whichever deck happens to be focused.
        // Everything around it already uses deckIndex -- browserRuntime is
        // resolved from it, and the refresh branch above reloads that deck --
        // so a browser cue taken on an unfocused deck started the browser on
        // the focused one instead: the wrong deck went live, and the deck the
        // operator was cueing got nothing.
        startBrowserCue(deckIndex, cue);
        triggerToast("browser jumped live");
      }
    } else if (cue.kind == CueKind::Composite) {
      triggerToast(effectiveAutoplay ? "scene live" : "scene loaded");
    } else if (isSourceCueKind(cue.kind)) {
      bool live = engine->isSourceCapturing();
      if (effectiveAutoplay && live) {
        triggerToast("source live");
      } else if (effectiveAutoplay && !live) {
        triggerToast("source unavailable");
      } else {
        triggerToast("source loaded");
      }
    } else {
      triggerToast(effectiveAutoplay ? "cue jumped live" : "cue loaded");
    }
    activateAttachedOverlaysForCue(deck, deckIndex, cue);
    playUiSound(UiSoundEffect::Take);
    notifyTallyStateChange();
    // AUTO-CONTINUE is counted from HERE -- the moment the cue starts -- which
    // is the whole difference between it and auto-follow. The next cue can
    // therefore begin while this one is still playing, which is what makes a
    // sting land over the top of a video rather than after it.
    scheduleContinueAfterStart(deckIndex, deck.selectedIndex);
    markProjectDirty();
  }

  void jumpSelectedCue() {
    // QUANTISED TAKES. The point of tempo in a video mixer is not that
    // anything moves by itself -- it is that what the OPERATOR does lands on
    // the music instead of a moment after it. So the take is held until the
    // next beat rather than being fired by a metronome.
    //
    // Held only when the wait is worth having: past nine tenths of the way to
    // the beat a human already hit it, and delaying would push the cue a whole
    // beat late, which is the opposite of the intent.
    if (project_.vjModeEnabled && project_.vjQuantiseTakes && !vjTakeFiring_) {
      // Waits for the next boundary of the chosen length: a beat, or 1, 2 or
      // 4 bars. With Link on, the bars are the session's, so the take lands
      // on the bar line every other app in the room is also counting.
      const double wait = vjSecondsToBoundary(project_.vjQuantiseBeats);
      const double beatSeconds = 60.0 / std::clamp(project_.vjTempoBpm, 20.0, 300.0);
      // A boundary within a tenth of a beat is the one the operator just hit.
      if (wait > beatSeconds * 0.1) {
        vjTakePending_ = true;
        vjTakeDueAt_ = static_cast<double>(SDL_GetTicks()) / 1000.0 + wait;
        vjTakeDeck_ = project_.focusedDeckIndex;
        vjTakeAdvances_ = operatorTakeAdvances_;   // moves on when it fires, not now
        return;
      }
    }
    const int taken = focusedDeck().selectedIndex;
    takeSelected(jumpTriggersPlayback(), project_.jumpTransitionEnabled);
    if (operatorTakeAdvances_ || (vjTakeFiring_ && vjTakeAdvances_)) selectNextAfterTake(taken);
  }

  // THE OPERATOR'S TAKE: Enter, the TAKE button, Companion's TAKE, MSC GO.
  // As jumpSelectedCue, then (Project::takeSelectsNext) the selection moves
  // to the next armed cue, so the next TAKE plays it. The lessons and the
  // tutorial take with jumpSelectedCue itself and leave the selection alone.
  void operatorTake() {
    operatorTakeAdvances_ = true;
    jumpSelectedCue();
    operatorTakeAdvances_ = false;
  }

  // The next armed cue below the one just taken. A standby, where one is set,
  // is the running order already, so the selection stays out of its way; and
  // at the end of the list the selection stays on the last cue.
  //
  // FROM THE CUE THAT WAS TAKEN, and only when the take did something. The
  // live cue was the starting point, but a take that does not change it -- a
  // cue waiting out its pre-wait, a master, a disarmed cue -- then moved the
  // selection BACK up the list (cue 3 live, cue 6 taken with a pre-wait: the
  // selection went to 4, and the next TAKE played 4).
  void selectNextAfterTake(int taken) {
    if (!project_.takeSelectsNext) return;
    const int di = project_.focusedDeckIndex;
    if (di < 0 || di >= static_cast<int>(project_.decks.size())) return;
    Deck& deck = project_.decks[static_cast<std::size_t>(di)];
    if (deck.standbyIndex >= 0) return;
    if (taken < 0 || taken >= static_cast<int>(deck.cues.size())) return;
    const Cue& was = deck.cues[static_cast<std::size_t>(taken)];
    const PendingTake& waiting = pendingTakeFor(di);
    // A cue that never goes on air (a memo, a WAIT, MIDI...) was taken when
    // it fired; without this the selection stayed on it and the next TAKE
    // fired it again.
    const bool tookIt = was.armed && (deck.activeIndex == taken || cueKindNeverOnAir(was.kind) ||
                                      laneOutputPlaying(di, taken) >= 0 ||   // went to one output's lane
                                      was.kind == CueKind::Group ||          // played its cues
                                      (waiting.armed && waiting.cueIndex == taken));
    if (!tookIt) return;   // refused (disarmed): the selection stays where the operator put it
    for (int k = taken + 1; k < static_cast<int>(deck.cues.size()); ++k) {
      if (!deck.cues[static_cast<std::size_t>(k)].armed) continue;
      if (cueIsSeparator(deck.cues[static_cast<std::size_t>(k)])) continue;   // a heading is never next
      if (!deck.cues[static_cast<std::size_t>(k)].groupId.empty()) continue;   // nor a cue in a group
      selectOnlyCue(deck, k);
      onSelectionChanged();
      return;
    }
  }

  // Called every update: fire a held take when its beat arrives.
  void serviceVjQuantisedTake() {
    if (!vjTakePending_) {
      return;
    }
    if (!project_.vjModeEnabled || !project_.vjQuantiseTakes) {
      vjTakePending_ = false;   // the mode went away under it
      vjSceneDecks_.clear();
      return;
    }
    if (static_cast<double>(SDL_GetTicks()) / 1000.0 < vjTakeDueAt_) {
      return;
    }
    vjTakePending_ = false;
    // The deck the operator was on when they asked, not whichever one has
    // focus a beat later.
    const int restore = project_.focusedDeckIndex;
    if (vjTakeDeck_ >= 0 && vjTakeDeck_ < static_cast<int>(project_.decks.size())) {
      project_.focusedDeckIndex = vjTakeDeck_;
    }
    vjTakeFiring_ = true;      // so the take does not queue itself again
    jumpSelectedCue();
    // A whole column (Clip Grid): the other playlists land on the same beat.
    for (const int d : vjSceneDecks_) {
      if (d < 0 || d >= static_cast<int>(project_.decks.size()) || d == vjTakeDeck_) continue;
      project_.focusedDeckIndex = d;
      jumpSelectedCue();
    }
    vjSceneDecks_.clear();
    vjTakeFiring_ = false;
    project_.focusedDeckIndex = restore;
  }

  // Fire the selected cue on every deck simultaneously.
  // Useful for synced multi-layer playback (e.g. video + audio on separate decks).
  void takeAllDecks(bool autoplay) {
    int savedFocus = project_.focusedDeckIndex;
    for (int di = 0; di < static_cast<int>(project_.decks.size()); ++di) {
      Deck& deck = project_.decks[di];
      if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
        continue;
      }
      project_.focusedDeckIndex = di;
      takeSelected(autoplay);
    }
    project_.focusedDeckIndex = savedFocus;
    triggerToast("all decks fired");
  }

  // Toggle play/pause on every deck simultaneously.
  void goAllDecks() {
    int savedFocus = project_.focusedDeckIndex;
    for (int di = 0; di < static_cast<int>(project_.decks.size()); ++di) {
      project_.focusedDeckIndex = di;
      MediaEngine* engine = focusedMediaEngine();
      const Cue* activeCue = activeCuePtr();
      if (engine && activeCue) {
        if (engine->state() == TransportState::Playing) {
          engine->pause();
        } else {
          engine->play();
        }
      } else {
        takeSelected(true);
      }
    }
    project_.focusedDeckIndex = savedFocus;
    triggerToast("all decks go");
  }

  // STOP EVERY DECK (Ctrl+Shift+Space). It stopped each deck's engine and
  // nothing else: no fade-out, the deck still thought its cue was live, and
  // anything waiting to start one -- a pre-wait counting down, a continue, a
  // sequence, the dashboard's tracker -- started it again seconds later. So
  // "stop every deck" did not leave every deck stopped (reported against
  // 0.99.422). Now nothing waits to restart a deck, and each deck that has
  // something on stops exactly the way its own STOP stops it, as STOPALL does.
  void allStop() {
    if (previewMediaEngine_) previewMediaEngine_->stopAll();
    clearPreviewCueTexture();
    stopAllSequences();
    trackerStop();
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      cancelPendingTake(d);
      cancelFadesForDeck(d);
    }
    transportAllDecks(CueTargetVerb::StopAll);
    triggerToast("all decks stopped");
  }

  void selectRelative(int direction, bool reorder) {
    Deck& deck = focusedDeckMutable();
    if (deck.cues.empty()) {
      return;
    }

    bool overlayGroup = false;
    if (deck.selectedIndex >= 0 && deck.selectedIndex < static_cast<int>(deck.cues.size())) {
      overlayGroup = cueIsOverlayOnly(deck.cues[deck.selectedIndex]);
    } else if (firstCueIndexForOverlayRole(deck, false) < 0) {
      overlayGroup = true;
    }

    if (deck.selectedIndex < 0) {
      int firstIndex = direction >= 0
        ? firstCueIndexForOverlayRole(deck, overlayGroup)
        : lastCueIndexForOverlayRole(deck, overlayGroup);
      if (firstIndex < 0 && !overlayGroup) {
        firstIndex = direction >= 0
          ? firstCueIndexForOverlayRole(deck, true)
          : lastCueIndexForOverlayRole(deck, true);
      }
      if (firstIndex >= 0) {
        selectOnlyCue(deck, firstIndex);
        onSelectionChanged();
        markProjectDirty();
      }
      return;
    }

    int nextIndex = adjacentCueIndexForOverlayRole(deck, deck.selectedIndex, direction, overlayGroup, false);
    if (nextIndex < 0) {
      return;
    }
    if (reorder && nextIndex != deck.selectedIndex) {
      // Through the shared rule, so standby and a waiting take move too; the
      // selection is set just below.
      const int a = deck.selectedIndex;
      std::swap(deck.cues[a], deck.cues[nextIndex]);
      const int keepSelected = deck.selectedIndex;
      remapDeckCueIndices(project_.focusedDeckIndex, [a, nextIndex](int index) {
        return index == a ? nextIndex : index == nextIndex ? a : index;
      });
      deck.selectedIndex = keepSelected;
      triggerToast("cue reordered");
      playUiSound(UiSoundEffect::Toggle);
    }
    if (deck.selectedIndex != nextIndex) {
      deck.selectedIndex = nextIndex;
      deck.selectedIndices.clear();
      deck.selectedIndices.push_back(nextIndex);
      onSelectionChanged();
    }
    markProjectDirty();
  }

  Cue* selectedCueMutable() {
    Deck& deck = focusedDeckMutable();
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) {
      return nullptr;
    }
    return &deck.cues[deck.selectedIndex];
  }

  void refreshSelectedCuePreviewCaches() {
    selectionChangedAt_ = SDL_GetTicks();
    const Cue* cue = selectedCuePtr();
    if (!cue) {
      clearSelectedThumbnail();
      return;
    }
    if (cue->kind == CueKind::Composite) {
      clearSelectedThumbnail();
      return;
    }
    if (cue->kind == CueKind::Pip) {
      Cue resolvedCue;
      if (buildResolvedPipSourceCue(focusedDeck(), *cue, resolvedCue, nullptr)) {
        requestThumbnail(resolvedCue);
      } else {
        clearSelectedThumbnail();
      }
      return;
    }
    requestThumbnail(*cue);
  }

  void applyCopiedCueSettings(Cue& target, const Cue& source) {
    target.audioEnabled = target.hasAudio ? source.audioEnabled : false;
    target.fadeInSeconds = std::clamp(source.fadeInSeconds, 0.0, 10.0);
    target.fadeOutSeconds = std::clamp(source.fadeOutSeconds, 0.0, 10.0);
    target.loop = source.loop;
    target.pauseAtBeginning = source.pauseAtBeginning;
    target.pauseOnLastFrame = source.pauseOnLastFrame;
    target.transitionToNext = source.transitionToNext;
    target.gotoTarget = source.gotoTarget;
    double cueDuration = target.duration > 0.0 ? target.duration : 3600.0;
    target.inPointSeconds = std::clamp(source.inPointSeconds, 0.0, cueDuration);
    target.outPointSeconds = source.outPointSeconds > 0.0
      ? std::clamp(source.outPointSeconds, target.inPointSeconds, cueDuration)
      : 0.0;
    target.stillDurationSeconds = std::max(0.0, source.stillDurationSeconds);
    target.cueTransitionSeconds = source.cueTransitionSeconds < 0.0
      ? -1.0
      : std::clamp(source.cueTransitionSeconds, 0.0, 10.0);
    target.cueTransitionStyle = source.cueTransitionStyle;
    target.lowerThirdBgAlpha = std::clamp(source.lowerThirdBgAlpha, 0, 255);
    target.attachedLowerThirdCue = source.attachedLowerThirdCue;
    target.attachedPipCue = source.attachedPipCue;
    target.compositeLayoutPreset = source.compositeLayoutPreset;
    target.compositeAudioSlotId = source.compositeAudioSlotId;
    target.compositeBackgroundColor = source.compositeBackgroundColor;
    target.compositeSlots = source.compositeSlots;
    target.loopCount = std::max(0, source.loopCount);
    target.playbackSpeed = std::clamp(source.playbackSpeed, 0.25, 4.0);
    target.colorTag = source.colorTag;
    target.outputScaleX = std::clamp(source.outputScaleX, 0.25f, 4.0f);
    target.outputScaleY = std::clamp(source.outputScaleY, 0.25f, 4.0f);
    target.scaleMode = source.scaleMode;
    target.outputOffsetX = std::clamp(source.outputOffsetX, -4096.0f, 4096.0f);
    target.outputOffsetY = std::clamp(source.outputOffsetY, -4096.0f, 4096.0f);
    target.outputRotationDegrees = std::clamp(source.outputRotationDegrees, -180.0f, 180.0f);
    target.geometryWiggle = source.geometryWiggle;
    target.layerStyle = source.layerStyle;
    target.cropLeft = std::clamp(source.cropLeft, 0.0f, 0.95f);
    target.cropRight = std::clamp(source.cropRight, 0.0f, 0.95f);
    target.cropTop = std::clamp(source.cropTop, 0.0f, 0.95f);
    target.cropBottom = std::clamp(source.cropBottom, 0.0f, 0.95f);
    target.chromaKeyEnabled = source.chromaKeyEnabled;
    target.chromaKeyColor = source.chromaKeyColor;
    target.chromaKeyTolerance = std::clamp(source.chromaKeyTolerance, 0.0f, 441.0f);
    target.chromaKeySoftness = std::clamp(source.chromaKeySoftness, 0.0f, 200.0f);
    target.brightness = std::clamp(source.brightness, 0.0f, 2.0f);
    target.contrast = std::clamp(source.contrast, 0.0f, 2.0f);
    target.saturation = std::clamp(source.saturation, 0.0f, 2.0f);
    target.hueShift = std::clamp(source.hueShift, -180.0f, 180.0f);
    target.endAction = source.endAction;
    target.pausePoints = source.pausePoints;
    // The effect stack is an inspector setting like any other, and it was the
    // one thing COPY silently dropped -- so copying a cue you had spent time
    // grading gave you back everything except the look.
    target.effects = source.effects;
    target.motionDriverPath = source.motionDriverPath;
    target.motionDriverSpeed = source.motionDriverSpeed;
    target.motionDriverPaused = source.motionDriverPaused;
    target.motionDriverRestartOnTake = source.motionDriverRestartOnTake;
  }

  // ---------------------------------------------------------------------------
  // The effect chain on its own.
  //
  // Separate from the whole-cue clipboard on purpose. Copying a cue brings its
  // geometry, fades, crop and colour with it, which is not what is wanted when
  // the only thing worth keeping is the look that took twenty minutes to dial
  // in. This moves the chain and nothing else.
  // ---------------------------------------------------------------------------
  void copySelectedEffectChain() {
    const Cue* cue = selectedCueMutable();
    if (!cue) {
      triggerToast("effects copy: select a cue");
      return;
    }
    if (cue->effects.empty()) {
      triggerToast("effects copy: this cue has no effects");
      return;
    }
    effectChainClipboard_ = cue->effects;
    effectChainClipboardDriver_ = cue->motionDriverPath;
    triggerToast("copied " + std::to_string(effectChainClipboard_.size()) +
                 (effectChainClipboard_.size() == 1 ? " effect" : " effects"));
    playUiSound(UiSoundEffect::Navigate);
  }

  void pasteSelectedEffectChain() {
    if (effectChainClipboard_.empty()) {
      triggerToast("effects paste: copy a chain first");
      return;
    }
    Deck& deck = focusedDeckMutable();
    auto indices = selectedCueIndices(deck);
    if (indices.empty()) {
      triggerToast("effects paste: select a cue");
      return;
    }
    pushUndoSnapshot();
    int applied = 0;
    for (int index : indices) {
      if (index < 0 || index >= static_cast<int>(deck.cues.size())) {
        continue;
      }
      Cue& target = deck.cues[index];
      target.effects = effectChainClipboard_;
      // The driver travels with the chain when there is one, because a motion
      // puppet pasted without its driver is an effect that does nothing and
      // gives no reason why.
      if (!effectChainClipboardDriver_.empty()) {
        target.motionDriverPath = effectChainClipboardDriver_;
      }
      // And a chain with no puppet in it leaves no driver behind on the cue
      // it landed on, the same as removing the last puppet by hand.
      if (!deckboy::effects::cueEffectStackNeedsDriver(target.effects)) {
        target.motionDriverPath.clear();
      }
      ++applied;
    }
    if (applied <= 0) {
      triggerToast("effects paste: no targets");
      return;
    }
    // Datamosh is a decode behaviour rather than a pixel one, so a pasted
    // chain containing it has to be reconciled with the cue's own flag, and
    // the decoder has to be reopened in a format the new chain can act on.
    syncDatamoshFromStack();
    refreshFocusedLiveCueRuntimeIfSelected();
    triggerToast(applied == 1
                   ? "effect chain pasted"
                   : ("effect chain pasted x" + std::to_string(applied)));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  // ── EFFECT CHAIN PRESETS ─────────────────────────────────────────────────
  //
  // Copy chain / paste chain move a look between cues, but the clipboard is
  // gone when the desk closes and never reaches another show. A preset is the
  // same thing with a name and a file: the chain exactly as copy chain takes it
  // (every effect in order, its settings, its LFOs, and the motion driver when
  // there is one), never geometry, fades or colour.
  //
  // One small text file per preset. The operator's own live in
  // stateDir()/effect-chains, beside the rest of what the desk keeps for them,
  // so they survive an update and can be backed up or handed to another
  // machine. Starters ship read-only in dataDir()/effect-chains and can only
  // be duplicated.
  //
  //   deckboy-effect-chain 1
  //   name<TAB>VHS wobble
  //   driver<TAB>C:/clips/puppet.mp4        (only when the chain has one)
  //   effects<TAB>breath:0.35:...|posterise:1:...   (serializeCueEffects)
  // ─────────────────────────────────────────────────────────────────────────

  struct EffectChainPreset {
    std::string name;
    std::string driver;
    std::string effects;     // serializeCueEffects form
    dbfs::path file;
    bool starter = false;
    int count = 0;           // effects this build can load
    int unknown = 0;         // entries written by a newer build, skipped on load
    std::string summary;     // "breath > posterise > scanlines"
  };

  std::vector<EffectChainPreset> effectPresets_;
  bool effectPresetsRead_ = false;
  bool effectPresetsOpen_ = false;
  SDL_Rect effectPresetSaveAnchor_ {};

  static dbfs::path effectPresetsUserDir() {
    return deckboy::core::Paths::stateDir() / "effect-chains";
  }
  // Not "effect-chains": on a portable install stateDir() IS dataDir(), and
  // the starters would land among your own chains (deletable, and stripped
  // by the packagers as build-machine state).
  static dbfs::path effectPresetsStarterDir() {
    return deckboy::core::Paths::dataDir() / "starter-chains";
  }

  static std::string effectPresetKey(const std::string& name) {
    std::string out;
    for (unsigned char c : trim(name)) out += static_cast<char>(std::tolower(c));
    return out;
  }

  // A file name from a preset name: letters and digits, the rest folded to
  // single dashes. The name itself lives inside the file, so nothing is lost.
  static std::string effectPresetSlug(const std::string& name) {
    std::string out;
    bool dash = false;
    for (unsigned char c : name) {
      if (std::isalnum(c)) {
        out += static_cast<char>(std::tolower(c));
        dash = false;
      } else if (!out.empty() && !dash) {
        out += '-';
        dash = true;
      }
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    if (out.size() > 48) out.resize(48);
    return out.empty() ? std::string("chain") : out;
  }

  static int effectPresetEntryCount(const std::string& serialized) {
    int n = 0;
    std::size_t start = 0;
    for (;;) {
      const std::size_t bar = serialized.find('|', start);
      if ((bar == std::string::npos ? serialized.size() : bar) > start) ++n;
      if (bar == std::string::npos) break;
      start = bar + 1;
    }
    return n;
  }

  // A starter's name is our text and is shown in the desk's language; a
  // chain you saved keeps the name you typed. FX LOAD matches either way.
  static std::string effectPresetShownName(const EffectChainPreset& p) {
    return p.starter ? deckboy::core::i18n::translate(p.name) : p.name;
  }

  static std::string effectChainSummary(const std::vector<deckboy::effects::CueEffect>& stack) {
    std::string out;
    for (const auto& fx : stack) {
      if (!out.empty()) out += " > ";
      out += deckboy::core::i18n::translate(deckboy::effects::cueEffectLabel(fx.kind));
    }
    return out;
  }

  static bool readEffectPresetFile(const dbfs::path& file, EffectChainPreset& out) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    std::string line;
    if (!std::getline(in, line) || line.rfind("deckboy-effect-chain", 0) != 0) return false;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      const std::size_t tab = line.find('\t');
      if (tab == std::string::npos) continue;
      const std::string key = line.substr(0, tab);
      const std::string value = line.substr(tab + 1);
      if (key == "name") out.name = trim(value);
      else if (key == "driver") out.driver = value;
      else if (key == "effects") out.effects = value;
    }
    if (out.name.empty()) out.name = file.stem().string();
    const auto stack = parseCueEffects(out.effects);
    out.count = static_cast<int>(stack.size());
    out.unknown = std::max(0, effectPresetEntryCount(out.effects) - out.count);
    out.summary = effectChainSummary(stack);
    out.file = file;
    return true;
  }

  static bool writeEffectPresetFile(const dbfs::path& file, const std::string& name,
                                    const std::string& driver, const std::string& effects) {
    std::error_code ec;
    dbfs::create_directories(file.parent_path(), ec);
    const dbfs::path tmp = file.string() + ".tmp";
    {
      std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
      if (!out) return false;
      out << "deckboy-effect-chain 1\n"
          << "name\t" << name << '\n';
      if (!driver.empty()) out << "driver\t" << driver << '\n';
      out << "effects\t" << effects << '\n';
      if (!out) return false;
    }
    dbfs::rename(tmp, file, ec);
    if (ec) {
      dbfs::remove(tmp, ec);
      return false;
    }
    return true;
  }

  void readEffectPresets() {
    effectPresets_.clear();
    std::vector<EffectChainPreset> mine;
    std::vector<EffectChainPreset> starters;
    for (int pass = 0; pass < 2; ++pass) {
      const dbfs::path dir = pass == 0 ? effectPresetsUserDir() : effectPresetsStarterDir();
      std::error_code ec;
      if (!dbfs::is_directory(dir, ec)) continue;
      for (dbfs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != ".chain") continue;
        EffectChainPreset p;
        if (!readEffectPresetFile(it->path(), p)) continue;
        p.starter = pass == 1;
        (pass == 0 ? mine : starters).push_back(std::move(p));
      }
    }
    auto byName = [](const EffectChainPreset& a, const EffectChainPreset& b) {
      return effectPresetKey(a.name) < effectPresetKey(b.name);
    };
    std::sort(mine.begin(), mine.end(), byName);
    std::sort(starters.begin(), starters.end(), byName);
    effectPresets_ = std::move(mine);
    effectPresets_.insert(effectPresets_.end(), starters.begin(), starters.end());
    effectPresetsRead_ = true;
  }

  void ensureEffectPresetsRead() {
    if (!effectPresetsRead_) readEffectPresets();
  }

  const EffectChainPreset* findUserEffectPreset(const std::string& name) const {
    const std::string key = effectPresetKey(name);
    for (const auto& p : effectPresets_) {
      if (!p.starter && effectPresetKey(p.name) == key) return &p;
    }
    return nullptr;
  }

  // A file name nobody is using yet in the operator's folder.
  static dbfs::path freshEffectPresetFile(const std::string& name) {
    const dbfs::path dir = effectPresetsUserDir();
    const std::string slug = effectPresetSlug(name);
    std::error_code ec;
    dbfs::path file = dir / (slug + ".chain");
    for (int n = 2; dbfs::exists(file, ec) && n < 1000; ++n) {
      file = dir / (slug + "-" + std::to_string(n) + ".chain");
    }
    return file;
  }

  // A name nobody is using yet: "VHS wobble 2", "VHS wobble 3" ...
  std::string freshEffectPresetName(const std::string& name) const {
    std::string candidate = name;
    for (int n = 2; findUserEffectPreset(candidate) && n < 1000; ++n) {
      candidate = name + " " + std::to_string(n);
    }
    return candidate;
  }

  // ── Saving ──────────────────────────────────────────────────────────────

  // The button: a name field where the button was. The default name is what
  // the chain is, which is usually a fair first guess and is selected, so
  // typing replaces it.
  void beginSaveEffectChainPreset() {
    const Cue* cue = selectedCueMutable();
    if (!cue) {
      triggerToast("save chain: select a cue");
      return;
    }
    if (cue->effects.empty()) {
      triggerToast("save chain: this cue has no effects");
      return;
    }
    ensureEffectPresetsRead();
    effectPresetSaveAnchor_ = lastInlineEditorAnchorRect_;
    std::string guess = effectChainSummary(cue->effects);
    if (guess.size() > 40) guess = guess.substr(0, 40);
    openInlineTextEditor("effects.chain.save", "Save Effect Chain",
                         "Name for this chain:", guess,
                         [this](const std::string& value) {
      const std::string name = trim(value);
      if (name.empty()) {
        triggerToast("save chain: a name is needed");
        return;
      }
      if (findUserEffectPreset(name)) {
        askEffectPresetClash(name);
        return;
      }
      saveEffectChainPreset(name, false);
    });
  }

  // The same name as one already saved: ask, because silently replacing a
  // look someone spent twenty minutes on is the one thing this must not do.
  void askEffectPresetClash(const std::string& name) {
    const std::vector<std::pair<std::string, std::string>> choices {
      {"replace", "replace \"" + name + "\""},
      {"keep", "keep both"},
      {"cancel", "cancel"}};
    openDropdown("effects.chain.clash", effectPresetSaveAnchor_, choices, "keep",
                 [this, name](const std::string& token) {
      if (token == "replace") saveEffectChainPreset(name, true);
      else if (token == "keep") saveEffectChainPreset(freshEffectPresetName(name), false);
    });
  }

  // replace: write over the operator's preset of that name rather than
  // adding a second one. Returns false (and says why) when nothing was saved.
  bool saveEffectChainPreset(const std::string& name, bool replace) {
    const Cue* cue = selectedCueMutable();
    if (!cue || cue->effects.empty()) {
      triggerToast("save chain: select a cue with effects");
      return false;
    }
    ensureEffectPresetsRead();
    dbfs::path file;
    if (const EffectChainPreset* existing = findUserEffectPreset(name); existing && replace) {
      file = existing->file;
    } else {
      file = freshEffectPresetFile(name);
    }
    const std::string driver =
      deckboy::effects::cueEffectStackNeedsDriver(cue->effects) ? cue->motionDriverPath : std::string();
    if (!writeEffectPresetFile(file, name, driver, serializeCueEffects(cue->effects))) {
      triggerToast("save chain: could not write " + file.parent_path().string(), ToastKind::Warning);
      return false;
    }
    readEffectPresets();
    triggerToastTranslated(deckboy::core::i18n::format("saved \"{1}\"", {name}));
    playUiSound(UiSoundEffect::Toggle);
    return true;
  }

  // ── Loading ─────────────────────────────────────────────────────────────

  // Onto every selected cue, as paste chain does. append: add the preset to
  // the end of each cue's chain instead of replacing it.
  bool applyEffectChainPreset(const EffectChainPreset& preset, bool append) {
    Deck& deck = focusedDeckMutable();
    auto indices = selectedCueIndices(deck);
    if (indices.empty()) {
      triggerToast("load chain: select a cue");
      return false;
    }
    const auto chain = parseCueEffects(preset.effects);
    if (chain.empty()) {
      triggerToast(preset.unknown > 0
                     ? "load chain: this preset needs a newer Deckboy"
                     : "load chain: this preset is empty");
      return false;
    }
    pushUndoSnapshot();
    int applied = 0;
    bool trimmed = false;
    for (int index : indices) {
      if (index < 0 || index >= static_cast<int>(deck.cues.size())) continue;
      Cue& target = deck.cues[index];
      if (append) {
        for (const auto& fx : chain) {
          if (target.effects.size() >= 12) {   // the stack's own cap
            trimmed = true;
            break;
          }
          target.effects.push_back(fx);
        }
      } else {
        target.effects = chain;
      }
      if (!preset.driver.empty()) target.motionDriverPath = preset.driver;
      if (!deckboy::effects::cueEffectStackNeedsDriver(target.effects)) {
        target.motionDriverPath.clear();
      }
      ++applied;
    }
    if (applied <= 0) {
      triggerToast("load chain: no targets");
      return false;
    }
    syncDatamoshFromStack();
    refreshFocusedLiveCueRuntimeIfSelected();
    std::string msg = deckboy::core::i18n::format(append ? "added \"{1}\"" : "loaded \"{1}\"", {effectPresetShownName(preset)});
    if (applied > 1) msg += " x" + std::to_string(applied);
    if (trimmed) msg += " " + deckboy::core::i18n::translate("(stack full at 12)");
    if (preset.unknown > 0) {
      msg += " " + deckboy::core::i18n::format("({1} skipped: newer Deckboy)", {std::to_string(preset.unknown)});
    }
    triggerToastTranslated(msg);
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  // ── The "..." menu ──────────────────────────────────────────────────────

  void openEffectPresetMenu(int index) {
    ensureEffectPresetsRead();
    if (index < 0 || index >= static_cast<int>(effectPresets_.size())) return;
    const EffectChainPreset& p = effectPresets_[index];
    std::vector<std::pair<std::string, std::string>> choices;
    if (!p.starter) choices.push_back({"rename", "rename"});
    choices.push_back({"duplicate", "duplicate"});
    if (!p.starter) choices.push_back({"delete", "delete"});
    choices.push_back({"folder", "show in folder"});
    const SDL_Rect anchor = lastInlineEditorAnchorRect_;
    const dbfs::path file = p.file;
    openDropdown("effects.chain.menu", anchor, choices, choices.front().first,
                 [this, file, anchor](const std::string& token) {
      const EffectChainPreset* live = nullptr;
      for (const auto& q : effectPresets_) {
        if (q.file == file) live = &q;
      }
      if (!live) return;
      const EffectChainPreset preset = *live;   // the list is re-read below
      if (token == "folder") {
        // file:///C:/... on Windows, file:///home/... elsewhere (the path
        // already starts with the third slash there).
        const std::string dir = preset.file.parent_path().generic_string();
        const std::string url = (dir.rfind('/', 0) == 0 ? "file://" : "file:///") + dir;
        SDL_OpenURL(url.c_str());
      } else if (token == "duplicate") {
        const std::string name = freshEffectPresetName(effectPresetShownName(preset) + " copy");
        if (writeEffectPresetFile(freshEffectPresetFile(name), name, preset.driver, preset.effects)) {
          readEffectPresets();
          triggerToastTranslated(deckboy::core::i18n::format("saved \"{1}\"", {name}));
        } else {
          triggerToast("duplicate: could not write the file", ToastKind::Warning);
        }
      } else if (token == "rename" && !preset.starter) {
        lastInlineEditorAnchorRect_ = anchor;
        openInlineTextEditor("effects.chain.rename", "Rename Effect Chain", "New name:", preset.name,
                             [this, preset](const std::string& value) {
          const std::string name = trim(value);
          if (name.empty() || name == preset.name) return;
          const EffectChainPreset* clash = findUserEffectPreset(name);
          if (clash && clash->file != preset.file) {
            triggerToast("rename: that name is taken");
            return;
          }
          if (writeEffectPresetFile(preset.file, name, preset.driver, preset.effects)) {
            readEffectPresets();
            triggerToastTranslated(deckboy::core::i18n::format("renamed to \"{1}\"", {name}));
          }
        });
      } else if (token == "delete" && !preset.starter) {
        // Asked once more, because there is no undo for a file.
        const std::vector<std::pair<std::string, std::string>> sure {
          {"delete", "delete \"" + preset.name + "\""}, {"cancel", "cancel"}};
        openDropdown("effects.chain.delete", anchor, sure, "cancel",
                     [this, preset](const std::string& answer) {
          if (answer != "delete") return;
          std::error_code ec;
          dbfs::remove(preset.file, ec);
          readEffectPresets();
          triggerToastTranslated(deckboy::core::i18n::format("deleted \"{1}\"", {preset.name}));
        });
      }
    });
  }

  // ── Quick actions ───────────────────────────────────────────────────────

  bool handleEffectPresetQuickAction(QuickAction action, int param) {
    switch (action) {
      case QuickAction::EffectChainSave:
        beginSaveEffectChainPreset();
        return true;
      case QuickAction::EffectChainPresetsToggle:
        effectPresetsOpen_ = !effectPresetsOpen_;
        if (effectPresetsOpen_) readEffectPresets();   // pick up files dropped in by hand
        return true;
      case QuickAction::EffectChainPresetLoad:
      case QuickAction::EffectChainPresetAdd: {
        ensureEffectPresetsRead();
        if (param < 0 || param >= static_cast<int>(effectPresets_.size())) return true;
        const bool shift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
        const bool append = action == QuickAction::EffectChainPresetAdd || shift;
        const EffectChainPreset preset = effectPresets_[param];
        applyEffectChainPreset(preset, append);
        return true;
      }
      case QuickAction::EffectChainPresetMenu:
        openEffectPresetMenu(param);
        return true;
      default:
        return false;
    }
  }

  // ── VJ mixer + tempo ─────────────────────────────────────────────────────

  // ── WHAT IS WRONG WITH THIS SHOW ──────────────────────────────────────
  //
  // Deckboy has always validated a cue -- at TAKE, which is during the show.
  // "MEDIA MISSING, take blocked" at 20:01 is the correct refusal at the worst
  // possible moment. The same checks, run across the whole show BEFORE doors,
  // are the difference between a surprise and a to-do list.
  //
  // Everything here is derived. Nothing is cached and nothing is stored on the
  // cue, so the list cannot go stale: fix the problem and it leaves.
  struct ShowProblem {
    int deckIndex = -1;
    int cueIndex = -1;
    std::string what;                  // short, operator-facing
  };

  std::vector<ShowProblem> scanShowForProblems() {
    std::vector<ShowProblem> out;
    // A master (a playlist master, or one of the tracker's own steps) firing
    // nothing, naming a deck that has gone, or naming a cue that has.
    auto checkMaster = [&](const Cue& cue, int d, int c) {
      if (cue.masterAssignments.empty()) {
        out.push_back({d, c, "master fires nothing"});
      }
      for (const auto& a : cue.masterAssignments) {
        if (a.deckIndex < 0 || a.deckIndex >= static_cast<int>(project_.decks.size())) {
          out.push_back({d, c, "master names deck " +
                               std::to_string(a.deckIndex + 1) +
                               ", which does not exist"});
        } else if (findCueIndexById(a.deckIndex, a.cueId) < 0) {
          out.push_back({d, c, "master target on deck " +
                               std::to_string(a.deckIndex + 1) + " is gone"});
        }
      }
    };
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      Deck& deck = project_.decks[d];
      for (int c = 0; c < static_cast<int>(deck.cues.size()); ++c) {
        Cue& cue = deck.cues[c];

        // The file is gone. The check TAKE already does, asked early.
        if (cueUsesFilesystemMedia(cue)) {
          auto resolved = resolveCueFilesystemPath(cue, currentProjectFile_);
          if (resolved && !resolved->empty()) {
            std::error_code ec;
            if (!fs::exists(*resolved, ec)) {
              out.push_back({d, c, "media missing"});
            }
          }
        }

        // A goto that points at nothing. The cue plays and then the show stops
        // where nobody expected it to, which is the hardest kind to find later.
        const std::string goto_ = trim(cue.gotoTarget);
        if (!goto_.empty() && !cueIndexByTokenInOverlayRole(deck, goto_, false)) {
          out.push_back({d, c, "goto \"" + goto_ + "\" matches no cue"});
        }

        // A master pointing at a cue that has been deleted or moved to another
        // deck. This class of fault did not exist until master cues did, and
        // it is invisible until the master is fired.
        if (cue.kind == CueKind::Master) {
          checkMaster(cue, d, c);
        }

        // A DMX cue whose channel list cannot be read. The whole point of
        // checking it here is that a typo is silent on the night.
        if (cue.kind == CueKind::Dmx) {
          auto spec = deckboy::platform::parseDmxChannelSpec(cue.dmxChannels);
          if (cue.dmxChannels.empty()) {
            out.push_back({d, c, "DMX cue has no channels"});
          } else if (!spec || spec->empty()) {
            out.push_back({d, c, "DMX channel list is not readable"});
          }
        }

        // A script with no lines in it. Not a fault anybody would notice
        // until the cue did nothing on the night.
        if (cue.kind == CueKind::Script && scriptLineCount(cue.scriptText) == 0) {
          out.push_back({d, c, "script has no lines"});
        }

        // A network cue with nowhere to send. The host is checked as an
        // address here rather than at GO for the same reason as everything
        // else on this list: a typo is silent on the night.
        if (cue.kind == CueKind::Network) {
          sockaddr_in probe {};
          const std::string host = trim(cue.netHost);
          if (host.empty()) {
            out.push_back({d, c, "network cue has no host"});
          } else if (inet_pton(AF_INET, host.c_str(), &probe.sin_addr) != 1) {
            out.push_back({d, c, "network cue host \"" + host +
                                 "\" is not an IPv4 address"});
          } else if (toLower(trim(cue.netProtocol)) == "osc" &&
                     (trim(cue.netAddress).empty() ||
                      trim(cue.netAddress).front() != '/')) {
            out.push_back({d, c, "OSC address must start with /"});
          }
        }

        // A MIDI cue whose message cannot be built. Checked here rather than
        // at GO, which is the whole point of the panel: a raw string with a
        // typo in it is silent on the night and obvious before doors.
        if (cue.kind == CueKind::Midi &&
            deckboy::platform::midi::encodeOutMessage(midiMessageForCue(cue)).empty()) {
          out.push_back({d, c, "MIDI cue has nothing to send"});
        }

        // A fade that does nothing: zero length AND already at its value is
        // fine (it is a set), but a fade naming a deck that has gone is not.
        if (cue.kind == CueKind::Fade && cue.fadeWhat != CueFadeWhat::MasterDimmer &&
            cue.targetDeckIndex >= 0 &&
            cue.targetDeckIndex >= static_cast<int>(project_.decks.size())) {
          out.push_back({d, c, "fade names deck " +
                               std::to_string(cue.targetDeckIndex + 1) +
                               ", which does not exist"});
        }

        // A target with nobody to act on, for the same reason.
        if (cue.kind == CueKind::Target && !cueTargetVerbIsAll(cue.targetVerb)) {
          int vd = -1;
          int vi = -1;
          if (cue.targetCueId.empty()) {
            out.push_back({d, c, "target acts on nothing"});
          } else if (!resolveTargetCue(cue, vd, vi)) {
            out.push_back({d, c, std::string(cueTargetVerbLabel(cue.targetVerb)) +
                                 " target is gone"});
          }
        }

        // A DISARMED CUE IS NOT A FAULT -- somebody meant it -- but a whole
        // deck of them is: GO would walk the list and never fire anything.
        // Reported once, on the first cue, rather than once per cue.
      }
      const bool anyArmed = std::any_of(deck.cues.begin(), deck.cues.end(),
                                        [](const Cue& c) { return c.armed; });
      if (!deck.cues.empty() && !anyArmed) {
        out.push_back({d, 0, "every cue on this deck is disarmed"});
      }
    }
    // THE MACHINE, not the show: a sound device a playlist is set to that is
    // not plugged in, and a plugin a cue uses that is not installed here. Both
    // play on (the default device; a silent slot) and both are what a touring
    // show meets in a strange room -- better on this list than at the cue.
    {
      std::vector<std::string> present;
      int count = 0;
      if (SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count)) {
        for (int i = 0; i < count; ++i) {
          if (const char* name = SDL_GetAudioDeviceName(ids[i])) present.emplace_back(name);
        }
        SDL_free(ids);
      }
      // An empty list is a driver mid-restart as often as no devices at all.
      for (int d = 0; !present.empty() && d < static_cast<int>(project_.decks.size()); ++d) {
        const std::string& wanted = project_.decks[d].audioOutputDeviceName;
        if (!wanted.empty() && std::find(present.begin(), present.end(), wanted) == present.end()) {
          out.push_back({d, -1, "sound device \"" + wanted + "\" is not connected"});
        }
      }
    }
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const Deck& deck = project_.decks[d];
      for (int c = 0; c < static_cast<int>(deck.cues.size()); ++c) {
        for (const auto& fx : deck.cues[c].audioEffects) {
          if (fx.pluginId.empty()) continue;
          // Scanned once, then read as cached: this runs every few seconds,
          // and the accessor rescans whenever the catalogue is empty.
          if (!audioPluginCatalogScanned_) audioPluginCatalog();
          const bool installed = std::any_of(
            audioPluginCatalog_.begin(), audioPluginCatalog_.end(),
            [&](const auto& p) { return p.id == fx.pluginId; });
          if (!installed) {
            const std::size_t slash = fx.pluginId.find_last_of("/\\");
            out.push_back({d, c, "plugin " +
                                 (slash == std::string::npos ? fx.pluginId : fx.pluginId.substr(slash + 1)) +
                                 " is not installed here"});
          }
        }
      }
    }
    // THE TRACKER'S OWN STEPS. Masters moved out of the playlists into these,
    // and a scan that only walked playlists stopped seeing every one of them.
    for (int s = 0; s < static_cast<int>(project_.trackerSteps.size()); ++s) {
      checkMaster(project_.trackerSteps[s], kTrackerStepsDeck, s);
    }
    return out;
  }

  // Where a problem lives, for the operator: "deck 2 cue 5" or "tracker step 3".
  static std::string showProblemPlace(const ShowProblem& p) {
    if (p.deckIndex == kTrackerStepsDeck) {
      return "tracker step " + std::to_string(p.cueIndex + 1);
    }
    if (p.cueIndex < 0) {
      return "deck " + std::to_string(p.deckIndex + 1);   // the playlist itself
    }
    return "deck " + std::to_string(p.deckIndex + 1) + " cue " + std::to_string(p.cueIndex + 1);
  }

  // Take the operator to it: the cue in its playlist, or the dashboard for a
  // tracker step (which lives in no playlist).
  void revealShowProblem(const ShowProblem& p) {
    if (p.deckIndex == kTrackerStepsDeck) {
      dashboardOverlayOpen_ = true;
      return;
    }
    setFocusedDeckIndex(p.deckIndex);
    if (p.cueIndex < 0) {
      return;
    }
    selectCueInDeck(p.deckIndex, p.cueIndex, false, false);
    scrollDeckToCueIndex(p.deckIndex, p.cueIndex, false);
  }

  // EVERYTHING WRONG, AS ONE LIST. The button used to walk the problems one
  // toast at a time, so "how much is left to fix before doors" meant clicking
  // until the count came round again. The list shows the lot; picking a line
  // takes the operator to that cue (or the tracker, for a step).
  int showProblemListOpens_ = 0;   // CHECK pressed, this session

  void openShowProblemList() {
    ++showProblemListOpens_;   // the lessons watch this
    const std::vector<ShowProblem> problems = scanShowForProblems();
    showProblemCount_ = static_cast<int>(problems.size());
    if (problems.empty()) {
      triggerToast("nothing broken");
      return;
    }
    std::vector<std::pair<std::string, std::string>> choices;
    for (std::size_t i = 0; i < problems.size(); ++i) {
      choices.emplace_back(std::to_string(i), showProblemPlace(problems[i]) + ": " + problems[i].what);
    }
    openDropdown("show.problems", fileCheckBtnRect_, choices, std::string(),
                 [this](const std::string& id) {
                   // Scanned again on the pick: a fix made with the list open
                   // must not send the operator to the wrong cue.
                   const std::vector<ShowProblem> now = scanShowForProblems();
                   const std::size_t i = static_cast<std::size_t>(std::atoi(id.c_str()));
                   if (i < now.size()) {
                     revealShowProblem(now[i]);
                     triggerToast(showProblemPlace(now[i]) + ": " + now[i].what);
                   }
                 });
  }

  // ADD A DECK. The app has always carried up to kMaxDecks and only VJ mode
  // could ever create one -- as a side effect, capped at two, so a show that
  // wanted three destinations could not have them unless a file already said
  // so. Master cues made that gap load-bearing: you cannot assign a master to
  // deck 3 if deck 3 cannot exist.
  //
  // This is VJ mode's recipe, generalised rather than copied: name it for its
  // POSITION (Deck's default name is "Deck 1", so a second one added naively is
  // another "Deck 1" in STATUS and in anything a controller labels from it),
  // then rebuild the runtimes so the new deck has an engine.
  //
  // APPEND ONLY, deliberately. Outputs address their source by hostDeckIndex
  // and master cues address their targets by deck index, so removing a deck
  // from the middle would silently repoint both at their neighbours. Removal
  // needs those references remapped and is not in here.
  bool addDeck(bool announce = true) {
    if (static_cast<int>(project_.decks.size()) >= kMaxDecks) {
      if (announce) {
        failRemoteCommand("deck limit is " + std::to_string(kMaxDecks));
      }
      return false;
    }
    Deck added;
    added.name = deckDefaultName(static_cast<int>(project_.decks.size()));
    const bool becomingSuper = project_.decks.size() == 1;
    project_.decks.push_back(added);
    // THE SECOND DECK IS THE EVOLUTION. Only the step from one to two: a
    // third or fourth deck is more of Super Deckboy, not another evolution,
    // and a jingle on every one would stop being a moment and start being a
    // noise.
    if (becomingSuper) {
      evolveIntoSuperDeckboy();
    }
    // Only the new playlist's engine is made: what is on air stays on air
    // (see growDeckRuntimes).
    growDeckRuntimes();
    markProjectDirty();
    if (announce) {
      // ITS OWN SOUND, and not on the second deck -- that one already gets
      // the power-up, and two jingles at once is a mess rather than a moment.
      if (!becomingSuper) {
        playUiSound(UiSoundEffect::DeckAdded);
      }
      triggerToast(deckboy::core::i18n::format(
        "added {1}", {deckboy::core::i18n::translate(added.name)}));
    }
    return true;
  }

  // ── REMOVING A PLAYLIST ───────────────────────────────────────────────
  //
  // addDeck() is append-only and said so, because everything that points at a
  // deck points at it BY INDEX: an output's host, an output's layer stack, a
  // master cue's assignments, a target cue's deck, each deck's own route, and
  // VJ mode's A and B. Removing one from the middle shifts every index above
  // it, and a reference that is not remapped does not break -- it silently
  // starts meaning the NEIGHBOUR, which is the worst way for this to fail.
  //
  // So the remap is one function and every holder goes through it. A reference
  // TO the removed deck is cleared where that is meaningful and repointed
  // where it is not (an output must have a host).
  void remapDeckReferencesAfterRemoval(int removed) {
    auto shift = [removed](int index) {
      if (index == removed) return -1;          // gone
      return index > removed ? index - 1 : index;
    };
    const int deckCount = static_cast<int>(project_.decks.size());

    for (OutputTarget& output : project_.outputs) {
      // THE HOST CANNOT BE NOTHING. If the removed deck was this output's
      // base, the first layer above it takes over; if there was none, it
      // falls to deck 0 -- an output with no source shows black and there is
      // nothing on screen to tell anyone why.
      std::vector<OutputLayer> layers;
      for (const OutputLayer& layer : output.layerDecks) {
        const int moved = shift(layer.deckIndex);
        if (moved >= 0 && moved < deckCount) {
          OutputLayer kept = layer;   // keeps its geometry and its blend
          kept.deckIndex = moved;
          layers.push_back(kept);
        }
      }
      const int host = shift(output.hostDeckIndex);
      if (host >= 0 && host < deckCount) {
        output.hostDeckIndex = host;
      } else if (!layers.empty()) {
        output.hostDeckIndex = layers.front().deckIndex;
        layers.erase(layers.begin());
      } else {
        output.hostDeckIndex = 0;
      }
      output.layerDecks.swap(layers);
    }

    // The tracker's own steps name playlists exactly as a master cue does.
    for (Cue& step : project_.trackerSteps) {
      std::vector<MasterAssignment> kept;
      for (const MasterAssignment& a : step.masterAssignments) {
        MasterAssignment moved = a;
        moved.deckIndex = shift(a.deckIndex);
        if (moved.deckIndex >= 0 && moved.deckIndex < deckCount) {
          kept.push_back(moved);
        }
      }
      step.masterAssignments.swap(kept);
    }

    for (int d = 0; d < deckCount; ++d) {
      Deck& deck = project_.decks[d];
      const int route = shift(deck.outputRouteDeckIndex);
      deck.outputRouteDeckIndex = (route >= 0 && route < deckCount) ? route : d;
      for (Cue& cue : deck.cues) {
        // A MASTER LOSES THE ASSIGNMENT, rather than keeping one that now
        // names a different playlist. An assignment that quietly moved would
        // fire the wrong cue on the wrong deck at the worst moment.
        std::vector<MasterAssignment> kept;
        for (const MasterAssignment& a : cue.masterAssignments) {
          MasterAssignment moved = a;
          moved.deckIndex = shift(a.deckIndex);
          if (moved.deckIndex >= 0 && moved.deckIndex < deckCount) {
            kept.push_back(moved);
          }
        }
        cue.masterAssignments.swap(kept);
        const int target = shift(cue.targetDeckIndex);
        cue.targetDeckIndex = target;
        if (target < 0 || target >= deckCount) {
          // The target is unresolvable now, and the inspector already draws
          // that state honestly as "nothing targeted yet".
          cue.targetCueId.clear();
          cue.targetDeckIndex = 0;
        }
      }
    }

    // A song's steps name playlists: a step on the removed one goes, the rest follow.
    {
      std::vector<Project::SongStep> kept;
      for (const Project::SongStep& step : project_.song) {
        const int moved = shift(step.playlist);
        if (moved >= 0 && moved < deckCount) kept.push_back({moved, step.repeats});
      }
      project_.song.swap(kept);
    }
    // A phone told to play playlist n (stored n + 1): the playlist it was given
    // follows its move; a phone on the removed one goes dark rather than
    // quietly showing the neighbour.
    for (auto& plays : project_.phonePlays) {
      if (plays.second < 1) continue;   // focus, dark, its own list
      const int moved = shift(plays.second - 1);
      plays.second = moved >= 0 && moved < deckCount ? moved + 1 : -1;
    }

    const int a = shift(project_.vjDeckA);
    const int b = shift(project_.vjDeckB);
    project_.vjDeckA = std::clamp(a < 0 ? 0 : a, 0, std::max(0, deckCount - 1));
    project_.vjDeckB = std::clamp(b < 0 ? 0 : b, 0, std::max(0, deckCount - 1));
    project_.focusedDeckIndex =
      std::clamp(project_.focusedDeckIndex > removed ? project_.focusedDeckIndex - 1
                                                     : project_.focusedDeckIndex,
                 0, std::max(0, deckCount - 1));

    // ── AND THE DEFAULT NAMES FOLLOW THE POSITIONS ──────────────────────
    //
    // A playlist called "Deck 3" sitting in slot 2 is a playlist whose label
    // disagrees with the tab it is under, the chip that routes it and the
    // number every remote verb takes -- and it stays wrong for the rest of
    // the show. Removing the middle of four left exactly that.
    //
    // ONLY THE DEFAULT ONES. A playlist somebody has named "Lower thirds"
    // keeps that name: renumbering it would throw away the one piece of
    // information in this that a person put there.
    for (int d = 0; d < deckCount; ++d) {
      Deck& deck = project_.decks[d];
      bool isDefaultName = deck.name.empty();
      for (int was = 0; was <= deckCount && !isDefaultName; ++was) {
        isDefaultName = deck.name == deckDefaultName(was);
      }
      if (isDefaultName) {
        deck.name = deckDefaultName(d);
      }
    }
  }

  bool removeDeck(int deckIndex, bool announce = true) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return false;
    }
    if (project_.decks.size() <= 1) {
      // THE LAST ONE STAYS. A show with no playlist has no cues, no
      // inspector and no way back to one.
      if (announce) {
        failRemoteCommand("a show needs at least one playlist");
      }
      return false;
    }
    const std::string name = deckLabel(deckIndex);
    const std::size_t cueCount = project_.decks[deckIndex].cues.size();
    // UNDOABLE. This took a playlist and every cue in it with no way back --
    // and it once took a 2000-cue deck when the one beside it was meant.
    // undo() resizes the engines when the deck count changes.
    // FORCED: the snapshot's debounce compares cue counts and selections, and
    // a removal straight after routing an output matched the step before it
    // -- so no step was taken, and undoing the removal put the output back on
    // the playlist it showed before the routing.
    pushUndoSnapshot(true);
    // The inspector's thumbnail and the row caches are keyed by deck index,
    // so after an erase they describe a playlist that is gone (or a
    // different one now at that index) -- the removed deck's picture stayed
    // in the inspector preview.
    resetTransientPreviewState();
    cueRowDisplayCache_.clear();
    project_.decks.erase(project_.decks.begin() + deckIndex);
    remapDeckReferencesAfterRemoval(deckIndex);
    normalizeProject(project_);
    // ONLY THIS PLAYLIST STOPS. Every other one keeps playing and moves into
    // its new place (reconcileDeckRuntimes); this used to rebuild them all,
    // which stopped the whole show to tidy one playlist away.
    reconcileDeckRuntimes();
    refreshWindowTitle();
    markProjectDirty();
    if (announce) {
      playUiSound(UiSoundEffect::DeckRemoved);
      triggerToast("removed " + name + " (" + std::to_string(cueCount) +
                   (cueCount == 1 ? " cue" : " cues") +
                   ") - the others play on; ctrl+z brings it back");
    }
    return true;
  }

  // ── SUPER DECKBOY ─────────────────────────────────────────────────────
  //
  // "Super Deckboy" was the name for the future where Deckboy could run more
  // than one deck to more than one output. That future is this release, so
  // the second deck gets the moment it earned: a power-up, a flash, and the
  // app wearing its new name.
  void evolveIntoSuperDeckboy() {
    // NEVER DURING A SHOW. Adding a deck is a setup action, and the jingle
    // goes to the operator's system audio,
    // and on plenty of rigs that IS the PA. A fanfare through the house
    // because somebody added a deck at the wrong moment is exactly the kind
    // of thing the app must never do to a room.
    if (!showIsLive()) {
      playUiSound(UiSoundEffect::PowerUp);
    }
    superDeckboyEvolveAt_ = SDL_GetTicks();
    refreshWindowTitle();
    triggerToast("Deckboy evolved into SUPER DECKBOY!");
  }

  // THE WINDOW SAYS WHICH SHOW THIS IS. It said only "Deckboy", and the
  // show's name appeared for a moment in a toast: Save and Save As were
  // guesswork, and two shows in two windows could not be told apart on the
  // taskbar (first-time walkthrough, 2026-10-26). The tour runs in its own
  // practice show (tutorialPracticeFile), and says so, so nobody thinks their
  // own show is being changed. A show never given a name autosaves to
  // defaultProjectFile(), and is a "New show", not "default".
  //
  // "not saved" is NOT "dirty": every change is written 300 ms later by
  // flushDirtyProject, so a dirty flag in the title would flash on each edit.
  // It means changes that are not reaching the file -- a save that failed, a
  // show that did not load cleanly (never autosaved), a recovery waiting on
  // the operator -- which is the case worth reading off the title bar.
  //
  // The app's name still follows the deck count both ways, so removing back
  // to one deck is plain Deckboy again. Checked every frame because decks, the
  // file and the dirty flag all change from many paths -- a show file, VJ
  // mode, the network -- and every one should agree rather than each
  // remembering to set it.
  std::string showDisplayName() const {
    if (tutorial_.active) return "Practice show";
    if (currentProjectFile_.empty() || currentProjectFile_ == Paths::defaultProjectFile()) {
      return "New show";
    }
    return currentProjectFile_.stem().string();
  }

  bool showChangesNotSaved() const {
    if (tutorial_.active) return false;
    if (projectSaveFailed_) return true;
    return projectDirty_ &&
           std::chrono::steady_clock::now() - projectDirtyAt_ > std::chrono::seconds(2);
  }

  void refreshWindowTitle() {
    if (!controlWindow_) {
      return;
    }
    const bool super = project_.decks.size() > 1;
    std::string title = showDisplayName();
    if (showChangesNotSaved()) {
      title += " \xC2\xB7 not saved";   // a middle dot
    }
    title += " \xE2\x80\x94 ";          // an em dash
    title += super ? std::string("Super Deckboy") : std::string(kAppTitle);
    if (title == windowTitle_) {
      return;
    }
    windowTitle_ = title;
    SDL_SetWindowTitle(controlWindow_, title.c_str());
  }

  // The evolution itself: a white flash that fades, a burst of stars, and the
  // name in the middle -- about a second and a half, then gone. Drawn over
  // everything but it is NOT modal and takes no input: a showpiece, not a
  // dialog anybody has to dismiss.
  void renderSuperDeckboyEvolution() {
    if (superDeckboyEvolveAt_ == 0) {
      return;
    }
    const Uint64 kDurationMs = 1600;
    const Uint64 elapsed = SDL_GetTicks() - superDeckboyEvolveAt_;
    if (elapsed >= kDurationMs) {
      superDeckboyEvolveAt_ = 0;
      return;
    }
    int winW = 0;
    int winH = 0;
    SDL_GetCurrentRenderOutputSize(controlRenderer_, &winW, &winH);
    const double t = static_cast<double>(elapsed) / static_cast<double>(kDurationMs);
    const int cx = winW / 2;
    const int cy = winH / 2;

    // The flash: three quick pulses, the way an evolution flickers between
    // the old form and the new one before it settles.
    const double flicker = (elapsed < 600)
      ? (std::sin(static_cast<double>(elapsed) * 0.035) * 0.5 + 0.5)
      : 0.0;
    const double fade = 1.0 - t;
    const Uint8 flashA = static_cast<Uint8>(
      std::clamp(flicker * 150.0 + fade * 60.0, 0.0, 200.0));
    Primitives::fillRect(controlRenderer_, SDL_Rect {0, 0, winW, winH},
                         SDL_Color {255, 255, 240, flashA});

    // The stars: twelve of them flying outward from the middle, in the
    // theme's own light colour so it belongs to whatever colourway is on.
    const double reach = std::min(winW, winH) * 0.45 * t;
    for (int i = 0; i < 12; ++i) {
      const double a = (static_cast<double>(i) / 12.0) * 6.2831853 + t * 1.5;
      const int sx = cx + static_cast<int>(std::cos(a) * reach);
      const int sy = cy + static_cast<int>(std::sin(a) * reach);
      const int r = std::max(2, uiScaled(6) - static_cast<int>(t * uiScaled(4)));
      SDL_Color star = pal.light;
      star.a = static_cast<Uint8>(255.0 * fade);
      Primitives::fillRect(controlRenderer_, SDL_Rect {sx - r, sy, r * 2 + 1, 1}, star);
      Primitives::fillRect(controlRenderer_, SDL_Rect {sx, sy - r, 1, r * 2 + 1}, star);
    }

    // The name, on a plate so it reads over any picture behind it.
    const std::string name = "SUPER DECKBOY!";
    const int textW = measuredTextWidth(fontLarge_, name);
    const int textH = textLineHeight(fontLarge_);
    const int pad = uiScaled(14);
    SDL_Rect plate {cx - textW / 2 - pad, cy - textH / 2 - pad / 2,
                    textW + pad * 2, textH + pad};
    SDL_Color plateCol = pal.dark;
    plateCol.a = static_cast<Uint8>(230.0 * std::min(1.0, fade * 2.0));
    drawUIPanel(plate, plateCol, pal.deep, pal.light);
    SDL_Color ink = pal.light;
    ink.a = static_cast<Uint8>(255.0 * std::min(1.0, fade * 2.0));
    drawCenteredTextSafe(controlRenderer_, fontLarge_, plate, name, ink);
  }

  void setVjMode(bool on) {
    if (project_.vjModeEnabled == on) {
      return;
    }
    project_.vjModeEnabled = on;
    // Start the drop-in. Set on both edges so leaving the mode is as visible
    // as entering it.
    vjBarRevealAt_ = animationNow_;
    if (on && project_.decks.size() < 2) {
      // A mixer needs something to mix. Adding the deck here rather than
      // refusing means turning the mode on does what it says on a show file
      // that has only ever had one deck, which is most of them.
      //
      // rebuildDeckRuntimes tears down every engine, so this stops playback --
      // acceptable for a mode switch during setup, and said out loud below so
      // it is not a surprise if someone flips it mid-show.
      // Named for its POSITION. Deck's default name is "Deck 1", so the deck
      // VJ mode added was a second "Deck 1" -- visible in STATUS JSON and in
      // anything a controller labels from it.
      // One deck-creating path, so the naming and the runtime rebuild cannot
      // drift between here and DECKADD.
      addDeck(false);
    }
    const int deckCount = static_cast<int>(project_.decks.size());
    project_.vjDeckA = std::clamp(project_.vjDeckA, 0, std::max(0, deckCount - 1));
    project_.vjDeckB = std::clamp(project_.vjDeckB, 0, std::max(0, deckCount - 1));
    if (on && project_.vjDeckB == project_.vjDeckA && deckCount > 1) {
      project_.vjDeckB = (project_.vjDeckA + 1) % deckCount;
    }
    // Ask every deck for CPU-side pixels while the mixer is up, then re-take
    // the live cues so the change actually reaches the decoders -- the format
    // is chosen when a cue is taken, not per frame.
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      if (DeckRuntime* runtime = runtimeForDeck(deckIndex)) {
        if (runtime->mediaEngine) {
          runtime->mediaEngine->setForcePixelFrames(on);
        }
      }
    }
    refreshAllLiveCueRuntimes();
    triggerToast(on ? "VJ mode on" : "VJ mode off");
    markProjectDirty();
  }

  void setVjMix(double position) {
    // THE OUTPUT'S FADER, not the old global. The widget is unchanged --
    // this is the one place that decides what it is moving.
    if (!project_.outputs.empty()) {
      OutputTarget& out = focusedOutputMutable();
      out.crossfadeMix = std::clamp(position, 0.0, 1.0);
      // Armed on first move, so dragging it does something rather than
      // storing a number nothing composites.
      if (!out.layerDecks.empty()) {
        out.crossfadeEnabled = true;
      }
    }
    markProjectDirty();
  }

  void setVjBlend(const std::string& mode) {
    // AGAINST THE SHARED LIST. This carried its own copy of the modes -- the
    // fourth place they were written out -- so a mode the renderer, the cycle
    // and the remote verb all knew about arrived here, failed an `== "add" ||
    // == "multiply"` test written before it existed, and became dissolve. The
    // command still answered OK, so it looked like a mode that does nothing.
    project_.vjBlendMode = isVjBlendMode(mode) ? mode : "dissolve";
    // THE OUTPUT DRAWS WITH THE LAYER'S BLEND, so this sets the layer the
    // focused output's crossfader brings in (or its top layer, before the
    // fader is set up). Before 0.99.426 it set only this label.
    if (!project_.outputs.empty()) {
      const int focusedOut = std::clamp(project_.focusedOutputIndex, 0,
                                        static_cast<int>(project_.outputs.size()) - 1);
      const OutputTarget& out = project_.outputs[focusedOut];
      const int top = static_cast<int>(out.layerDecks.size());
      const int to = out.crossfadeEnabled ? std::clamp(out.crossfadeTo, 0, top) : top;
      if (to > 0) {
        setLayerBlend(out.layerDecks[to - 1].deckIndex, focusedOut,
                      project_.vjBlendMode, false);
      }
    }
    triggerToast("mix: " + project_.vjBlendMode);
    markProjectDirty();
  }

  // One layer's blend on one output. False when the deck is not a layer there.
  bool setLayerBlend(int deckIndex, int outputIndex, const std::string& mode,
                     bool toast = true) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size()) ||
        !isVjBlendMode(mode)) {
      return false;
    }
    for (OutputLayer& layer : project_.outputs[outputIndex].layerDecks) {
      if (layer.deckIndex == deckIndex) {
        layer.blendMode = mode;
        if (toast) {
          triggerToast(deckLabel(deckIndex) + " on " + outputLabel(outputIndex) +
                       ": blend " + mode);
        }
        markProjectDirty();
        return true;
      }
    }
    return false;
  }

  // TAP TEMPO.
  //
  // Averaged over the recent taps rather than taken from the last interval,
  // because no one taps evenly and a single interval makes the tempo jump
  // around on every beat. Taps more than two seconds apart start a new
  // measurement: that is a person starting again, not a 25bpm track.
  double tapVjTempo() {
    const double now = static_cast<double>(SDL_GetTicks()) / 1000.0;
    if (!vjTapTimes_.empty() && now - vjTapTimes_.back() > 2.0) {
      vjTapTimes_.clear();
    }
    vjTapTimes_.push_back(now);
    if (vjTapTimes_.size() > 8) {
      vjTapTimes_.erase(vjTapTimes_.begin());
    }
    if (vjTapTimes_.size() >= 2) {
      const double span = vjTapTimes_.back() - vjTapTimes_.front();
      const double intervals = static_cast<double>(vjTapTimes_.size() - 1);
      if (span > 0.05) {
        project_.vjTempoBpm = std::clamp(60.0 * intervals / span, 20.0, 300.0);
        // The downbeat is the tap that set the tempo, so the beat grid lines up
        // with the hand that tapped it rather than with when the app started.
        vjBeatOrigin_ = vjTapTimes_.back();
        link_.proposeTempo(project_.vjTempoBpm);
        markProjectDirty();
      }
    }
    return project_.vjTempoBpm;
  }

  void setVjTempo(double bpm) {
    project_.vjTempoBpm = std::clamp(bpm, 20.0, 300.0);
    vjBeatOrigin_ = static_cast<double>(SDL_GetTicks()) / 1000.0;
    // In a Link session the tempo is the session's: ask for it, and every
    // other app follows. The bar phase stays the session's too.
    link_.proposeTempo(project_.vjTempoBpm);
    markProjectDirty();
  }

  // Join or leave the Link session. The tempo we hold is the first offer, so
  // a lone Deckboy keeps its BPM; if peers are already playing, their tempo
  // takes over within a frame or two.
  void setVjLink(bool on) {
    if (on && !deckboy::LinkSession::available()) {
      triggerToast("this build has no Ableton Link");
      return;
    }
    project_.vjLinkEnabled = on;
    link_.setEnabled(on, project_.vjTempoBpm);
    markProjectDirty();
  }

  // Each update: keep Link in step with the show's setting, and take the
  // session's tempo as ours.
  void serviceVjLink() {
    if (link_.enabled() != project_.vjLinkEnabled &&
        deckboy::LinkSession::available()) {
      link_.setEnabled(project_.vjLinkEnabled, project_.vjTempoBpm);
    }
    if (!link_.enabled()) {
      return;
    }
    const double tempo = link_.tempo();
    if (tempo >= 20.0 && std::fabs(tempo - project_.vjTempoBpm) > 0.001) {
      project_.vjTempoBpm = std::clamp(tempo, 20.0, 300.0);
    }
  }

  // Beats on the Link session's timeline, when we are in one.
  bool vjLinkBeats(double& beats) const {
    return project_.vjLinkEnabled && link_.beatsNow(deckboy::vjclock::kBeatsPerBar, beats);
  }

  // The four-beat light: which beat of the bar this is, 0..3.
  int vjBeatInBar() const { return deckboy::vjclock::beatInBar(vjBeatCount()); }

  // Seconds until the next boundary `lengthBeats` long.
  double vjSecondsToBoundary(int lengthBeats) const {
    return deckboy::vjclock::secondsToBoundary(vjBeatCount(), project_.vjTempoBpm, lengthBeats);
  }

  // The words STATUS answers with: "off", "beat", "1", "2" or "4" (bars).
  std::string vjQuantiseStatus() const {
    if (!project_.vjQuantiseTakes) return "off";
    switch (deckboy::vjclock::sanitiseQuantiseBeats(project_.vjQuantiseBeats)) {
      case 4: return "1";
      case 8: return "2";
      case 16: return "4";
      default: return "beat";
    }
  }

  // "off", "unavailable" (a build without Link), or "on, 3 peers".
  std::string vjLinkStatus() const {
    if (!deckboy::LinkSession::available()) return "unavailable";
    if (!project_.vjLinkEnabled) return "off";
    return "on, " + std::to_string(link_.peers()) + (link_.peers() == 1 ? " peer" : " peers");
  }

  // A held take's remaining wait, in seconds; 0 when none is held.
  double vjTakeWaitSeconds() const {
    if (!vjTakePending_) {
      return 0.0;
    }
    return std::max(0.0, vjTakeDueAt_ - static_cast<double>(SDL_GetTicks()) / 1000.0);
  }

  // Where we are between beats, 0 at the beat and approaching 1 just before the
  // next. Derived from a wall clock rather than counted per frame, so it cannot
  // drift when a frame is late.
  // Beats since the tempo origin, FRACTIONAL and running.
  //
  // vjBeatPhase wraps inside one beat, which is what a flashing badge wants and
  // useless to an LFO with a four-beat cycle -- that needs to know which beat
  // it is on, not just where it sits inside the current one.
  double vjBeatCount() const {
    const double bpm = std::clamp(project_.vjTempoBpm, 20.0, 300.0);
    const double beatSeconds = 60.0 / bpm;
    double linkBeats = 0.0;
    if (vjLinkBeats(linkBeats)) {
      return linkBeats;
    }
    const double now = static_cast<double>(SDL_GetTicks()) / 1000.0;
    return (now - vjBeatOrigin_) / beatSeconds;
  }

  // ONE clock for every LFO in the show.
  //
  // The preview and the output both modulate the stack, and if each read its
  // own clock the operator's monitor would show a slightly different moment of
  // the same oscillator than the audience saw. Sampled once per frame and
  // handed to both.
  void sampleLfoClock() {
    lfoSeconds_ = static_cast<double>(SDL_GetTicks()) / 1000.0;
    lfoBeats_ = vjBeatCount();
    // The same sample, for the generators drawn on engine threads.
    deckboy::effects::publishLfoClock(lfoSeconds_, lfoBeats_,
                                      std::clamp(reactiveAudioLevel_, 0.0, 1.0));
  }

  double vjBeatPhase() const {
    const double beats = vjBeatCount();
    const double phase = beats - std::floor(beats);
    return phase;
  }

  double vjSecondsToNextBeat() const { return vjSecondsToBoundary(1); }

  std::vector<double> vjTapTimes_;
  deckboy::LinkSession link_;
  double vjBeatOrigin_ = 0.0;
  // A take waiting for the downbeat. Quantising is the whole point of tempo in
  // a video mixer: not that anything moves by itself, but that what the
  // operator does lands ON the music instead of a moment after it.
  bool vjTakePending_ = false;
  double vjTakeDueAt_ = 0.0;

  void copySelectedCueSettings() {
    Cue* cue = selectedCueMutable();
    if (!cue) {
      triggerToast("cue copy: select cue");
      return;
    }
    cueSettingsClipboard_ = *cue;
    triggerToast("cue settings copied");
    playUiSound(UiSoundEffect::Navigate);
  }

  void pasteSelectedCueSettings() {
    if (!cueSettingsClipboard_) {
      triggerToast("cue paste: copy first");
      return;
    }
    Deck& deck = focusedDeckMutable();
    auto indices = selectedCueIndices(deck);
    if (indices.empty()) {
      triggerToast("cue paste: select cue");
      return;
    }
    pushUndoSnapshot();
    const Cue source = *cueSettingsClipboard_;
    int appliedCount = 0;
    for (int index : indices) {
      if (index < 0 || index >= static_cast<int>(deck.cues.size())) {
        continue;
      }
      applyCopiedCueSettings(deck.cues[index], source);
      ++appliedCount;
    }
    if (appliedCount <= 0) {
      triggerToast("cue paste: no targets");
      return;
    }
    refreshFocusedLiveCueRuntimeIfSelected();
    syncPipOverlayRuntimesForDeck(project_.focusedDeckIndex, SDL_GetTicks());
    refreshSelectedCuePreviewCaches();
    triggerToast(appliedCount == 1 ? "cue settings pasted"
                                   : ("cue settings pasted x" + std::to_string(appliedCount)));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  // Reset every selected cue's inspector settings (geometry, color, fades,
  // crop, chroma, etc.) back to deck defaults, leaving media path/name/id and
  // probed metadata intact. Applies to the whole selection like paste.
  void resetSelectedCueSettings() {
    Deck& deck = focusedDeckMutable();
    auto indices = selectedCueIndices(deck);
    if (indices.empty()) {
      triggerToast("cue reset: select cue");
      return;
    }
    pushUndoSnapshot();
    int appliedCount = 0;
    for (int index : indices) {
      if (index < 0 || index >= static_cast<int>(deck.cues.size())) {
        continue;
      }
      Cue& cue = deck.cues[index];
      // Match the target's kind so kind-specific defaults (still duration, fade
      // defaults) reset correctly; hasAudio/duration keep audio + trim sane.
      Cue defaults;
      defaults.kind = cue.kind;
      defaults.hasAudio = cue.hasAudio;
      defaults.duration = cue.duration;
      applyDeckDefaultsToCue(defaults, deck);
      applyCopiedCueSettings(cue, defaults);
      ++appliedCount;
    }
    if (appliedCount <= 0) {
      triggerToast("cue reset: no targets");
      return;
    }
    refreshFocusedLiveCueRuntimeIfSelected();
    syncPipOverlayRuntimesForDeck(project_.focusedDeckIndex, SDL_GetTicks());
    refreshSelectedCuePreviewCaches();
    triggerToast(appliedCount == 1 ? "cue settings reset"
                                   : ("cue settings reset x" + std::to_string(appliedCount)));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  // COPY AND PASTE THE OUTPUT'S MAPPING, not the deck's. These took Decks
  // and so kept working on the fields the 0.99.374 migration left behind --
  // copy read zeroes and paste wrote them to a struct nothing renders.
  void applyCopiedWarpSettings(OutputTarget& target, const OutputTarget& source) {
    target.warpEnabled = source.warpEnabled;
    target.warpMode = normalizeWarpMode(source.warpMode);
    target.warpTopLeftX = source.warpTopLeftX;
    target.warpTopLeftY = source.warpTopLeftY;
    target.warpTopRightX = source.warpTopRightX;
    target.warpTopRightY = source.warpTopRightY;
    target.warpBottomRightX = source.warpBottomRightX;
    target.warpBottomRightY = source.warpBottomRightY;
    target.warpBottomLeftX = source.warpBottomLeftX;
    target.warpBottomLeftY = source.warpBottomLeftY;
    target.edgeBlendLeft = source.edgeBlendLeft;
    target.edgeBlendRight = source.edgeBlendRight;
    target.edgeBlendTop = source.edgeBlendTop;
    target.edgeBlendBottom = source.edgeBlendBottom;
    target.edgeBlendProjectorCurve = source.edgeBlendProjectorCurve;
    target.edgeBlendGamma = source.edgeBlendGamma;
    target.edgeBlendBlackLift = source.edgeBlendBlackLift;
    target.warpGridCols = source.warpGridCols;
    target.warpGridRows = source.warpGridRows;
    target.warpGridSmooth = source.warpGridSmooth;
    target.warpGridOffsets = source.warpGridOffsets;
    // No normalize call: OutputTarget's own normalisation runs from
    // normalizeProject, and the values copied here are already valid.
  }

  void copyFocusedWarpSettings() {
    warpSettingsClipboard_ = focusedOutput();
    triggerToast("warp settings copied");
    playUiSound(UiSoundEffect::Navigate);
  }

  void pasteFocusedWarpSettings() {
    if (!warpSettingsClipboard_) {
      triggerToast("warp paste: copy first");
      return;
    }
    pushUndoSnapshot();
    OutputTarget& out = focusedOutputMutable();
    applyCopiedWarpSettings(out, *warpSettingsClipboard_);
    triggerToast("warp settings pasted");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  std::optional<int> cueIndexById(const Deck& deck, const std::string& cueId) const {
    std::string needle = toUpper(trim(cueId));
    if (needle.empty()) {
      return std::nullopt;
    }
    for (int index = 0; index < static_cast<int>(deck.cues.size()); ++index) {
      if (toUpper(deck.cues[index].id) == needle) {
        return index;
      }
    }
    return std::nullopt;
  }

  std::optional<int> cueIndexByTokenInOverlayRole(const Deck& deck, const std::string& token,
                                                  bool overlayGroup) const {
    std::string trimmed = trim(token);
    if (trimmed.empty()) {
      return std::nullopt;
    }

    std::string upperToken = toUpper(trimmed);
    if (upperToken == "FIRST") {
      int firstIndex = firstCueIndexForOverlayRole(deck, overlayGroup);
      if (firstIndex < 0 && !overlayGroup) {
        firstIndex = firstCueIndexForOverlayRole(deck, true);
      }
      return firstIndex >= 0 ? std::optional<int> {firstIndex} : std::nullopt;
    }
    if (upperToken == "LAST") {
      int lastIndex = lastCueIndexForOverlayRole(deck, overlayGroup);
      if (lastIndex < 0 && !overlayGroup) {
        lastIndex = lastCueIndexForOverlayRole(deck, true);
      }
      return lastIndex >= 0 ? std::optional<int> {lastIndex} : std::nullopt;
    }
    if (upperToken == "NEXT") {
      int nextIndex = adjacentCueIndexForOverlayRole(deck, deck.selectedIndex, 1, overlayGroup, false);
      if (nextIndex < 0 && !overlayGroup) {
        nextIndex = firstCueIndexForOverlayRole(deck, false);
      }
      return nextIndex >= 0 ? std::optional<int> {nextIndex} : std::nullopt;
    }
    if (upperToken == "PREV" || upperToken == "PREVIOUS") {
      int prevIndex = adjacentCueIndexForOverlayRole(deck, deck.selectedIndex, -1, overlayGroup, false);
      if (prevIndex < 0 && !overlayGroup) {
        prevIndex = firstCueIndexForOverlayRole(deck, false);
      }
      return prevIndex >= 0 ? std::optional<int> {prevIndex} : std::nullopt;
    }
    if (upperToken == "SEL" || upperToken == "SELECTED") {
      if (deck.selectedIndex >= 0 && deck.selectedIndex < static_cast<int>(deck.cues.size())) {
        return deck.selectedIndex;
      }
      return std::nullopt;
    }
    if (upperToken == "ACT" || upperToken == "ACTIVE") {
      if (deck.activeIndex >= 0 && deck.activeIndex < static_cast<int>(deck.cues.size())) {
        return deck.activeIndex;
      }
      return std::nullopt;
    }
    if ((trimmed[0] == '+' || trimmed[0] == '-') && deck.selectedIndex >= 0) {
      try {
        int delta = std::stoi(trimmed);
        return std::clamp(deck.selectedIndex + delta, 0, static_cast<int>(deck.cues.size()) - 1);
      } catch (...) {
      }
    }

    try {
      int index = std::stoi(trimmed);
      if (index >= 1 && index <= static_cast<int>(deck.cues.size())) {
        return index - 1;
      }
    } catch (...) {
    }

    if (auto byId = cueIndexById(deck, trimmed); byId) {
      return byId;
    }

    // Exact match on operator-facing short cue id / cue number
    std::string needle = toUpper(trimmed);
    for (int index = 0; index < static_cast<int>(deck.cues.size()); ++index) {
      if (!deck.cues[index].cueId.empty() && toUpper(deck.cues[index].cueId) == needle) {
        return index;
      }
      if (!deck.cues[index].cueNumber.empty() && toUpper(deck.cues[index].cueNumber) == needle) {
        return index;
      }
    }

    // Prefix match on short cue id / cue number (operator-friendly shorthand)
    for (int index = 0; index < static_cast<int>(deck.cues.size()); ++index) {
      if (!deck.cues[index].cueId.empty()) {
        std::string cueIdShort = toUpper(deck.cues[index].cueId);
        if (cueIdShort.rfind(needle, 0) == 0) {
          return index;
        }
      }
      if (!deck.cues[index].cueNumber.empty()) {
        std::string cueNum = toUpper(deck.cues[index].cueNumber);
        if (cueNum.rfind(needle, 0) == 0) {
          return index;
        }
      }
    }

    // Partial match on name
    for (int index = 0; index < static_cast<int>(deck.cues.size()); ++index) {
      if (toUpper(deck.cues[index].name).find(needle) != std::string::npos) {
        return index;
      }
    }
    return std::nullopt;
  }

  std::optional<int> cueIndexByToken(const Deck& deck, const std::string& token) const {
    bool overlayGroup = deck.selectedIndex >= 0 &&
                        deck.selectedIndex < static_cast<int>(deck.cues.size()) &&
                        cueIsOverlayOnly(deck.cues[deck.selectedIndex]);
    return cueIndexByTokenInOverlayRole(deck, token, overlayGroup);
  }

  std::vector<int> cueFindMatches(const Deck& deck, const std::string& token) const {
    std::string needle = toUpper(trim(token));
    if (needle.empty()) {
      return {};
    }

    std::vector<int> matches;
    std::unordered_set<int> seen;
    auto pushMatch = [&](int cueIndex) {
      if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
        return;
      }
      if (seen.insert(cueIndex).second) {
        matches.push_back(cueIndex);
      }
    };

    auto isExact = [&](const Cue& cue) {
      return toUpper(cue.id) == needle
        || toUpper(cue.cueId) == needle
        || toUpper(cue.cueNumber) == needle
        || toUpper(cue.name) == needle;
    };
    auto isPrefix = [&](const Cue& cue) {
      std::string cueId = toUpper(cue.id);
      std::string cueIdShort = toUpper(cue.cueId);
      std::string cueNum = toUpper(cue.cueNumber);
      std::string cueName = toUpper(cue.name);
      return cueId.rfind(needle, 0) == 0
        || cueIdShort.rfind(needle, 0) == 0
        || cueNum.rfind(needle, 0) == 0
        || cueName.rfind(needle, 0) == 0;
    };
    auto isContains = [&](const Cue& cue) {
      std::string cueId = toUpper(cue.id);
      std::string cueIdShort = toUpper(cue.cueId);
      std::string cueNum = toUpper(cue.cueNumber);
      std::string cueName = toUpper(cue.name);
      return cueId.find(needle) != std::string::npos ||
        cueIdShort.find(needle) != std::string::npos ||
        cueNum.find(needle) != std::string::npos ||
        cueName.find(needle) != std::string::npos;
    };

    if (auto direct = cueIndexByToken(deck, token); direct) {
      pushMatch(*direct);
    }
    for (int cueIndex = 0; cueIndex < static_cast<int>(deck.cues.size()); ++cueIndex) {
      if (isExact(deck.cues[cueIndex])) {
        pushMatch(cueIndex);
      }
    }
    for (int cueIndex = 0; cueIndex < static_cast<int>(deck.cues.size()); ++cueIndex) {
      if (isPrefix(deck.cues[cueIndex])) {
        pushMatch(cueIndex);
      }
    }
    for (int cueIndex = 0; cueIndex < static_cast<int>(deck.cues.size()); ++cueIndex) {
      if (isContains(deck.cues[cueIndex])) {
        pushMatch(cueIndex);
      }
    }

    return matches;
  }

  const Cue* resolvePipTargetCue(const Deck& deck, const Cue& pipCue, int* targetCueIndexOut = nullptr) const {
    if (pipCue.kind != CueKind::Pip) {
      return nullptr;
    }
    std::string token = pipCueTargetDisplayToken(pipCue);
    if (token.empty()) {
      return nullptr;
    }
    auto targetIndex = cueIndexByToken(deck, token);
    if (!targetIndex || *targetIndex < 0 || *targetIndex >= static_cast<int>(deck.cues.size())) {
      return nullptr;
    }
    const Cue& targetCue = deck.cues[*targetIndex];
    if (&targetCue == &pipCue || !cueCanBePipSource(targetCue)) {
      return nullptr;
    }
    if (targetCueIndexOut) {
      *targetCueIndexOut = *targetIndex;
    }
    return &targetCue;
  }

  std::string pipSourceDisplayLabel(const Cue& pipCue) const {
    std::string sourceType = pipSourceTypeTokenFromCue(pipCue);
    if (sourceType == "legacy") {
      return std::string("legacy  ") + pipCueTargetDisplayToken(pipCue);
    }
    if (sourceType == "browser") {
      return pipCue.path.empty() ? std::string("(set url)") : pipCue.path;
    }
    if (pipSourceTypeUsesSourceRef(sourceType)) {
      Cue tempCue;
      tempCue.kind = sourceCueKindFromToken(sourceType);
      tempCue.path = pipCue.path;
      std::string sourceRef = sourceCueRefFromCue(tempCue);
      if (sourceRef.empty()) {
        sourceRef = defaultSourceRefForKind(tempCue.kind);
      }
      return sourceCueRefFriendlyLabel(tempCue.kind, sourceRef);
    }
    if (pipCue.path.empty() || pipCue.path == "graphic://pip") {
      return "(set media file)";
    }
    return pipCue.path;
  }

  bool buildResolvedPipSourceCue(const Deck& deck, const Cue& pipCue, Cue& resolvedCue,
                                 int* legacyTargetCueIndexOut = nullptr) const {
    if (legacyTargetCueIndexOut) {
      *legacyTargetCueIndexOut = -1;
    }
    std::string sourceType = pipSourceTypeTokenFromCue(pipCue);
    if (sourceType == "legacy") {
      int targetCueIndex = -1;
      if (const Cue* targetCue = resolvePipTargetCue(deck, pipCue, &targetCueIndex)) {
        resolvedCue = *targetCue;
        if (legacyTargetCueIndexOut) {
          *legacyTargetCueIndexOut = targetCueIndex;
        }
        return true;
      }
      return false;
    }

    resolvedCue = pipCue;
    resolvedCue.id = pipCue.id + "|pipsrc";
    resolvedCue.cueId.clear();
    resolvedCue.cueNumber.clear();
    resolvedCue.colorTag.clear();
    resolvedCue.notes.clear();
    resolvedCue.gotoTarget.clear();
    resolvedCue.pausePoints.clear();
    resolvedCue.lowerThirdText.clear();
    resolvedCue.lowerThirdSubtext.clear();
    resolvedCue.lowerThirdBgAlpha = 180;
    resolvedCue.pipTargetCue.clear();
    resolvedCue.attachedLowerThirdCue.clear();
    resolvedCue.attachedPipCue.clear();
    resolvedCue.fadeInSeconds = 0.0;
    resolvedCue.fadeOutSeconds = 0.0;
    resolvedCue.transitionToNext = false;
    resolvedCue.pauseAtBeginning = false;
    resolvedCue.pauseOnLastFrame = true;
    resolvedCue.loop = false;
    resolvedCue.loopCount = 0;
    resolvedCue.audioEnabled = false;

    int outputIndex = std::clamp(project_.focusedOutputIndex, 0,
                                 std::max(0, static_cast<int>(project_.outputs.size()) - 1));
    auto [defaultW, defaultH] = outputRenderSizeForOutput(outputIndex);

    if (sourceType == "browser") {
      std::string url = normalizeBrowserUrl(pipCue.path);
      if (url.empty()) {
        return false;
      }
      resolvedCue.kind = CueKind::Browser;
      resolvedCue.path = url;
      resolvedCue.width = std::max(1, pipCue.width > 0 ? pipCue.width : defaultW);
      resolvedCue.height = std::max(1, pipCue.height > 0 ? pipCue.height : defaultH);
      resolvedCue.duration = 0.0;
      resolvedCue.stillDurationSeconds = 0.0;
      resolvedCue.fps = 30.0;
      resolvedCue.formatName = "browser";
      resolvedCue.videoCodec = "browser";
      resolvedCue.audioCodec.clear();
      resolvedCue.hasAudio = false;
      resolvedCue.audioChannels = 0;
      resolvedCue.audioSampleRate = 0;
      return true;
    }

    if (pipSourceTypeUsesSourceRef(sourceType)) {
      CueKind sourceKind = sourceCueKindFromToken(sourceType);
      std::string sourceRef = trim(pipCue.path);
      if (sourceRef.rfind("source://", 0) == 0) {
        Cue tempCue;
        tempCue.kind = sourceKind;
        tempCue.path = sourceRef;
        sourceRef = sourceCueRefFromCue(tempCue);
      }
      sourceRef = sourceCueRefFromAlias(sourceKind, sourceRef);
      resolvedCue.kind = sourceKind;
      resolvedCue.path = "source://" + sourceCueTokenForKind(sourceKind) + "/" + sourceRef;
      resolvedCue.width = std::max(1, pipCue.width > 0 ? pipCue.width : defaultW);
      resolvedCue.height = std::max(1, pipCue.height > 0 ? pipCue.height : defaultH);
      resolvedCue.duration = 0.0;
      resolvedCue.stillDurationSeconds = 0.0;
      resolvedCue.fps = 30.0;
      resolvedCue.formatName = "source";
      resolvedCue.videoCodec = sourceCueTokenForKind(sourceKind);
      resolvedCue.hasAudio = sourceKind == CueKind::Camera;
      resolvedCue.audioCodec = resolvedCue.hasAudio ? "source" : "";
      resolvedCue.audioChannels = resolvedCue.hasAudio ? std::max(2, pipCue.audioChannels) : 0;
      resolvedCue.audioSampleRate = resolvedCue.hasAudio ? std::max(48000, pipCue.audioSampleRate) : 0;
      return true;
    }

    std::string mediaPath = resolvedCueFilesystemPathString(pipCue, currentProjectFile_);
    if (trim(mediaPath).empty() || mediaPath == "graphic://pip") {
      return false;
    }
    resolvedCue.path = mediaPath;
    resolvedCue.kind = isImagePath(fs::path(mediaPath)) ? CueKind::Image : CueKind::Video;
    resolvedCue.width = std::max(1, pipCue.width > 0 ? pipCue.width : defaultW);
    resolvedCue.height = std::max(1, pipCue.height > 0 ? pipCue.height : defaultH);
    return true;
  }

  bool applyPipSourceToCue(Cue& cue, const std::string& rawType, const std::string& rawValue,
                           std::string* errorOut = nullptr) {
    auto setError = [&](const std::string& message) {
      if (errorOut) {
        *errorOut = message;
      }
      return false;
    };
    auto refreshAutoName = [&](const std::string& sourceType) {
      if (cue.name.empty() || cue.name == "PIP" || cue.name.rfind("PIP · ", 0) == 0) {
        cue.name = "PIP · " + pipSourceTypeLabel(sourceType);
      }
    };
    std::string sourceType = toLower(trim(rawType));
    if (sourceType.empty()) {
      sourceType = "media";
    }

    if (sourceType == "browser") {
      std::string url = normalizeBrowserUrl(rawValue);
      if (url.empty()) {
        return setError("pip url required");
      }
      auto [defaultW, defaultH] = outputRenderSizeForOutput(project_.focusedOutputIndex);
      cue.pipSourceType = sourceType;
      cue.path = url;
      cue.duration = 0.0;
      cue.stillDurationSeconds = 0.0;
      cue.width = std::max(1, cue.width > 0 ? cue.width : defaultW);
      cue.height = std::max(1, cue.height > 0 ? cue.height : defaultH);
      cue.fps = 30.0;
      cue.formatName = "browser";
      cue.videoCodec = "browser";
      cue.audioCodec.clear();
      cue.hasAudio = false;
      cue.audioEnabled = false;
      cue.audioChannels = 0;
      cue.audioSampleRate = 0;
      cue.sizeBytes = 0;
      cue.pipTargetCue.clear();
      refreshAutoName(sourceType);
      return true;
    }

    if (pipSourceTypeUsesSourceRef(sourceType)) {
      CueKind sourceKind = sourceCueKindFromToken(sourceType);
      std::string sourceRef = sourceCueRefFromAlias(sourceKind, rawValue);
      auto [defaultW, defaultH] = outputRenderSizeForOutput(project_.focusedOutputIndex);
      cue.pipSourceType = sourceType;
      cue.path = "source://" + sourceCueTokenForKind(sourceKind) + "/" + sourceRef;
      cue.duration = 0.0;
      cue.stillDurationSeconds = 0.0;
      cue.width = std::max(1, cue.width > 0 ? cue.width : defaultW);
      cue.height = std::max(1, cue.height > 0 ? cue.height : defaultH);
      cue.fps = 30.0;
      cue.formatName = "source";
      cue.videoCodec = sourceCueTokenForKind(sourceKind);
      cue.hasAudio = sourceKind == CueKind::Camera;
      cue.audioEnabled = false;
      cue.audioCodec = cue.hasAudio ? "source" : "";
      cue.audioChannels = cue.hasAudio ? 2 : 0;
      cue.audioSampleRate = cue.hasAudio ? 48000 : 0;
      cue.sizeBytes = 0;
      cue.pipTargetCue.clear();
      refreshAutoName(sourceType);
      return true;
    }

    std::string mediaValue = trim(rawValue);
    if (mediaValue.empty() || mediaValue == "graphic://pip") {
      cue.pipSourceType = "media";
      cue.path = "graphic://pip";
      cue.duration = 0.0;
      cue.sizeBytes = 0;
      cue.width = 0;
      cue.height = 0;
      cue.fps = 0.0;
      cue.formatName = "overlay";
      cue.videoCodec.clear();
      cue.audioCodec.clear();
      cue.hasAudio = false;
      cue.audioEnabled = false;
      cue.audioChannels = 0;
      cue.audioSampleRate = 0;
      cue.pipTargetCue.clear();
      refreshAutoName("media");
      return true;
    }

    std::error_code ec;
    fs::path inputPath(mediaValue);
    if (!inputPath.is_absolute() && !fs::exists(inputPath, ec)) {
      fs::path base = currentProjectFile_.has_parent_path() ? currentProjectFile_.parent_path() : fs::path(".");
      inputPath = base / inputPath;
    }
    inputPath = fs::absolute(inputPath, ec);
    auto probed = probeCue(inputPath);
    if (!probed) {
      return setError("pip media unavailable");
    }
    if (probed->kind != CueKind::Video && probed->kind != CueKind::Image) {
      return setError("pip needs video or still");
    }
    cue.pipSourceType = "media";
    cue.path = inputPath.string();
    cue.duration = probed->duration;
    cue.width = probed->width;
    cue.height = probed->height;
    cue.fps = probed->fps;
    cue.formatName = probed->formatName;
    cue.videoCodec = probed->videoCodec;
    cue.sourceHasAlpha = probed->sourceHasAlpha;
    cue.audioCodec = probed->audioCodec;
    cue.hasAudio = probed->hasAudio;
    cue.audioEnabled = false;
    cue.sizeBytes = probed->sizeBytes;
    cue.audioChannels = probed->audioChannels;
    cue.audioSampleRate = probed->audioSampleRate;
    cue.audioChannelMode = 0;
    cue.audioStreamChannels = probed->audioStreamChannels;
    cue.audioTrack = 0;   // a new file: its own first track
    cue.audioTrackCount = probed->audioTrackCount;
    cue.subtitleTrackCount = probed->subtitleTrackCount;
    cue.subtitleStreamId = probed->subtitleStreamId;   // a new file: its own subtitle track, if it has one
    cue.pipTargetCue.clear();
    refreshAutoName("media");
    return true;
  }

  void setSelectedPipSourceType(const std::string& rawType) {
    Cue* selected = selectedCueMutable();
    if (!selected || selected->kind != CueKind::Pip) {
      return;
    }
    std::string sourceType = toLower(trim(rawType));
    if (sourceType.empty()) {
      sourceType = "media";
    }
    std::string currentValue = selected->path;
    if (pipSourceTypeUsesSourceRef(sourceType)) {
      if (currentValue.rfind("source://", 0) == 0) {
        Cue tempCue;
        tempCue.kind = sourceCueKindFromToken(sourceType);
        tempCue.path = currentValue;
        currentValue = sourceCueRefFromCue(tempCue);
      } else {
        currentValue = defaultSourceRefForKind(sourceCueKindFromToken(sourceType));
      }
    } else if (sourceType == "browser") {
      // Deckboy's own card rather than someone else's website: a PiP just
      // switched to a browser source should show something that says what it
      // is, and it works with no network.
      if (currentValue == "graphic://pip") {
        currentValue = defaultBrowserPageUrl();
        if (currentValue.empty()) {
          currentValue = "https://example.com";
        }
      }
    } else if (currentValue == "graphic://pip") {
      currentValue.clear();
    }

    std::string error;
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (cue.kind != CueKind::Pip) {
        return;
      }
      if (applyPipSourceToCue(cue, sourceType, currentValue, &error)) {
        changed = true;
      }
    });
    if (!changed) {
      if (!error.empty()) {
        triggerToast(error);
      }
      return;
    }
    syncPipOverlayRuntimesForDeck(project_.focusedDeckIndex, SDL_GetTicks());
    onSelectionChanged();
    triggerToast("pip source type: " + pipSourceTypeLabel(sourceType));
    markProjectDirty();
  }

  void setSelectedPipSourceValue(const std::string& rawValue) {
    Cue* selected = selectedCueMutable();
    if (!selected || selected->kind != CueKind::Pip) {
      return;
    }
    std::string sourceType = pipSourceTypeTokenFromCue(*selected);
    std::string error;
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (cue.kind != CueKind::Pip) {
        return;
      }
      if (applyPipSourceToCue(cue, sourceType, rawValue, &error)) {
        changed = true;
      }
    });
    if (!changed) {
      if (!error.empty()) {
        triggerToast(error);
      }
      return;
    }
    syncPipOverlayRuntimesForDeck(project_.focusedDeckIndex, SDL_GetTicks());
    onSelectionChanged();
    triggerToast("pip source set");
    markProjectDirty();
  }

  std::string attachedOverlaySummaryLabel(const Deck& deck, const Cue& cue, CueKind overlayKind) const {
    std::string token = trim(overlayKind == CueKind::LowerThird ? cue.attachedLowerThirdCue : cue.attachedPipCue);
    if (token.empty()) {
      return "(none)";
    }
    if (auto cueIndex = cueIndexByTokenInOverlayRole(deck, token, true); cueIndex) {
      const Cue& targetCue = deck.cues[*cueIndex];
      if (targetCue.kind == overlayKind) {
        return cueDisplayToken(targetCue, *cueIndex) + "  " + targetCue.name;
      }
    }
    return token + "  (missing)";
  }

  void setSelectedAttachedOverlayCue(CueKind overlayKind, const std::string& rawToken) {
    Cue* selected = selectedCueMutable();
    if (!selected || cueIsOverlayOnly(*selected)) {
      return;
    }
    std::string token = trim(rawToken);
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (cueIsOverlayOnly(cue)) {
        return;
      }
      if (overlayKind == CueKind::LowerThird) {
        cue.attachedLowerThirdCue = token;
      } else if (overlayKind == CueKind::Pip) {
        cue.attachedPipCue = token;
      }
      changed = true;
    });
    if (!changed) {
      return;
    }
    triggerToast(token.empty()
      ? (overlayKind == CueKind::LowerThird ? "Lower Third cleared" : "pip cleared")
      : (overlayKind == CueKind::LowerThird ? "Lower Third attached" : "pip attached"));
    markProjectDirty();
  }

  void anchorPipCueToCorner(Cue& cue, int horizontalDir, int verticalDir) {
    int outputIndex = std::clamp(project_.focusedOutputIndex, 0,
                                 std::max(0, static_cast<int>(project_.outputs.size()) - 1));
    auto [outW, outH] = outputRenderSizeForOutput(outputIndex);
    float marginX = std::max(32.0f, static_cast<float>(outW) * 0.04f);
    float marginY = std::max(28.0f, static_cast<float>(outH) * 0.05f);
    float freeX = std::max(0.0f, static_cast<float>(outW) * std::max(0.0f, 1.0f - cue.outputScaleX) * 0.5f - marginX);
    float freeY = std::max(0.0f, static_cast<float>(outH) * std::max(0.0f, 1.0f - cue.outputScaleY) * 0.5f - marginY);
    cue.outputOffsetX = static_cast<float>(horizontalDir) * freeX * 0.72f;
    cue.outputOffsetY = static_cast<float>(verticalDir) * freeY * 0.72f;
  }

  std::pair<int, int> pipCueCornerDirections(const Cue& cue) const {
    int xDir = cue.outputOffsetX < -1.0f ? -1 : 1;
    int yDir = cue.outputOffsetY > 1.0f ? 1 : -1;
    return {xDir, yDir};
  }

  void applySelectedPipCornerPreset(int horizontalDir, int verticalDir, const std::string& label) {
    if (forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
          if (cue.kind == CueKind::Pip) {
            anchorPipCueToCorner(cue, horizontalDir, verticalDir);
          }
        })) {
      triggerToast("pip corner: " + label);
      playUiSound(UiSoundEffect::Toggle);
      markProjectDirty();
    }
  }

  void applySelectedPipSizePreset(float scale, const std::string& label) {
    if (forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
          if (cue.kind == CueKind::Pip) {
            cue.outputScaleX = std::clamp(scale, 0.18f, 0.90f);
            cue.outputScaleY = std::clamp(scale, 0.18f, 0.90f);
            auto [xDir, yDir] = pipCueCornerDirections(cue);
            anchorPipCueToCorner(cue, xDir, yDir);
          }
        })) {
      triggerToast("pip size: " + label);
      playUiSound(UiSoundEffect::Toggle);
      markProjectDirty();
    }
  }

  void setSelectedPipCueTarget(const std::string& rawTarget) {
    Cue* selected = selectedCueMutable();
    if (!selected || selected->kind != CueKind::Pip) {
      return;
    }
    std::string normalized = trim(rawTarget);
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (cue.kind != CueKind::Pip) {
        return;
      }
      cue.pipSourceType.clear();
      cue.pipTargetCue = normalized;
      std::string prefix = "PIP";
      if (!normalized.empty()) {
        prefix += " · " + normalized;
      }
      if (cue.name.empty() || cue.name == "PIP" || cue.name.rfind("PIP · ", 0) == 0) {
        cue.name = prefix;
      }
      changed = true;
    });
    if (!changed) {
      return;
    }
    if (const Cue* current = selectedCuePtr()) {
      if (current->kind == CueKind::Pip) {
        const Deck& deck = focusedDeck();
        int targetCueIndex = -1;
        if (const Cue* targetCue = resolvePipTargetCue(deck, *current, &targetCueIndex)) {
          (void) targetCueIndex;
          requestThumbnail(*targetCue);
        } else {
          clearSelectedThumbnail();
        }
        syncPipOverlayRuntimesForDeck(project_.focusedDeckIndex, SDL_GetTicks());
      }
    }
    triggerToast(normalized.empty() ? "pip target cleared" : ("pip target: " + normalized));
    markProjectDirty();
  }

  void syncPipOverlayRuntimesForDeck(int deckIndex, Uint64 now) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    Deck& deck = project_.decks[deckIndex];
    std::unordered_set<std::string> keepKeys;
    for (int overlayCueIndex : deck.overlayActiveIndices) {
      if (overlayCueIndex < 0 || overlayCueIndex >= static_cast<int>(deck.cues.size())) {
        continue;
      }
      const Cue& overlayCue = deck.cues[overlayCueIndex];
      if (overlayCue.kind != CueKind::Pip) {
        continue;
      }
      std::string runtimeKey = pipOverlayRuntimeKey(deckIndex, overlayCueIndex);
      keepKeys.insert(runtimeKey);
      Cue resolvedCue;
      int targetCueIndex = -1;
      if (!buildResolvedPipSourceCue(deck, overlayCue, resolvedCue, &targetCueIndex)) {
        auto stale = pipOverlayRuntimes_.find(runtimeKey);
        if (stale != pipOverlayRuntimes_.end()) {
          if (stale->second.mediaEngine) {
            stale->second.mediaEngine->stopAll();
          }
          pipOverlayRuntimes_.erase(stale);
        }
        continue;
      }

      PipOverlayRuntime& runtime = pipOverlayRuntimes_[runtimeKey];
      if (!runtime.mediaEngine) {
        runtime.mediaEngine = std::make_unique<MediaEngine>(
          controlRenderer_,
          nullptr,
          MediaEngine::AudioTapCallback {},
          [this](const Cue& cue) {
            return resolvedCueFilesystemPathString(cue, currentProjectFile_);
          }
        );
      }

      std::string targetCueKey = cueRuntimeCacheKey(resolvedCue);
      if (runtime.loadedCueKey != targetCueKey ||
          runtime.targetCueIndex != targetCueIndex ||
          !runtime.resolvedCueValid ||
          !runtime.mediaEngine->activeCue()) {
        runtime.mediaEngine->stopAll();
        runtime.resolvedCue = resolvedCue;
        runtime.resolvedCueValid = true;
        runtime.mediaEngine->loadCue(&runtime.resolvedCue, !runtime.resolvedCue.pauseAtBeginning);
        runtime.loadedCueKey = targetCueKey;
        runtime.targetCueIndex = targetCueIndex;
      } else {
        runtime.resolvedCue = resolvedCue;
        runtime.resolvedCueValid = true;
      }

      runtime.mediaEngine->update();
      if (runtime.resolvedCue.kind == CueKind::Pattern && patternTypeIsAnimated(runtime.resolvedCue.path) &&
          runtime.mediaEngine->hasPictureToShow()) {   // a STOPped deck stays dark
        runtime.mediaEngine->rebuildPatternFrame(runtime.resolvedCue, static_cast<double>(now) / 1000.0);
      }
      if (runtime.mediaEngine->reachedEnd()) {
        runtime.mediaEngine->finalizeReachedEnd(runtime.resolvedCue.pauseOnLastFrame);
      }
    }

    std::vector<std::string> staleKeys;
    staleKeys.reserve(pipOverlayRuntimes_.size());
    for (const auto& [runtimeKey, runtime] : pipOverlayRuntimes_) {
      (void) runtime;
      if (runtimeKey.rfind(std::to_string(deckIndex) + ":", 0) == 0 &&
          keepKeys.find(runtimeKey) == keepKeys.end()) {
        staleKeys.push_back(runtimeKey);
      }
    }
    for (const std::string& runtimeKey : staleKeys) {
      auto it = pipOverlayRuntimes_.find(runtimeKey);
      if (it == pipOverlayRuntimes_.end()) {
        continue;
      }
      if (it->second.mediaEngine) {
        it->second.mediaEngine->stopAll();
      }
      pipOverlayRuntimes_.erase(it);
    }
  }

  PipOverlayRuntime* pipOverlayRuntimeForCue(int deckIndex, int cueIndex) {
    auto it = pipOverlayRuntimes_.find(pipOverlayRuntimeKey(deckIndex, cueIndex));
    return it == pipOverlayRuntimes_.end() ? nullptr : &it->second;
  }

  std::string compositeAudioSummaryLabel(const Cue& cue) const {
    if (cue.compositeSlots.empty()) {
      return "(no slots)";
    }
    if (trim(cue.compositeAudioSlotId).empty()) {
      return "none";
    }
    for (const CompositeSlot& slot : cue.compositeSlots) {
      if (slot.id == cue.compositeAudioSlotId) {
        return slot.name + "  " + compositeSourceDisplayLabel(slot);
      }
    }
    return "(missing)";
  }

  void applySelectedCompositePreset(const std::string& presetToken, const std::string& label) {
    if (forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
          if (cue.kind == CueKind::Composite) {
            applyCompositePresetToCue(cue, presetToken);
          }
        })) {
      refreshSelectedCuePreviewCaches();
      triggerToast("scene preset: " + label);
      playUiSound(UiSoundEffect::Toggle);
      markProjectDirty();
    }
  }

  void setSelectedCompositeSlotSource(int slotIndex, const std::string& rawSpec) {
    Cue* selected = selectedCueMutable();
    if (!selected || selected->kind != CueKind::Composite) {
      return;
    }
    std::string spec = trim(rawSpec);
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (cue.kind != CueKind::Composite) {
        return;
      }
      if (slotIndex < 0 || slotIndex >= static_cast<int>(cue.compositeSlots.size())) {
        return;
      }
      CompositeSlot& slot = cue.compositeSlots[slotIndex];
      auto [sourceType, sourceValue] = parseCompositeSourceSpec(spec);
      slot.sourceType = sourceType;
      slot.source = sourceValue;
      ensureCompositeSlotIdentity(slot, slotIndex);
      changed = true;
    });
    if (!changed) {
      return;
    }
    refreshSelectedCuePreviewCaches();
    triggerToast("scene slot source set");
    markProjectDirty();
  }

  void cycleSelectedCompositeAudioSlot() {
    Cue* selected = selectedCueMutable();
    if (!selected || selected->kind != CueKind::Composite) {
      return;
    }
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (cue.kind != CueKind::Composite) {
        return;
      }
      std::vector<std::string> choices;
      choices.push_back("");
      for (const CompositeSlot& slot : cue.compositeSlots) {
        choices.push_back(slot.id);
      }
      if (choices.empty()) {
        return;
      }
      auto it = std::find(choices.begin(), choices.end(), cue.compositeAudioSlotId);
      size_t index = it == choices.end() ? 0u : static_cast<size_t>(std::distance(choices.begin(), it));
      cue.compositeAudioSlotId = choices[(index + 1) % choices.size()];
      changed = true;
    });
    if (!changed) {
      return;
    }
    triggerToast("scene audio: " + compositeAudioSummaryLabel(*selectedCuePtr()));
    markProjectDirty();
  }

  bool findCueToken(const std::string& token, int direction = 1, bool triggerJump = false) {
    normalizeProject(project_);
    Deck& deck = focusedDeckMutable();
    if (deck.cues.empty()) {
      triggerToast("find: empty deck");
      return false;
    }
    std::string trimmed = trim(token);
    if (trimmed.empty()) {
      triggerToast("find: enter cue id/number/name");
      return false;
    }

    bool tokenChanged = toUpper(trimmed) != toUpper(lastCueFindToken_) ||
      lastCueFindDeckIndex_ != project_.focusedDeckIndex || lastCueFindMatches_.empty();
    if (tokenChanged) {
      lastCueFindToken_ = trimmed;
      lastCueFindDeckIndex_ = project_.focusedDeckIndex;
      lastCueFindMatches_ = cueFindMatches(deck, trimmed);
      lastCueFindCursor_ = -1;
    }
    if (lastCueFindMatches_.empty()) {
      triggerToast("find: none");
      return false;
    }

    if (lastCueFindCursor_ < 0 || tokenChanged) {
      lastCueFindCursor_ = direction < 0
        ? static_cast<int>(lastCueFindMatches_.size()) - 1
        : 0;
    } else if (direction != 0) {
      int count = static_cast<int>(lastCueFindMatches_.size());
      lastCueFindCursor_ = (lastCueFindCursor_ + (direction > 0 ? 1 : -1) + count) % count;
    }

    int cueIndex = lastCueFindMatches_[lastCueFindCursor_];
    if (deck.selectedIndex != cueIndex) {
      selectOnlyCue(deck, cueIndex);
      onSelectionChanged();
      markProjectDirty();
    }

    std::string cueNum = cueDisplayToken(deck.cues[cueIndex], cueIndex);
    triggerToast("find " + std::to_string(lastCueFindCursor_ + 1) + "/" +
      std::to_string(lastCueFindMatches_.size()) + " -> " + cueNum + " " + deck.cues[cueIndex].name);
    if (triggerJump) {
      operatorTake();
    }
    return true;
  }

  void clearCueFindState() {
    lastCueFindToken_.clear();
    lastCueFindMatches_.clear();
    lastCueFindCursor_ = -1;
    lastCueFindDeckIndex_ = -1;
  }

  bool handleCueTypeAheadKey(SDL_Keycode key, Uint16 mod) {
    if ((mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0) {
      return false;
    }
    auto toSearchChar = [&](SDL_Keycode code) -> char {
      if (code >= SDLK_0 && code <= SDLK_9) {
        return static_cast<char>('0' + (code - SDLK_0));
      }
      if (code >= SDLK_A && code <= SDLK_Z) {
        return static_cast<char>('A' + (code - SDLK_A));
      }
      if (code == SDLK_MINUS) return '-';
      if (code == SDLK_UNDERSCORE) return '_';
      return '\0';
    };

    Uint64 now = SDL_GetTicks();
    if (now > typedCueSearchLastKeyAtMs_ + 1200) {
      typedCueSearchBuffer_.clear();
    }
    typedCueSearchLastKeyAtMs_ = now;

    if (key == SDLK_BACKSPACE) {
      if (!typedCueSearchBuffer_.empty()) {
        typedCueSearchBuffer_.pop_back();
        if (!typedCueSearchBuffer_.empty()) {
          findCueToken(typedCueSearchBuffer_, 1, false);
          triggerToast("id: " + typedCueSearchBuffer_);
        } else {
          triggerToast("id: cleared");
        }
      }
      return true;
    }

    char ch = toSearchChar(key);
    if (ch == '\0') {
      return false;
    }
    typedCueSearchBuffer_.push_back(ch);
    if (typedCueSearchBuffer_.size() > 6) {
      typedCueSearchBuffer_.erase(typedCueSearchBuffer_.begin());
    }
    findCueToken(typedCueSearchBuffer_, 1, false);
    triggerToast("id: " + typedCueSearchBuffer_);
    // Seal L (core/seal.hpp): a number with no cue to jump to finds something.
    if (!hiddenSourcesFound_ && typedCueSearchBuffer_.size() >= 3) {
      const std::string tail = typedCueSearchBuffer_.substr(typedCueSearchBuffer_.size() - 3);
      if (!cueIndexByToken(focusedDeck(), tail) && deckboy::core::seal::opensL(tail)) {
        hiddenSourcesFound_ = true;
        deckboy::extras::openSeal("l", deckboy::core::seal::keyL(tail));
        std::error_code ec;
        fs::create_directories(Paths::stateDir(), ec);
        std::ofstream(Paths::stateDir() / "found-sources") << "lava-lamp" << std::endl;
        triggerToast(deckboy::extras::kiln::text(deckboy::extras::kiln::Text::Found));
      }
    }
    return true;
  }

  void renumberFocusedDeckCueNumbers(const std::string& prefix = "", int startAt = 1) {
    Deck& deck = focusedDeckMutable();
    if (deck.cues.empty()) {
      triggerToast("renumber: empty deck");
      return;
    }
    int start = std::max(1, startAt);
    for (int cueIndex = 0; cueIndex < static_cast<int>(deck.cues.size()); ++cueIndex) {
      std::string token = prefix + std::to_string(start + cueIndex);
      deck.cues[cueIndex].cueNumber = token;
      deck.cues[cueIndex].cueId = normalizeCueIdShort(token);
    }
    clearCueFindState();
    triggerToast("renumbered " + std::to_string(deck.cues.size()) + " cues");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  void clearFocusedDeckCueNumbers() {
    Deck& deck = focusedDeckMutable();
    if (deck.cues.empty()) {
      return;
    }
    for (auto& cue : deck.cues) {
      cue.cueNumber.clear();
      cue.cueId.clear();
    }
    clearCueFindState();
    triggerToast("cue numbers cleared");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  bool selectCueById(const std::string& cueId) {
    Deck& deck = focusedDeckMutable();
    auto index = cueIndexById(deck, cueId);
    if (!index) {
      return false;
    }
    selectCueInDeck(project_.focusedDeckIndex, *index, false, false);
    triggerToast("cue " + std::to_string(*index + 1) + " armed");
    return true;
  }

  double snapToCueFrame(const Cue& cue, double seconds) const {
    double duration = std::max(0.0, cue.duration);
    double clamped = std::clamp(seconds, 0.0, duration);
    double fps = cue.fps;
    if (!std::isfinite(fps) || fps <= 0.0) {
      return clamped;
    }
    double frameIndex = std::round(clamped * fps);
    double snapped = frameIndex / fps;
    return std::clamp(snapped, 0.0, duration);
  }

  bool setSelectedTrimIn(double seconds) {
    if (!firstFocusedSelectedCueMutable([&](const Cue& cue) {
      return cueSupportsTrimPoints(cue.kind);
    })) {
      return false;
    }
    double sampleNext = 0.0;
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsTrimPoints(cue.kind)) {
        return;
      }
      double duration = std::max(0.0, cue.duration);
      double next = snapToCueFrame(cue, seconds);
      double out = cue.outPointSeconds > 0.0 ? cue.outPointSeconds : duration;
      out = std::clamp(snapToCueFrame(cue, out), next, duration);
      cue.inPointSeconds = next;
      cue.outPointSeconds = out;
      if (!changed) {
        sampleNext = next;
      }
      changed = true;
    });
    if (!changed) {
      return false;
    }
    triggerToast("in " + formatSeconds(sampleNext));
    markProjectDirty();
    return true;
  }

  bool setSelectedTrimOut(double seconds) {
    if (!firstFocusedSelectedCueMutable([&](const Cue& cue) {
      return cueSupportsTrimPoints(cue.kind);
    })) {
      return false;
    }
    double sampleNext = 0.0;
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsTrimPoints(cue.kind)) {
        return;
      }
      double duration = std::max(0.0, cue.duration);
      double next = std::clamp(snapToCueFrame(cue, seconds), cue.inPointSeconds, duration);
      cue.outPointSeconds = next;
      if (!changed) {
        sampleNext = next;
      }
      changed = true;
    });
    if (!changed) {
      return false;
    }
    triggerToast("out " + formatSeconds(sampleNext));
    markProjectDirty();
    return true;
  }

  void clearSelectedTrim() {
    bool changed = false;
    forEachFocusedSelectedCueMutable([&](Cue& cue, int) {
      if (!cueSupportsTrimPoints(cue.kind)) {
        return;
      }
      cue.inPointSeconds = 0.0;
      cue.outPointSeconds = cue.duration;
      changed = true;
    });
    if (!changed) {
      return;
    }
    triggerToast("trim reset");
    markProjectDirty();
  }

  bool setActiveTrimFromPlayhead(bool setInPoint) {
    Deck& deck = focusedDeckMutable();
    if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) {
      return false;
    }
    Cue& cue = deck.cues[deck.activeIndex];
    if (!cueSupportsTrimPoints(cue.kind)) {
      return false;
    }
    MediaEngine* engine = focusedMediaEngine();
    if (!engine) {
      return false;
    }
    double duration = std::max(0.0, cue.duration);
    double playhead = snapToCueFrame(cue, cueAbsolutePlayheadSeconds(cue, *engine));
    if (setInPoint) {
      double out = cue.outPointSeconds > 0.0 ? cue.outPointSeconds : duration;
      cue.inPointSeconds = playhead;
      cue.outPointSeconds = std::clamp(snapToCueFrame(cue, out), cue.inPointSeconds, duration);
      triggerToast("in " + formatSeconds(cue.inPointSeconds));
    } else {
      cue.outPointSeconds = std::clamp(playhead, cue.inPointSeconds, duration);
      triggerToast("out " + formatSeconds(cue.outPointSeconds));
    }
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  bool nudgeFocusedPausedPlayback(int direction, Uint16 mod) {
    if (direction == 0) {
      return false;
    }
    MediaEngine* engine = focusedMediaEngine();
    const Cue* cue = activeCuePtr();
    if (!engine || !cue || cue->kind != CueKind::Video) {
      return false;
    }
    if (engine->state() != TransportState::Paused) {
      return false;
    }
    double fps = (std::isfinite(cue->fps) && cue->fps > 1.0) ? cue->fps : 30.0;
    double stepSeconds = 1.0 / fps;
    std::string stepLabel = "1f";
    if ((mod & SDL_KMOD_ALT) != 0) {
      stepSeconds = 1.0;
      stepLabel = "1s";
    } else if (deckboyShortcutHeld(mod)) {
      stepSeconds = 10.0 / fps;
      stepLabel = "10f";
    }   // Shift alone: one frame. Plain arrows are the clicker.
    double target = snapToCueFrame(*cue, engine->position() + static_cast<double>(direction) * stepSeconds);
    engine->seek(target);
    triggerToast((direction > 0 ? ">> " : "<< ") + stepLabel + "  " + formatTimecode(target, fps));
    playUiSound(UiSoundEffect::Toggle);
    return true;
  }

  void setTimeOverlayEnabled(bool enabled) {
    Deck& deck = focusedDeckMutable();
    if (deck.timeOverlayEnabled == enabled) {
      return;
    }
    deck.timeOverlayEnabled = enabled;
    triggerToast(deck.timeOverlayEnabled ? "time overlay on" : "time overlay off");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  void toggleTimeOverlayEnabled() {
    setTimeOverlayEnabled(!focusedDeck().timeOverlayEnabled);
  }

  // Exactly 4.20 seconds. (Not in the changelog, on purpose.)
  static bool isMellowTransitionSeconds(double seconds) {
    return std::abs(seconds - 4.2) < 0.005;
  }

  static std::string mellowTransitionToast(const std::string& style) {
    const std::string word = (style.empty() || style == "crossfade" || style == "dissolve")
                               ? std::string("crossfade") : style;
    return "a very relaxed 4.20 s " + word;
  }

  void setTransitionSeconds(double seconds) {
    Deck& deck = focusedDeckMutable();
    double next = std::clamp(seconds, 0.0, 10.0);
    if (std::abs(deck.transitionSeconds - next) < 0.001) {
      return;
    }
    deck.transitionSeconds = next;
    triggerToast(isMellowTransitionSeconds(deck.transitionSeconds)
                   ? mellowTransitionToast(deck.transitionStyle)
                   : "transition " + formatSeconds(deck.transitionSeconds));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  void setTransitionStyle(TransitionStyle style) {
    Deck& deck = focusedDeckMutable();
    std::string token = transitionStyleToken(style);
    if (deck.transitionStyle == token) {
      return;
    }
    deck.transitionStyle = token;
    triggerToast("style " + deck.transitionStyle);
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  // ── CAPTIONS MADE HERE ────────────────────────────────────────────────
  //
  // Opt-in twice over: nothing is fetched until asked, and the first time it
  // is asked it says what it is about to download and waits for a second
  // press. Then one background job: download the model if needed, listen,
  // write <name>.auto.srt beside the media, and attach it to the cue.
  // Is the captioning engine here at all? Asked once and remembered: finding
  // it can mean starting a process (a PATH lookup), which the inspector must
  // not do every frame. Asked again whenever the operator presses the row, so
  // whisper-cli put in place while Deckboy runs is found without a restart.
  bool captioningInstalled(bool recheck = false) {
    if (captioningInstalled_ < 0 || recheck) {
      captioningInstalled_ = deckboy::captioning::whisperCliPath().empty() ? 0 : 1;
    }
    return captioningInstalled_ == 1;
  }

  // The next speech model in the CAPTIONS section's list, saved with the show.
  void cycleCaptionsModel() {
    const auto& choices = deckboy::captioning::kModelChoices;
    const std::size_t n = sizeof(choices) / sizeof(choices[0]);
    std::size_t at = 0;
    for (std::size_t i = 0; i < n; ++i) {
      if (project_.captionsModel == choices[i].token) at = (i + 1) % n;
    }
    project_.captionsModel = choices[at].token;
    captionDownloadArmedAtMs_ = 0;   // a new model asks again before downloading
    markProjectDirty();
    triggerToast(std::string("captions: ") + choices[at].label +
                 (deckboy::captioning::modelPresent(choices[at].token)
                    ? std::string(" (downloaded)")
                    : " (" + std::to_string(choices[at].megabytes) + " MB the first time)"));
    playUiSound(UiSoundEffect::Toggle);
  }

  void generateCaptionsForSelected(std::string model = std::string()) {
    if (model.empty()) {
      model = project_.captionsModel.empty() ? std::string(deckboy::captioning::kDefaultModel)
                                             : project_.captionsModel;
    }
    const Cue* cue = selectedCuePtr();
    if (!cue || !cue->hasAudio || !cueUsesFilesystemMedia(*cue)) {
      failRemoteCommand("captions: select a cue with sound from a file");
      return;
    }
    if (captionJob_.valid()) {
      failRemoteCommand(captionJobDownloading_ ? "captions: still downloading the model"
                                                : "captions: already listening to a cue");
      return;
    }
    if (const char* why = deckboy::captioning::captionsNeedNewerSystem()) {
      failRemoteCommand(std::string("captions: ") + why);
      return;
    }
    if (!captioningInstalled(true)) {
      failRemoteCommand("captions: the captioning engine (whisper-cli) is not beside Deckboy - "
                        "see the manual, Captions made on this computer");
      return;
    }
    const bool needDownload = !deckboy::captioning::modelPresent(model);
    if (needDownload) {
      const Uint64 now = SDL_GetTicks();
      if (captionDownloadArmedAtMs_ == 0 || now - captionDownloadArmedAtMs_ > 8000) {
        captionDownloadArmedAtMs_ = now;
        triggerToast("captions need a one-time " +
                       std::to_string(deckboy::captioning::modelChoice(model).megabytes) +
                       " MB download (stays on this computer) - press again to fetch it",
                     ToastKind::Help, kToastReadableMs);
        remoteCommandDetail_ = "needs the model: ask again to download it";
        return;
      }
      captionDownloadArmedAtMs_ = 0;
    }
    const auto resolved = resolveCueFilesystemPath(*cue, currentProjectFile_);
    if (!resolved || resolved->empty()) {
      failRemoteCommand("captions: the cue's file is missing");
      return;
    }
    const fs::path media = *resolved;
    captionJobCueId_ = cue->id;
    captionJobDownloading_ = needDownload;
    captionJob_ = std::async(std::launch::async, [media, model, needDownload]() {
      if (needDownload) {
        auto got = deckboy::captioning::downloadModel(model);
        if (!got.ok) return got;
      }
      return deckboy::captioning::transcribe(media, model);
    });
    triggerToast(needDownload ? "downloading the caption model, then listening..." : "listening for captions...");
    remoteCommandDetail_ = "started";
  }

  // From update(): when the job is done, attach what it made.
  void collectCaptionJob() {
    if (!captionJob_.valid() ||
        captionJob_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
      return;
    }
    const deckboy::captioning::Result result = captionJob_.get();
    captionJobDownloading_ = false;
    if (!result.ok) {
      triggerToast(result.message, ToastKind::Warning, kToastReadableMs);
      return;
    }
    for (Deck& deck : project_.decks) {
      for (Cue& cue : deck.cues) {
        if (cue.id != captionJobCueId_) continue;
        cue.subtitlePath = result.srt.string();
        cue.subtitleEnabled = true;
        subtitleCache_.erase(cue.subtitlePath);
        markProjectDirty();
      }
    }
    triggerToast(result.message);
  }

  bool captionJobRunning() const { return captionJob_.valid(); }

  // DEVAMP: the looping cue on this deck plays out the pass it is on and then
  // ends as if it had never looped. False when nothing is playing there.
  bool devampDeck(int deckIndex) {
    MediaEngine* engine = mediaEngineForDeck(deckIndex);
    if (!engine || deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size()) ||
        project_.decks[deckIndex].activeIndex < 0) {
      return false;
    }
    engine->devamp();
    triggerToast("devamp: " + deckLabel(deckIndex) + " ends after this pass");
    return true;
  }

#include "app_cue_triggers.ipp"

#include "app_cue_settings.ipp"

