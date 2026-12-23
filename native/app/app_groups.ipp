  // ═══════════════════════════════════════════════════════════════════════
  // GROUP CUES (competitor gap #1, James 2026-11-28): STAGE 1
  // ═══════════════════════════════════════════════════════════════════════
  //
  // A Group cue (CueKind::Group) plays the cues under it (Cue::groupId) from
  // one GO. The children are ordinary cues sitting directly under their group
  // in the list, so every editor, inspector and save path already knows
  // them; GO and the running order step the group, never a child
  // (cueIndexSteppableInOverlayRole). Modes (Cue::groupMode):
  //   SEQUENCE  the children in order on the playlist's own engine, each
  //             going on to the next as it ends; after the last, the group's
  //             own end action (and the running order goes on after it);
  //   MULTI-OUT child 1 on output 1, child 2 on output 2 ... together, each
  //             in its output's lane (app_lanes.ipp); a child with no output
  //             to go to is said and not shown (Mitti does the same).
  // Stages 2 and 3 (LAYERS, MOSAIC, TIMELINE) need children drawn together on
  // one output, which is lanes placed in rects: private-notes NEXT.md.

  // Groups shown folded in the list, by the group cue's id. The desk's own
  // view, not the show's: a show opens with every group open.
  std::set<std::string> collapsedGroups_;
  bool cueSectionGroupOpen_ = true;

  // THE TIMELINE EDITOR (James 2026-11-29, "Bars + a number"): a bar per cue
  // on a time ruler in the GROUP section. The bar picked (its "starts at" row
  // edits it), and a drag in progress: grabbed at grabX on a cue starting at
  // grabStart, at a scale frozen for the drag so the bars do not slide under
  // the pointer.
  std::string timelinePickedId_;
  bool timelineDragActive_ = false;
  std::string timelineDragId_;
  int timelineGrabX_ = 0;
  double timelineGrabStart_ = 0.0;
  double timelineSecondsPerPx_ = 0.0;
  bool timelineDragPushed_ = false;          // its one undo step, taken on the first move
  double timelineRulerSecondsPerPx_ = 0.0;   // the scale drawn last, for a drag to start from

  static bool cueIsGroup(const Cue& cue) { return cue.kind == CueKind::Group; }

  // The cues in a group, in list order.
  std::vector<int> groupChildren(const Deck& deck, int groupIndex) const {
    std::vector<int> out;
    if (groupIndex < 0 || groupIndex >= static_cast<int>(deck.cues.size())) return out;
    const std::string& id = deck.cues[static_cast<std::size_t>(groupIndex)].id;
    if (id.empty()) return out;
    for (int i = 0; i < static_cast<int>(deck.cues.size()); ++i) {
      if (deck.cues[static_cast<std::size_t>(i)].groupId == id) out.push_back(i);
    }
    return out;
  }

  int groupIndexOf(const Deck& deck, const std::string& groupId) const {
    if (groupId.empty()) return -1;
    for (int i = 0; i < static_cast<int>(deck.cues.size()); ++i) {
      const Cue& cue = deck.cues[static_cast<std::size_t>(i)];
      if (cueIsGroup(cue) && cue.id == groupId) return i;
    }
    return -1;
  }

  // A child whose group is folded is not drawn (nor clicked) in the list.
  bool cueHiddenInFoldedGroup(const Cue& cue) const {
    return !cue.groupId.empty() && collapsedGroups_.count(cue.groupId) != 0;
  }

  // The playlist's cue on air is a sequence group's: a hold at its end still
  // ends it, so the group goes on (MediaEngine::setSignalEndOnHold). Not for
  // the last child, whose own hold stands unless the group's end action goes on.
  void markSequenceChildOnAir(int deckIndex) {
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    MediaEngine* engine = mediaEngineForDeck(deckIndex);
    if (!engine || deck.activeIndex < 0) return;
    const Cue& onAir = deck.cues[static_cast<std::size_t>(deck.activeIndex)];
    const int group = groupIndexOf(deck, onAir.groupId);
    if (group < 0 || deck.cues[static_cast<std::size_t>(group)].groupMode != "sequence") return;
    const bool last = sequenceNextChild(deck, deck.activeIndex) < 0;
    const Cue& g = deck.cues[static_cast<std::size_t>(group)];
    engine->setSignalEndOnHold(!last || cueAdvancesWhenFinished(g) || g.continueMode == CueContinueMode::AutoFollow);
  }

  // In a SEQUENCE group: the child after this one, or -1 after the last.
  int sequenceNextChild(const Deck& deck, int childIndex) const {
    if (childIndex < 0 || childIndex >= static_cast<int>(deck.cues.size())) return -1;
    const Cue& child = deck.cues[static_cast<std::size_t>(childIndex)];
    const int group = groupIndexOf(deck, child.groupId);
    if (group < 0 || deck.cues[static_cast<std::size_t>(group)].groupMode != "sequence") return -1;
    const std::vector<int> children = groupChildren(deck, group);
    auto it = std::find(children.begin(), children.end(), childIndex);
    if (it == children.end()) return -1;
    // A disarmed one is stepped over, as in the list.
    while (++it != children.end()) {
      if (deck.cues[static_cast<std::size_t>(*it)].armed) return *it;
    }
    return -1;
  }

  // How long a group runs: SEQUENCE, its children end to end; MULTI-OUT, its
  // longest child. 0 while any child holds (no length of its own).
  double groupDurationSeconds(const Deck& deck, int groupIndex) const {
    const std::vector<int> children = groupChildren(deck, groupIndex);
    const std::string& mode = deck.cues[static_cast<std::size_t>(groupIndex)].groupMode;
    double total = 0.0;
    for (const int i : children) {
      const Cue& c = deck.cues[static_cast<std::size_t>(i)];
      const double length = cueLengthSeconds(c);
      if (length <= 0.0) return 0.0;
      if (mode == "sequence") total += length;
      else if (mode == "timeline") total = std::max(total, c.groupStartSeconds + length);
      else total = std::max(total, length);
    }
    return total;
  }

  // A cue's own length, or 0 when it holds with none (a source, a still
  // with no duration).
  static double cueLengthSeconds(const Cue& c) {
    return (c.kind == CueKind::Video || c.kind == CueKind::Audio) ? c.duration : c.stillDurationSeconds;
  }

  static std::string groupModeLabel(const std::string& mode) {
    if (mode == "multiout") return "MULTI-OUT";
    if (mode == "layers") return "LAYERS";
    if (mode == "mosaic") return "MOSAIC";
    if (mode == "timeline") return "TIMELINE";
    return "SEQUENCE";
  }
  static const char* nextGroupMode(const std::string& mode) {
    if (mode == "sequence") return "layers";
    if (mode == "layers") return "mosaic";
    if (mode == "mosaic") return "timeline";
    if (mode == "timeline") return "multiout";
    return "sequence";
  }

  // MOSAIC's layouts. GRID (the default) fits the cues in rows and columns;
  // the other three are the Composite cue's (core/show_helpers.ipp), so a
  // group lays out exactly as one did.
  static std::string mosaicLayoutOf(const Cue& group) {
    const std::string& p = group.compositeLayoutPreset;
    return (p == "2up" || p == "7030" || p == "quad") ? p : std::string("grid");
  }
  static std::string mosaicLayoutLabel(const std::string& layout) {
    if (layout == "2up") return "2-UP";
    if (layout == "7030") return "70/30";
    if (layout == "quad") return "QUAD";
    return "GRID";
  }
  static const char* nextMosaicLayout(const std::string& layout) {
    if (layout == "grid") return "2up";
    if (layout == "2up") return "7030";
    if (layout == "7030") return "quad";
    return "grid";
  }
  // The places, as fractions of the output, for `count` cues.
  static std::vector<SDL_FRect> mosaicSlots(const std::string& layout, int count) {
    std::vector<SDL_FRect> slots;
    if (layout != "grid") {
      Cue shape;
      applyCompositePresetToCue(shape, layout);
      for (const CompositeSlot& s : shape.compositeSlots) slots.push_back({s.normX, s.normY, s.normW, s.normH});
      return slots;
    }
    const int n = std::max(1, count);
    const int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(n))));
    const int rows = (n + cols - 1) / cols;
    for (int i = 0; i < n; ++i) {
      slots.push_back({static_cast<float>(i % cols) / static_cast<float>(cols),
                       static_cast<float>(i / cols) / static_cast<float>(rows),
                       1.0f / static_cast<float>(cols), 1.0f / static_cast<float>(rows)});
    }
    return slots;
  }

  // MAKE GROUP from the selection (Mitti: "Make Playback Group"): a group cue
  // where the first selected cue was, the selected cues straight under it in
  // their order. Separators, groups and cues already in a group stay out:
  // no group inside a group.
  // Alt+G: one selected group comes apart; two or more cues become one.
  void groupOrUngroupSelection() {
    const int d = project_.focusedDeckIndex;
    if (d < 0 || d >= static_cast<int>(project_.decks.size())) return;
    const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
    const int i = deck.selectedIndex;
    if (deck.selectedIndices.size() <= 1 && i >= 0 && i < static_cast<int>(deck.cues.size()) &&
        cueIsGroup(deck.cues[static_cast<std::size_t>(i)])) {
      ungroup(d, i);
      return;
    }
    makeGroupFromSelection(d);
  }

  bool makeGroupFromSelection(int deckIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return false;
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    std::vector<int> picked;
    std::vector<int> selection = deck.selectedIndices;
    if (selection.empty() && deck.selectedIndex >= 0) selection.push_back(deck.selectedIndex);
    std::sort(selection.begin(), selection.end());
    selection.erase(std::unique(selection.begin(), selection.end()), selection.end());
    for (const int i : selection) {
      if (i < 0 || i >= static_cast<int>(deck.cues.size())) continue;
      const Cue& c = deck.cues[static_cast<std::size_t>(i)];
      if (cueIsGroup(c) || cueIsSeparator(c) || !c.groupId.empty()) continue;
      picked.push_back(i);
    }
    if (picked.size() < 2) {
      failRemoteCommand("select two or more cues to make a group");
      return false;
    }
    pushUndoSnapshot();
    Cue group;
    group.kind = CueKind::Group;
    // The playlist's defaults, as every new cue has: its end (HOLD, unless
    // the playlist says otherwise) is the group's, after its last cue. Never
    // a loop: a group does not go round.
    applyDeckDefaultsToCue(group, deck);
    group.loop = false;
    group.name = "Group";
    group.groupMode = "sequence";
    group.color = {120, 100, 160, 255};
    group.formatName = "group";
    // The new order: everything as it was, the group where the first picked
    // cue was, and the picked cues straight after it.
    const int count = static_cast<int>(deck.cues.size());
    std::vector<int> order;   // old indices; -1 = the new group
    std::vector<bool> isPicked(static_cast<std::size_t>(count), false);
    for (const int i : picked) isPicked[static_cast<std::size_t>(i)] = true;
    for (int i = 0; i < count; ++i) {
      if (i == picked.front()) {
        order.push_back(-1);
        for (const int p : picked) order.push_back(p);
      } else if (!isPicked[static_cast<std::size_t>(i)]) {
        order.push_back(i);
      }
    }
    std::vector<int> oldToNew(static_cast<std::size_t>(count), -1);
    std::vector<Cue> cues;
    cues.reserve(order.size());
    for (std::size_t n = 0; n < order.size(); ++n) {
      if (order[n] < 0) {
        cues.push_back(group);
      } else {
        oldToNew[static_cast<std::size_t>(order[n])] = static_cast<int>(n);
        cues.push_back(deck.cues[static_cast<std::size_t>(order[n])]);
      }
    }
    deck.cues = std::move(cues);
    remapDeckCueIndices(deckIndex, [&oldToNew](int index) {
      return index >= 0 && index < static_cast<int>(oldToNew.size()) ? oldToNew[static_cast<std::size_t>(index)] : -1;
    });
    const int groupAt = static_cast<int>(std::find(order.begin(), order.end(), -1) - order.begin());
    normalizeProject(project_);   // gives the group its id
    const std::string id = deck.cues[static_cast<std::size_t>(groupAt)].id;
    for (const int p : picked) deck.cues[static_cast<std::size_t>(oldToNew[static_cast<std::size_t>(p)])].groupId = id;
    selectOnlyCue(deck, groupAt);
    onSelectionChanged();
    markProjectDirty();
    triggerToast(deckboy::core::i18n::format("group of {1} cues", {std::to_string(picked.size())}));
    return true;
  }

  // UNGROUP: the children stay where they are, as ordinary cues; the group
  // row goes.
  bool ungroup(int deckIndex, int groupIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return false;
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    if (groupIndex < 0 || groupIndex >= static_cast<int>(deck.cues.size()) ||
        !cueIsGroup(deck.cues[static_cast<std::size_t>(groupIndex)])) {
      return false;
    }
    pushUndoSnapshot();
    const std::string id = deck.cues[static_cast<std::size_t>(groupIndex)].id;
    for (Cue& c : deck.cues) {
      if (c.groupId == id) c.groupId.clear();
    }
    collapsedGroups_.erase(id);
    deck.cues.erase(deck.cues.begin() + groupIndex);
    remapDeckCueIndices(deckIndex, [groupIndex](int index) {
      return index == groupIndex ? -1 : index > groupIndex ? index - 1 : index;
    });
    if (deck.selectedIndex < 0 && !deck.cues.empty()) {
      selectOnlyCue(deck, std::min(groupIndex, static_cast<int>(deck.cues.size()) - 1));
    }
    onSelectionChanged();
    markProjectDirty();
    triggerToast("ungrouped");
    return true;
  }

  void setGroupFolded(int deckIndex, int groupIndex, bool folded) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    if (groupIndex < 0 || groupIndex >= static_cast<int>(deck.cues.size())) return;
    const Cue& group = deck.cues[static_cast<std::size_t>(groupIndex)];
    if (!cueIsGroup(group)) return;
    if (folded) collapsedGroups_.insert(group.id);
    else collapsedGroups_.erase(group.id);
    cueRowDisplayCache_.clear();
  }

  void setGroupLayout(int deckIndex, int groupIndex, const std::string& layout) {
    Cue& group = project_.decks[static_cast<std::size_t>(deckIndex)].cues[static_cast<std::size_t>(groupIndex)];
    if (!cueIsGroup(group) || mosaicLayoutOf(group) == layout) return;
    pushUndoSnapshot();
    group.compositeLayoutPreset = layout == "grid" ? std::string() : layout;
    markProjectDirty();
  }

  void setGroupMode(int deckIndex, int groupIndex, const std::string& mode) {
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    Cue& group = deck.cues[static_cast<std::size_t>(groupIndex)];
    if (!cueIsGroup(group) || group.groupMode == mode) return;
    pushUndoSnapshot();
    group.groupMode = mode;
    cueRowDisplayCache_.clear();
    markProjectDirty();
  }

  // THE TAKE of a group, from takeSelected (after the group's own pre-wait).
  void takeGroup(int deckIndex, int groupIndex, bool autoplay, bool useTransition,
                 bool suppressIncomingFadeIn) {
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    const Cue& group = deck.cues[static_cast<std::size_t>(groupIndex)];
    const std::vector<int> children = groupChildren(deck, groupIndex);
    showLog("GROUP", showLogCueRef(deckIndex, groupIndex) + " " + groupModeLabel(group.groupMode));
    if (children.empty()) {
      triggerToast("this group has no cues in it", ToastKind::Warning, kToastReadableMs);
      return;
    }
    const std::string groupId = group.id;
    const std::string mode = group.groupMode;
    DeckRuntime& runtime = deckRuntimes_[static_cast<std::size_t>(deckIndex)];
    if (mode == "multiout") {
      // Every output its own child, together, each in its output's lane.
      // WHAT WAS ON AIR GOES OVER THE GROUP'S TRANSITION, as it does for
      // LAYERS and MOSAIC: a group's layers leave, fading over the lanes, and
      // each output's new lane fades in over the playlist's own picture
      // (takeIntoLane). Both were instant, so a MULTI-OUT take cut on every
      // output (the 0.99.432 tour, 12-11).
      double transSecs = 0.0;
      if (useTransition) {
        transSecs = group.cueTransitionSeconds >= 0.0 ? group.cueTransitionSeconds : deck.transitionSeconds;
        const std::string style = !group.cueTransitionStyle.empty() ? group.cueTransitionStyle : deck.transitionStyle;
        if (parseTransitionStyleToken(style) == TransitionStyle::Cut) transSecs = 0.0;
      }
      for (auto it = runtime.lanes.begin(); it != runtime.lanes.end();) {
        if (isLayerKey(it->first)) {
          if (transSecs > 0.0001 && it->second.rt) {
            if (!it->second.leaving) retireLane(it->second, transSecs);
            ++it;
            continue;
          }
          destroyLane(it->second);
          it = runtime.lanes.erase(it);
        } else {
          ++it;
        }
      }
      // Each output's new lane fades in over the playlist's picture
      // (takeIntoLane), so an output with no cue of the group keeps its own.
      const int outputs = static_cast<int>(project_.outputs.size());
      for (int n = 0; n < static_cast<int>(children.size()) && n < outputs; ++n) {
        selectOnlyCue(deck, children[static_cast<std::size_t>(n)]);
        takeIntoLane(deckIndex, n, autoplay, useTransition, suppressIncomingFadeIn, false);
        markGroupLaneEnds(deckIndex, n);
      }
      if (static_cast<int>(children.size()) > outputs) {
        triggerToast(deckboy::core::i18n::format("this group has {1} cues and {2} outputs: the rest are not shown",
                                                 {std::to_string(children.size()), std::to_string(outputs)}),
                     ToastKind::Warning, kToastReadableMs);
      }
      runtime.orderIndex = groupIndex;   // the order goes on after the group
      runtime.orderCueId = groupId;
      runtime.groupLiveId = groupId;
      selectOnlyCue(deck, groupIndex);
      return;
    }
    if (mode == "layers" || mode == "mosaic" || mode == "timeline") {
      takeGroupLayers(deckIndex, groupIndex, children, autoplay, useTransition, suppressIncomingFadeIn);
      return;
    }
    // SEQUENCE: the first child that is armed, on the playlist's own engine;
    // the rest follow as each ends (app_update.ipp, sequenceNextChild).
    const auto first = std::find_if(children.begin(), children.end(),
                                    [&deck](int i) { return deck.cues[static_cast<std::size_t>(i)].armed; });
    if (first == children.end()) {
      triggerToast("disarmed: " + deck.cues[static_cast<std::size_t>(groupIndex)].name);
      return;
    }
    selectOnlyCue(deck, *first);
    takeSelected(autoplay, useTransition, suppressIncomingFadeIn, true);
    markSequenceChildOnAir(deckIndex);
    selectOnlyCue(deck, groupIndex);
  }

  // A group's cue in a lane says when it reaches its end even if it then
  // holds its last frame (the default for a picture), so the GROUP ends with
  // its longest cue and its own end action decides (groupEnded). The held
  // frame stays: a hold never marks its picture to clear.
  void markGroupLaneEnds(int deckIndex, int key) {
    DeckRuntime::Lane* lane = laneFor(deckIndex, key);
    if (lane && lane->rt && lane->rt->mediaEngine) lane->rt->mediaEngine->setSignalEndOnHold(true);
  }

  // LAYERS and MOSAIC: every cue at once, each in a group layer (a lane of
  // its own, drawn on every output the playlist is): LAYERS over the whole
  // picture, the group's first cue on top (Mitti's order); MOSAIC each in
  // its place. Whatever was on air -- the playlist's own cue, or the layers
  // of a group before -- LEAVES over the group's transition, drawn over the
  // new picture and fading out (app_accessors.ipp, outputSourceEntries), so
  // a group dissolves in. Each cue starts as a cut inside its layer.
  void takeGroupLayers(int deckIndex, int groupIndex, const std::vector<int>& children, bool autoplay,
                       bool useTransition, bool suppressIncomingFadeIn) {
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    const Cue group = deck.cues[static_cast<std::size_t>(groupIndex)];
    double transSecs = 0.0;
    if (useTransition) {
      transSecs = group.cueTransitionSeconds >= 0.0 ? group.cueTransitionSeconds : deck.transitionSeconds;
      const std::string style = !group.cueTransitionStyle.empty() ? group.cueTransitionStyle : deck.transitionStyle;
      if (parseTransitionStyleToken(style) == TransitionStyle::Cut) transSecs = 0.0;
    }
    // Outputs' own lanes end; the layers on air now leave.
    endLanesOfDeck(deckIndex, transSecs);
    DeckRuntime& runtime = deckRuntimes_[static_cast<std::size_t>(deckIndex)];
    // The playlist's own cue leaves too.
    if (deck.activeIndex >= 0 && deck.activeIndex < static_cast<int>(deck.cues.size())) {
      if (transSecs > 0.0001 && runtime.mediaEngine) {
        runtime.mainLeaveCueId = deck.cues[static_cast<std::size_t>(deck.activeIndex)].id;
        runtime.mainLeaveStartMs = SDL_GetTicks();
        runtime.mainLeaveMs = static_cast<Uint32>(std::lround(transSecs * 1000.0));
        runtime.mediaEngine->beginTailFade(transSecs);   // its sound; endTailFade on its next cue
      } else {
        if (runtime.mediaEngine) runtime.mediaEngine->clear();
        deck.activeIndex = -1;
      }
    }
    const bool mosaic = group.groupMode == "mosaic";
    const std::string layout = mosaicLayoutOf(group);
    const int count = static_cast<int>(children.size());
    const std::vector<SDL_FRect> slots = mosaic ? mosaicSlots(layout, std::min(count, kMaxGroupLayers))
                                                : std::vector<SDL_FRect> {};
    const int shown = std::min({count, kMaxGroupLayers, mosaic ? static_cast<int>(slots.size()) : kMaxGroupLayers});
    // TIMELINE: like LAYERS, each cue from its own start; a later one waits
    // in timelinePending for serviceLanes.
    const bool timeline = group.groupMode == "timeline";
    const Uint64 goMs = SDL_GetTicks();
    for (int n = 0; n < shown; ++n) {
      const Cue& child = deck.cues[static_cast<std::size_t>(children[static_cast<std::size_t>(n)])];
      if (timeline && child.groupStartSeconds > 0.0005) {
        runtime.timelinePending.push_back({child.id, n, goMs + static_cast<Uint64>(std::llround(child.groupStartSeconds * 1000.0))});
        continue;
      }
      const int key = freeLayerKey(deckIndex);
      if (key < 0) break;
      selectOnlyCue(deck, children[static_cast<std::size_t>(n)]);
      takeIntoLane(deckIndex, key, autoplay, false, suppressIncomingFadeIn, false);
      markGroupLaneEnds(deckIndex, key);
      if (DeckRuntime::Lane* lane = laneFor(deckIndex, key)) {
        lane->voice = n;
        lane->slot = mosaic ? slots[static_cast<std::size_t>(n)] : SDL_FRect {0.0f, 0.0f, 1.0f, 1.0f};
      }
    }
    if (count > shown) {
      triggerToast(mosaic && shown < std::min(count, kMaxGroupLayers)
                     ? deckboy::core::i18n::format("this group has {1} cues and {2} places: the rest are not shown",
                                                   {std::to_string(count), std::to_string(shown)})
                     : deckboy::core::i18n::format("this group has {1} cues: it plays the first {2}",
                                                   {std::to_string(count), std::to_string(shown)}),
                   ToastKind::Warning, kToastReadableMs);
    }
    runtime.orderIndex = groupIndex;   // the order goes on after the group
    runtime.orderCueId = group.id;
    runtime.groupLiveId = group.id;
    refreshOutputSoundLists();
    notifyTallyStateChange();
    selectOnlyCue(deck, groupIndex);
  }

  // A TIMELINE cue's start has come (serviceLanes): taken into a group
  // layer of its own, as LAYERS takes one at GO. The operator's selection
  // and focus are left as they were.
  void launchTimelineCue(int deckIndex, const std::string& cueId, int voice) {
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    int childIndex = -1;
    for (int i = 0; i < static_cast<int>(deck.cues.size()); ++i) {
      if (deck.cues[static_cast<std::size_t>(i)].id == cueId) childIndex = i;
    }
    if (childIndex < 0) return;   // deleted since the GO
    const int key = freeLayerKey(deckIndex);
    if (key < 0) return;
    const int keepSelected = deck.selectedIndex;
    const std::vector<int> keepSelection = deck.selectedIndices;
    const int previousFocus = project_.focusedDeckIndex;
    project_.focusedDeckIndex = deckIndex;
    selectOnlyCue(deck, childIndex);
    takeIntoLane(deckIndex, key, true, false, false, false);
    markGroupLaneEnds(deckIndex, key);
    if (DeckRuntime::Lane* lane = laneFor(deckIndex, key)) {
      lane->voice = voice;
      lane->slot = SDL_FRect {0.0f, 0.0f, 1.0f, 1.0f};
    }
    project_.focusedDeckIndex = previousFocus;
    deck.selectedIndex = keepSelected;
    deck.selectedIndices = keepSelection;
    if (deckIndex == project_.focusedDeckIndex) onSelectionChanged();
    // The order goes on after the GROUP, not after this cue.
    DeckRuntime& runtime = deckRuntimes_[static_cast<std::size_t>(deckIndex)];
    const int groupIndex = groupIndexOf(deck, deck.cues[static_cast<std::size_t>(childIndex)].groupId);
    if (groupIndex >= 0) {
      runtime.orderIndex = groupIndex;
      runtime.orderCueId = deck.cues[static_cast<std::size_t>(groupIndex)].id;
    }
    refreshOutputSoundLists();
  }

  // The cue whose start the "starts at" row and its steppers change: the bar
  // picked in a TIMELINE group's section, or the selected cue when it is in
  // a TIMELINE group. -1 when there is none.
  int timelineStartTarget() const {
    const Deck& deck = focusedDeck();
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) return -1;
    const Cue& sel = deck.cues[static_cast<std::size_t>(deck.selectedIndex)];
    if (cueIsGroup(sel)) {
      if (sel.groupMode != "timeline") return -1;
      for (const int i : groupChildren(deck, deck.selectedIndex)) {
        if (deck.cues[static_cast<std::size_t>(i)].id == timelinePickedId_) return i;
      }
      const std::vector<int> children = groupChildren(deck, deck.selectedIndex);
      return children.empty() ? -1 : children.front();
    }
    const int group = groupIndexOf(deck, sel.groupId);
    if (group < 0 || deck.cues[static_cast<std::size_t>(group)].groupMode != "timeline") return -1;
    return deck.selectedIndex;
  }

  // Snapped to a tenth, never before the GO. `undoable` is false during a
  // drag, which took its one undo step when it grabbed the bar.
  void setTimelineStart(int deckIndex, int cueIndex, double seconds, bool undoable = true) {
    Cue& cue = project_.decks[static_cast<std::size_t>(deckIndex)].cues[static_cast<std::size_t>(cueIndex)];
    const double snapped = std::clamp(std::round(seconds * 10.0) / 10.0, 0.0, 3600.0);
    if (std::abs(cue.groupStartSeconds - snapped) < 0.0001) return;
    if (undoable) pushUndoSnapshot();
    cue.groupStartSeconds = snapped;
    cueRowDisplayCache_.clear();
    markProjectDirty();
  }

  static std::string timelineStartText(double seconds) {
    std::ostringstream o;
    o << std::fixed << std::setprecision(1) << seconds << " s";
    return o.str();
  }

  // THE EDITOR (GROUP section of a TIMELINE group): a ruler, a bar per cue
  // (where it starts, how long it is; a cue that holds runs to the end of
  // the ruler), and "starts at" for the picked bar. Returns the y below it.
  int drawTimelineEditor(const InspectorCtx& ix, int y, int groupIndex) {
    const Deck& deck = focusedDeck();
    const std::vector<int> children = groupChildren(deck, groupIndex);
    if (children.empty()) return y;
    const int left = ix.ctrl.x + ix.inset;
    const int width = ix.ctrlW - 2 * ix.inset;
    const int nameW = width * 3 / 10;
    const int barX = left + nameW + uiScaled(4);
    const int barW = std::max(uiScaled(40), left + width - barX);
    // The scale: the group's end and a tenth more, frozen while a bar is dragged.
    double total = 0.0;
    if (timelineDragActive_ && timelineSecondsPerPx_ > 0.0) {
      total = timelineSecondsPerPx_ * barW;
    } else {
      for (const int i : children) {
        const Cue& c = deck.cues[static_cast<std::size_t>(i)];
        const double length = cueLengthSeconds(c);
        total = std::max(total, c.groupStartSeconds + (length > 0.0 ? length : 1.0));
      }
      total = std::max(1.0, total * 1.1);
    }
    timelineRulerSecondsPerPx_ = total / barW;
    // The ruler: a tick every 0.5, 1, 2, 5 ... seconds, at most five.
    static constexpr double kSteps[] = {0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800};
    double step = kSteps[sizeof(kSteps) / sizeof(kSteps[0]) - 1];
    for (const double s : kSteps) {
      if (total / s <= 5.0) {
        step = s;
        break;
      }
    }
    const int lineH = textLineHeight(ix.labelFont);
    for (double t = 0.0; t <= total + 0.0001; t += step) {
      const int tx = barX + static_cast<int>(std::lround(t / total * barW));
      Primitives::fillRect(controlRenderer_, SDL_Rect {tx, y + lineH, 1, uiScaled(4)}, pal.fgSoft);
      std::ostringstream label;
      label << t << "s";
      // A label that would run past the ruler's end is left off; its tick stays.
      const int labelW = measuredTextWidth(ix.labelFont, label.str());
      if (tx + uiScaled(2) + labelW <= barX + barW) {
        drawTextSafe(controlRenderer_, ix.labelFont, SDL_Rect {tx + uiScaled(2), y, labelW + uiScaled(2), lineH},
                     label.str(), pal.fgSoft);
      }
    }
    Primitives::fillRect(controlRenderer_, SDL_Rect {barX, y + lineH + uiScaled(4), barW, 1}, pal.fgSoft);
    y += lineH + uiScaled(8);
    const int target = timelineStartTarget();
    for (std::size_t k = 0; k < children.size(); ++k) {
      const int ci = children[k];
      const Cue& c = deck.cues[static_cast<std::size_t>(ci)];
      const double length = cueLengthSeconds(c);
      const int x0 = barX + static_cast<int>(std::lround(std::min(c.groupStartSeconds, total) / total * barW));
      const int x1 = length > 0.0
        ? barX + static_cast<int>(std::lround(std::min(c.groupStartSeconds + length, total) / total * barW))
        : barX + barW;   // it holds: on to the end
      const SDL_Rect bar {x0, y, std::max(uiScaled(6), x1 - x0), ix.rowH};
      const bool picked = ci == target;
      drawTextSafe(controlRenderer_, ix.labelFont, SDL_Rect {left, y, nameW, ix.rowH},
                   std::to_string(k + 1) + " " + c.name, pal.fg);
      Primitives::fillRect(controlRenderer_, bar, picked ? pal.deep : pal.light);
      Primitives::strokeRect(controlRenderer_, bar, pal.dark);
      quickButtons_.push_back({bar, QuickAction::CueGroupTimelineBar,
                               "Drag to move when this cue starts. Pick it to type its start below", ci});
      y += ix.rowH + uiScaled(4);
    }
    if (target >= 0) {
      inspDrawQuickRow(ix, y, "starts at", QuickAction::CueGroupStartDec,
                       timelineStartText(deck.cues[static_cast<std::size_t>(target)].groupStartSeconds),
                       QuickAction::CueGroupStartInc, QuickAction::ToggleLoop, false, false,
                       "When this cue starts, in seconds after the group's GO. Click to type it",
                       true, QuickAction::CueGroupStartEdit);
      y += ix.rowStep;
    }
    return y;
  }

  // A press on a bar (app_input.ipp, before the button list): pick it, and
  // take hold of it at the scale it was drawn at.
  void beginTimelineDrag(int cueIndex, int x) {
    const Deck& deck = focusedDeck();
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) return;
    const Cue& c = deck.cues[static_cast<std::size_t>(cueIndex)];
    timelinePickedId_ = c.id;
    timelineDragActive_ = true;
    timelineDragId_ = c.id;
    timelineGrabX_ = x;
    timelineGrabStart_ = c.groupStartSeconds;
    timelineSecondsPerPx_ = timelineRulerSecondsPerPx_;
    timelineDragPushed_ = false;
  }

  void moveTimelineDrag(int x) {
    const int deckIndex = project_.focusedDeckIndex;
    const Deck& deck = focusedDeck();
    int cueIndex = -1;
    for (int i = 0; i < static_cast<int>(deck.cues.size()); ++i) {
      if (deck.cues[static_cast<std::size_t>(i)].id == timelineDragId_) cueIndex = i;
    }
    if (cueIndex < 0) {
      timelineDragActive_ = false;
      return;
    }
    const double seconds = timelineGrabStart_ + (x - timelineGrabX_) * timelineSecondsPerPx_;
    const double snapped = std::clamp(std::round(seconds * 10.0) / 10.0, 0.0, 3600.0);
    if (std::abs(snapped - deck.cues[static_cast<std::size_t>(cueIndex)].groupStartSeconds) < 0.0001) return;
    if (!timelineDragPushed_) {
      pushUndoSnapshot(true);
      timelineDragPushed_ = true;
    }
    setTimelineStart(deckIndex, cueIndex, snapped, false);
  }

  void editTimelineStart() {
    const int target = timelineStartTarget();
    if (target < 0) return;
    const int deckIndex = project_.focusedDeckIndex;
    const std::string id = focusedDeck().cues[static_cast<std::size_t>(target)].id;
    std::ostringstream current;
    current << focusedDeck().cues[static_cast<std::size_t>(target)].groupStartSeconds;
    openInlineTextEditor("group_start", "Starts at", "Seconds after the group's GO", current.str(),
      [this, deckIndex, id](const std::string& value) {
        if (deckIndex >= static_cast<int>(project_.decks.size())) return;
        const Deck& d = project_.decks[static_cast<std::size_t>(deckIndex)];
        for (int i = 0; i < static_cast<int>(d.cues.size()); ++i) {
          if (d.cues[static_cast<std::size_t>(i)].id != id) continue;
          try {
            setTimelineStart(deckIndex, i, deckboy::core::utils::finiteStod(value));
          } catch (...) {
            triggerToast("starts at: a number of seconds", ToastKind::Warning, kToastReadableMs);
          }
          return;
        }
      });
  }

  // A group in lanes (LAYERS, MOSAIC, MULTI-OUT) has ended: every cue of it
  // reached its end (serviceLanes). Its OWN end action decides, as a cue's
  // does (app_update.ipp): go on to the next cue, after a post-wait if it
  // has one, or stay where it is.
  void groupEnded(int deckIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    DeckRuntime& runtime = deckRuntimes_[static_cast<std::size_t>(deckIndex)];
    const int groupIndex = groupIndexOf(deck, runtime.groupLiveId);
    runtime.groupLiveId.clear();
    if (groupIndex < 0) return;
    const Cue group = deck.cues[static_cast<std::size_t>(groupIndex)];
    showLog("GROUP END", showLogCueRef(deckIndex, groupIndex));
    const bool autoFollow = group.continueMode == CueContinueMode::AutoFollow;
    const bool advance = cueAdvancesWhenFinished(group) || autoFollow;
    if (!advance) return;
    if (cueGoesToTargetAtEnd(group) && !gotoTargetIndex(deck, group)) {
      warnGotoHasNoCue(deckIndex, groupIndex, group);
      return;
    }
    const int nextIndex = resolveAutoAdvanceIndex(deck, group, true);
    if (nextIndex < 0) return;
    selectOnlyCue(deck, nextIndex);
    if (deckIndex == project_.focusedDeckIndex) onSelectionChanged();
    markProjectDirty();
    if (autoFollow && group.postWaitSeconds > 0.0) {
      schedulePendingTake(deckIndex, nextIndex, group.postWaitSeconds, group.transitionToNext, "continue");
      return;
    }
    const int previousFocus = project_.focusedDeckIndex;
    project_.focusedDeckIndex = deckIndex;
    takeSelected(true, group.transitionToNext, false);
    project_.focusedDeckIndex = previousFocus;
  }

  // CUEGROUP [STATUS] | MAKE | UNGROUP | MODE SEQUENCE|MULTIOUT | FOLD | OPEN:
  // on the selection (MAKE) or the selected group (or the group of the
  // selected cue).
  void handleCueGroupCommand(const std::vector<std::string>& parts) {
    const int deckIndex = std::clamp(project_.focusedDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1);
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
    if (sub == "MAKE") {
      // MAKE <first> <last>: those cues (a controller has no multi-select);
      // bare MAKE: the selection.
      if (parts.size() >= 4) {
        const int first = std::atoi(parts[2].c_str()) - 1;
        const int last = std::atoi(parts[3].c_str()) - 1;
        const int count = static_cast<int>(deck.cues.size());
        if (first < 0 || last <= first || last >= count) {
          failRemoteCommand(deckboy::core::i18n::format("CUEGROUP MAKE: two cue numbers from 1 to {1}, the first lower",
                                                        {std::to_string(count)}));
          return;
        }
        deck.selectedIndices.clear();
        for (int i = first; i <= last; ++i) deck.selectedIndices.push_back(i);
        deck.selectedIndex = first;
      }
      if (makeGroupFromSelection(deckIndex)) remoteCommandDetail_ = "group at " + std::to_string(deck.selectedIndex + 1);
      return;
    }
    int group = -1;
    if (deck.selectedIndex >= 0 && deck.selectedIndex < static_cast<int>(deck.cues.size())) {
      const Cue& sel = deck.cues[static_cast<std::size_t>(deck.selectedIndex)];
      group = cueIsGroup(sel) ? deck.selectedIndex : groupIndexOf(deck, sel.groupId);
    }
    if (group < 0) {
      failRemoteCommand("CUEGROUP: select a group or a cue in one (CUEGROUP MAKE groups the selection)");
      return;
    }
    if (sub == "UNGROUP") {
      ungroup(deckIndex, group);
      return;
    }
    if (sub == "MODE") {
      const std::string mode = parts.size() > 2 ? toUpper(parts[2]) : std::string();
      if (mode != "SEQUENCE" && mode != "LAYERS" && mode != "MOSAIC" && mode != "TIMELINE" && mode != "MULTIOUT") {
        failRemoteCommand("CUEGROUP MODE: SEQUENCE, LAYERS, MOSAIC, TIMELINE or MULTIOUT");
        return;
      }
      std::string token = mode;
      for (char& c : token) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      setGroupMode(deckIndex, group, token);
    } else if (sub == "START") {
      // START <seconds>: the selected cue's start in its TIMELINE group.
      const Cue& sel = deck.cues[static_cast<std::size_t>(deck.selectedIndex)];
      if (cueIsGroup(sel) || deck.cues[static_cast<std::size_t>(group)].groupMode != "timeline") {
        failRemoteCommand("CUEGROUP START: select a cue in a TIMELINE group");
        return;
      }
      double seconds = -1.0;
      try {
        seconds = parts.size() > 2 ? deckboy::core::utils::finiteStod(parts[2]) : -1.0;
      } catch (...) {
        seconds = -1.0;
      }
      if (seconds < 0.0 || seconds > 3600.0) {
        failRemoteCommand("CUEGROUP START: seconds from 0 to 3600");
        return;
      }
      setTimelineStart(deckIndex, deck.selectedIndex, seconds);
    } else if (sub == "LAYOUT") {
      const std::string layout = parts.size() > 2 ? toUpper(parts[2]) : std::string();
      if (layout != "GRID" && layout != "2UP" && layout != "7030" && layout != "QUAD") {
        failRemoteCommand("CUEGROUP LAYOUT: GRID, 2UP, 7030 or QUAD");
        return;
      }
      setGroupLayout(deckIndex, group, layout == "GRID" ? "grid" : layout == "2UP" ? "2up" : layout == "7030" ? "7030" : "quad");
    } else if (sub == "FOLD" || sub == "OPEN") {
      setGroupFolded(deckIndex, group, sub == "FOLD");
    } else if (sub != "STATUS") {
      failRemoteCommand("CUEGROUP: STATUS | MAKE | UNGROUP | MODE SEQUENCE|LAYERS|MOSAIC|TIMELINE|MULTIOUT | LAYOUT GRID|2UP|7030|QUAD | START <seconds> | FOLD | OPEN");
      return;
    }
    const Cue& g = deck.cues[static_cast<std::size_t>(group)];
    std::string list, starts;
    for (const int i : groupChildren(deck, group)) {
      list += (list.empty() ? "" : ",") + std::to_string(i + 1);
      std::ostringstream s;
      s << deck.cues[static_cast<std::size_t>(i)].groupStartSeconds;
      starts += (starts.empty() ? "" : ",") + s.str();
    }
    int leaving = 0;
    const std::string layers = layerStatusField(deckIndex, &leaving);
    remoteCommandDetail_ = "group " + std::to_string(group + 1) + " mode=" + g.groupMode + " cues=" + list +
                           " folded=" + (collapsedGroups_.count(g.id) ? "1" : "0") + " layout=" + mosaicLayoutOf(g) +
                           " layers=" + layers + " leaving=" + std::to_string(leaving) + " starts=" + starts +
                           " waiting=" + std::to_string(deckRuntimes_[static_cast<std::size_t>(deckIndex)].timelinePending.size());
  }
