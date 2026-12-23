// ============================================================================
// app_pip_composite.ipp — picture-in-picture and composite cues.
//
// What a PiP cue shows and where (its source, target cue, corner and size
// presets, the overlay runtimes that follow a deck), attached overlays, and a
// composite cue's preset, slot sources and audio slot.
//
// Part of class App — included inside the class body by app_cue_transport.ipp,
// at the place this code used to stand. Do NOT compile it separately.
// ============================================================================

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

