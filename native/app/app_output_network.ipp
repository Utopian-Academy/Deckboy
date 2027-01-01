// ============================================================================
// app_output_network.ipp — outputs that leave on a wire or a card.
//
// NDI (settings, video, audio, alpha key, tally and the switch-off action),
// DeckLink, Spout, SMPTE ST 2110 with PTP, and the NMOS node.
//
// Part of class App — included inside the class body by app_output_mgmt.ipp,
// at the place these functions used to stand. Do NOT compile it separately.
// ============================================================================

  bool ensureNdiRuntimeReady(std::string* errorMessage = nullptr) {
#if defined(DECKBOY_HAS_NDI_SDK)
    if (ndiApi_.ensureLoaded()) {
      return true;
    }
    if (errorMessage) {
      *errorMessage = ndiApi_.loadError;
    }
    return false;
#else
    if (errorMessage) {
      *errorMessage = "built without NDI SDK headers";
    }
    return false;
#endif
  }

  void applyOutputNdiSettings(int outputIndex, bool withToast) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return;
    }
    OutputTarget& output = project_.outputs[outputIndex];
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime) {
      if (output.enabled) {
        setOutputHealthState(outputIndex, OutputHealthState::Error, "ndi runtime unavailable");
      }
      return;
    }

#if defined(DECKBOY_HAS_NDI_SDK)
    auto clearFillSender = [&]() {
      if (runtime->ndiSender && ndiApi_.sendDestroyFn) {
        ndiApi_.sendDestroyFn(runtime->ndiSender);
      }
      runtime->ndiSender = nullptr;
      runtime->ndiSenderName.clear();
      runtime->ndiFrameBuffer.clear();
      runtime->ndiTallySeen = false;   // a new sender starts from its own first reading
      runtime->ndiAudioReadSamplesByDeck.clear();
      runtime->ndiAudioSampleRemainder = 0.0;
    };
    auto clearKeySender = [&]() {
      if (runtime->ndiKeySender && ndiApi_.sendDestroyFn) {
        ndiApi_.sendDestroyFn(runtime->ndiKeySender);
      }
      runtime->ndiKeySender = nullptr;
      runtime->ndiKeySenderName.clear();
      runtime->ndiKeyFrameBuffer.clear();
    };
    auto clearSenders = [&]() {
      clearFillSender();
      clearKeySender();
    };

    if (!output.ndiEnabled) {
      clearSenders();
      output.ndiKeyEnabled = false;
      if (output.enabled) {
        setOutputHealthState(outputIndex, OutputHealthState::Armed);
      }
      if (withToast) {
        triggerToast("ndi off");
      }
      return;
    }

    std::string loadError;
    if (!ensureNdiRuntimeReady(&loadError)) {
      output.ndiEnabled = false;
      output.ndiKeyEnabled = false;
      clearSenders();
      setOutputHealthState(outputIndex, OutputHealthState::Error,
                           loadError.empty() ? "ndi unavailable" : ("ndi unavailable: " + loadError));
      if (withToast) {
        triggerToast("ndi unavailable");
      }
      return;
    }

    if (trim(output.ndiSourceName).empty()) {
      output.ndiSourceName = defaultOutputNdiSourceName(output, outputIndex);
    }
    if (trim(output.ndiKeySourceName).empty()) {
      output.ndiKeySourceName = defaultOutputNdiKeySourceName(output, outputIndex);
    }

    clearSenders();

    NDIlib_send_create_t fillCreate {};
    fillCreate.p_ndi_name = output.ndiSourceName.c_str();
    fillCreate.p_groups = nullptr;
    fillCreate.clock_video = false;
    fillCreate.clock_audio = false;
    runtime->ndiSender = ndiApi_.sendCreateFn ? ndiApi_.sendCreateFn(&fillCreate) : nullptr;
    if (!runtime->ndiSender) {
      output.ndiEnabled = false;
      output.ndiKeyEnabled = false;
      setOutputHealthState(outputIndex, OutputHealthState::Error, "ndi sender failed");
      if (withToast) {
        triggerToast("ndi sender failed");
      }
      return;
    }
    runtime->ndiSenderName = output.ndiSourceName;
    primeOutputNdiAudioReadPositions(outputIndex, *runtime);
    runtime->ndiAudioSampleRemainder = 0.0;

    if (output.ndiKeyEnabled) {
      NDIlib_send_create_t keyCreate {};
      keyCreate.p_ndi_name = output.ndiKeySourceName.c_str();
      keyCreate.p_groups = nullptr;
      keyCreate.clock_video = false;
      keyCreate.clock_audio = false;
      runtime->ndiKeySender = ndiApi_.sendCreateFn ? ndiApi_.sendCreateFn(&keyCreate) : nullptr;
      if (!runtime->ndiKeySender) {
        output.ndiKeyEnabled = false;
      } else {
        runtime->ndiKeySenderName = output.ndiKeySourceName;
      }
    }
    if (output.enabled) {
      setOutputHealthState(outputIndex, OutputHealthState::Live);
    }

    if (withToast) {
      triggerToast("ndi: " + currentNdiOutputLabel());
    }
#else
    (void) output;
    (void) runtime;
    if (project_.outputs[outputIndex].enabled) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "ndi unsupported build");
    }
    if (withToast) {
      triggerToast("ndi unsupported build");
    }
