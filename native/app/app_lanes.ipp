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

  // The output whose lane plays this cue now, or -1.
  // EVERY ENGINE PLAYING THIS CUE NOW: the playlist's own, when it is the
  // cue on air, and each lane -- an output of its own (CUEOUTPUT), a group
  // layer. An edit reaches all of them. Before (audit 2026-12-12, F2) edits
  // reached the playlist's own engine only: a cue on an output of its own,
  // or in a group, kept its old out point, track or look until taken again.
  template <class Fn>
  void forEachEngineOnCue(int deckIndex, int cueIndex, Fn&& fn) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size()) || cueIndex < 0) return;
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    if (cueIndex >= static_cast<int>(deck.cues.size())) return;
    if (deck.activeIndex == cueIndex) {
      if (MediaEngine* engine = mediaEngineForDeck(deckIndex)) fn(*engine);
    }
    if (deckIndex >= static_cast<int>(deckRuntimes_.size())) return;
    for (auto& entry : deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes) {
      DeckRuntime::Lane& lane = entry.second;
      if (!lane.rt || !lane.rt->mediaEngine || lane.leaving) continue;
      if (laneCueIndexNow(deck, lane) == cueIndex) fn(*lane.rt->mediaEngine);
    }
  }

  int laneOutputPlaying(int deckIndex, int cueIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size()) ||
        deckIndex >= static_cast<int>(project_.decks.size())) return -1;
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    for (const auto& entry : deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes) {
      if (entry.second.rt && !entry.second.leaving && laneCueIndexNow(deck, entry.second) == cueIndex) return entry.first;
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

  void destroyLane(DeckRuntime::Lane& lane, bool retireOutputCaches = true) {
    if (!lane.rt) return;
    // The hidden renderer is the playlist's: never destroyed from here.
    lane.rt->outputRenderer = nullptr;
    lane.rt->outputWindow = nullptr;
    destroyDeckRuntime(*lane.rt, retireOutputCaches);
    lane.rt.reset();
    lane.cueIndex = -1;
  }

  // By KEY: an output's lane, or a group layer's (isLayerKey).
  DeckRuntime::Lane* ensureLane(int deckIndex, int outputIndex) {
    if (DeckRuntime::Lane* lane = laneFor(deckIndex, outputIndex)) {
      if (!lane->leaving) return lane;
      // Still fading out from the last PLAYLIST'S take: a new cue for this
      // output starts a lane of its own, as if the old one had gone.
      destroyLane(*lane);
      deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes.erase(outputIndex);
    }
    const bool validKey = isLayerKey(outputIndex) ||
      (outputIndex >= 0 && outputIndex < std::min(kMaxOutputs, static_cast<int>(project_.outputs.size())));
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size()) || !validKey) {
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

  // A group layer LEAVES: drawn over what replaced it, its picture and sound
  // fading over `seconds`, then destroyed by serviceLanes. The sound fade is
  // the outgoing tail's (MediaEngine::beginTailFade): this engine is thrown
  // away after, as a tail's is.
  void retireLane(DeckRuntime::Lane& lane, double seconds) {
    lane.leaving = true;
    lane.voice = -1;
    lane.leaveStartMs = SDL_GetTicks();
    lane.leaveMs = static_cast<Uint32>(std::lround(std::max(0.0, seconds) * 1000.0));
    if (lane.rt && lane.rt->mediaEngine) lane.rt->mediaEngine->beginTailFade(seconds);
  }

  // A free group-layer key, or -1. When every one is taken, the oldest
  // leaving layer gives its own up early.
  int freeLayerKey(int deckIndex) {
    auto& lanes = deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes;
    for (int key = kMaxOutputs; key < kLaneKeys; ++key) {
      if (lanes.find(key) == lanes.end()) return key;
    }
    int oldest = -1;
    Uint64 oldestAt = 0;
    for (auto& [key, lane] : lanes) {
      if (isLayerKey(key) && lane.leaving && (oldest < 0 || lane.leaveStartMs < oldestAt)) {
        oldest = key;
        oldestAt = lane.leaveStartMs;
      }
    }
    if (oldest < 0) return -1;
    destroyLane(lanes[oldest]);
    lanes.erase(oldest);
    return oldest;
  }

  // A cue for ALL (or STOP, CLEAR) ends the playlist's lanes: "a cue for ALL
  // takes every output back" (James 2026-11-28). With a transition, nothing
  // vanishes: a group's layers LEAVE over `fadeSeconds`, and so does an
  // output's own lane, over that output's own transition when it has one,
  // drawn over the playlist's picture as it fades (outputSourceEntries). It
  // used to end at once, so the output jumped back to the playlist's OLD
  // picture and dissolved from there (the 0.99.432 tour, 12-11).
  double outputLeaveSeconds(int outputIndex, double takeSeconds) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) return takeSeconds;
    const OutputTarget& out = project_.outputs[static_cast<std::size_t>(outputIndex)];
    if (outputFollowsPlaylist(out)) return takeSeconds;
    if (parseTransitionStyleToken(out.transitionMode) == TransitionStyle::Cut) return 0.0;
    return takeSeconds > 0.0001 ? out.transitionSeconds : 0.0;   // STOP and CLEAR still end at once
  }
  // `cueFades`: STOP, where a lane goes down over its own cue's fade-out, and
  // one already leaving is cut.
  void endLanesOfDeck(int deckIndex, double fadeSeconds = 0.0, bool cueFades = false) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size())) return;
    DeckRuntime& runtime = deckRuntimes_[static_cast<std::size_t>(deckIndex)];
    runtime.orderIndex = -1;
    runtime.groupLiveId.clear();
    runtime.mainLeaveCueId.clear();
    runtime.timelinePending.clear();
    runtime.timelinePausedAtMs = 0;
    if (runtime.lanes.empty()) return;
    for (auto it = runtime.lanes.begin(); it != runtime.lanes.end();) {
      double secs = isLayerKey(it->first) ? fadeSeconds : outputLeaveSeconds(it->first, fadeSeconds);
      if (cueFades && !it->second.leaving && it->second.rt && it->second.rt->mediaEngine) {
        const MediaEngine& engine = *it->second.rt->mediaEngine;
        const Cue* cue = engine.activeCue();
        if (cue && engine.state() != TransportState::Stopped) secs = cue->fadeOutSeconds;
      }
      if (secs > 0.0001 && it->second.rt && (isLayerKey(it->first) || it->second.cueIndex >= 0)) {
        if (!it->second.leaving) retireLane(it->second, secs);
        ++it;
        continue;
      }
      destroyLane(it->second);
      it = runtime.lanes.erase(it);
    }
    refreshOutputSoundLists();
  }

  void endAllLanes(bool retireOutputCaches = true) {
    bool any = false;
    for (DeckRuntime& runtime : deckRuntimes_) {
      runtime.orderIndex = -1;
      runtime.groupLiveId.clear();
      runtime.mainLeaveCueId.clear();
      runtime.timelinePending.clear();
      runtime.timelinePausedAtMs = 0;
      for (auto& entry : runtime.lanes) {
        destroyLane(entry.second, retireOutputCaches);
        any = true;
      }
      runtime.lanes.clear();
    }
    if (any && retireOutputCaches) refreshOutputSoundLists();
  }

  // The TAKE, into the lane. The whole of takeSelected runs, with the lane's
  // playback swapped into the playlist's runtime and the lane's own previous
  // cue as the one on air: its transition starts from the lane's picture, a
  // playing cue there hands off to a tail of the lane's, and a pre-wait,
  // continue or auto-next arrives through takeSelected again and is routed
  // here again. The playlist's own cue on air is put back after.
  void takeIntoLane(int deckIndex, int outputIndex, bool autoplay, bool useTransition,
                    bool suppressIncomingFadeIn, bool honourPreWait) {
    const bool fresh = !isLayerKey(outputIndex) &&
      (!laneFor(deckIndex, outputIndex) || laneFor(deckIndex, outputIndex)->leaving ||
       laneFor(deckIndex, outputIndex)->cueIndex < 0);
    DeckRuntime::Lane* lane = ensureLane(deckIndex, outputIndex);
    if (!lane) {
      const Deck& d = project_.decks[static_cast<std::size_t>(deckIndex)];
      triggerToast(isLayerKey(outputIndex)
                     ? deckboy::core::i18n::format("could not play {1}", {d.cues[static_cast<std::size_t>(d.selectedIndex)].name})
                     : deckboy::core::i18n::format("could not play on {1}", {outputLabel(outputIndex)}),
                   ToastKind::Warning, kToastReadableMs);
      return;
    }
    lane->ended = false;
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    DeckRuntime& parent = deckRuntimes_[static_cast<std::size_t>(deckIndex)];
    // A NEW lane has no picture of its own to dissolve from: it fades in over
    // the playlist's picture on this output, over the take's transition (this
    // output's own, when it has one). It used to cut (the 0.99.432 tour).
    lane->arriveMs = 0;
    if (fresh && useTransition && deck.selectedIndex >= 0 && deck.selectedIndex < static_cast<int>(deck.cues.size())) {
      const Cue& picked = deck.cues[static_cast<std::size_t>(deck.selectedIndex)];
      const std::string style = !picked.cueTransitionStyle.empty() ? picked.cueTransitionStyle : deck.transitionStyle;
      double secs = parseTransitionStyleToken(style) == TransitionStyle::Cut ? 0.0
        : (picked.cueTransitionSeconds >= 0.0 ? picked.cueTransitionSeconds : deck.transitionSeconds);
      if (outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size())) {   // its own wins
        const OutputTarget& out = project_.outputs[static_cast<std::size_t>(outputIndex)];
        if (!outputFollowsPlaylist(out)) {
          secs = parseTransitionStyleToken(out.transitionMode) == TransitionStyle::Cut ? 0.0 : out.transitionSeconds;
        }
      }
      if (secs > 0.0001) {
        lane->arriveStartMs = SDL_GetTicks();
        lane->arriveMs = static_cast<Uint32>(std::lround(secs * 1000.0));
      }
    }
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
    const Uint64 now = SDL_GetTicks();
    std::vector<int> groupsEnded;
    for (int d = 0; d < static_cast<int>(deckRuntimes_.size()); ++d) {
      DeckRuntime& parent = deckRuntimes_[static_cast<std::size_t>(d)];
      // Layers that have finished leaving go.
      bool removed = false;
      for (auto it = parent.lanes.begin(); it != parent.lanes.end();) {
        if (it->second.leaving && now >= it->second.leaveStartMs + it->second.leaveMs) {
          destroyLane(it->second);
          it = parent.lanes.erase(it);
          removed = true;
        } else {
          ++it;
        }
      }
      if (removed) refreshOutputSoundLists();
      // The playlist's own cue, faded out under a group: cleared at the end,
      // if it is still the one on air.
      if (!parent.mainLeaveCueId.empty() && now >= parent.mainLeaveStartMs + parent.mainLeaveMs &&
          d < static_cast<int>(project_.decks.size())) {
        Deck& deck = project_.decks[static_cast<std::size_t>(d)];
        const bool stillOnAir = deck.activeIndex >= 0 && deck.activeIndex < static_cast<int>(deck.cues.size()) &&
                                deck.cues[static_cast<std::size_t>(deck.activeIndex)].id == parent.mainLeaveCueId;
        parent.mainLeaveCueId.clear();
        if (stillOnAir) {
          if (parent.mediaEngine) parent.mediaEngine->clear();
          deck.activeIndex = -1;
          notifyTallyStateChange();
        }
      }
      // A TIMELINE group's cues whose start has come (not while paused).
      if (!parent.timelinePending.empty() && parent.timelinePausedAtMs == 0) {
        std::vector<DeckRuntime::TimelineStart> due;
        for (auto it = parent.timelinePending.begin(); it != parent.timelinePending.end();) {
          if (now >= it->dueMs) {
            due.push_back(*it);
            it = parent.timelinePending.erase(it);
          } else {
            ++it;
          }
        }
        for (const auto& start : due) launchTimelineCue(d, start.cueId, start.voice);
      }
      for (auto& entry : parent.lanes) {
        DeckRuntime::Lane& lane = entry.second;
        if (!lane.rt || !lane.rt->mediaEngine) continue;
        const int laneIndex = laneIndexFor(d, entry.first);
        MediaEngine& engine = *lane.rt->mediaEngine;
        engine.setMasterGain(deckSoundGain(d));
        publishDeckEq(engine, d);
        if (parent.mediaEngine) {
          engine.setVolume(parent.mediaEngine->volume());
          engine.setMonitorMuted(parent.mediaEngine->monitorMuted());
          engine.setMainDeviceMuted(parent.mediaEngine->mainDeviceMuted());
        }
        engine.setEffectsOnGpu(deckEffectsCanStayOnGpu(laneIndex));
        engine.setHdrLinearWanted(anyOutputRunsHdr());
        engine.setEveryOutputHdr(everyOutputRunsHdr());
        engine.setShownRate(shownOutputRateHz());
        engine.setSourcesOnGpu(deckSourcesCanStayOnGpu(laneIndex));
        engine.update();
        if (engine.consumeDecodeStall()) handleDecodeStall(laneIndex, engine);
        // Its pattern, timer or synth moves as the playlist's own does.
        if (d < static_cast<int>(project_.decks.size()) && !lane.leaving) {
          const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
          const int ci = laneCueIndexNow(deck, lane);
          if (ci >= 0) {
            const Cue& cue = deck.cues[static_cast<std::size_t>(ci)];
            animateGeneratedPicture(d, engine, &cue, now, cue.id + "@lane" + std::to_string(entry.first),
                                    !deckIsHeldOffOutput(d)&&!lane.ended&&engine.state()!=TransportState::Stopped);
          }
        }
        // ITS CUE'S END (James 2026-11-28): no loop and no hold leaves this
        // output black (the engine marks it; the playlist's transport handler
        // finalizes its own, so this one finalizes the lane's). A lane does
        // not advance by itself: auto-next from one output's cue is v2.
        if (engine.reachedEnd()) {
          engine.finalizeReachedEnd(false);
          lane.ended = true;
        }
        serviceOutgoingTail(laneIndex);
      }
      // THE GROUP'S END: every one of its cues still in a lane has ended
      // (a cue that holds never does, so the group holds with it).
      if (!parent.groupLiveId.empty() && d < static_cast<int>(project_.decks.size())) {
        const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
        int playing = 0, ended = 0;
        for (const auto& entry : parent.lanes) {
          if (!entry.second.rt || entry.second.leaving) continue;
          const int ci = laneCueIndexNow(deck, entry.second);
          if (ci < 0 || deck.cues[static_cast<std::size_t>(ci)].groupId != parent.groupLiveId) continue;
          ++playing;
          if (entry.second.ended) ++ended;
        }
        // A TIMELINE cue still to start keeps the group going.
        if (!parent.timelinePending.empty()) {
        } else if (playing == 0) {
          parent.groupLiveId.clear();
        } else if (ended == playing) {
          groupsEnded.push_back(d);
        }
      }
    }
    for (const int d : groupsEnded) groupEnded(d);
  }

  // A group's layers are what this playlist has on air: its own engine was
  // cleared for them (app_groups.ipp), so PLAY and PLAY/PAUSE act on them
  // rather than taking the next cue.
  bool layersOnAir(int deckIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size())) return false;
    const DeckRuntime& runtime = deckRuntimes_[static_cast<std::size_t>(deckIndex)];
    if (runtime.groupLiveId.empty()) return false;
    if (!runtime.timelinePending.empty()) return true;
    for (const auto& [key, lane] : runtime.lanes) {
      if (isLayerKey(key) && lane.rt && !lane.leaving) return true;
    }
    return false;
  }
  bool lanesPaused(int deckIndex) const {
    return deckIndex >= 0 && deckIndex < static_cast<int>(deckRuntimes_.size()) &&
           deckRuntimes_[static_cast<std::size_t>(deckIndex)].timelinePausedAtMs != 0;
  }

  // PLAY / PAUSE / STOP on a playlist reach its lanes too (James: "like a
  // column in Resolume"). STOP ends them: their outputs show the playlist's
  // own picture again, which STOP has just stopped.
  void pauseLanesOfDeck(int deckIndex, bool pause) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size())) return;
    // A TIMELINE's clock stops with them: the cues still to start start as
    // much later as the pause lasted.
    DeckRuntime& runtime = deckRuntimes_[static_cast<std::size_t>(deckIndex)];
    const Uint64 now = SDL_GetTicks();
    if (pause && runtime.timelinePausedAtMs == 0) {
      runtime.timelinePausedAtMs = now;
    } else if (!pause && runtime.timelinePausedAtMs != 0) {
      for (auto& start : runtime.timelinePending) start.dueMs += now - runtime.timelinePausedAtMs;
      runtime.timelinePausedAtMs = 0;
    }
    for (auto& entry : deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes) {
      if (!entry.second.rt || !entry.second.rt->mediaEngine || entry.second.leaving) continue;
      if (pause) entry.second.rt->mediaEngine->pause();
      else entry.second.rt->mediaEngine->play();
    }
  }

  // STATUS: lanes="2:5,3:7" (output:cue, both counted from 1).
  std::string laneStatusField(int deckIndex) const {
    std::string out;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(deckRuntimes_.size())) return out;
    for (const auto& entry : deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes) {
      if (!entry.second.rt || isLayerKey(entry.first)) continue;
      if (!out.empty()) out += ',';
      const int cue = deckIndex < static_cast<int>(project_.decks.size())
        ? laneCueIndexNow(project_.decks[static_cast<std::size_t>(deckIndex)], entry.second) : -1;
      out += std::to_string(entry.first + 1) + ":" + std::to_string(cue + 1);
    }
    return out;
  }

  // STATUS: layers="1:3,2:4" (place in the group:cue, both from 1; 1 is on
  // top), and how many are still leaving.
  std::string layerStatusField(int deckIndex, int* leaving = nullptr) const {
    std::vector<std::pair<int, int>> rows;
    int gone = 0;
    if (deckIndex >= 0 && deckIndex < static_cast<int>(deckRuntimes_.size()) &&
        deckIndex < static_cast<int>(project_.decks.size())) {
      for (const auto& entry : deckRuntimes_[static_cast<std::size_t>(deckIndex)].lanes) {
        if (!entry.second.rt || !isLayerKey(entry.first)) continue;
        if (entry.second.leaving) {
          ++gone;
          continue;
        }
        rows.emplace_back(entry.second.voice,
                          laneCueIndexNow(project_.decks[static_cast<std::size_t>(deckIndex)], entry.second));
      }
    }
    std::sort(rows.begin(), rows.end());
    std::string out;
    for (const auto& r : rows) out += (out.empty() ? "" : ",") + std::to_string(r.first + 1) + ":" + std::to_string(r.second + 1);
    if (leaving) *leaving = gone;
    return out;
  }
