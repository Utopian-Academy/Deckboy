  // ═══════════════════════════════════════════════════════════════════════
  // LANES: ONE OUTPUT PER CUE (competitor gap #2, James 2026-11-28)
  // ═══════════════════════════════════════════════════════════════════════
  //
  // A cue set to one output (Cue::outputTarget) plays in a LANE: a second
  // DeckRuntime of its playlist for that output, while every other output
  // keeps what the playlist's own engine shows. The rules (James):
  //   - a cue for ALL ends every lane of its playlist;
  //   - a lane's cue that ends (no loop or hold) leaves that output black,
  //     until a cue for ALL or STOP / CLEAR;
  //   - STOP, PLAY/PAUSE and CLEAR act on every output of the playlist,
  //     "like a column in Resolume";
  //   - the running order goes on from the last cue taken, whichever output
  //     it went to.
  // Everything per-deck already keys by index, so a lane is known by its
  // lane index (laneIndexFor) everywhere: runtimeForDeck, the compositor
  // (outputSourceEntries), the effect state, the audio ring.
  bool inLaneTake_ = false;

  // The playback half of a runtime: what a take changes. Not the identity
  // (deckKey), the shared hidden renderer, or the lanes themselves. The
  // SLOT goes with them: a take may build a fresh engine (the outgoing
  // tail's hand-off), and its sound tap must write the lane's buffer.
  static void swapRuntimePlayback(DeckRuntime& a, DeckRuntime& b) {
    std::swap(a.slot, b.slot);
    std::swap(a.audioStream, b.audioStream);
    std::swap(a.extraAudioStreams, b.extraAudioStreams);
    std::swap(a.monitorAudioStream, b.monitorAudioStream);
    std::swap(a.audioDeviceInUse, b.audioDeviceInUse);
    std::swap(a.patchSignature, b.patchSignature);
    std::swap(a.audioFollowTried, b.audioFollowTried);
    std::swap(a.mediaEngine, b.mediaEngine);
    std::swap(a.outgoingTail, b.outgoingTail);
    std::swap(a.browserRenderer, b.browserRenderer);
    std::swap(a.browserScrollbarNextMs, b.browserScrollbarNextMs);
    std::swap(a.browserScrollbarUntilMs, b.browserScrollbarUntilMs);
    std::swap(a.browserCueLive, b.browserCueLive);
  }

  // Where "the next cue" counts from: the last cue taken, on any output.
  int runningOrderIndex(const Deck& deck) const {
    if (project_.decks.empty()) return deck.activeIndex;
    const std::ptrdiff_t d = &deck - project_.decks.data();
    if (d < 0 || d >= static_cast<std::ptrdiff_t>(deckRuntimes_.size())) return deck.activeIndex;
    const DeckRuntime& runtime = deckRuntimes_[static_cast<std::size_t>(d)];
    const int count = static_cast<int>(deck.cues.size());
    if (runtime.orderIndex < 0) return deck.activeIndex;
    if (runtime.orderIndex < count &&
        deck.cues[static_cast<std::size_t>(runtime.orderIndex)].id == runtime.orderCueId) {
      return runtime.orderIndex;
    }
    // Found again by id (an undo replaced the list); gone: the cue on air.
    for (int i = 0; i < count; ++i) {
      if (deck.cues[static_cast<std::size_t>(i)].id == runtime.orderCueId) return i;
    }
    return deck.activeIndex;
  }

  bool deckHasLanes(int deckIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size())) return false;
    for (const auto& entry : deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes) {
      if (entry.second.rt) return true;
    }
    return false;
  }

  // The output whose lane plays this cue now, or -1.
  int laneOutputPlaying(int deckIndex, int cueIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size()) ||
        deckIndex >= static_cast<int>(project_.decks.size())) return -1;
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    for (const auto& entry : deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes) {
      if (entry.second.rt && laneCueIndexNow(deck, entry.second) == cueIndex) return entry.first;
    }
    return -1;
  }

  // A recording, stream or NDI sender started before a lane came or went
  // keeps the list of sounds it mixes; give it the one that matches now.
  // A reader new to a lane starts at its newest sample (DeckAudioRing::
  // mixDecks), so nothing old is replayed.
  void refreshOutputSoundLists() {
    for (int o = 0; o < static_cast<int>(outputRuntimes_.size()); ++o) {
      OutputRuntime& runtime = outputRuntimes_[static_cast<std::size_t>(o)];
      if (runtime.streamWriter) runtime.streamAudioDecks = streamAudioDecksForOutput(o);
    }
  }

  void destroyLane(DeckRuntime::Lane& lane) {
    if (!lane.rt) return;
    // The hidden renderer is the playlist's: never destroyed from here.
    lane.rt->outputRenderer = nullptr;
    lane.rt->outputWindow = nullptr;
    destroyDeckRuntime(*lane.rt);
    lane.rt.reset();
    lane.cueIndex = -1;
  }

  DeckRuntime::Lane* ensureLane(int deckIndex, int outputIndex) {
    if (DeckRuntime::Lane* lane = laneFor(deckIndex, outputIndex)) return lane;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size()) ||
        outputIndex < 0 || outputIndex >= std::min(kMaxOutputs, static_cast<int>(project_.outputs.size()))) {
      return nullptr;
    }
    DeckRuntime& parent = deckRuntimes_[static_cast<std::size_t>(deckIndex)];
    if (!parent.outputRenderer) return nullptr;
    DeckRuntime::Lane& lane = parent.lanes[outputIndex];
    lane.rt = std::make_unique<DeckRuntime>();
    lane.cueIndex = -1;
    lane.rt->deckKey = parent.deckKey;
    lane.rt->slot->store(laneIndexFor(deckIndex, outputIndex), std::memory_order_relaxed);
    lane.rt->outputRenderer = parent.outputRenderer;   // shared, as the outgoing tail does
    // Its sound and its engine, by the playlist's own rules (devices, patch).
    // No device is not fatal, as for a playlist: the picture carries on.
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    reopenDeckAudioOutput(laneIndexFor(deckIndex, outputIndex), deck.audioOutputDeviceName);
    if (!lane.rt->mediaEngine) {
      destroyLane(lane);
      parent.lanes.erase(outputIndex);
      return nullptr;
    }
    if (parent.mediaEngine) lane.rt->mediaEngine->inheritDeckSettingsFrom(*parent.mediaEngine);
    refreshOutputSoundLists();
    return &lane;
  }

  void endLanesOfDeck(int deckIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size())) return;
    deckRuntimes_[static_cast<std::size_t>(deckIndex)].orderIndex = -1;
    auto& lanes = deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes;
    if (lanes.empty()) return;
    for (auto& entry : lanes) destroyLane(entry.second);
    lanes.clear();
    refreshOutputSoundLists();
  }

  void endAllLanes() {
    bool any = false;
    for (DeckRuntime& runtime : deckRuntimes_) {
      runtime.orderIndex = -1;
      for (auto& entry : runtime.lanes) {
        destroyLane(entry.second);
        any = true;
      }
      runtime.lanes.clear();
    }
    if (any) refreshOutputSoundLists();
  }

  // The TAKE, into the lane. The whole of takeSelected runs, with the lane's
  // playback swapped into the playlist's runtime and the lane's own previous
  // cue as the one on air: its transition starts from the lane's picture, a
  // playing cue there hands off to a tail of the lane's, and a pre-wait,
  // continue or auto-next arrives through takeSelected again and is routed
  // here again. The playlist's own cue on air is put back after.
  void takeIntoLane(int deckIndex, int outputIndex, bool autoplay, bool useTransition,
                    bool suppressIncomingFadeIn, bool honourPreWait) {
    DeckRuntime::Lane* lane = ensureLane(deckIndex, outputIndex);
    if (!lane) {
      triggerToast(deckboy::core::i18n::format("could not play on {1}", {outputLabel(outputIndex)}),
                   ToastKind::Warning, kToastReadableMs);
      return;
    }
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    DeckRuntime& parent = deckRuntimes_[static_cast<std::size_t>(deckIndex)];
    const int savedActive = deck.activeIndex;
    parent.orderIndex = deck.selectedIndex;   // the order goes on from here, set before any continue is armed
    parent.orderCueId = deck.cues[static_cast<std::size_t>(deck.selectedIndex)].id;
    swapRuntimePlayback(parent, *lane->rt);
    deck.activeIndex = lane->cueIndex;
    inLaneTake_ = true;
    takeSelected(autoplay, useTransition, suppressIncomingFadeIn, honourPreWait);
    inLaneTake_ = false;
    lane->cueIndex = deck.activeIndex;
    lane->cueId = lane->cueIndex >= 0 && lane->cueIndex < static_cast<int>(deck.cues.size())
      ? deck.cues[static_cast<std::size_t>(lane->cueIndex)].id : std::string();
    deck.activeIndex = savedActive;
    swapRuntimePlayback(parent, *lane->rt);
  }

  // Every tick, as the playlist's own engine is (app_update.ipp): the GPU
  // paths, the engine, its outgoing tail, and the playlist's level and
  // mutes, which reach a playlist's engine on events rather than per tick.
  void serviceLanes() {
    for (int d = 0; d < static_cast<int>(deckRuntimes_.size()); ++d) {
      DeckRuntime& parent = deckRuntimes_[static_cast<std::size_t>(d)];
      for (auto& entry : parent.lanes) {
        DeckRuntime::Lane& lane = entry.second;
        if (!lane.rt || !lane.rt->mediaEngine) continue;
        const int laneIndex = laneIndexFor(d, entry.first);
        MediaEngine& engine = *lane.rt->mediaEngine;
        engine.setMasterGain(syncHoldsOutputsDark() ? 0.0f : static_cast<float>(project_.masterVolume));
        if (parent.mediaEngine) {
          engine.setVolume(parent.mediaEngine->volume());
          engine.setMonitorMuted(parent.mediaEngine->monitorMuted());
          engine.setMainDeviceMuted(parent.mediaEngine->mainDeviceMuted());
        }
        engine.setEffectsOnGpu(deckEffectsCanStayOnGpu(laneIndex));
        engine.setSourcesOnGpu(deckSourcesCanStayOnGpu(laneIndex));
        engine.update();
        // ITS CUE'S END (James 2026-11-28): no loop and no hold leaves this
        // output black (the engine marks it; the playlist's transport handler
        // finalizes its own, so this one finalizes the lane's). A lane does
        // not advance by itself: auto-next from one output's cue is v2.
        if (engine.reachedEnd()) engine.finalizeReachedEnd(false);
        serviceOutgoingTail(laneIndex);
      }
    }
  }

  // PLAY / PAUSE / STOP on a playlist reach its lanes too (James: "like a
  // column in Resolume"). STOP ends them: their outputs show the playlist's
  // own picture again, which STOP has just stopped.
  void pauseLanesOfDeck(int deckIndex, bool pause) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size())) return;
    for (auto& entry : deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes) {
      if (!entry.second.rt || !entry.second.rt->mediaEngine) continue;
      if (pause) entry.second.rt->mediaEngine->pause();
      else entry.second.rt->mediaEngine->play();
    }
  }

  // STATUS: lanes="2:5,3:7" (output:cue, both counted from 1).
  std::string laneStatusField(int deckIndex) const {
    std::string out;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size())) return out;
    for (const auto& entry : deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes) {
      if (!entry.second.rt) continue;
      if (!out.empty()) out += ',';
      const int cue = deckIndex < static_cast<int>(project_.decks.size())
        ? laneCueIndexNow(project_.decks[static_cast<std::size_t>(deckIndex)], entry.second) : -1;
      out += std::to_string(entry.first + 1) + ":" + std::to_string(cue + 1);
    }
    return out;
  }