#endif
  }

  void setFocusedOutputNdiEnabled(bool enabled) {
    normalizeProject(project_);
    if (project_.outputs.empty()) {
      return;
    }
    OutputTarget& output = focusedOutputMutable();
    if (output.ndiEnabled == enabled) {
      return;
    }
    // Enable path is operator-initiated by every path that reaches this
    // setter (UI toggle, hotkey, OSC command). Project file load writes
    // the field directly and never comes through here, so prompting here
    // never surprises a project being opened from disk.
    if (enabled && !ndiRuntimeAvailable()) {
      promptForNdiRuntime();
      return;
    }
    output.ndiEnabled = enabled;
    if (!output.ndiEnabled) {
      output.ndiKeyEnabled = false;
    }
    applyOutputNdiSettings(project_.focusedOutputIndex, true);
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  void toggleFocusedOutputNdi() {
    setFocusedOutputNdiEnabled(!focusedOutput().ndiEnabled);
  }

  // DeckLink enable wrapper — gates on deckLinkRuntimeAvailable() so the
  // dependency prompt fires from every operator-initiated path (settings
  // toggle, OSC command, hotkey if one ever exists). Project file load
  // writes the field directly and stays silent.
  void setFocusedOutputDeckLinkEnabled(bool enabled) {
    normalizeProject(project_);
    if (project_.outputs.empty()) {
      return;
    }
    OutputTarget& output = focusedOutputMutable();
    if (output.deckLinkEnabled == enabled) {
      return;
    }
    if (enabled && !deckLinkRuntimeAvailable()) {
      promptForDeckLinkRuntime();
      return;
    }
    output.deckLinkEnabled = enabled;
    if (!output.deckLinkEnabled) {
      auto& rt = outputRuntimes_[project_.focusedOutputIndex];
      shutdownOutputDeckLink(rt);
    }
    triggerToast(std::string("decklink: ") + (output.deckLinkEnabled ? "on" : "off"));
    markProjectDirty();
  }

  void toggleFocusedOutputDeckLink() {
    setFocusedOutputDeckLinkEnabled(!focusedOutput().deckLinkEnabled);
  }

  // SPOUT HAD NO SETTER AT ALL, and so no verb, no hotkey and no OSC path --
  // the only way to route an output to Spout was to edit the show file by
  // hand, which is how it was tested. NDI and DeckLink beside it have had
  // these since they were written.
  void setFocusedOutputSpoutEnabled(bool enabled) {
    normalizeProject(project_);
    if (project_.outputs.empty()) {
      return;
    }
    OutputTarget& output = focusedOutputMutable();
    if (output.spoutEnabled == enabled) {
      return;
    }
    output.spoutEnabled = enabled;
    // A sender with no name is invisible to a receiver, so give it one the
    // first time it is turned on rather than leaving that to be discovered.
    if (enabled && trim(output.spoutSenderName).empty()) {
      output.spoutSenderName = "Deckboy";
    }
    playUiSound(UiSoundEffect::Toggle);
    triggerToast(enabled ? ("spout: " + output.spoutSenderName) : "spout: off");
    markProjectDirty();
  }

  void setFocusedOutputSpoutName(const std::string& requestedName) {
    normalizeProject(project_);
    if (project_.outputs.empty()) {
      return;
    }
    OutputTarget& output = focusedOutputMutable();
    std::string normalized = trim(requestedName);
    if (normalized.empty()) {
      normalized = "Deckboy";
    }
    output.spoutSenderName = normalized;
    triggerToast("spout name: " + normalized);
    markProjectDirty();
  }

  void setFocusedOutputNdiName(const std::string& requestedName) {
    normalizeProject(project_);
    if (project_.outputs.empty()) {
      return;
    }
    OutputTarget& output = focusedOutputMutable();
    std::string normalized = trim(requestedName);
    if (normalized.empty()) {
      normalized = defaultOutputNdiSourceName(output, project_.focusedOutputIndex);
    }
    if (output.ndiSourceName == normalized) {
      return;
    }
    output.ndiSourceName = normalized;
    if (output.ndiEnabled) {
      applyOutputNdiSettings(project_.focusedOutputIndex, true);
    } else {
      triggerToast("ndi name: " + output.ndiSourceName);
    }
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  void setFocusedOutputNdiKeyEnabled(bool enabled) {
    normalizeProject(project_);
    if (project_.outputs.empty()) {
      return;
    }
    OutputTarget& output = focusedOutputMutable();
    if (output.ndiKeyEnabled == enabled && (!enabled || output.ndiEnabled)) {
      return;
    }
    // Enabling the key also implicitly enables the main NDI sender below,
    // so the runtime check applies to both sides of the path.
    if (enabled && !ndiRuntimeAvailable()) {
      promptForNdiRuntime();
      return;
    }
    if (enabled) {
      output.ndiEnabled = true;
      if (trim(output.ndiKeySourceName).empty()) {
        output.ndiKeySourceName = defaultOutputNdiKeySourceName(output, project_.focusedOutputIndex);
      }
    }
    output.ndiKeyEnabled = enabled;
    applyOutputNdiSettings(project_.focusedOutputIndex, true);
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  void toggleFocusedOutputNdiKey() {
    setFocusedOutputNdiKeyEnabled(!focusedOutput().ndiKeyEnabled);
  }

  void setFocusedOutputNdiKeyName(const std::string& requestedName) {
    normalizeProject(project_);
    if (project_.outputs.empty()) {
      return;
    }
    OutputTarget& output = focusedOutputMutable();
    std::string normalized = trim(requestedName);
    if (normalized.empty()) {
      normalized = defaultOutputNdiKeySourceName(output, project_.focusedOutputIndex);
    }
    if (output.ndiKeySourceName == normalized) {
      return;
    }
    output.ndiKeySourceName = normalized;
    if (output.ndiEnabled && output.ndiKeyEnabled) {
      applyOutputNdiSettings(project_.focusedOutputIndex, true);
    } else {
      triggerToast("ndi key name: " + output.ndiKeySourceName);
    }
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  void sendOutputNdiAudioFrame(int outputIndex, double fpsHint) {
#if defined(DECKBOY_HAS_NDI_SDK)
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->ndiSender || !ndiApi_.sendAudioInterleaved16sFn) {
      return;
    }
    std::vector<std::int16_t> samples = collectOutputAudioFrameSamples(
      outputIndex,
      runtime->ndiAudioReadSamplesByDeck,
      runtime->ndiAudioSampleRemainder,
      fpsHint);
    if (samples.empty()) {
      return;
    }
    constexpr int kChannels = 2;
    int sampleCount = static_cast<int>(samples.size() / static_cast<size_t>(kChannels));
    if (sampleCount <= 0) {
      return;
    }
    NDIlib_audio_frame_interleaved_16s_t frame {};
    frame.sample_rate = kAudioRate;
    frame.no_channels = kChannels;
    frame.no_samples = sampleCount;
    frame.timecode = NDIlib_send_timecode_synthesize;
    frame.reference_level = 0;
    frame.p_data = samples.data();
    ndiApi_.sendAudioInterleaved16sFn(runtime->ndiSender, &frame);
#else
    (void) outputIndex;
    (void) fpsHint;
#endif
  }

  // ── Going to air is the cue ─────────────────────────────────────────────
  //
  // An NDI receiver reports back to the sender whether it is showing that
  // source on program or preview. On a switched show that is the only signal
  // that matters: the operator's hands are on the switcher, and the roll should
  // start because the clip was just put to air -- not because somebody also
  // remembered to press GO on the playout machine.
  //
  // EDGE TRIGGERED, both ways. Tally is a level, and a level would re-fire the
  // take on every frame it stayed high; only the transition is an event. The
  // previous state is per output, because two outputs can be watched by two
  // different receivers and the one that changed is the one that means it.
  //
  // Nothing here happens unless the operator asked for it. A machine that
  // silently starts rolling because a receiver glanced at it is a worse show
  // than one that does nothing.
  //
  // WHAT IS NOT A CUT. A receiver sends its tally the moment it connects, so
  // a switcher that already has this source on program when the desk starts
  // (or when it reconnects) reports ON as it joins. That is the state the
  // switcher was in, not an operator putting the clip to air, and taking on
  // it is how a rehearsal becomes a broadcast. In the same way a receiver
  // that goes away (the network, a switcher restarting) takes its ON with it,
  // and running "when taken off air" for that would stop a clip on air. So a
  // change that arrives within kNdiTallyReceiverChangeMs of the receiver
  // count changing is remembered, not acted on. The first reading after the sender is made or the watch is turned on
  // is the starting state too. Before 2026-11-28 the "first reading" guard
  // sat after the no-change return, so it swallowed the first real cut
  // instead (a sender always reads OFF before anyone connects).
  // Measured 2026-11-28 (tools/check_ndi_tally.py, the desk's own log): a
  // receiver that joins or leaves on program changes the count and the tally
  // in the SAME reading on one computer. Over a network the tally rides the
  // connection right after it opens, so a few ms more. 500 ms covers that
  // with room; a cut less than half a second after a switcher connects is
  // read as its starting state.
  static constexpr Uint64 kNdiTallyReceiverChangeMs = 500;
  void pollOutputNdiTally(int outputIndex, OutputRuntime& outputRuntime) {
#if defined(DECKBOY_HAS_NDI_SDK)
    if (!project_.ndiTallyTriggerEnabled || !outputRuntime.ndiSender ||
        !ndiApi_.sendTallyFn) {
      outputRuntime.ndiTallySeen = false;   // turned back on: start again
      return;
    }
    NDIlib_tally_t tally {};
    // Zero timeout: this is polled from the render loop and must never block a
    // frame waiting on a receiver that has gone quiet. With no timeout the SDK
    // fills in the current tally whatever it returns (Processing.NDI.Send.h).
    ndiApi_.sendTallyFn(outputRuntime.ndiSender, &tally, 0);
    const bool onProgram = tally.on_program;
    const int receivers = ndiApi_.sendConnectionsFn
      ? std::max(0, ndiApi_.sendConnectionsFn(outputRuntime.ndiSender, 0)) : 0;
    const Uint64 now = SDL_GetTicks();
    const bool changed = !outputRuntime.ndiTallySeen || onProgram != outputRuntime.ndiTallyOnProgram ||
                         receivers != outputRuntime.ndiTallyReceivers;
    if (changed) {
      if (const char* logPath = std::getenv("DECKBOY_NDI_TALLY_LOG")) {
        if (FILE* f = std::fopen(logPath, "a")) {
          std::fprintf(f, "tally output %d program %d receivers %d ms %llu\n", outputIndex + 1,
                       onProgram ? 1 : 0, receivers, static_cast<unsigned long long>(now));
          std::fclose(f);
        }
      }
    }
    if (!outputRuntime.ndiTallySeen) {
      outputRuntime.ndiTallySeen = true;
      outputRuntime.ndiTallyOnProgram = onProgram;
      outputRuntime.ndiTallyReceivers = receivers;
      outputRuntime.ndiTallyQuietUntilMs = now + kNdiTallyReceiverChangeMs;
      return;
    }
    if (receivers != outputRuntime.ndiTallyReceivers) {
      outputRuntime.ndiTallyQuietUntilMs = now + kNdiTallyReceiverChangeMs;
    }
    outputRuntime.ndiTallyReceivers = receivers;
    if (onProgram == outputRuntime.ndiTallyOnProgram) {
      return;
    }
    outputRuntime.ndiTallyOnProgram = onProgram;
    if (now < outputRuntime.ndiTallyQuietUntilMs) {
      return;
    }
    handleTallyTransition(onProgram, "NDI");
#else
    (void)outputIndex;
    (void)outputRuntime;
#endif
  }

  // The switch-off vocabulary, in one place, so the label an operator reads and
  // the branch that runs can never drift apart.
  static const std::vector<std::string>& tallySwitchOffOrder() {
    static const std::vector<std::string> kOrder {
      "nothing", "next", "pause", "stop", "clear"};
    return kOrder;
  }

  static std::string tallySwitchOffLabel(const std::string& action) {
    if (action == "next") return "LOAD NEXT";
    if (action == "pause") return "PAUSE";
    if (action == "stop") return "STOP";
    if (action == "clear") return "CLEAR";
    return "NOTHING";
  }

  void cycleTallySwitchOffAction() {
    const auto& order = tallySwitchOffOrder();
    auto it = std::find(order.begin(), order.end(), project_.tallySwitchOffAction);
    const std::size_t next = (it == order.end()) ? 0
                                                 : (static_cast<std::size_t>(it - order.begin()) + 1) % order.size();
    project_.tallySwitchOffAction = order[next];
    markProjectDirty();
    triggerToast("off air: " + tallySwitchOffLabel(project_.tallySwitchOffAction));
  }

  // What a tally edge means, for every tally source there will ever be.
  //
  // Kept in one place deliberately: an ATEM's program bus and an NDI receiver's
  // tally are the same statement about the same show, and an operator who sets
  // "on switch-off: load next cue" must not have to discover that the two
  // integrations interpret it differently.
  void handleTallyTransition(bool onProgram, const char* sourceLabel) {
    if (onProgram) {
      handleRemoteCommand("TAKE");
      triggerToast(std::string(sourceLabel) + " tally: on program -- take");
      return;
    }
    const std::string& action = project_.tallySwitchOffAction;
    if (action == "next") {
      handleRemoteCommand("NEXT");
    } else if (action == "pause") {
      handleRemoteCommand("PAUSE");
    } else if (action == "stop") {
      handleRemoteCommand("STOP");
    } else if (action == "clear") {
      handleRemoteCommand("CLEAR");
    } else {
      return;   // "nothing" -- and nothing is a legitimate answer
    }
    triggerToast(std::string(sourceLabel) + " tally: off program -- " + action);
  }

  // ── The house frame ─────────────────────────────────────────────────────
  //
  // A matte and a bug belong to the SCREEN, not to what is playing on it. A
  // 2.39 letterbox or a station logo has to survive every cut, every clear and
  // every panic -- doing it with an overlay cue means attaching it to all of
  // them and losing it the moment anything goes wrong.
  //
  // Drawn into the output's own compositor while it is still the render target,
  // so it reaches the recording, the stream, NDI and the program monitor as
  // part of the one picture rather than as four separate near-misses.

  // The largest centred rect of `aspect` that fits inside w x h.
  //
  // Returns the whole frame for "off" or anything unparseable: an unrecognised
  // token must mean NO MASK. Guessing a ratio would black out part of a show
  // over a typo.
  static SDL_Rect matteContentRect(const std::string& aspect, int w, int h) {
    SDL_Rect full {0, 0, w, h};
    const std::string token = trim(aspect);
    if (token.empty() || toUpper(token) == "OFF" || w <= 0 || h <= 0) {
      return full;
    }
    double num = 0.0, den = 0.0;
    const std::size_t colon = token.find(':');
    if (colon == std::string::npos) {
      return full;
    }
    try {
      num = deckboy::core::utils::finiteStod(token.substr(0, colon));
      den = deckboy::core::utils::finiteStod(token.substr(colon + 1));
    } catch (...) {
      return full;
    }
    if (!(num > 0.0) || !(den > 0.0)) {
      return full;
    }
    const double want = num / den;
    const double have = static_cast<double>(w) / static_cast<double>(h);
    if (std::abs(want - have) < 0.0005) {
      return full;   // already that shape; no bars to draw
    }
    SDL_Rect out = full;
    if (want > have) {
      // Wider than the raster: bars top and bottom.
      out.h = std::max(1, static_cast<int>(std::lround(w / want)));
      out.y = (h - out.h) / 2;
    } else {
      // Taller: bars left and right.
      out.w = std::max(1, static_cast<int>(std::lround(h * want)));
      out.x = (w - out.w) / 2;
    }
    return out;
  }

  // Decode the overlay still once and keep it against the path it came from.
  //
  // Through the same ffmpeg single-frame decode every other still in Deckboy
  // uses, rather than a second image loader that would support a different set
  // of formats than the rest of the app.
  SDL_Texture* ensureOutputOverlayTexture(OutputRuntime& runtime, const std::string& path) {
    if (path.empty()) {
      if (runtime.overlayTexture) {
        SDL_DestroyTexture(runtime.overlayTexture);
        runtime.overlayTexture = nullptr;
      }
      runtime.overlayTexturePath.clear();
      return nullptr;
    }
    if (runtime.overlayTexture && runtime.overlayTexturePath == path) {
      return runtime.overlayTexture;
    }
    if (runtime.overlayTexture) {
      SDL_DestroyTexture(runtime.overlayTexture);
      runtime.overlayTexture = nullptr;
    }
    // Remembered even on failure, so a missing or unreadable file is attempted
    // once rather than on every frame for the length of the show.
    runtime.overlayTexturePath = path;
    if (!runtime.outputRenderer || deckRuntimes_.empty() || !deckRuntimes_[0].mediaEngine) {
      return nullptr;
    }
    ChildProcess decodeProcess;
    auto frame = deckRuntimes_[0].mediaEngine->decodeSingleFrame(
      decodeProcess, path, 0, 0, 0.0);
    if (!frame || frame->width <= 0 || frame->height <= 0 || frame->pixels.empty()) {
      triggerToast("overlay: could not read " + fs::path(path).filename().string(),
                   ToastKind::Warning, kToastReadableMs);
      return nullptr;
    }
    SDL_Texture* tex = deckboyCreateTexture(runtime.outputRenderer, SDL_PIXELFORMAT_RGBA32,
                                            SDL_TEXTUREACCESS_STATIC,
                                            frame->width, frame->height);
    if (!tex) {
      return nullptr;
    }
    // LINEAR, not the app default. This is scaled to the output raster and a
    // nearest-neighbour bug crawls with jagged edges.
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
    SDL_UpdateTexture(tex, nullptr, frame->pixels.data(), frame->width * 4);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    runtime.overlayTexture = tex;
    return tex;
  }

  void drawOutputMatteAndOverlay(int outputIndex, OutputRuntime& runtime,
                                 int renderW, int renderH) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size()) ||
        !runtime.outputRenderer) {
      return;
    }
    const OutputTarget& output = project_.outputs[outputIndex];

    // A mask in the matte slot ("mask:<id>"); matteContentRect reads that
    // token as no bars, so the two cannot both draw.
    drawMaskMatte(outputIndex, runtime, renderW, renderH);
    const SDL_Rect content = matteContentRect(output.matteAspect, renderW, renderH);
    const bool hasMatte = (content.w != renderW || content.h != renderH) &&
                          output.matteOpacity > 0.001;
    if (hasMatte) {
      const Uint8 alpha = static_cast<Uint8>(
        std::clamp(output.matteOpacity, 0.0, 1.0) * 255.0);
      SDL_SetRenderDrawBlendMode(runtime.outputRenderer, SDL_BLENDMODE_BLEND);
      SDL_SetRenderDrawColor(runtime.outputRenderer, 0, 0, 0, alpha);
      // All four, unconditionally: a rect of zero width or height draws
      // nothing, so the letterbox and pillarbox cases need no branch.
      const SDL_Rect bars[4] {
        {0, 0, renderW, content.y},
        {0, content.y + content.h, renderW, renderH - (content.y + content.h)},
        {0, content.y, content.x, content.h},
        {content.x + content.w, content.y, renderW - (content.x + content.w), content.h},
      };
      for (const SDL_Rect& bar : bars) {
        if (bar.w > 0 && bar.h > 0) {
          SDL_RenderFillRect(runtime.outputRenderer, &bar);
        }
      }
      SDL_SetRenderDrawBlendMode(runtime.outputRenderer, SDL_BLENDMODE_NONE);
    }

    if (output.overlayEnabled && !output.overlayImagePath.empty() &&
        output.overlayOpacity > 0.001) {
      if (SDL_Texture* tex = ensureOutputOverlayTexture(runtime, output.overlayImagePath)) {
        SDL_SetTextureAlphaMod(tex, static_cast<Uint8>(
          std::clamp(output.overlayOpacity, 0.0, 1.0) * 255.0));
        // OVER THE WHOLE RASTER, including any matte bars. A bug that sits in
        // the black of a letterbox is a normal thing to want, and a matte that
        // covered it would make the two features contradict each other.
        const SDL_Rect whole {0, 0, renderW, renderH};
        SDL_RenderTexture(runtime.outputRenderer, tex, nullptr, &whole);
      }
    } else if (!output.overlayEnabled && runtime.overlayTexture) {
      // Let go of the picture when it is switched off; a 4K still per output is
      // real memory to hold for something nobody is looking at.
      SDL_DestroyTexture(runtime.overlayTexture);
      runtime.overlayTexture = nullptr;
      runtime.overlayTexturePath.clear();
    }
  }

  void sendOutputNdiFrame(int outputIndex, OutputRuntime& outputRuntime, int width, int height, double fpsHint) {
#if defined(DECKBOY_HAS_NDI_SDK)
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size()) || !outputRuntime.outputRenderer) {
      return;
    }
    OutputTarget& output = project_.outputs[outputIndex];
    if (!output.ndiEnabled) {
      return;
    }
    if (!outputRuntime.ndiSender || (output.ndiKeyEnabled && !outputRuntime.ndiKeySender)) {
      applyOutputNdiSettings(outputIndex, false);
      if (!outputRuntime.ndiSender || (output.ndiKeyEnabled && !outputRuntime.ndiKeySender)) {
        return;
      }
    }
    const OutputRuntime::CapturedFrame* frameCapture = outputFrameForEgress(outputIndex, outputRuntime);
    if (!frameCapture || frameCapture->width <= 0 || frameCapture->height <= 0 || frameCapture->pixels.empty()) {
      frameCapture = ensureBlackOutputFrameForEgress(outputIndex, outputRuntime, width, height);
    }
    if (!frameCapture || frameCapture->width <= 0 || frameCapture->height <= 0 || frameCapture->pixels.empty()) {
      return;
    }
    width = frameCapture->width;
    height = frameCapture->height;

    size_t stride = static_cast<size_t>(width) * 4u;
    size_t frameBytes = stride * static_cast<size_t>(height);
    if (outputRuntime.ndiFrameBuffer.size() != frameBytes) {
      outputRuntime.ndiFrameBuffer.resize(frameBytes);
    }
    if (outputRuntime.ndiFrameBuffer.empty()) {
      return;
    }

    std::memcpy(outputRuntime.ndiFrameBuffer.data(), frameCapture->pixels.data(), frameBytes);

    int frameRateN = 30000;
    int frameRateD = 1000;
    if (std::isfinite(fpsHint) && fpsHint > 1.0) {
      frameRateN = std::max(1, static_cast<int>(std::round(fpsHint * 1000.0)));
    }

    NDIlib_video_frame_v2_t frame {};
    frame.xres = width;
    frame.yres = height;
    frame.FourCC = NDIlib_FourCC_video_type_BGRA;
    frame.frame_rate_N = frameRateN;
    frame.frame_rate_D = frameRateD;
    frame.picture_aspect_ratio = height > 0 ? static_cast<float>(width) / static_cast<float>(height) : (16.0f / 9.0f);
    frame.frame_format_type = NDIlib_frame_format_type_progressive;
    frame.timecode = NDIlib_send_timecode_synthesize;
    frame.p_data = outputRuntime.ndiFrameBuffer.data();
    frame.line_stride_in_bytes = static_cast<int>(stride);
    frame.p_metadata = nullptr;
    frame.timestamp = 0;
    ndiApi_.sendVideoFn(outputRuntime.ndiSender, &frame);

    if (output.ndiKeyEnabled && outputRuntime.ndiKeySender) {
      if (outputRuntime.ndiKeyFrameBuffer.size() != frameBytes) {
        outputRuntime.ndiKeyFrameBuffer.resize(frameBytes);
      }
      if (!outputRuntime.ndiKeyFrameBuffer.empty()) {
        for (size_t i = 0; i + 3 < outputRuntime.ndiFrameBuffer.size(); i += 4) {
          Uint8 a = outputRuntime.ndiFrameBuffer[i + 3];
          outputRuntime.ndiKeyFrameBuffer[i + 0] = a;
          outputRuntime.ndiKeyFrameBuffer[i + 1] = a;
          outputRuntime.ndiKeyFrameBuffer[i + 2] = a;
          outputRuntime.ndiKeyFrameBuffer[i + 3] = 255;
        }
        NDIlib_video_frame_v2_t keyFrame {};
        keyFrame.xres = width;
        keyFrame.yres = height;
        keyFrame.FourCC = NDIlib_FourCC_video_type_BGRA;
        keyFrame.frame_rate_N = frameRateN;
        keyFrame.frame_rate_D = frameRateD;
        keyFrame.picture_aspect_ratio = frame.picture_aspect_ratio;
        keyFrame.frame_format_type = NDIlib_frame_format_type_progressive;
        keyFrame.timecode = NDIlib_send_timecode_synthesize;
        keyFrame.p_data = outputRuntime.ndiKeyFrameBuffer.data();
        keyFrame.line_stride_in_bytes = static_cast<int>(stride);
        keyFrame.p_metadata = nullptr;
        keyFrame.timestamp = 0;
        ndiApi_.sendVideoFn(outputRuntime.ndiKeySender, &keyFrame);
      }
    }
    sendOutputNdiAudioFrame(outputIndex, fpsHint);
