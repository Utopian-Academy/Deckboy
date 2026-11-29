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
    engine->setSignalEndOnHold(!last || cueAdvancesWhenFinished(deck.cues[static_cast<std::size_t>(group)]));
  }

  // In a SEQUENCE group: the child after this one, or -1 after the last.
  int sequenceNextChild(const Deck& deck, int childIndex) const {
    if (childIndex < 0 || childIndex >= static_cast<int>(deck.cues.size())) return -1;
    const Cue& child = deck.cues[static_cast<std::size_t>(childIndex)];
    const int group = groupIndexOf(deck, child.groupId);
    if (group < 0 || deck.cues[static_cast<std::size_t>(group)].groupMode != "sequence") return -1;
    const std::vector<int> children = groupChildren(deck, group);
    auto it = std::find(children.begin(), children.end(), childIndex);
    if (it == children.end() || ++it == children.end()) return -1;
    return *it;
  }

  // How long a group runs: SEQUENCE, its children end to end; MULTI-OUT, its
  // longest child. 0 while any child holds (no length of its own).
  double groupDurationSeconds(const Deck& deck, int groupIndex) const {
    const std::vector<int> children = groupChildren(deck, groupIndex);
    const bool sequence = deck.cues[static_cast<std::size_t>(groupIndex)].groupMode == "sequence";
    double total = 0.0;
    for (const int i : children) {
      const Cue& c = deck.cues[static_cast<std::size_t>(i)];
      const double length = (c.kind == CueKind::Video || c.kind == CueKind::Audio) ? c.duration : c.stillDurationSeconds;
      if (length <= 0.0) return 0.0;
      total = sequence ? total + length : std::max(total, length);
    }
    return total;
  }

  static std::string groupModeLabel(const std::string& mode) {
    return mode == "multiout" ? "MULTI-OUT" : "SEQUENCE";
  }

  // MAKE GROUP from the selection (Mitti: "Make Playback Group"): a group cue
  // where the first selected cue was, the selected cues straight under it in
  // their order. Separators, groups and cues already in a group stay out:
  // no group inside a group.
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
    if (group.groupMode == "multiout") {
      // Every output its own child, together, each in its output's lane.
      const int outputs = static_cast<int>(project_.outputs.size());
      for (int n = 0; n < static_cast<int>(children.size()) && n < outputs; ++n) {
        selectOnlyCue(deck, children[static_cast<std::size_t>(n)]);
        takeIntoLane(deckIndex, n, autoplay, useTransition, suppressIncomingFadeIn, false);
      }
      if (static_cast<int>(children.size()) > outputs) {
        triggerToast(deckboy::core::i18n::format("this group has {1} cues and {2} outputs: the rest are not shown",
                                                 {std::to_string(children.size()), std::to_string(outputs)}),
                     ToastKind::Warning, kToastReadableMs);
      }
      selectOnlyCue(deck, groupIndex);
      return;
    }
    // SEQUENCE: the first child, on the playlist's own engine; the rest follow
    // as each ends (app_update.ipp, sequenceNextChild).
    selectOnlyCue(deck, children.front());
    takeSelected(autoplay, useTransition, suppressIncomingFadeIn, true);
    markSequenceChildOnAir(deckIndex);
    selectOnlyCue(deck, groupIndex);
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
      if (mode != "SEQUENCE" && mode != "MULTIOUT") {
        failRemoteCommand("CUEGROUP MODE: SEQUENCE or MULTIOUT");
        return;
      }
      setGroupMode(deckIndex, group, mode == "MULTIOUT" ? "multiout" : "sequence");
    } else if (sub == "FOLD" || sub == "OPEN") {
      setGroupFolded(deckIndex, group, sub == "FOLD");
    } else if (sub != "STATUS") {
      failRemoteCommand("CUEGROUP: STATUS | MAKE | UNGROUP | MODE SEQUENCE|MULTIOUT | FOLD | OPEN");
      return;
    }
    const Cue& g = deck.cues[static_cast<std::size_t>(group)];
    std::string list;
    for (const int i : groupChildren(deck, group)) list += (list.empty() ? "" : ",") + std::to_string(i + 1);
    remoteCommandDetail_ = "group " + std::to_string(group + 1) + " mode=" + g.groupMode + " cues=" + list +
                           " folded=" + (collapsedGroups_.count(g.id) ? "1" : "0");
  }