#else
    (void) outputIndex;
    (void) outputRuntime;
    (void) width;
    (void) height;
    (void) fpsHint;
#endif
  }

  void sendOutputDeckLinkFrame(int outputIndex, OutputRuntime& outputRuntime, int width, int height, double fpsHint) {
#if defined(DECKBOY_HAS_DECKLINK)
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size()) || !outputRuntime.outputRenderer) {
      return;
    }
    OutputTarget& output = project_.outputs[outputIndex];
    if (!output.deckLinkEnabled) {
      return;
    }
    // Lazy-init DeckLink output
    if (!outputRuntime.deckLinkOutput) {
      outputRuntime.deckLinkOutput = std::make_unique<deckboy::platform::video::DeckLinkOutput>();
    }
    if (!outputRuntime.deckLinkOutput->isInitialized()) {
      auto mode = deckboy::platform::video::parseDeckLinkMode(output.deckLinkMode);
      if (!outputRuntime.deckLinkOutput->init(output.deckLinkDeviceId, mode, output.deckLink10Bit)) {
        return;
      }
      outputRuntime.deckLinkAudioReadSamplesByDeck.clear();
      outputRuntime.programAudioStates.erase(&outputRuntime.deckLinkAudioReadSamplesByDeck);
      inputAudioRing_.primeEndPositions({0},
        outputRuntime.inputAudioReadSamplesBySink[&outputRuntime.deckLinkAudioReadSamplesByDeck]);
      outputRuntime.deckLinkAudioSampleRemainder = 0.0;
      deckAudioRing_.primeEndPositions(streamAudioDecksForOutput(outputIndex),
                                       outputRuntime.deckLinkAudioReadSamplesByDeck);
    }
    const OutputRuntime::CapturedFrame* frameCapture = outputFrameForEgress(outputIndex, outputRuntime);
    if (!frameCapture || frameCapture->width <= 0 || frameCapture->height <= 0 || frameCapture->pixels.empty()) {
      frameCapture = ensureBlackOutputFrameForEgress(outputIndex, outputRuntime, width, height);
    }
    if (!frameCapture || frameCapture->width <= 0 || frameCapture->height <= 0 || frameCapture->pixels.empty()) {
      return;
    }
    int fw = frameCapture->width;
    int fh = frameCapture->height;
    int stride = fw * 4;

    const auto audio = collectOutputAudioFrameSamples(outputIndex,
      outputRuntime.deckLinkAudioReadSamplesByDeck,
      outputRuntime.deckLinkAudioSampleRemainder, fpsHint);
    if (!audio.empty() && !outputRuntime.deckLinkOutput->sendAudio(
        audio.data(), static_cast<int>(audio.size() / 2), 48000, 2))
      setOutputHealthState(outputIndex, OutputHealthState::Recovering, "SDI audio scheduling failed");

    // HDR SDI: an HDR output on a 10-bit route sends its picture in its
    // signal, tagged Rec.2020 PQ/HLG. NOT TESTED ON A CARD (see
    // DeckLinkOutput::sendFrameHdr). Key+fill stays the SDR pair below.
    if (!output.deckLinkKeyFill && output.deckLink10Bit && outputHdrWireAvailable(outputRuntime)) {
      const int hw = outputRuntime.compositorWidth & ~1, hh = outputRuntime.compositorHeight & ~1;
      if (hw > 0 && hh > 0 && readHdrWireFrame(outputIndex, outputRuntime, hw, hh)) {
        if (!outputRuntime.deckLinkOutput->sendFrameHdr(
              reinterpret_cast<const std::uint16_t*>(outputRuntime.hdrWirePlanes.data()), hw, hh,
              hdrSignalHlg(outputIndex)))
          setOutputHealthState(outputIndex, OutputHealthState::Recovering, "SDI video scheduling failed");
        return;
      }
      // Nothing new from the ring yet: the card repeats its last frame. If the
      // GPU path has just retired, fall through and send SDR instead.
      if (outputHdrWireAvailable(outputRuntime)) return;
    }
    if (!output.deckLinkKeyFill) {
      if (!outputRuntime.deckLinkOutput->sendFrame(frameCapture->pixels.data(), fw, fh, stride))
        setOutputHealthState(outputIndex, OutputHealthState::Recovering, "SDI video scheduling failed");
      return;
    }

    // ── KEY + FILL ───────────────────────────────────────────────────────
    //
    // Two signals out of one composite. The FILL is the picture and the KEY
    // is a greyscale matte saying how opaque it is; a vision mixer downstream
    // lays the fill over its programme through the key.
    //
    // THE FILL IS PREMULTIPLIED. Every hardware keyer expects fill = RGB x
    // alpha: a half-transparent white goes out as mid grey at 50% key, not
    // white at 50% key. Sending straight RGB puts a bright fringe around
    // every soft edge, which is the classic "why does my lower third have a
    // halo" fault and is invisible until it is on air.
    //
    // Both buffers are kept on the runtime rather than allocated per frame:
    // at 1080p that would be sixteen megabytes of churn a frame.
    const std::size_t pixels = static_cast<std::size_t>(fw) * fh;
    const std::size_t bytes = pixels * 4;
    if (outputRuntime.deckLinkFillBuffer.size() != bytes) {
      outputRuntime.deckLinkFillBuffer.assign(bytes, 0);
    }
    if (outputRuntime.deckLinkKeyBuffer.size() != bytes) {
      outputRuntime.deckLinkKeyBuffer.assign(bytes, 0);
    }
    // The arithmetic lives in core so it can be checked without a card --
    // see splitKeyAndFill in output_runtime.hpp and its --smoke case.
    std::uint8_t* fill = outputRuntime.deckLinkFillBuffer.data();
    std::uint8_t* key = outputRuntime.deckLinkKeyBuffer.data();
    splitKeyAndFill(frameCapture->pixels.data(), pixels, fill, key);
    if (!outputRuntime.deckLinkOutput->sendFrame(fill, fw, fh, stride))
      setOutputHealthState(outputIndex, OutputHealthState::Recovering, "SDI fill scheduling failed");

    // The key goes out of a SECOND device. Without one there is nothing to
    // send it down, and sending only the fill would be worse than not
    // offering the mode -- the fill alone is a premultiplied picture on
    // black, which is not what the operator asked for and looks almost right.
    if (output.deckLinkKeyDeviceId < 0) {
      return;
    }
    if (!outputRuntime.deckLinkKeyOutput) {
      outputRuntime.deckLinkKeyOutput =
        std::make_unique<deckboy::platform::video::DeckLinkOutput>();
    }
    if (!outputRuntime.deckLinkKeyOutput->isInitialized()) {
      auto mode = deckboy::platform::video::parseDeckLinkMode(output.deckLinkMode);
      if (!outputRuntime.deckLinkKeyOutput->init(output.deckLinkKeyDeviceId, mode,
                                                 output.deckLink10Bit, false)) {
        return;
      }
    }
    if (!outputRuntime.deckLinkKeyOutput->sendFrame(key, fw, fh, stride))
      setOutputHealthState(outputIndex, OutputHealthState::Recovering, "SDI key scheduling failed");
#else
    (void) outputIndex;
    (void) outputRuntime;
    (void) width;
    (void) height;
    (void) fpsHint;
#endif
  }

  void shutdownOutputDeckLink(OutputRuntime& outputRuntime) {
#if defined(DECKBOY_HAS_DECKLINK)
    if (outputRuntime.deckLinkOutput) {
      outputRuntime.deckLinkOutput->shutdown();
      outputRuntime.deckLinkOutput.reset();
    }
    if (outputRuntime.deckLinkKeyOutput) {
      outputRuntime.deckLinkKeyOutput->shutdown();
      outputRuntime.deckLinkKeyOutput.reset();
    }
    outputRuntime.deckLinkFrameBuffer.clear();
    outputRuntime.deckLinkFillBuffer.clear();
    outputRuntime.deckLinkKeyBuffer.clear();
#else
    (void) outputRuntime;
#endif
  }

  // ── Spout output ──────────────────────────────────────────────────────────
  void sendOutputSpoutFrame(int outputIndex, OutputRuntime& outputRuntime, int width, int height) {
#if defined(DECKBOY_HAS_SPOUT)
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return;
    }
    const OutputTarget& output = project_.outputs[outputIndex];
    if (!output.spoutEnabled) {
      return;
    }
    // Lazy-init Spout sender
    if (!outputRuntime.spoutSender) {
      std::string name = trim(output.spoutSenderName);
      if (name.empty()) {
        name = "Deckboy Output " + std::to_string(outputIndex + 1);
      }
      outputRuntime.spoutSender = std::make_unique<deckboy::platform::video::SiphonSpoutSender>(name);
      if (!outputRuntime.spoutSender->init(width, height)) {
        std::cerr << "[Spout] Failed to init sender for output " << outputIndex << "\n";
        outputRuntime.spoutSender.reset();
        return;
      }
    }
    // Check if sender name changed
    std::string desiredName = trim(output.spoutSenderName);
    if (desiredName.empty()) {
      desiredName = "Deckboy Output " + std::to_string(outputIndex + 1);
    }
    if (outputRuntime.spoutSender->getName() != desiredName) {
      outputRuntime.spoutSender->setName(desiredName);
    }
    // Get the latest captured frame and send via Spout using the output texture
    if (!outputRuntime.outputRenderer) {
      return;
    }
    // Use the composited output texture from the render target
    const auto& frameCapture = outputRuntime.latestCapturedFrame;
    if (frameCapture.pixels.empty()) {
      return;
    }
    int fw = frameCapture.width;
    int fh = frameCapture.height;
    if (fw <= 0 || fh <= 0) {
      return;
    }
    // Straight out of the capture buffer, the way DeckLink and ST2110 below
    // are already fed. This used to build a streaming texture every frame,
    // copy the capture into it, and hand that over -- and the sender locked it
    // and copied the pixels back out to get to the bytes that were already
    // here. Two full-frame copies and a texture create/destroy per frame, some
    // 66MB of memcpy at 4K, for no change to the pixels.
    // DECKBOY_SPOUT_DUMP writes ONE frame of exactly what goes to the sender,
    // as a PPM, and says what the corners and the alpha are. When a receiver
    // shows the picture flipped or the wrong colour, the first question is
    // whether the fault is in what we sent or in how it was interpreted, and
    // that cannot be answered by looking at the receiver.
    static bool dumpedSpoutFrame = false;
    if (!dumpedSpoutFrame) {
      if (const char* dumpPath = std::getenv("DECKBOY_SPOUT_DUMP")) {
        // A PROPERLY LIT FRAME, not merely a non-black one. Requiring "any
        // content" caught the first frame of a fade-in -- 5% of the raster
        // lit -- and made a faithful render of a nearly-black picture look
        // like an effect that covers a quarter of the screen. The dump is
        // for judging what the output looks like, so it has to wait for a
        // frame worth judging.
        std::size_t litPixels = 0;
        const std::size_t pixelCount = frameCapture.pixels.size() / 4;
        for (std::size_t i = 0; i + 3 < frameCapture.pixels.size(); i += 4) {
          if (frameCapture.pixels[i] > 8 || frameCapture.pixels[i + 1] > 8 ||
              frameCapture.pixels[i + 2] > 8) {
            ++litPixels;
          }
        }
        if (pixelCount == 0 || litPixels * 5 < pixelCount) {
          return;   // under 20% lit: still fading in, or genuinely dark
        }
        dumpedSpoutFrame = true;
        const std::uint8_t* px = frameCapture.pixels.data();
        auto at = [&](int x, int y) { return px + (static_cast<std::size_t>(y) * fw + x) * 4; };
        std::fprintf(stderr,
          "spout-dump: %dx%d  BGRA bytes  topleft=%u,%u,%u,%u  "
          "topright=%u,%u,%u,%u  bottomleft=%u,%u,%u,%u\n",
          fw, fh,
          at(2, 2)[0], at(2, 2)[1], at(2, 2)[2], at(2, 2)[3],
          at(fw - 3, 2)[0], at(fw - 3, 2)[1], at(fw - 3, 2)[2], at(fw - 3, 2)[3],
          at(2, fh - 3)[0], at(2, fh - 3)[1], at(2, fh - 3)[2], at(2, fh - 3)[3]);
        if (std::FILE* f = std::fopen(dumpPath, "wb")) {
          std::fprintf(f, "P6\n%d %d\n255\n", fw, fh);
          std::vector<std::uint8_t> row(static_cast<std::size_t>(fw) * 3);
          for (int y = 0; y < fh; ++y) {
            const std::uint8_t* s = at(0, y);
            for (int x = 0; x < fw; ++x) {
              // BGRA in memory -> RGB out, so the PPM shows what the pixels
              // MEAN rather than repeating any confusion about their order.
              row[static_cast<std::size_t>(x) * 3 + 0] = s[x * 4 + 2];
              row[static_cast<std::size_t>(x) * 3 + 1] = s[x * 4 + 1];
              row[static_cast<std::size_t>(x) * 3 + 2] = s[x * 4 + 0];
            }
            std::fwrite(row.data(), 1, row.size(), f);
          }
          std::fclose(f);
          std::fprintf(stderr, "spout-dump: wrote %s\n", dumpPath);
        }
      }
    }
    outputRuntime.spoutSender->sendFrame(frameCapture.pixels.data(), fw, fh,
                                         fw * 4);
#else
    (void) outputIndex;
    (void) outputRuntime;
    (void) width;
    (void) height;
#endif
  }

  void shutdownOutputSpout(OutputRuntime& outputRuntime) {
#if defined(DECKBOY_HAS_SPOUT)
    if (outputRuntime.spoutSender) {
      outputRuntime.spoutSender->shutdown();
      outputRuntime.spoutSender.reset();
    }
#else
    (void) outputRuntime;
#endif
  }

  // ── ST 2110-20 egress ──────────────────────────────────────────────────────
  // Same shape as the Spout/DeckLink senders: lazily open on first frame,
  // reopen when the operator changes anything the socket or packetiser depends
  // on, and feed it the BGRA egress capture the other backends already use.
  void sendOutputSt2110Frame(int outputIndex, OutputRuntime& outputRuntime,
                             int width, int height, double fpsHint) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return;
    }
    const OutputTarget& output = project_.outputs[outputIndex];
    if (!output.st2110Enabled) {
      return;
    }
    const auto& frameCapture = outputRuntime.latestCapturedFrame;
    // AN HDR OUTPUT GOES OUT HDR: its compositor converted on the GPU to
    // 10-bit 4:2:2 in its signal (PQ or HLG), and the SDP says so. Where that
    // conversion is not available the route stays SDR, as before.
    const bool hdrWire = outputHdrWireAvailable(outputRuntime);
    if (!hdrWire && (frameCapture.pixels.empty() || frameCapture.width <= 0 || frameCapture.height <= 0)) {
      return;
    }
    // ST 2110-20 carries 4:2:2, so the raster must be an even number of pixels
    // wide — a half pgroup cannot be expressed on the wire.
    const int sendW = (hdrWire ? outputRuntime.compositorWidth : frameCapture.width) & ~1;
    const int sendH = hdrWire ? (outputRuntime.compositorHeight & ~1) : frameCapture.height;
    if (sendW <= 0 || sendH <= 0) {
      return;
    }

    using deckboy::platform::video::St2110Config;
    using deckboy::platform::video::St2110Sampling;
    St2110Config wanted;
    wanted.enabled = true;
    wanted.destinationAddress = trim(output.st2110Address).empty()
      ? std::string("239.20.10.1") : trim(output.st2110Address);
    wanted.interfaceAddress = trim(output.st2110Interface);
    wanted.destinationPort = std::clamp(output.st2110Port, 1, 65535);
    wanted.sourcePort = output.st2110VideoSourcePort;
    wanted.width = sendW;
    wanted.height = sendH;
    wanted.frameRate = st2110FrameRate(outputIndex, fpsHint);
    wanted.hdrTransfer = hdrWire ? (hdrSignalHlg(outputIndex) ? 2 : 1) : 0;
    wanted.sampling = output.st2110TenBit ? St2110Sampling::YCbCr422_10bit
                                          : St2110Sampling::YCbCr422_8bit;

    const bool videoWanted = output.st2110VideoMasterEnabled && output.st2110VideoRtpEnabled;
    const bool audioWanted = output.st2110AudioMasterEnabled && output.st2110AudioRtpEnabled;
    if (videoWanted || audioWanted) ensurePtpClientStarted();
    if (!videoWanted) outputRuntime.st2110Sender.reset();
    const bool needsReopen = videoWanted && (
      !outputRuntime.st2110Sender ||
      !outputRuntime.st2110Sender->isOpen() ||
      outputRuntime.st2110Sender->config().width != wanted.width ||
      outputRuntime.st2110Sender->config().height != wanted.height ||
      outputRuntime.st2110Sender->config().destinationAddress != wanted.destinationAddress ||
      outputRuntime.st2110Sender->config().interfaceAddress != wanted.interfaceAddress ||
      outputRuntime.st2110Sender->config().destinationPort != wanted.destinationPort ||
      outputRuntime.st2110Sender->config().sourcePort != wanted.sourcePort ||
      outputRuntime.st2110Sender->config().frameRate != wanted.frameRate ||
      outputRuntime.st2110Sender->config().sampling != wanted.sampling ||
      outputRuntime.st2110Sender->config().hdrTransfer != wanted.hdrTransfer);

    if (needsReopen) {
      outputRuntime.st2110Sender =
        std::make_unique<deckboy::platform::video::St2110Output>();
      outputRuntime.st2110Sender->setPtpClient(&ptpClient_);
      if (!outputRuntime.st2110Sender->open(wanted)) {
        triggerToast("st 2110: " + outputRuntime.st2110Sender->lastError());
        outputRuntime.st2110Sender.reset();
      }
    }
    // Each advertised essence has an independent transport and enable state.
    const auto audioCfg = st2110AudioConfigForOutput(outputIndex);
    if (!audioWanted) outputRuntime.st2110AudioSender.reset();
    if (audioWanted && (!outputRuntime.st2110AudioSender ||
        !outputRuntime.st2110AudioSender->isOpen() ||
        outputRuntime.st2110AudioSender->config().destinationAddress != audioCfg.destinationAddress ||
        outputRuntime.st2110AudioSender->config().destinationPort != audioCfg.destinationPort ||
        outputRuntime.st2110AudioSender->config().interfaceAddress != audioCfg.interfaceAddress ||
        outputRuntime.st2110AudioSender->config().sourcePort != audioCfg.sourcePort)) {
      auto audioSender = std::make_unique<deckboy::platform::video::St2110AudioOutput>();
      audioSender->setPtpClient(&ptpClient_);
      if (audioSender->open(audioCfg)) {
        outputRuntime.st2110AudioSender = std::move(audioSender);
      } else {
        // Audio failing must not take the video flow down with it.
        triggerToast("st 2110 audio: " + audioSender->lastError());
        outputRuntime.st2110AudioSender.reset();
      }
      outputRuntime.st2110AudioReadSamplesByDeck.clear();
      outputRuntime.programAudioStates.erase(&outputRuntime.st2110AudioReadSamplesByDeck);
      inputAudioRing_.primeEndPositions({0},
        outputRuntime.inputAudioReadSamplesBySink[&outputRuntime.st2110AudioReadSamplesByDeck]);
      outputRuntime.st2110AudioSampleRemainder = 0.0;
      deckAudioRing_.primeEndPositions(streamAudioDecksForOutput(outputIndex),
                                       outputRuntime.st2110AudioReadSamplesByDeck);
    }

    const int stride = frameCapture.width * 4;
    if (outputRuntime.st2110AudioSender) {
      const auto audio = collectOutputAudioFrameSamples(outputIndex,
        outputRuntime.st2110AudioReadSamplesByDeck,
        outputRuntime.st2110AudioSampleRemainder, fpsHint);
      if (!audio.empty()) outputRuntime.st2110AudioSender->pushSamples(audio.data(), audio.size() / 2);
    }
    if (outputRuntime.st2110Sender && hdrWire) {
      // Nothing new from the ring yet: send nothing this tick, as when the
      // capture repeats -- the receiver holds the last frame.
      if (readHdrWireFrame(outputIndex, outputRuntime, sendW, sendH)) {
        outputRuntime.st2110Sender->sendFrame16(
          reinterpret_cast<const std::uint16_t*>(outputRuntime.hdrWirePlanes.data()),
          outputRuntime.hdrWirePlanes.size() / 2);
      }
    } else if (outputRuntime.st2110Sender && !outputRuntime.st2110Sender->sendFrame(frameCapture.pixels.data(), stride)) {
      triggerToast("st 2110: " + outputRuntime.st2110Sender->lastError());
      outputRuntime.st2110Sender.reset();
    }
  }

  // ST 2110-20 IS A FIXED-RATE ESSENCE: the output's own rate (a set refresh,
  // else its display's), not the programme's -- a clip's 25 fps must not
  // reopen the flow, and the SDP must say what the sender paces at. The two
  // disagreed: the SDP said 30 while the sender paced at the display's 60.
  double st2110FrameRate(int outputIndex, double fpsHint) const {
    if (std::isfinite(project_.outputRefreshRateHz) && project_.outputRefreshRateHz > 1.0) {
      return std::clamp(project_.outputRefreshRateHz, 1.0, 120.0);
    }
    const double display = outputDisplayRefreshHz(outputIndex);
    if (display > 1.0) return display;
    return fpsHint > 1.0 ? fpsHint : 60000.0 / 1001.0;
  }

  // An HDR output can send HDR down a wire (ST 2110, SDI) when its compositor
  // is up and the GPU conversion has not been found missing.
  bool outputHdrWireAvailable(const OutputRuntime& runtime) const {
    return runtime.hdr && runtime.compositorTexture && !runtime.hdrWireUnavailable;
  }

  // The HDR output's picture as 16-bit 4:2:2 planes (luma, then Cb,Cr pairs;
  // P216's layout) in its signal, into runtime.hdrWirePlanes. False when the
  // ring has nothing new; a second of nothing retires the path, and the wire
  // goes back to SDR.
  bool readHdrWireFrame(int outputIndex, OutputRuntime& runtime, int width, int height) {
    if (runtime.hdrWireReadAtPresent == runtime.presentsCounted && !runtime.hdrWirePlanes.empty()) {
      return runtime.hdrWireLastRead;
    }
    runtime.hdrWireReadAtPresent = runtime.presentsCounted;
    runtime.hdrWireLastRead = readHdrWireFrameNow(outputIndex, runtime, width, height);
    return runtime.hdrWireLastRead;
  }
  bool readHdrWireFrameNow(int outputIndex, OutputRuntime& runtime, int width, int height) {
    if (!runtime.hdrWireReadback) {
      runtime.hdrWireReadback = deckboy::gpu::createHdrP010Readback(runtime.outputRenderer, width, height, true);
      if (!runtime.hdrWireReadback) {
        runtime.hdrWireUnavailable = true;
        std::cerr << "hdr-wire: no GPU conversion on this renderer; ST 2110 and SDI stay SDR" << std::endl;
        return false;
      }
    }
    const std::size_t bytes = static_cast<std::size_t>(width) * height * 4;
    if (runtime.hdrWirePlanes.size() != bytes) runtime.hdrWirePlanes.resize(bytes);
    if (deckboy::gpu::hdrP010ReadbackFrame(runtime.hdrWireReadback, runtime.compositorTexture,
                                           static_cast<float>(project_.hdrSdrWhiteNits), hdrSignalHlg(outputIndex),
                                           runtime.hdrWirePlanes.data(), bytes)) {
      runtime.hdrWireMisses = 0;
      return true;
    }
    if (++runtime.hdrWireMisses >= 30) {
      deckboy::gpu::destroyHdrP010Readback(runtime.hdrWireReadback);
      runtime.hdrWireReadback = nullptr;
      runtime.hdrWireUnavailable = true;
      std::cerr << "hdr-wire: GPU conversion produced nothing for 30 frames; ST 2110 and SDI go SDR" << std::endl;
    }
    return false;
  }

  // Lazy, once, and non-fatal on failure.
  void ensurePtpClientStarted() {
    if (ptpStartAttempted_ && ptpClient_.running()) {
      return;
    }
    if (ptpStartAttempted_ && !ptpClient_.running()) {
      return;  // already tried and failed; don't retry every frame
    }
    ptpStartAttempted_ = true;
    deckboy::platform::video::PtpConfig cfg;
    cfg.domain = std::clamp(project_.ptpDomain, 0, 127);
    if (!ptpClient_.start(cfg)) {
      triggerToast("ptp: " + ptpClient_.lastError() + " - using local clock");
    }
  }

  // One line for the settings panel: whether the media clock is traceable.
  std::string ptpStatusLabel() const {
    if (!ptpClient_.running()) {
      return "PTP: not running (local clock)";
    }
    if (!ptpClient_.locked()) {
      return "PTP: listening on domain " + std::to_string(project_.ptpDomain) + " (local clock)";
    }
    char buf[160];
    std::snprintf(buf, sizeof(buf), "PTP LOCKED  gm %s  domain %d  offset %+.3f ms  path %.0f us",
                  ptpClient_.grandmasterIdentity().c_str(),
                  project_.ptpDomain,
                  static_cast<double>(ptpClient_.offsetNanos()) / 1e6,
                  ptpClient_.meanPathDelayMicros());
    return buf;
  }

  void shutdownOutputSt2110(OutputRuntime& outputRuntime) {
    if (outputRuntime.st2110AudioSender) {
      // Sender ownership and input now stay on the main thread. close joins
      // the owned packet thread before the socket or buffers are destroyed.
      outputRuntime.st2110AudioSender->close();
      outputRuntime.st2110AudioSender.reset();
    }
    if (outputRuntime.st2110Sender) {
      outputRuntime.st2110Sender->close();
      outputRuntime.st2110Sender.reset();
    }
    outputRuntime.st2110AudioReadSamplesByDeck.clear();
    outputRuntime.st2110AudioSampleRemainder = 0.0;
  }

  // The ST 2110-20 config for one output, exactly as the sender would open it.
  // Single source of truth: both the SDP shown in settings and the SDP served
  // as the NMOS IS-05 transportfile come from here, so a receiver can never be
  // handed two different descriptions of the same flow.
  deckboy::platform::video::St2110Config st2110ConfigForOutput(int outputIndex) const {
    using deckboy::platform::video::St2110Config;
    using deckboy::platform::video::St2110Sampling;
    static const OutputTarget kFallback {};
    const bool valid = outputIndex >= 0 &&
                       outputIndex < static_cast<int>(project_.outputs.size());
    const OutputTarget& output = valid ? project_.outputs[outputIndex] : kFallback;
    auto [rasterW, rasterH] = outputRenderSizeForOutput(outputIndex);
    St2110Config cfg;
    cfg.destinationAddress = trim(output.st2110Address).empty()
      ? std::string("239.20.10.1") : trim(output.st2110Address);
    cfg.interfaceAddress = trim(output.st2110Interface);
    cfg.destinationPort = std::clamp(output.st2110Port, 1, 65535);
    cfg.sourcePort = output.st2110VideoSourcePort;
    cfg.width = std::max(2, rasterW & ~1);
    cfg.height = std::max(1, rasterH);
    cfg.frameRate = st2110FrameRate(outputIndex, 0.0);
    cfg.sampling = output.st2110TenBit ? St2110Sampling::YCbCr422_10bit
                                       : St2110Sampling::YCbCr422_8bit;
    // What sendOutputSt2110Frame will actually send, so the SDP a receiver
    // (or NMOS) is given matches the wire.
    if (const OutputRuntime* rt = runtimeForOutput(outputIndex); rt && outputHdrWireAvailable(*rt)) {
      cfg.hdrTransfer = hdrSignalHlg(outputIndex) ? 2 : 1;
      cfg.width = std::max(2, rt->compositorWidth & ~1);
      cfg.height = std::max(2, rt->compositorHeight & ~1);
    }
    return cfg;
  }

  deckboy::platform::video::St2110AudioConfig st2110AudioConfigForOutput(int outputIndex) const {
    const OutputTarget& output = project_.outputs[outputIndex];
    const auto video = st2110ConfigForOutput(outputIndex);
    deckboy::platform::video::St2110AudioConfig cfg;
    cfg.destinationAddress = output.st2110AudioAddress.empty()
      ? video.destinationAddress : output.st2110AudioAddress;
    cfg.destinationPort = output.st2110AudioPort > 0
      ? output.st2110AudioPort : std::min(65535, video.destinationPort + 2);
    cfg.interfaceAddress = output.st2110AudioInterface.empty()
      ? video.interfaceAddress : output.st2110AudioInterface;
    cfg.sourcePort = output.st2110AudioSourcePort;
    return cfg;
  }

  std::string outputSt2110Sdp(int outputIndex) {
    return deckboy::platform::video::st2110BuildSdp(
      st2110ConfigForOutput(outputIndex), deskLabel() + " " + outputLabel(outputIndex),
      ptpClient_.locked(), ptpClient_.grandmasterIdentity(), project_.ptpDomain);
  }

  // The SDP a receiver needs. Surfaced in settings so the operator can copy it
  // to the receiving device by hand — still the fallback when no NMOS registry
  // is configured, or when the receiving device predates IS-05.
  std::string focusedOutputSt2110Sdp() {
    return outputSt2110Sdp(project_.focusedOutputIndex);
  }

  // ── NMOS ──────────────────────────────────────────────────────────────────
  // Build the sender list the node advertises: every output with ST 2110 armed
  // contributes a video sender, and a paired audio sender on the +2 port that
  // shutdownOutputSt2110/ensureOutputSt2110 use by convention.
  std::vector<deckboy::platform::video::NmosSenderInfo> nmosSenderSnapshot() {
    using deckboy::platform::video::NmosFormat;
    using deckboy::platform::video::NmosSenderInfo;
    std::vector<NmosSenderInfo> senders;
    for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
      const OutputTarget& output = project_.outputs[i];
      if (!output.st2110Enabled) {
        continue;
      }
      const auto cfg = st2110ConfigForOutput(i);
      const std::string label = outputLabel(i);
      const OutputRuntime* runtime = runtimeForOutput(i);

      NmosSenderInfo video;
      // The key is the stable identity seed. It must depend ONLY on which
      // output this is — fold in the address or the label and every retune
      // would look like a brand new sender to every controller that has us
      // saved.
      video.key = "output-" + std::to_string(i) + "-video";
      video.label = deskLabel() + " " + label;
      video.description = "Deckboy programme output " + std::to_string(i + 1);
      video.format = NmosFormat::Video;
      video.destinationAddress = cfg.destinationAddress;
      video.destinationPort = cfg.destinationPort;
      video.sourceAddress = cfg.interfaceAddress;
      video.sourcePort = runtime && runtime->st2110Sender
        ? runtime->st2110Sender->boundSourcePort() : cfg.sourcePort;
      video.masterEnabled = output.st2110Enabled && output.st2110VideoMasterEnabled;
      video.rtpEnabled = output.st2110VideoRtpEnabled;
      video.active = runtime && runtime->st2110Sender && runtime->st2110Sender->isOpen();
      video.width = cfg.width;
      video.height = cfg.height;
      video.frameRate = cfg.frameRate;
      video.bitDepth = output.st2110TenBit ? 10 : 8;
      video.sdp = outputSt2110Sdp(i);
      senders.push_back(std::move(video));

      const auto audioCfg = st2110AudioConfigForOutput(i);

      NmosSenderInfo audio;
      audio.key = "output-" + std::to_string(i) + "-audio";
      audio.label = deskLabel() + " " + label + " Audio";
      audio.description = "Deckboy programme output " + std::to_string(i + 1) + " audio";
      audio.format = NmosFormat::Audio;
      audio.destinationAddress = audioCfg.destinationAddress;
      audio.destinationPort = audioCfg.destinationPort;
      audio.sourceAddress = audioCfg.interfaceAddress;
      audio.sourcePort = runtime && runtime->st2110AudioSender
        ? runtime->st2110AudioSender->boundSourcePort() : audioCfg.sourcePort;
      audio.masterEnabled = output.st2110Enabled && output.st2110AudioMasterEnabled;
      audio.rtpEnabled = output.st2110AudioRtpEnabled;
      audio.active = runtime && runtime->st2110AudioSender && runtime->st2110AudioSender->isOpen();
      audio.channels = 2;
      audio.sampleRate = 48000;
      audio.sdp = deckboy::platform::video::st2110BuildAudioSdp(
        audioCfg, deskLabel() + " " + label + " Audio", ptpClient_.locked(),
        ptpClient_.grandmasterIdentity(), project_.ptpDomain);
      senders.push_back(std::move(audio));
    }
    return senders;
  }

  // Map a sender key back to the output it came from. Returns -1 if the key is
  // not one we minted.
  int nmosOutputIndexForKey(const std::string& key) const {
    if (key.rfind("output-", 0) != 0) {
      return -1;
    }
    const std::size_t dash = key.find('-', 7);
    if (dash == std::string::npos) {
      return -1;
    }
    const int index = std::atoi(key.substr(7, dash - 7).c_str());
    if (index < 0 || index >= static_cast<int>(project_.outputs.size())) {
      return -1;
    }
    return index;
  }

  // Main thread. Drains IS-05 patches queued by the node's HTTP thread and
  // really applies them, then wakes whoever is blocked waiting on the result.
  void applyPendingNmosPatches() {
    std::vector<std::shared_ptr<PendingNmosPatch>> batch;
    {
      std::lock_guard<std::mutex> lock(nmosPatchMutex_);
      if (nmosPendingPatches_.empty()) {
        return;
      }
      batch.swap(nmosPendingPatches_);
    }
    for (auto& pending : batch) {
      const auto& patch = pending->patch;
      const int index = nmosOutputIndexForKey(patch.senderKey);
      bool applied = false;
      if (index >= 0) {
        OutputTarget& output = project_.outputs[index];
        const OutputTarget previous = output;
        const auto previousAudio = st2110AudioConfigForOutput(index);
        const bool isAudioLeg = patch.senderKey.find("-audio") != std::string::npos;
        if (patch.destinationChanged) {
          if (isAudioLeg) {
            output.st2110AudioAddress = patch.destinationAddress;
            output.st2110AudioPort = patch.destinationPort;
          } else {
            output.st2110AudioAddress = previousAudio.destinationAddress;
            output.st2110AudioPort = previousAudio.destinationPort;
            output.st2110Address = patch.destinationAddress;
            output.st2110Port = patch.destinationPort;
          }
        }
        if (patch.masterEnableChanged) {
          (isAudioLeg ? output.st2110AudioMasterEnabled : output.st2110VideoMasterEnabled) = patch.masterEnable;
          if (patch.masterEnable) {
            output.st2110Enabled = true;
            output.enabled = true;
          }
        }
        if (patch.rtpEnabledChanged)
          (isAudioLeg ? output.st2110AudioRtpEnabled : output.st2110VideoRtpEnabled) = patch.rtpEnabled;
        if (patch.sourceChanged) {
          if (!isAudioLeg && output.st2110AudioInterface.empty())
            output.st2110AudioInterface = previousAudio.interfaceAddress.empty()
              ? "0.0.0.0" : previousAudio.interfaceAddress;
          (isAudioLeg ? output.st2110AudioInterface : output.st2110Interface) = patch.sourceAddress;
          (isAudioLeg ? output.st2110AudioSourcePort : output.st2110VideoSourcePort) = patch.sourcePort;
        }
        if (patch.destinationChanged || patch.masterEnableChanged || patch.sourceChanged || patch.rtpEnabledChanged) {
          // Bind the requested transport before acknowledging activation.
          // Audio and video retain independent sockets and enable states.
          applied = false;
          if (OutputRuntime* runtime = runtimeForOutput(index)) {
            if (isAudioLeg) {
              runtime->st2110AudioSender.reset();
              applied = true;
              if (output.st2110Enabled && output.st2110AudioMasterEnabled && output.st2110AudioRtpEnabled) {
                auto candidate = std::make_unique<deckboy::platform::video::St2110AudioOutput>();
                candidate->setPtpClient(&ptpClient_);
                applied = candidate->open(st2110AudioConfigForOutput(index));
                if (applied) {
                  runtime->st2110AudioSender = std::move(candidate);
                  runtime->st2110AudioSampleRemainder = 0.0;
                  deckAudioRing_.primeEndPositions(streamAudioDecksForOutput(index),
                    runtime->st2110AudioReadSamplesByDeck);
                }
              }
            } else {
              runtime->st2110Sender.reset();
              applied = true;
              if (output.st2110Enabled && output.st2110VideoMasterEnabled && output.st2110VideoRtpEnabled) {
                auto candidate = std::make_unique<deckboy::platform::video::St2110Output>();
                candidate->setPtpClient(&ptpClient_);
                applied = candidate->open(st2110ConfigForOutput(index));
                if (applied) runtime->st2110Sender = std::move(candidate);
              }
            }
          }
          if (applied) {
            if (previous.enabled != output.enabled) applyOutputDisplaySelection(index);
            markProjectDirty();
          } else output = previous;
        } else {
          applied = true;
        }
      }
      {
        std::lock_guard<std::mutex> lock(nmosPatchMutex_);
        pending->applied = applied;
        pending->done = true;
      }
    }
    nmosPatchCv_.notify_all();
  }

  // Stopping the node JOINS its HTTP thread — and that thread may be parked in
  // the patch handler waiting for this very thread to apply its change. Joining
  // without releasing it first is a straight deadlock (it would eventually
  // break on the handler's 2s timeout, but a 2s freeze on every settings change
  // is not acceptable either). So: fail every waiter, wake them, then join.
  void shutdownNmosNode() {
    {
      std::lock_guard<std::mutex> lock(nmosPatchMutex_);
      for (auto& pending : nmosPendingPatches_) {
        pending->applied = false;
        pending->done = true;
      }
      nmosPendingPatches_.clear();
    }
    nmosPatchCv_.notify_all();
    nmosNode_.stop();
    nmosStarted_ = false;
  }

  // Called every update tick. Starts, stops and refreshes the node to match
  // the project. Cheap when nothing changed — setSenders() early-outs on an
  // unchanged list, so this does not spam the registry at frame rate.
  void syncNmosNode() {
    // Hard early-out for the overwhelmingly common case: NMOS off and never
    // started. This runs on every update tick, and a show that never touches
    // ST 2110 should not pay a mutex acquisition per frame for a subsystem it
    // is not using. Two bool loads and out.
    if (!project_.nmosEnabled && !nmosStarted_) {
      return;
    }
    applyPendingNmosPatches();

    const bool wantRunning = project_.nmosEnabled;
    const int wantPort = std::clamp(project_.nmosPort, 1, 65535);
    // NMOS only means anything if the node is reachable. With LOCAL ONLY the
    // listener binds 127.0.0.1, so registering would publish an href to the
    // machine's LAN address that nothing on the network can open — a
    // controller would find the sender, try to fetch its transport file, and
    // fail. Refusing to register is the honest behaviour; the operator sees
    // why in the status line and flips REMOTE ON in the Network tab. A blank
    // registry under LOCAL ONLY reaches the node as blank, and the node does
    // not run discovery without the remote network either.
    nmosLocalOnlyBlocked_ = wantRunning && !project_.allowRemoteNetwork &&
                            !trim(project_.nmosRegistryUrl).empty();
    const std::string wantRegistry =
      nmosLocalOnlyBlocked_ ? std::string() : trim(project_.nmosRegistryUrl);

    // A port or registry change needs a genuine restart — the listen socket is
    // already bound and the registry client caches the parsed URL.
    const bool settingsMoved =
      nmosStarted_ && (wantPort != nmosLastPort_ || wantRegistry != nmosLastRegistry_ ||
                      project_.allowRemoteNetwork != nmosLastAllowRemote_ ||
                      deskLabel() != nmosLastLabel_);   // re-register under the desk's new name

    if ((!wantRunning && nmosStarted_) || settingsMoved) {
      shutdownNmosNode();
    }

    if (wantRunning && !nmosStarted_) {
      deckboy::platform::video::NmosConfig cfg;
      cfg.enabled = true;
      cfg.registryUrl = wantRegistry;
      cfg.nodePort = wantPort;
      cfg.label = deskLabel();   // shown; the node's id does not follow it (nmos_node.cpp)
      cfg.interfaceName = trim(project_.nmosInterfaceName).empty()
        ? std::string("eth0") : trim(project_.nmosInterfaceName);
      cfg.allowRemote = project_.allowRemoteNetwork;
      cfg.ptpLocked = ptpClient_.locked();
      cfg.ptpGrandmaster = ptpClient_.grandmasterIdentity();
      nmosNode_.setPatchHandler([this](const deckboy::platform::video::NmosSenderPatch& patch) {
        auto pending = std::make_shared<PendingNmosPatch>();
        pending->patch = patch;
        {
          std::lock_guard<std::mutex> lock(nmosPatchMutex_);
          nmosPendingPatches_.push_back(pending);
        }
        // Block until the main thread has really done it. Two seconds is far
        // longer than a frame; if we time out the app is wedged and reporting
        // failure to the controller is the truthful answer.
        std::unique_lock<std::mutex> lock(nmosPatchMutex_);
        const bool settled = nmosPatchCv_.wait_for(
          lock, std::chrono::seconds(2), [&pending]() { return pending->done; });
        return settled && pending->applied;
      });
      if (!nmosNode_.start(cfg)) {
        triggerToast("nmos: " + nmosNode_.lastError());
        project_.nmosEnabled = false;   // don't retry every tick against a bound port
        return;
      }
      nmosStarted_ = true;
      nmosLastPort_ = wantPort;
      nmosLastRegistry_ = wantRegistry;
      nmosLastAllowRemote_ = project_.allowRemoteNetwork;
      nmosLastLabel_ = cfg.label;
    }

    if (!nmosStarted_) {
      return;
    }
    nmosNode_.setPtpState(ptpClient_.locked(), ptpClient_.grandmasterIdentity());
    nmosNode_.setSenders(nmosSenderSnapshot());
  }

  // One line for the settings panel.
  std::string nmosStatusLabel() const {
    if (!project_.nmosEnabled) {
      return "NMOS: off";
    }
    if (!nmosStarted_ || !nmosNode_.httpReady()) {
      return "NMOS: not running";
    }
    if (nmosLocalOnlyBlocked_) {
      return "NMOS: NOT registering - network is LOCAL ONLY (turn REMOTE ON to publish)";
    }
    if (!project_.allowRemoteNetwork && trim(project_.nmosRegistryUrl).empty()) {
      return "NMOS: discovery needs the remote network allowed";
    }
    const int senders = nmosNode_.senderCount();
    if (trim(project_.nmosRegistryUrl).empty() && nmosNode_.registryUrl().empty()) {
      return nmosNode_.lastError().empty() ? "NMOS: searching for a registry (mDNS)" : nmosNode_.lastError();
    }
    if (!nmosNode_.registered()) {
      return "NMOS: registering... " + nmosNode_.lastError();
    }
    char buf[160];
    std::snprintf(buf, sizeof(buf), "NMOS REGISTERED  %d sender%s  %llu heartbeat%s",
                  senders, senders == 1 ? "" : "s",
                  static_cast<unsigned long long>(nmosNode_.heartbeatCount()),
                  nmosNode_.heartbeatCount() == 1 ? "" : "s");
    return buf;
  }

  int ndiConnectionCountForOutput(int outputIndex) const {
#if defined(DECKBOY_HAS_NDI_SDK)
    const OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->ndiSender || !ndiApi_.sendConnectionsFn) {
      return 0;
    }
    return std::max(0, ndiApi_.sendConnectionsFn(runtime->ndiSender, 0));
#else
    (void) outputIndex;
    return 0;
#endif
  }

  int ndiKeyConnectionCountForOutput(int outputIndex) const {
#if defined(DECKBOY_HAS_NDI_SDK)
    const OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->ndiKeySender || !ndiApi_.sendConnectionsFn) {
      return 0;
    }
    return std::max(0, ndiApi_.sendConnectionsFn(runtime->ndiKeySender, 0));
#else
    (void) outputIndex;
    return 0;
#endif
  }

