// ============================================================================
// app_output_mgmt.ipp — Output window and stream lifecycle management.
//
// Manages the complete lifecycle of output destinations: SDL windows, ffmpeg
// streams, NDI senders, and DeckLink card outputs. Two parts live in their own
// files and are included below at the place their code used to stand:
//   app_output_egress.ipp  — recording, streams, the stream writer, preview tap
//   app_output_network.ipp — NDI, DeckLink, Spout, ST 2110, NMOS
//
// Output window management:
//   setFocusedOutputEnabled()       — arm/disarm an output destination
//   addOutput() / removeOutput()    — add/remove output targets
//   applyOutputDisplaySelection()   — configure display/monitor assignment
//   setOutputFullscreen()           — toggle fullscreen on output windows
//
// Stream writer:
//   startStreamWriter()     — spawn ffmpeg subprocess for SRT/RTMP streaming
//   stopStreamWriter()      — shut down the stream writer thread
//   queueStreamPacket()     — push a captured frame + audio to the writer
//   streamWriterLoop()      — background thread: reads packets, pipes to ffmpeg
//
// NDI output:
//   initNdiSender()         — create NDI sender via dynamic library
//   shutdownNdiSender()     — destroy NDI sender
//   sendNdiFrame()          — send BGRA frame to NDI
//
// DeckLink output:
//   initDeckLinkOutput()    — open DeckLink device, set mode
//   shutdownDeckLinkOutput() — release DeckLink resources
//   sendDeckLinkFrame()     — convert and send frame to DeckLink card
//
// Output health state machine:
//   Off → Armed → Live → (Error → Recovering → Live)
//
// Part of class App — included inside the class body in main.cpp.
// Do NOT compile this file separately.
// ============================================================================

  // Enable or disable the focused output. A window output goes fullscreen.
  // It LEAVES THE VIDEO SIZE ALONE (James, 2026-11-13). It used to switch a
  // show with a fixed size (VIDEO 1920X1080) to the display's own size
  // ("auto native"), which re-sized every output mid-show: a recording was
  // fed frames of a new size, NDI and streams changed resolution, and a 4K
  // screen made the show render 4K nobody asked for. The fixed-size picture
  // is shown scaled to the screen, as it is whenever the two differ.
  bool setFocusedOutputEnabled(bool enabled, bool autoFullscreenWhenEnabling = true) {
    normalizeProject(project_);
    if (project_.outputs.empty()) {
      return false;
    }
    int outputIndex = std::clamp(project_.focusedOutputIndex, 0, static_cast<int>(project_.outputs.size()) - 1);
    OutputTarget& output = project_.outputs[outputIndex];
    // A window someone sees: not NO SCREEN, whose type is still the picture
    // it draws (turned on, it was fullscreening its hidden window).
    bool windowOutput = normalizeOutputType(output.outputType) == "window" && !output.noScreen;

    if (output.enabled == enabled) {
      if (enabled) {
        setOutputHealthState(outputIndex, OutputHealthState::Recovering,
                             windowOutput ? "reasserting fullscreen" : "restarting egress");
        setOutputRecoveryPausedByEscape(outputIndex, false);
        if (windowOutput) {
          bool recovered = recoverWindowOutputIfNeeded(outputIndex, true);
          if (!recovered) {
            bool fullscreenOk = enableOutputFullscreen(outputIndex, false);
            if (fullscreenOk) {
              setOutputHealthState(outputIndex, OutputHealthState::Live);
              triggerToast("output on");
            } else {
              setOutputHealthState(outputIndex, OutputHealthState::Error, "fullscreen unavailable");
              triggerToast("output recover failed: fullscreen unavailable");
            }
          }
        } else {
          stopOutputStream(outputIndex);
          if (auto* runtime = runtimeForOutput(outputIndex)) {
            runtime->streamStartFailed = false;
          }
          applyOutputNdiSettings(outputIndex, false);
          setOutputHealthState(outputIndex, OutputHealthState::Armed);
          triggerToast("output recovering: stream");
        }
        playUiSound(UiSoundEffect::Toggle);
        return true;
      }
      setOutputHealthState(outputIndex, OutputHealthState::Off);
      triggerToast("output: off");
      return false;
    }

    output.enabled = enabled;
    if (outputIndex == scopesOutputIndex()) releaseScopesCapture();
    setOutputRecoveryPausedByEscape(outputIndex, false);
    
    // Ensure runtimes exist for newly enabled outputs
    if (enabled) {
      ensureOutputRuntimesSynced();
    }

    if (!enabled) {
      stopOutputStream(outputIndex);
      if (auto* runtime = runtimeForOutput(outputIndex)) {
        runtime->delayFrames.clear();
        runtime->latestCapturedFrame = {};
      }
      setOutputHealthState(outputIndex, OutputHealthState::Off);
    } else {
      setOutputHealthState(outputIndex, OutputHealthState::Armed);
    }
    
    applyOutputDisplaySelection(outputIndex, !enabled);

    if (enabled && autoFullscreenWhenEnabling && windowOutput) {
      // Defer fullscreen by one event loop tick so macOS commits the window to
      // the target display (NSWindow.screen) before SDL_SetWindowFullscreen is
      // called. Synchronous fullscreen here lands on the wrong display on macOS
      // when an HDMI or Blackmagic switcher is the target.
      if (OutputRuntime* runtime = runtimeForOutput(outputIndex)) {
        runtime->fullscreenIntended = true;
        runtime->pendingDisplayMoveFullscreen = true;
        runtime->displayMoveRetryAtMs = SDL_GetTicks() + 100;
        runtime->lastRecoveryAttemptMs = SDL_GetTicks();
      }
      setOutputHealthState(outputIndex, OutputHealthState::Recovering, "entering fullscreen");
      triggerToast("output on: " + currentDisplayLabel());
    } else {
      if (!enabled) {
        setOutputHealthState(outputIndex, OutputHealthState::Off);
      }
      triggerToast(std::string("output: ") + (enabled ? "on" : "off"));
    }

    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  void toggleFocusedOutputEnabled() {
    setFocusedOutputEnabled(!focusedOutput().enabled);
  }

  // THE OUTPUT CHIP IS A SWITCH (first-time walkthrough, 2026-10-26). It read
  // OUTPUT OFF above the big preview and looked like a button, and a click did
  // nothing: the switch was three clicks away under MENU. Off, a click turns
  // the output on, as MENU > OUTPUT ON does. On, a click only OFFERS -- turn
  // off, or Video Outputs -- and never switches it off by itself, so a stray
  // click mid-show cannot cut the picture. With several outputs the chip is
  // one of them, so it opens Video Outputs, where they all are.
  void openVideoOutputsSettings() {
    settingsOpen_ = true;
    settingsTab_ = 3;
    uiWatchdogPopupEvent("settings_modal", true);
  }

  void handleOutputBadgeClick() {
    if (project_.outputs.size() > 1) {
      openVideoOutputsSettings();
      return;
    }
    if (!focusedOutput().enabled) {
      setFocusedOutputEnabled(true);
      return;
    }
    openDropdown("output.badge", outputBadgeRect_,
                 {{"off", "TURN OFF"}, {"outputs", "VIDEO OUTPUTS"}}, "",
                 [this](const std::string& id) {
                   if (id == "off") {
                     if (focusedOutput().enabled) setFocusedOutputEnabled(false);
                   } else if (id == "outputs") {
                     openVideoOutputsSettings();
                   }
                 });
  }

  // DOES THIS OUTPUT HAVE A SCREEN? Not a stream output (an encoder; its
  // window is hidden and never presented) and not one set to NO SCREEN
  // (feeds only: NDI, Spout, DeckLink, ST 2110). Every "is there a window to
  // place, show, size from or pace by" question asks this, never the type:
  // the type still says what is drawn and whether an encoder runs.
  bool outputHasScreen(const OutputTarget& output) const {
    return normalizeOutputType(output.outputType) != "stream" && !output.noScreen;
  }
  bool outputHasScreen(int outputIndex) const {
    return outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size()) &&
           outputHasScreen(project_.outputs[static_cast<std::size_t>(outputIndex)]);
  }
  // The rate a NO SCREEN output draws and sends at: its own, else the show's
  // Refresh rate, else 60 (there is no screen to follow).
  double noScreenRateHz(const OutputTarget& output) const {
    if (output.noScreenRateHz > 1.0) return output.noScreenRateHz;
    return project_.outputRefreshRateHz > 1.0 ? project_.outputRefreshRateHz : 60.0;
  }
  double noScreenRateHz(int outputIndex) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) return 60.0;
    return noScreenRateHz(project_.outputs[static_cast<std::size_t>(outputIndex)]);
  }

  bool setFocusedOutputType(const std::string& outputType) {
    normalizeProject(project_);
    if (project_.outputs.empty()) {
      return false;
    }
    int outputIndex = std::clamp(project_.focusedOutputIndex, 0, static_cast<int>(project_.outputs.size()) - 1);
    OutputTarget& output = project_.outputs[outputIndex];
    std::string current = normalizeOutputType(output.outputType);
    std::string nextType = normalizeOutputType(outputType);
    if (current == nextType) {
      triggerToast("output type: " + current);
      return false;
    }
    output.outputType = nextType;
    if (nextType == "stream") {
      output.streamEnabled = true;
    } else {
      output.mirrorSourceOutputIndex = -1;
    }
    stopOutputStream(outputIndex);
    if (rebuildOutputRuntimes()) {
      if (project_.outputs[outputIndex].enabled && nextType == "window") {
        // createOutputRuntime already scheduled deferred fullscreen via
        // pendingDisplayMoveFullscreen — don't race it with a synchronous call here.
        // Health state is set to Recovering inside createOutputRuntime.
      } else if (project_.outputs[outputIndex].enabled) {
        setOutputHealthState(outputIndex, OutputHealthState::Armed);
      } else {
        setOutputHealthState(outputIndex, OutputHealthState::Off);
      }
      triggerToast("output type: " + nextType);
      playUiSound(UiSoundEffect::Toggle);
      markProjectDirty();
      return true;
    }
    setOutputHealthState(outputIndex, OutputHealthState::Error, "output type change failed");
    triggerToast("output type change failed");
    return false;
  }

  bool setFocusedOutputMirrorSource(int sourceOutputIndex) {
    normalizeProject(project_);
    int normalized = sourceOutputIndex;
    if (normalized < 0 || normalized >= static_cast<int>(project_.outputs.size()) ||
        normalized == project_.focusedOutputIndex) {
      normalized = -1;
    }
    OutputTarget& output = focusedOutputMutable();
    if (output.mirrorSourceOutputIndex == normalized) {
      triggerToast("source: " + outputSourceLabel(normalized));
      return false;
    }
    output.mirrorSourceOutputIndex = normalized;
    stopOutputStream(project_.focusedOutputIndex);
    webMonitorDirSyncedMs_ = 0;
    triggerToast("source: " + outputSourceLabel(normalized));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  void cycleFocusedOutputMirrorSource(int direction) {
    normalizeProject(project_);
    std::vector<int> candidates;
    candidates.push_back(-1);
    for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
      if (i == project_.focusedOutputIndex) {
        continue;
      }
      candidates.push_back(i);
    }
    if (candidates.empty()) {
      return;
    }
    int current = focusedOutput().mirrorSourceOutputIndex;
    auto it = std::find(candidates.begin(), candidates.end(), current);
    int index = (it == candidates.end()) ? 0 : static_cast<int>(std::distance(candidates.begin(), it));
    int next = (index + direction + static_cast<int>(candidates.size())) % static_cast<int>(candidates.size());
    setFocusedOutputMirrorSource(candidates[next]);
  }

  bool setFocusedOutputStreamEnabled(bool enabled) {
    normalizeProject(project_);
    int outputIndex = std::clamp(project_.focusedOutputIndex, 0, static_cast<int>(project_.outputs.size()) - 1);
    OutputTarget& output = focusedOutputMutable();
    if (output.streamEnabled == enabled) {
      triggerToast("stream: " + std::string(enabled ? "on" : "off"));
      return false;
    }
    output.streamEnabled = enabled;
    output.streamProtocol = normalizeOutputStreamProtocol(output.streamProtocol);
    if (trim(output.streamUrl).empty()) {
      output.streamUrl = defaultOutputStreamUrl(output.streamProtocol, outputIndex);
    }
    stopOutputStream(outputIndex);
    if (OutputRuntime* runtime = runtimeForOutput(outputIndex)) {
      runtime->streamStartFailed = false;
    }
    if (!output.enabled) {
      setOutputHealthState(outputIndex, OutputHealthState::Off);
    } else if (enabled) {
      setOutputHealthState(outputIndex, OutputHealthState::Armed);
    } else {
      setOutputHealthState(outputIndex, OutputHealthState::Armed);
    }
    triggerToast("stream: " + std::string(enabled ? "on" : "off"));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  void toggleFocusedOutputStreamEnabled() {
    setFocusedOutputStreamEnabled(!focusedOutput().streamEnabled);
  }

  bool setFocusedOutputStreamProtocol(const std::string& protocol) {
    normalizeProject(project_);
    int outputIndex = std::clamp(project_.focusedOutputIndex, 0, static_cast<int>(project_.outputs.size()) - 1);
    OutputTarget& output = focusedOutputMutable();
    std::string current = normalizeOutputStreamProtocol(output.streamProtocol);
    std::string nextProtocol = normalizeOutputStreamProtocol(protocol);
    if (nextProtocol == current) {
      triggerToast("stream protocol: " + toUpper(current));
      return false;
    }
    output.streamProtocol = nextProtocol;
    if (trim(output.streamUrl).empty() || output.streamUrl == defaultOutputStreamUrl(current, outputIndex)) {
      output.streamUrl = defaultOutputStreamUrl(nextProtocol, outputIndex);
    }
    stopOutputStream(outputIndex);
    if (OutputRuntime* runtime = runtimeForOutput(outputIndex)) {
      runtime->streamStartFailed = false;
    }
    if (output.enabled) {
      setOutputHealthState(outputIndex, OutputHealthState::Armed);
    }
    triggerToast("stream protocol: " + toUpper(nextProtocol));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  bool setFocusedOutputStreamUrl(const std::string& streamUrl) {
    normalizeProject(project_);
    OutputTarget& output = focusedOutputMutable();
    std::string normalized = trim(streamUrl);
    if (normalized.empty()) {
      normalized = defaultOutputStreamUrl(output.streamProtocol, project_.focusedOutputIndex);
    }
    // Validate URL scheme — only allow known streaming protocols
    {
      std::string lower = normalized;
      std::transform(lower.begin(), lower.end(), lower.begin(),
                     [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
      bool validScheme = lower.rfind("srt://", 0) == 0
                      || lower.rfind("rtmp://", 0) == 0
                      || lower.rfind("rtmps://", 0) == 0
                      || lower.rfind("rtsp://", 0) == 0
                      || lower.rfind("udp://", 0) == 0
                      || lower.rfind("tcp://", 0) == 0
                      || lower.rfind("rtp://", 0) == 0;
      if (!validScheme) {
        triggerToast("stream url: unsupported scheme");
        return false;
      }
    }
    if (output.streamUrl == normalized) {
      triggerToast("stream url unchanged");
      return false;
    }
    output.streamUrl = normalized;
    stopOutputStream(project_.focusedOutputIndex);
    triggerToast("stream url set");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  bool setFocusedOutputStreamBitrateKbps(int bitrateKbps) {
    normalizeProject(project_);
    OutputTarget& output = focusedOutputMutable();
    int clamped = std::clamp(bitrateKbps, 500, 50000);
    if (output.streamBitrateKbps == clamped) {
      triggerToast("stream bitrate: " + std::to_string(clamped) + " kbps");
      return false;
    }
    output.streamBitrateKbps = clamped;
    stopOutputStream(project_.focusedOutputIndex);
    triggerToast("stream bitrate: " + std::to_string(clamped) + " kbps");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  bool setFocusedOutputAlpha(float alpha) {
    normalizeProject(project_);
    OutputTarget& output = focusedOutputMutable();
    float clamped = std::clamp(alpha, 0.0f, 1.0f);
    if (std::fabs(output.outputAlpha - clamped) < 0.001f) {
      int pct = static_cast<int>(std::lround(clamped * 100.0f));
      triggerToast("output alpha: " + std::to_string(pct) + "%");
      return false;
    }
    output.outputAlpha = clamped;
    int pct = static_cast<int>(std::lround(clamped * 100.0f));
    triggerToast("output alpha: " + std::to_string(pct) + "%");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  bool setFocusedOutputDelayMs(int delayMs) {
    normalizeProject(project_);
    OutputTarget& output = focusedOutputMutable();
    int clamped = std::clamp(delayMs, 0, 5000);
    if (output.outputDelayMs == clamped) {
      triggerToast("output delay: " + std::to_string(clamped) + " ms");
      return false;
    }
    output.outputDelayMs = clamped;
    if (auto* runtime = runtimeForOutput(project_.focusedOutputIndex)) {
      runtime->delayFrames.clear();
    }
    triggerToast("output delay: " + std::to_string(clamped) + " ms");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  bool setFocusedOutputTimeOverlayEnabled(bool enabled) {
    normalizeProject(project_);
    OutputTarget& output = focusedOutputMutable();
    if (output.outputTimeOverlayEnabled == enabled) {
      triggerToast(enabled ? "output overlay on" : "output overlay off");
      return false;
    }
    output.outputTimeOverlayEnabled = enabled;
    triggerToast(enabled ? "output overlay on" : "output overlay off");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  bool toggleFocusedOutputTimeOverlayEnabled() {
    return setFocusedOutputTimeOverlayEnabled(!focusedOutput().outputTimeOverlayEnabled);
  }

  bool setFocusedOutputColorSpace(const std::string& colorSpaceToken) {
    normalizeProject(project_);
    OutputTarget& output = focusedOutputMutable();
    std::string next = normalizeOutputColorSpace(colorSpaceToken);
    if (output.outputColorSpace == next) {
      triggerToast("color space: " + toUpper(next));
      return false;
    }
    output.outputColorSpace = next;
    stopOutputStream(project_.focusedOutputIndex);
    triggerToast("color space: " + toUpper(next));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  bool cycleFocusedOutputColorSpace(int direction) {
    normalizeProject(project_);
    static const std::array<std::string, 3> kColorSpaces {"auto", "bt709", "srgb"};
    std::string current = normalizeOutputColorSpace(focusedOutput().outputColorSpace);
    int index = 0;
    for (int i = 0; i < static_cast<int>(kColorSpaces.size()); ++i) {
      if (kColorSpaces[i] == current) {
        index = i;
        break;
      }
    }
    int next = (index + direction + static_cast<int>(kColorSpaces.size())) % static_cast<int>(kColorSpaces.size());
    return setFocusedOutputColorSpace(kColorSpaces[next]);
  }

  bool setFocusedOutputLayoutMode(const std::string& modeToken) {
    normalizeProject(project_);
    OutputTarget& output = focusedOutputMutable();
    std::string next = normalizeOutputLayoutMode(modeToken);
    if (normalizeOutputLayoutMode(output.outputLayoutMode) == next) {
      triggerToast("layout: " + next);
      return false;
    }
    output.outputLayoutMode = next;
    triggerToast("layout: " + next);
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  bool cycleFocusedOutputLayoutMode(int direction) {
    normalizeProject(project_);
    static const std::array<std::string, 2> kModes {"span", "duplicate"};
    std::string current = normalizeOutputLayoutMode(focusedOutput().outputLayoutMode);
    int index = 0;
    for (int i = 0; i < static_cast<int>(kModes.size()); ++i) {
      if (kModes[i] == current) {
        index = i;
        break;
      }
    }
    int next = (index + direction + static_cast<int>(kModes.size())) % static_cast<int>(kModes.size());
    return setFocusedOutputLayoutMode(kModes[next]);
  }

  bool setFocusedOutputOrientationDegrees(int degrees) {
    normalizeProject(project_);
    OutputTarget& output = focusedOutputMutable();
    int normalized = normalizeOutputOrientationDegrees(degrees);
    if (normalizeOutputOrientationDegrees(output.outputOrientationDegrees) == normalized) {
      triggerToast("orientation: " + outputOrientationLabel(normalized));
      return false;
    }
    output.outputOrientationDegrees = normalized;
    if (auto* runtime = runtimeForOutput(project_.focusedOutputIndex)) {
      runtime->delayFrames.clear();
      runtime->latestCapturedFrame = {};
    }
    triggerToast("orientation: " + outputOrientationLabel(normalized));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  bool cycleFocusedOutputOrientation(int direction) {
    normalizeProject(project_);
    static const std::array<int, 4> kOrientations {0, 90, 180, 270};
    int current = normalizeOutputOrientationDegrees(focusedOutput().outputOrientationDegrees);
    int index = 0;
    for (int i = 0; i < static_cast<int>(kOrientations.size()); ++i) {
      if (kOrientations[i] == current) {
        index = i;
        break;
      }
    }
    int next = (index + direction + static_cast<int>(kOrientations.size())) % static_cast<int>(kOrientations.size());
    return setFocusedOutputOrientationDegrees(kOrientations[next]);
  }

  // MIRROR (OutputTarget::outputFlipHorizontal/Vertical, shared with Pocket's
  // OUTPUT > AREA): the output's picture reversed, for rear projection or a
  // mirror in the path. Drawn with the orientation in app_render_output.ipp.
  // flips: bit 1 horizontal, bit 2 vertical.
  static const char* outputFlipLabel(int flips) {
    return flips == 3 ? "both" : flips == 1 ? "horizontal" : flips == 2 ? "vertical" : "off";
  }
  void setFocusedOutputFlips(int flips) {
    normalizeProject(project_);
    OutputTarget& output = focusedOutputMutable();
    output.outputFlipHorizontal = (flips & 1) != 0;
    output.outputFlipVertical = (flips & 2) != 0;
    if (auto* runtime = runtimeForOutput(project_.focusedOutputIndex)) {
      runtime->delayFrames.clear();
      runtime->latestCapturedFrame = {};
    }
    triggerToast(std::string("mirror: ") + outputFlipLabel(flips & 3));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }
  void cycleFocusedOutputFlips() {
    const OutputTarget& output = focusedOutput();
    const int now = (output.outputFlipHorizontal ? 1 : 0) | (output.outputFlipVertical ? 2 : 0);
    setFocusedOutputFlips((now + 1) % 4);
  }

  bool setFocusedOutputTestCardEnabled(bool enabled) {
    normalizeProject(project_);
    OutputTarget& output = focusedOutputMutable();
    const std::string where = outputLabel(project_.focusedOutputIndex);
    if (output.outputTestCardEnabled == enabled) {
      triggerToast(std::string("test card ") + (enabled ? "already on " : "already off ") + where);
      return false;
    }
    output.outputTestCardEnabled = enabled;
    if (auto* runtime = runtimeForOutput(project_.focusedOutputIndex)) {
      runtime->delayFrames.clear();
      runtime->latestCapturedFrame = {};
    }
    restartTestCardClockIfNoneUp();
    triggerToast(std::string("test card ") + (enabled ? "on " : "off ") + where);
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  // The card's shared clock starts again from zero the next time one goes up,
  // so a frame count read off a screen is the count since the card appeared.
  void restartTestCardClockIfNoneUp() {
    for (const auto& out : project_.outputs) {
      if (out.outputTestCardEnabled) return;
    }
    testCardEpochNs_ = 0;
  }

  bool toggleFocusedOutputTestCardEnabled() {
    return setFocusedOutputTestCardEnabled(!focusedOutput().outputTestCardEnabled);
  }

  // An output ALL gives the card to: every screen, not a file recording.
  bool outputTakesTestCardFromAll(const OutputTarget& output) const {
    return !(normalizeOutputType(output.outputType) == "stream" &&
             outputStreamProtocolIsFile(normalizeOutputStreamProtocol(output.streamProtocol)));
  }

  // What the ALL switch does next: OFF while any output shows the card, ON
  // only when none does (James 12-09: toggling on two outputs was "sticky").
  // It used to turn every card ON whenever ANY output was without one, so
  // with one card up the first press put the other up too, and a file
  // recording -- which ALL never gives the card -- kept it ON for good.
  bool allTestCardToggleTurnsOn() const {
    for (const auto& output : project_.outputs) {
      if (output.outputTestCardEnabled) return false;
    }
    return true;
  }

  bool setAllOutputsTestCardEnabled(bool enabled) {
    normalizeProject(project_);
    bool changed = false;
    for (int outputIndex = 0; outputIndex < static_cast<int>(project_.outputs.size()); ++outputIndex) {
      OutputTarget& output = project_.outputs[outputIndex];
      // Every SCREEN, not the recording: a recording keeps recording
      // programme (James, 2026-10-15). It can still be given one on its own.
      const bool recording = !outputTakesTestCardFromAll(output);
      if (output.outputTestCardEnabled == enabled || (enabled && recording)) {
        continue;
      }
      output.outputTestCardEnabled = enabled;
      if (auto* runtime = runtimeForOutput(outputIndex)) {
        runtime->delayFrames.clear();
        runtime->latestCapturedFrame = {};
      }
      changed = true;
    }
    restartTestCardClockIfNoneUp();
    triggerToast(std::string("test card ") + (enabled ? "on every output" : "off every output"));
    if (changed) {
      playUiSound(UiSoundEffect::Toggle);
      markProjectDirty();
    }
    return changed;
  }

  // Operator buffer-size setting → SDL3 device buffer hint. Must be set
  // before a device open; replaces the SDL2 SDL_AudioSpec.samples field.
  void applyAudioBufferSizeHint() {
    std::string samples = std::to_string(std::clamp(project_.audioBufferSamples, 256, 2048));
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, samples.c_str());
  }

  bool ensureUiAudioDevice() {
    if (uiAudioStream_) {
      return true;
    }

    applyAudioBufferSizeHint();
    SDL_AudioSpec desired {};
    desired.freq = kAudioRate;
    desired.format = kAudioFormat;
    desired.channels = kAudioChannels;
    // Opens a logical device + bound stream in one call; starts paused.
    const SDL_AudioDeviceID target = systemDefaultPlaybackTarget();
    uiAudioStream_ = SDL_OpenAudioDeviceStream(target, &desired, nullptr, nullptr);
    if (!uiAudioStream_ && target != SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) {
      uiAudioStream_ = SDL_OpenAudioDeviceStream(
        SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &desired, nullptr, nullptr);
    }
    return uiAudioStream_ != nullptr;
  }

  // Resolve a persisted device name to a live SDL3 playback device id.
  // Returns 0 when the name is not currently present.
  SDL_AudioDeviceID audioPlaybackDeviceIdForName(const std::string& name) {
    if (name.empty()) {
      return SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    }
    SDL_AudioDeviceID result = 0;
    int count = 0;
    if (SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count)) {
      for (int index = 0; index < count; ++index) {
        const char* deviceName = SDL_GetAudioDeviceName(ids[index]);
        if (deviceName && name == deviceName) {
          result = ids[index];
          break;
        }
      }
      SDL_free(ids);
    }
    return result;
  }

  // THE SYSTEM OUTPUT, CHECKED RATHER THAN TRUSTED.
  //
  // A stream opened on SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK is moved by SDL to
  // each new default -- when SDL hears of the change and can open the new
  // device. On a Mac it can miss it (platform/mac_audio_default.hpp), and then
  // the show plays on into the speakers with headphones plugged in, until a
  // restart. So on the Mac the OS is asked; elsewhere SDL's answer is all there
  // is, which still catches a move SDL started and could not finish.
  //
  // DECKBOY_TEST_SYSTEM_OUTPUT_FILE names a file whose first line stands in
  // for the OS's answer, read afresh each time, so tools/check_audio_follow.py
  // can move "the system output" under a running app while SDL's default stays
  // put -- which is what SDL looks like when it has missed the change.
  static std::string osDefaultPlaybackName() {
    if (const char* file = std::getenv("DECKBOY_TEST_SYSTEM_OUTPUT_FILE"); file && *file) {
      std::ifstream in(file);
      std::string line;
      if (std::getline(in, line) && !trim(line).empty()) {
        return trim(line);
      }
    }
    return deckboy::platform::macDefaultPlaybackDeviceName();
  }

  static std::string sdlDefaultPlaybackName() {
    const char* name = SDL_GetAudioDeviceName(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
    return name ? name : "";
  }

  // The device a stream's sound is actually going to, after any move SDL made.
  // A stream on a limited device answers for its shared device even while it
  // is paused (unbound), or a paused playlist would read as on no device.
  static std::string audioStreamDeviceName(SDL_AudioStream* stream) {
    const char* name = stream ? SDL_GetAudioDeviceName(deckboyAudioStreamDevice(stream)) : nullptr;
    return name ? name : "";
  }

  // ── OUTPUT EFFECTS AND THE LIMITER ────────────────────────────────────────
  //
  // A chain on a whole device (Settings > Audio, OUTPUT EFFECTS): the cue's
  // own effects, then a ceiling. Every deck stream and extra send going there
  // shares one logical device, whose postmix callback runs them on the mix:
  // everything that plays to it, after the mix (deckboyOpenSharedPlaybackStream).
  // The headphone monitor, the desk's own sounds and LTC open devices of their
  // own and stay out of it. Under ASIO the show's sound is on the driver,
  // which this does not reach yet.
  static constexpr std::size_t kMaxOutputEffects = 4;
  struct OutputLimiterBus {
    deckboy::audiofx::BusLimiter limiter;      // the audio thread's alone
    std::atomic<double> ceilingDb {-1.0};
    std::atomic<bool> limiterOn {false};
    std::atomic<bool> bypassAll {false};
    // The chain before the limiter. The desk publishes a fresh copy; the
    // audio thread takes a reference under the lock, held only for that.
    // chainShape moves when the KINDS change, and then the effects' filter
    // memory starts again rather than running one effect on another's.
    std::mutex chainMutex;
    std::shared_ptr<const std::vector<deckboy::audiofx::AudioEffect>> chain;
    std::uint64_t chainShape = 0;
    std::vector<int> publishedKinds;           // the desk's
    std::vector<deckboy::audiofx::AudioEffectState> chainStates;   // the audio thread's: one per channel pair
    std::vector<double> scratch;
    std::uint64_t appliedShape = 0;
    std::atomic<double> reductionDb {0.0};     // the last callback's, for the meter
    std::atomic<double> outPeakDb {-120.0};    // what left for the device, for OUTPUTFX
    std::atomic<std::uint64_t> clamped {0};
    std::atomic<std::uint64_t> callbacks {0};
    std::FILE* capture = nullptr;              // DECKBOY_LIMITER_CAPTURE: what the device was given
    bool captureHeader = false;
    ~OutputLimiterBus() {
      if (capture) std::fclose(capture);
    }
  };
  std::map<std::string, std::unique_ptr<OutputLimiterBus>> outputLimiterBuses_;
  double limiterMeterHeldDb_ = 0.0;   // Settings' LIMITING meter, held briefly
  Uint64 limiterMeterHeldAtMs_ = 0;

  // The chain, a channel pair at a time: the effects are stereo, a device may
  // not be. In the int16 scale the effects are written for (their thresholds
  // are), and back.
  static void runOutputChain(OutputLimiterBus& bus, const std::vector<deckboy::audiofx::AudioEffect>& chain,
                             float* buffer, std::size_t frames, int channels, int rate) {
    const int pairs = (channels + 1) / 2;
    if (static_cast<int>(bus.chainStates.size()) < pairs) bus.chainStates.resize(static_cast<std::size_t>(pairs));
    bus.scratch.resize(frames * 2);
    deckboy::audiofx::AudioEffectContext ctx;
    ctx.sampleRate = rate;
    const std::size_t stride = static_cast<std::size_t>(channels);
    for (int pair = 0; pair < pairs; ++pair) {
      const std::size_t left = static_cast<std::size_t>(pair) * 2;
      const std::size_t right = std::min(left + 1, stride - 1);
      for (std::size_t i = 0; i < frames; ++i) {
        bus.scratch[i * 2] = buffer[i * stride + left] * 32768.0;
        bus.scratch[i * 2 + 1] = buffer[i * stride + right] * 32768.0;
      }
      deckboy::audiofx::applyAudioEffectStack(bus.scratch, chain, bus.chainStates[static_cast<std::size_t>(pair)], ctx);
      for (std::size_t i = 0; i < frames; ++i) {
        buffer[i * stride + left] = static_cast<float>(bus.scratch[i * 2] / 32768.0);
        if (right != left) buffer[i * stride + right] = static_cast<float>(bus.scratch[i * 2 + 1] / 32768.0);
      }
    }
  }

  // On the audio thread, once a device period.
  static void SDLCALL outputLimiterPostmix(void* userdata, const SDL_AudioSpec* spec, float* buffer, int buflen) {
    auto* bus = static_cast<OutputLimiterBus*>(userdata);
    if (!bus || !spec || !buffer || buflen <= 0) return;
    const int channels = std::max(1, spec->channels);
    const std::size_t frames = static_cast<std::size_t>(buflen) / sizeof(float) / static_cast<std::size_t>(channels);
    const bool limiting = bus->limiterOn.load(std::memory_order_relaxed);
    if (!bus->bypassAll.load(std::memory_order_relaxed)) {
      std::shared_ptr<const std::vector<deckboy::audiofx::AudioEffect>> chain;
      std::uint64_t shape = 0;
      {
        std::lock_guard<std::mutex> lock(bus->chainMutex);
        chain = bus->chain;
        shape = bus->chainShape;
      }
      if (chain && !chain->empty()) {
        if (shape != bus->appliedShape) {
          for (auto& state : bus->chainStates) state.clear();
          bus->appliedShape = shape;
        }
        runOutputChain(*bus, *chain, buffer, frames, channels, spec->freq);
      }
      if (limiting) {
        bus->limiter.setCeilingDb(bus->ceilingDb.load(std::memory_order_relaxed));
        bus->limiter.process(buffer, frames, channels, spec->freq);
      }
    }
    const bool limited = limiting && !bus->bypassAll.load(std::memory_order_relaxed);
    bus->reductionDb.store(limited ? bus->limiter.gainReductionDb() : 0.0, std::memory_order_relaxed);
    bus->clamped.store(bus->limiter.clampedSamples(), std::memory_order_relaxed);
    float peak = 0.0f;
    for (std::size_t i = 0; i < frames * static_cast<std::size_t>(channels); ++i) peak = std::max(peak, std::fabs(buffer[i]));
    bus->outPeakDb.store(peak > 1e-6f ? 20.0 * std::log10(peak) : -120.0, std::memory_order_relaxed);
    bus->callbacks.fetch_add(1, std::memory_order_relaxed);
    if (bus->capture) {   // tests only: raw float frames after "DBLC", channels, rate
      if (!bus->captureHeader) {
        const std::int32_t header[3] {0x434C4244, channels, spec->freq};
        std::fwrite(header, sizeof(header), 1, bus->capture);
        bus->captureHeader = true;
      }
      std::fwrite(buffer, sizeof(float), frames * static_cast<std::size_t>(channels), bus->capture);
      std::fflush(bus->capture);
    }
  }

  OutputLimiterSetting* outputLimiterSetting(const std::string& deviceName) {
    for (auto& limiter : project_.outputLimiters) {
      if (limiter.deviceName == deviceName) return &limiter;
    }
    return nullptr;
  }

  // Whether a device's sound has to go through the shared device at all.
  static bool outputBusWanted(const OutputLimiterSetting* setting) {
    return setting && (setting->enabled || !setting->effects.empty());
  }

  // Created on first use; always handed back carrying the current settings.
  OutputLimiterBus& outputLimiterBus(const std::string& deviceName) {
    auto& slot = outputLimiterBuses_[deviceName];
    if (!slot) {
      slot = std::make_unique<OutputLimiterBus>();
      if (const char* path = std::getenv("DECKBOY_LIMITER_CAPTURE"); path && *path) {
        slot->capture = std::fopen(path, "wb");
      }
    }
    const OutputLimiterSetting* setting = outputLimiterSetting(deviceName);
    slot->ceilingDb.store(setting ? setting->ceilingDb : -1.0, std::memory_order_relaxed);
    slot->limiterOn.store(setting && setting->enabled, std::memory_order_relaxed);
    slot->bypassAll.store(setting && setting->bypassAll, std::memory_order_relaxed);
    auto chain = std::make_shared<const std::vector<deckboy::audiofx::AudioEffect>>(
      setting ? setting->effects : std::vector<deckboy::audiofx::AudioEffect> {});
    std::vector<int> kinds;
    for (const auto& fx : *chain) kinds.push_back(static_cast<int>(fx.kind));
    {
      std::lock_guard<std::mutex> lock(slot->chainMutex);
      if (kinds != slot->publishedKinds) {
        slot->publishedKinds = kinds;
        ++slot->chainShape;
      }
      slot->chain = std::move(chain);
    }
    return *slot;
  }

  // The device a playlist's sound is on, as the limiter settings name it.
  std::string deckLimiterDeviceName(int deckIndex) const {
    const DeckRuntime* runtime = runtimeForDeck(deckIndex);
    return runtime ? runtime->audioDeviceInUse : std::string();
  }

  // Every change to a device's chain goes through here. A change that puts
  // the device's sound onto the shared device, or takes it off (the first
  // effect or the limiter in, the last one out), moves the playlists on that
  // device, which is a reopen like any device change: mid-cue they keep
  // playing. Anything else is read by the audio thread and needs no reopen.
  void editOutputBus(const std::string& deviceName, const std::function<void(OutputLimiterSetting&)>& edit) {
    OutputLimiterSetting* setting = outputLimiterSetting(deviceName);
    if (!setting) {
      project_.outputLimiters.push_back(OutputLimiterSetting {deviceName, false, -1.0, {}, false});
      setting = &project_.outputLimiters.back();
    }
    const bool wasShared = outputBusWanted(setting);
    edit(*setting);
    setting->ceilingDb = std::clamp(std::round(setting->ceilingDb * 10.0) / 10.0, -40.0, 0.0);
    if (setting->effects.size() > kMaxOutputEffects) setting->effects.resize(kMaxOutputEffects);
    const bool shared = outputBusWanted(setting);
    outputLimiterBus(deviceName);   // publishes the new settings
    markProjectDirty();
    if (shared == wasShared) return;
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const Deck& deck = project_.decks[d];
      bool sendsThere = deckLimiterDeviceName(d) == deviceName;
      for (const std::string& name : deck.extraAudioDeviceNames) sendsThere = sendsThere || trim(name) == deviceName;
      if (sendsThere) reopenDeckAudioOutput(d, deck.audioOutputDeviceName);
    }
    applyAudioMonitorSelection();   // the reopen gave each deck a fresh monitor stream
  }

  void setOutputLimiter(const std::string& deviceName, std::optional<bool> enabled,
                        std::optional<double> ceilingDb) {
    editOutputBus(deviceName, [&](OutputLimiterSetting& setting) {
      if (enabled) setting.enabled = *enabled;
      if (ceilingDb) setting.ceilingDb = *ceilingDb;
    });
  }

  // ── THE CARD'S ONE KNOB PER EFFECT ──────────────────────────────────────
  //
  // Five effects make sense on a whole PA: high pass, low pass, tilt,
  // compressor, width. Each shows its first knob in its own units, and one
  // press of - or + moves it a step an engineer would: a sixth of an octave,
  // half a decibel, a decibel of threshold, ten percent of width. The rest of
  // each effect keeps the value it arrives with (audioEffectDefaults).
  static constexpr std::array<deckboy::audiofx::AudioEffectKind, 5> kOutputEffectKinds {
    deckboy::audiofx::AudioEffectKind::HighPass, deckboy::audiofx::AudioEffectKind::LowPass,
    deckboy::audiofx::AudioEffectKind::Tilt, deckboy::audiofx::AudioEffectKind::Compressor,
    deckboy::audiofx::AudioEffectKind::Width};

  static float outputEffectStep(deckboy::audiofx::AudioEffectKind kind) {
    using Kind = deckboy::audiofx::AudioEffectKind;
    switch (kind) {
      case Kind::HighPass:
      case Kind::LowPass: return static_cast<float>(std::log(2.0) / 6.0 / std::log(100.0));
      case Kind::Tilt: return 0.5f / 24.0f;
      case Kind::Compressor: return 1.0f / 60.0f;
      default: return 0.05f;
    }
  }

  static std::string outputEffectReadout(const deckboy::audiofx::AudioEffect& fx) {
    using Kind = deckboy::audiofx::AudioEffectKind;
    const double a = std::clamp(static_cast<double>(fx.paramA), 0.0, 1.0);
    char text[48] = "";
    switch (fx.kind) {
      case Kind::HighPass:
      case Kind::LowPass: {
        const double hz = (fx.kind == Kind::HighPass ? 20.0 : 200.0) * std::pow(100.0, a);
        if (hz >= 1000.0) std::snprintf(text, sizeof(text), "%.1f kHz", hz / 1000.0);
        else std::snprintf(text, sizeof(text), "%.0f Hz", hz);
        break;
      }
      case Kind::Tilt: {
        const double tiltDb = (a - 0.5) * 24.0;
        if (std::fabs(tiltDb) < 0.05) std::snprintf(text, sizeof(text), "flat");
        else std::snprintf(text, sizeof(text), "%s %.1f dB", tiltDb < 0.0 ? "darker" : "brighter", std::fabs(tiltDb));
        break;
      }
      case Kind::Compressor:
        std::snprintf(text, sizeof(text), "%.0f dBFS, %.1f:1", -60.0 + a * 60.0,
                      1.0 + std::clamp(static_cast<double>(fx.paramB), 0.0, 1.0) * 19.0);
        break;
      case Kind::Width:
        std::snprintf(text, sizeof(text), "%.0f%% wide", a * 200.0);
        break;
      default:
        std::snprintf(text, sizeof(text), "%.0f%%", a * 100.0);
        break;
    }
    return text;
  }

  std::string systemDefaultPlaybackName() const {
    const std::string os = osDefaultPlaybackName();
    return os.empty() ? sdlDefaultPlaybackName() : os;
  }

  // Where to open a stream that belongs on the system output: SDL's default
  // while SDL agrees with the OS, so SDL keeps moving it; the device itself
  // while SDL is behind, and then reconcileDeckAudioDevices does the moving.
  SDL_AudioDeviceID systemDefaultPlaybackTarget() {
    const std::string os = osDefaultPlaybackName();
    if (!os.empty() && os != sdlDefaultPlaybackName()) {
      if (const SDL_AudioDeviceID id = audioPlaybackDeviceIdForName(os)) {
        return id;
      }
    }
    return SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
  }

  // THE DECK PLAYBACK DEVICE, opened at the rate the show asks for.
  //
  // Only this one follows the setting. The UI sound effects are bundled 48k
  // assets, the mic input path converts to 48k mono of its own accord, and
  // LTC is generated against 48k -- all three are deliberately left alone,
  // because none of them is the signal the operator chose a rate for.
  SDL_AudioStream* openMainAudioDevice(const std::string& preferredDeviceName, std::string& effectiveName,
                                       int channels = kAudioChannels, bool joinOutputLimiter = true,
                                       bool exactWidth = false) {
    applyAudioBufferSizeHint();
    SDL_AudioSpec desired {};
    desired.freq = project_.audioSampleRate > 0 ? project_.audioSampleRate
                                                : kAudioRate;
    desired.format = kAudioFormat;
    // Even channel counts only (stereo pairs); SDL folds down when the
    // physical device has fewer outs. EXACT for the patch, which opens a
    // device at its own width: SDL converts between widths by speaker layout,
    // so four channels into an eight-channel device would put "3" on out 5.
    desired.channels = exactWidth
      ? std::clamp(channels, 1, 8)
      : std::clamp(channels - (channels % 2), static_cast<int>(kAudioChannels), 8);

    effectiveName = preferredDeviceName;
    SDL_AudioDeviceID target = audioPlaybackDeviceIdForName(preferredDeviceName);
    if (target == 0) {
      // Preferred device not present — fall back to the system default.
      effectiveName.clear();
      target = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    }
    if (target == SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) {
      // The system output as the OS has it, which SDL's default may not be.
      // effectiveName stays empty either way: this IS the system default.
      target = systemDefaultPlaybackTarget();
    }

    // A device with effects or its limiter on: onto the device every stream
    // for it shares, so they work on the mix.
    if (joinOutputLimiter) {
      const OutputLimiterSetting* limiter = outputLimiterSetting(effectiveName);
      if (outputBusWanted(limiter)) {
        if (SDL_AudioStream* shared = deckboyOpenSharedPlaybackStream(
              target, &desired, outputLimiterPostmix, &outputLimiterBus(effectiveName))) {
          return shared;
        }
        std::cerr << "audio: could not share "
                  << (effectiveName.empty() ? std::string("the system output") : effectiveName)
                  << " for its output effects (" << SDL_GetError() << "); playing it without them\n";
      }
    }

    SDL_AudioStream* mainOut = SDL_OpenAudioDeviceStream(target, &desired, nullptr, nullptr);
    if (!mainOut && target != SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) {
      effectiveName.clear();
      mainOut = SDL_OpenAudioDeviceStream(
        SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &desired, nullptr, nullptr);
    }
    // Stream starts paused; the media engine resumes it per transport state.
    return mainOut;
  }

  // ── SMPTE LTC generator (timecode OUT) ─────────────────────────────────────
  // Deckboy's own show clock, encoded as LTC onto a real audio device. This is
  // what makes Deckboy a timecode MASTER rather than only a chaser: feed the
  // chosen output to a spare pair or an interface's TC out and everything else
  // on the floor can lock to the deck.
  //
  // The timecode emitted is the focused deck's playlist start offset plus the
  // live cue's position. When nothing is playing the generator HOLDS the last
  // value and keeps emitting it, rather than stopping — a receiver that loses
  // carrier drops out of lock, and coming back from that is far more disruptive
  // than sitting on a stationary code.
  double ltcOutputTimecodeSeconds() const {
    const Deck& deck = focusedDeck();
    double seconds = deck.playlistStartOffsetSeconds;
    if (const MediaEngine* engine = focusedMediaEngine()) {
      seconds += std::max(0.0, engine->position());
    }
    // Plus whatever a timecode cue jammed the clock to. Added here rather
    // than written into the deck, so it disappears when the app does.
    return std::max(0.0, seconds + ltcJamOffsetSeconds_);
  }

  bool startLtcOutput() {
    if (ltcOutStream_) {
      return true;
    }
    if (!ltcApi_.ensureLoaded()) {
      triggerToast("ltc out: libltc unavailable");
      return false;
    }
    if (!ltcApi_.encoderAvailable) {
      triggerToast("ltc out: libltc has no encoder");
      return false;
    }
    // 48 kHz s16. LTC is a single-channel biphase-mark signal, but the device is
    // opened with the operator's channel count so the code can be placed on ONE
    // channel and every other channel held silent — timecode is a control
    // signal and must not leak into the programme mix.
    ltcOutChannels_ = std::clamp(project_.ltcOutputChannelCount, 1, 8);
    ltcOutChannel_ = std::clamp(project_.ltcOutputChannel, 0, ltcOutChannels_ - 1);
    SDL_AudioSpec desired {};
    desired.freq = 48000;
    desired.format = SDL_AUDIO_S16;
    desired.channels = ltcOutChannels_;

    ltcOutDeviceName_ = trim(project_.ltcOutputDeviceName);
    SDL_AudioDeviceID target = audioPlaybackDeviceIdForName(ltcOutDeviceName_);
    if (target == 0) {
      ltcOutDeviceName_.clear();
      target = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    }
    ltcOutStream_ = SDL_OpenAudioDeviceStream(target, &desired, nullptr, nullptr);
    if (!ltcOutStream_ && target != SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) {
      ltcOutDeviceName_.clear();
      ltcOutStream_ = SDL_OpenAudioDeviceStream(
        SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &desired, nullptr, nullptr);
    }
    if (!ltcOutStream_) {
      triggerToast("ltc out: no audio device");
      return false;
    }

    ltcOutFps_ = std::clamp(project_.ltcOutputFps, 23.0, 60.0);
    // standard 0 = LTC_TV_525_60, the generic choice for 30/29.97.
    ltcEncoder_ = ltcApi_.encoderCreateFn(48000.0, ltcOutFps_, 0, 0);
    if (!ltcEncoder_) {
      SDL_DestroyAudioStream(ltcOutStream_);
      ltcOutStream_ = nullptr;
      triggerToast("ltc out: encoder failed");
      return false;
    }
    if (ltcApi_.encoderSetVolumeFn) {
      // -3 dBFS: hot enough for a reader to lock, short of clipping.
      ltcApi_.encoderSetVolumeFn(ltcEncoder_, -3.0);
    }
    ltcOutFrameBuf_.assign(static_cast<std::size_t>(48000.0 / ltcOutFps_) + 64, 0);
    ltcOutPrimed_ = false;
    deckboySetAudioPaused(ltcOutStream_, false);
    triggerToast("ltc out: on @ " + fmtFloat(ltcOutFps_, 2) + "fps"
                 + (ltcOutDeviceName_.empty() ? " (default device)" : (" - " + ltcOutDeviceName_)));
    return true;
  }

  void stopLtcOutput() {
    if (ltcEncoder_) {
      ltcApi_.encoderFreeFn(ltcEncoder_);
      ltcEncoder_ = nullptr;
    }
    if (ltcOutStream_) {
      SDL_DestroyAudioStream(ltcOutStream_);
      ltcOutStream_ = nullptr;
    }
    ltcOutPrimed_ = false;
  }

  // Called every tick. Keeps roughly 120 ms of LTC queued: enough that a
  // scheduling hiccup cannot punch a hole in the carrier, short enough that the
  // code a receiver reads is never far behind the deck.
  void pumpLtcOutput() {
    if (!project_.ltcOutputEnabled) {
      if (ltcOutStream_) {
        stopLtcOutput();
      }
      return;
    }
    // Re-open on a settings change (device or rate).
    const double wantFps = std::clamp(project_.ltcOutputFps, 23.0, 60.0);
    if (ltcOutStream_ && (std::abs(wantFps - ltcOutFps_) > 0.001 ||
                          trim(project_.ltcOutputDeviceName) != ltcOutDeviceName_ ||
                          std::clamp(project_.ltcOutputChannelCount, 1, 8) != ltcOutChannels_ ||
                          std::clamp(project_.ltcOutputChannel, 0, ltcOutChannels_ - 1) != ltcOutChannel_)) {
      stopLtcOutput();
    }
    if (!ltcOutStream_ && !startLtcOutput()) {
      // Don't retry every frame on a hard failure — the operator turns it off.
      project_.ltcOutputEnabled = false;
      return;
    }

    constexpr int kTargetQueuedMs = 120;
    // s16 x channels: the queue target must scale with the opened channel
    // count or a multi-channel route would be starved.
    const int targetBytes = 48000 * 2 * ltcOutChannels_ * kTargetQueuedMs / 1000;

    double sourceSeconds = ltcOutputTimecodeSeconds();
    int guard = 0;
    while (SDL_GetAudioStreamQueued(ltcOutStream_) < targetBytes && guard++ < 32) {
      // Re-seat the encoder when it has drifted more than a frame from the
      // deck, but let it free-run otherwise: re-setting every frame from a
      // jittery position read would make the emitted code stutter, and a
      // stuttering master is worse than a slightly late one.
      const double encoderSeconds = ltcOutEmittedFrames_ / ltcOutFps_ + ltcOutBaseSeconds_;
      if (!ltcOutPrimed_ || std::abs(sourceSeconds - encoderSeconds) > (2.0 / ltcOutFps_)) {
        const long long totalFrames =
          static_cast<long long>(std::llround(sourceSeconds * ltcOutFps_));
        const long long fpsWhole = static_cast<long long>(std::llround(ltcOutFps_));
        LtcSmpteTimecode tc {};
        std::snprintf(tc.timezone, sizeof(tc.timezone), "+0000");
        tc.frame = static_cast<unsigned char>(totalFrames % std::max(1LL, fpsWhole));
        const long long totalSecs = totalFrames / std::max(1LL, fpsWhole);
        tc.secs  = static_cast<unsigned char>(totalSecs % 60);
        tc.mins  = static_cast<unsigned char>((totalSecs / 60) % 60);
        tc.hours = static_cast<unsigned char>((totalSecs / 3600) % 24);
        ltcApi_.encoderSetTimecodeFn(ltcEncoder_, &tc);
        ltcOutBaseSeconds_ = sourceSeconds;
        ltcOutEmittedFrames_ = 0;
        ltcOutPrimed_ = true;
      }

      ltcApi_.encoderEncodeFrameFn(ltcEncoder_);
      const int got = ltcApi_.encoderGetBufferFn(ltcEncoder_, ltcOutFrameBuf_.data());
      if (got <= 0) {
        break;
      }
      // libltc emits unsigned 8-bit centred on 128; widen to s16 and place it on
      // the routed channel only, leaving the rest silent.
      const std::size_t frames = static_cast<std::size_t>(got);
      ltcOutPcm_.assign(frames * static_cast<std::size_t>(ltcOutChannels_), 0);
      for (std::size_t f = 0; f < frames; ++f) {
        const int centred = static_cast<int>(ltcOutFrameBuf_[f]) - 128;
        ltcOutPcm_[f * static_cast<std::size_t>(ltcOutChannels_) +
                   static_cast<std::size_t>(ltcOutChannel_)] =
          static_cast<std::int16_t>(std::clamp(centred * 256, -32768, 32767));
      }
      SDL_PutAudioStreamData(ltcOutStream_, ltcOutPcm_.data(),
                             static_cast<int>(ltcOutPcm_.size() * sizeof(std::int16_t)));
      if (ltcApi_.encoderBufferFlushFn) {
        ltcApi_.encoderBufferFlushFn(ltcEncoder_);
      }
      ltcApi_.encoderIncTimecodeFn(ltcEncoder_);
      ++ltcOutEmittedFrames_;
    }
  }

  double defaultLtcCaptureFpsHint() const {
    if (project_.focusedDeckIndex >= 0 &&
        project_.focusedDeckIndex < static_cast<int>(project_.decks.size())) {
      double fps = project_.decks[project_.focusedDeckIndex].timecodeFps;
      if (std::isfinite(fps) && fps > 1.0) {
        return fps;
      }
    }
    return 30.0;
  }

  std::string preferredLtcCaptureDeviceName() const {
    if (const char* env = std::getenv("DECKBOY_LTC_DEVICE"); env && *env) {
      return std::string(env);
    }
    return {};
  }

  void ltcLoop(void* decoder, SDL_AudioStream* captureStream, int sampleRate, int channelCount, double fpsHint) {
    std::vector<std::int16_t> interleavedSamples(4096u * static_cast<size_t>(std::max(1, channelCount)));
    std::vector<std::int16_t> monoSamples(4096);
    std::array<std::uint8_t, LtcApi::kFrameExtBytes> frameExt {};
    std::int64_t samplePos = 0;
    LtcFpsEstimator fpsEstimator;
    fpsEstimator.estimate = std::isfinite(fpsHint) && fpsHint > 1.0 ? fpsHint : 30.0;
    double lastSentSeconds = -1.0;
    double lastSentFps = 0.0;

    while (!ltcStop_.load()) {
      Uint32 queuedBytes = static_cast<Uint32>(
        std::max(0, SDL_GetAudioStreamAvailable(captureStream)));
      Uint32 minBytes = static_cast<Uint32>(sizeof(std::int16_t) * std::max(1, channelCount));
      if (queuedBytes < minBytes) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        continue;
      }

      size_t sampleFramesAvailable = queuedBytes / (sizeof(std::int16_t) * static_cast<size_t>(std::max(1, channelCount)));
      size_t framesToRead = std::clamp<size_t>(sampleFramesAvailable, 1, 4096);
      interleavedSamples.resize(framesToRead * static_cast<size_t>(std::max(1, channelCount)));
      int bytesRead = SDL_GetAudioStreamData(
        captureStream,
        interleavedSamples.data(),
        static_cast<int>(interleavedSamples.size() * sizeof(std::int16_t)));
      size_t samplesRead = bytesRead > 0 ? static_cast<size_t>(bytesRead) / sizeof(std::int16_t) : 0;
      size_t framesRead = samplesRead / static_cast<size_t>(std::max(1, channelCount));
      if (framesRead == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        continue;
      }

      monoSamples.resize(framesRead);
      for (size_t frameIndex = 0; frameIndex < framesRead; ++frameIndex) {
        monoSamples[frameIndex] = interleavedSamples[frameIndex * static_cast<size_t>(std::max(1, channelCount))];
      }

      ltcApi_.decoderWriteS16Fn(decoder, monoSamples.data(), monoSamples.size(), samplePos);
      samplePos += static_cast<std::int64_t>(monoSamples.size());

      while (ltcApi_.decoderQueueLengthFn(decoder) > 0) {
        if (ltcApi_.decoderReadFn(decoder, frameExt.data()) <= 0) {
          break;
        }
        auto decoded = decodeLtcFrameBytes(frameExt.data());
        if (!decoded) {
          continue;
        }

        fpsEstimator.observe(*decoded);
        double decodedFps = fpsEstimator.current(fpsHint);
        if (!std::isfinite(decodedFps) || decodedFps <= 1.0) {
          decodedFps = 30.0;
        }
        double tcSeconds = decoded->hours * 3600.0
          + decoded->minutes * 60.0
          + decoded->seconds
          + (decoded->frames / decodedFps);

        bool changed = std::fabs(tcSeconds - lastSentSeconds) > (0.5 / std::max(1.0, decodedFps))
                     || std::fabs(decodedFps - lastSentFps) > 0.01;
        if (!changed) {
          continue;
        }

        std::ostringstream secondsText;
        secondsText << std::fixed << std::setprecision(6) << tcSeconds;
        std::ostringstream fpsText;
        if (std::fabs(decodedFps - 29.97) < 0.01) {
          fpsText << "29.97";
        } else {
          fpsText << std::fixed << std::setprecision(2) << decodedFps;
        }
        enqueueRemoteCommand("LTCEXT " + secondsText.str() + " " + fpsText.str());
        lastSentSeconds = tcSeconds;
        lastSentFps = decodedFps;
      }
    }

    ltcApi_.decoderQueueFlushFn(decoder);
    ltcApi_.decoderFreeFn(decoder);
  }

  // Resolve a preferred recording device name to a live SDL3 device id.
  // ---- Live audio input ----------------------------------------------------
  // Opening someone's microphone is not something to do implicitly, so this is
  // strictly opt-in and reports the device that actually opened rather than the
  // one that was asked for -- they differ whenever the saved device has been
  // unplugged, and silently falling back to a different mic is the kind of
  // surprise that ruins a recording.
  bool startAudioInput() {
    stopAudioInput();
    SDL_AudioSpec desired {};
    desired.freq = kAudioRate;
    desired.format = SDL_AUDIO_S16;
    desired.channels = 2;

    std::string wanted = project_.audioInputDeviceName;
    std::string effective = wanted;
    SDL_AudioDeviceID target = audioRecordingDeviceIdForName(wanted);
    if (target == 0) {
      effective.clear();
      target = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
    }
    SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(target, &desired, nullptr, nullptr);
    if (!stream && target != SDL_AUDIO_DEVICE_DEFAULT_RECORDING) {
      effective.clear();
      stream = SDL_OpenAudioDeviceStream(
        SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &desired, nullptr, nullptr);
    }
    if (!stream) {
      failRemoteCommand("audio input: device unavailable");
      showLog("AUDIO IN FAIL", wanted.empty() ? "(default)" : wanted);
      return false;
    }
    // A recording stream opens PAUSED like any other; without this it captures
    // nothing and the meter sits at zero looking like a dead microphone.
    deckboySetAudioPaused(stream, false);
    audioInputStream_ = stream;
    audioInputActiveDevice_ = effective;
    const std::string shown = effective.empty() ? "(system default)" : effective;
    triggerToast("audio input: " + shown);
    showLog("AUDIO IN", shown);
    if (!wanted.empty() && effective.empty()) {
      // Said out loud rather than swallowed: the operator chose a device and
      // is getting a different one.
      triggerToast("requested input missing - using default");
    }
    return true;
  }

  void stopAudioInput() {
    if (!audioInputStream_) return;
    SDL_DestroyAudioStream(audioInputStream_);
    audioInputStream_ = nullptr;
    audioInputActiveDevice_.clear();
    audioInputPeak_ = 0.0;
    // Drop anything captured but not yet muxed, or the next recording would
    // open with audio from the previous session.
    inputAudioRing_.clear(1);
  }

  bool audioInputRunning() const { return audioInputStream_ != nullptr; }

  // Drain the device each tick, meter it, and retain programme input in a
  // bounded ring that every active egress can read independently.
  void pumpAudioInput() {
    if (!audioInputStream_) return;
    const int avail = SDL_GetAudioStreamAvailable(audioInputStream_);
    if (avail <= 0) return;
    audioInputScratch_.resize(static_cast<std::size_t>(avail) / sizeof(std::int16_t));
    const int got = SDL_GetAudioStreamData(
      audioInputStream_, audioInputScratch_.data(), avail);
    if (got <= 0) return;
    const std::size_t n = static_cast<std::size_t>(got) / sizeof(std::int16_t);
    const double gain = std::pow(10.0, std::clamp(project_.audioInputGainDb, -40.0, 40.0) / 20.0);
    double peak = 0.0;
    // Gain is applied to the SAMPLES, not just to the meter. Metering a level
    // the recording does not actually carry would make the meter a liar.
    for (std::size_t i = 0; i < n; ++i) {
      const double scaled = audioInputScratch_[i] * gain;
      // Clip is detected BEFORE the clamp. Checking the clamped value can only
      // ever report exactly full scale, which real signals rarely hit even
      // when badly overdriven.
      if (std::abs(scaled) >= 32767.0) project_.audioInputClipLatch = true;
      audioInputScratch_[i] = static_cast<std::int16_t>(std::clamp(scaled, -32768.0, 32767.0));
      const double v = std::abs(audioInputScratch_[i] / 32768.0);
      if (v > peak) peak = v;
    }
    // A ~ listening to the live input hears it here while Settings has it open.
    if (lfoInputHistoryWanted_) {
      appendLfoHistory(lfoInputHistory_, audioInputScratch_.data(), n / 2, kLfoInputHistoryFrames);
    }
    // A mono source captured as stereo lands in one leg with silence in the
    // other. Sum to both so it plays back centred rather than one-sided.
    if (project_.audioInputMono) {
      for (std::size_t i = 0; i + 1 < n; i += 2) {
        const int mixL = audioInputScratch_[i];
        const int mixR = audioInputScratch_[i + 1];
        const std::int16_t m = static_cast<std::int16_t>(
          std::clamp((mixL + mixR) / 2, -32768, 32767));
        audioInputScratch_[i] = m;
        audioInputScratch_[i + 1] = m;
      }
    }
    // Live captions listening to the input need it too, programme or not.
    if (project_.audioInputToProgram || liveCaptionsListensToInput()) {
      audioInputScratch_.resize(n);
      inputAudioRing_.push(0, audioInputScratch_);
    }
    // Fast attack, slow release. A meter that falls as fast as it rises is
    // unreadable, and a visualiser driven by one twitches instead of moving.
    if (peak > audioInputPeak_) {
      audioInputPeak_ = peak;
    } else {
      audioInputPeak_ += (peak - audioInputPeak_) * 0.08;
    }
  }

  SDL_AudioDeviceID audioRecordingDeviceIdForName(const std::string& name) {
    if (name.empty()) {
      return SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
    }
    SDL_AudioDeviceID result = 0;
    int count = 0;
    if (SDL_AudioDeviceID* ids = SDL_GetAudioRecordingDevices(&count)) {
      for (int index = 0; index < count; ++index) {
        const char* deviceName = SDL_GetAudioDeviceName(ids[index]);
        if (deviceName && name == deviceName) {
          result = ids[index];
          break;
        }
      }
      SDL_free(ids);
    }
    return result;
  }

  bool startLtcIngest() {
    if (ltcThread_.joinable() || ltcCaptureStream_ != nullptr) {
      return true;
    }
    if (!ltcApi_.ensureLoaded()) {
      ltcLastError_ = ltcApi_.loadError.empty() ? "ltc runtime missing" : ltcApi_.loadError;
      return false;
    }

    // The SDL3 recording stream converts to this spec regardless of the
    // hardware format, so no "obtained"-spec handling is needed: the read
    // side is always 48 kHz mono S16.
    SDL_AudioSpec desired {};
    desired.freq = kAudioRate;
    desired.format = SDL_AUDIO_S16;
    desired.channels = 1;

    std::string preferredDevice = preferredLtcCaptureDeviceName();
    std::string effectiveDevice = preferredDevice;
    SDL_AudioDeviceID target = audioRecordingDeviceIdForName(preferredDevice);
    if (target == 0) {
      effectiveDevice.clear();
      target = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
    }
    SDL_AudioStream* captureStream = SDL_OpenAudioDeviceStream(target, &desired, nullptr, nullptr);
    if (!captureStream && target != SDL_AUDIO_DEVICE_DEFAULT_RECORDING) {
      effectiveDevice.clear();
      captureStream = SDL_OpenAudioDeviceStream(
        SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &desired, nullptr, nullptr);
    }
    if (!captureStream) {
      ltcLastError_ = "ltc audio input unavailable";
      return false;
    }

    int sampleRate = kAudioRate;
    int channelCount = 1;
    double fpsHint = defaultLtcCaptureFpsHint();
    int apv = static_cast<int>(std::llround(static_cast<double>(sampleRate) / std::max(1.0, fpsHint)));
    apv = std::clamp(apv, 200, 4000);
    void* decoder = ltcApi_.decoderCreateFn(apv, 32);
    if (!decoder) {
      SDL_DestroyAudioStream(captureStream);
      ltcLastError_ = "ltc decoder init failed";
      return false;
    }

    ltcCaptureStream_ = captureStream;
    ltcCaptureSampleRate_ = sampleRate;
    ltcCaptureChannels_ = channelCount;
    ltcCaptureDeviceName_ = effectiveDevice;
    ltcLastError_.clear();
    ltcLastAnnouncedError_.clear();
    ltcRestartBlockedUntilMs_ = 0;
    ltcStop_.store(false);
    ltcThread_ = std::thread([this, decoder, captureStream, sampleRate, channelCount, fpsHint]() {
      deckboyReleaseSdlStateAtThreadExit();
      ltcLoop(decoder, captureStream, sampleRate, channelCount, fpsHint);
    });
    SDL_ResumeAudioStreamDevice(captureStream);
    return true;
  }

  void stopLtcIngest() {
    ltcRestartBlockedUntilMs_ = 0;
    ltcStop_.store(true);
    if (ltcThread_.joinable()) {
      ltcThread_.join();
    }
    if (ltcCaptureStream_) {
      SDL_DestroyAudioStream(ltcCaptureStream_);
      ltcCaptureStream_ = nullptr;
    }
    ltcCaptureSampleRate_ = 0;
    ltcCaptureChannels_ = 0;
    ltcCaptureDeviceName_.clear();
  }

  void refreshLtcCaptureState() {
    if (!project_.ltcIngestEnabled) {
      stopLtcIngest();
      ltcLastError_.clear();
      ltcLastAnnouncedError_.clear();
      return;
    }
    if (ltcThread_.joinable() || ltcCaptureStream_ != nullptr) {
      return;
    }
    Uint64 now = SDL_GetTicks();
    if (ltcRestartBlockedUntilMs_ > now) {
      return;
    }
    if (!startLtcIngest()) {
      ltcRestartBlockedUntilMs_ = now + 3000;
      if (!ltcLastError_.empty() && ltcLastError_ != ltcLastAnnouncedError_) {
        triggerToast("ltc: " + ltcLastError_);
        ltcLastAnnouncedError_ = ltcLastError_;
      }
    }
  }

  void destroyDeckRuntime(DeckRuntime& runtime) {
    // Its LANES first: their engines' textures live on this runtime's hidden
    // renderer, which a lane shares and must never destroy (destroyLane).
    for (auto& entry : runtime.lanes) destroyLane(entry.second);
    runtime.lanes.clear();
    finishOutgoingTail(runtime);   // its engine and streams first, same rules
    if (runtime.mediaEngine) {
      // Take the device back BEFORE tearing the engine down. Without this the
      // engine still holds the stream through stopAll() and again through
      // ~MediaEngine's own stopAll(), touching an SDL audio stream while the
      // rest of the shutdown is pulling the audio subsystem apart around it.
      runtime.mediaEngine->detachAudioDevice();
      runtime.mediaEngine->stopAll();
      runtime.mediaEngine.reset();
    }
    if (runtime.browserRenderer) {
      runtime.browserRenderer->stop();
      runtime.browserRenderer.reset();
    }
    runtime.browserCueLive = false;
    if (runtime.audioStream) {
      SDL_DestroyAudioStream(runtime.audioStream);
      runtime.audioStream = nullptr;
    }
    // The monitor is opened per deck, so it is closed per deck. Adding a
    // playlist rebuilds every runtime, so a miss here leaks one audio device
    // per deck per rebuild rather than once.
    if (runtime.monitorAudioStream) {
      SDL_DestroyAudioStream(runtime.monitorAudioStream);
      runtime.monitorAudioStream = nullptr;
    }
    if (runtime.outputRenderer) {
      releaseEgressGpuOn(runtime.outputRenderer);
      SDL_DestroyRenderer(runtime.outputRenderer);
      runtime.outputRenderer = nullptr;
    }
    if (runtime.outputWindow) {
      SDL_DestroyWindow(runtime.outputWindow);
      runtime.outputWindow = nullptr;
    }
  }

  static std::string shellQuoteSingle(const std::string& value) {
    std::string escaped;
    escaped.reserve(value.size() + 8);
    escaped.push_back('\'');
    for (char ch : value) {
      if (ch == '\'') {
        escaped += "'\"'\"'";
      } else {
        escaped.push_back(ch);
      }
    }
    escaped.push_back('\'');
    return escaped;
  }

  struct OutputBackendRuntimeRoute {
    bool windowSupported = true;
    bool streamSupported = false;
    bool ndiSupported = false;
    bool deckLinkSupported = false;
    bool spoutSupported = false;
    std::string summary;
  };

  const deckboy::platform::OutputBackendCatalog& outputBackendCatalog() const {
    static std::unique_ptr<deckboy::platform::OutputBackendCatalog> catalog =
      deckboy::platform::createOutputBackendCatalog();
    return *catalog;
  }

  deckboy::platform::OutputBackendRouteRequest outputBackendRouteRequestForOutput(int outputIndex) const {
    deckboy::platform::OutputBackendRouteRequest request;
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return request;
    }
    const OutputTarget& output = project_.outputs[outputIndex];
    request.outputType = normalizeOutputType(output.outputType);
    request.streamEnabled = output.streamEnabled;
    request.ndiEnabled = output.ndiEnabled || output.ndiKeyEnabled;
    request.deckLinkEnabled = output.deckLinkEnabled;
    request.spoutEnabled = output.spoutEnabled;
    return request;
  }

  OutputBackendRuntimeRoute resolveOutputBackendRuntimeRoute(int outputIndex) const {
    OutputBackendRuntimeRoute route;
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      route.summary = "invalid";
      return route;
    }
    auto request = outputBackendRouteRequestForOutput(outputIndex);
    auto plan = deckboy::platform::planOutputBackendRoute(request, outputBackendCatalog());
    std::ostringstream summary;
    bool wroteToken = false;
    for (const auto& step : plan.steps) {
      if (wroteToken) {
        summary << '+';
      }
      summary << step.backendId << '[' << (step.supported ? "ok" : "stub") << ']';
      wroteToken = true;
      switch (step.kind) {
        case deckboy::platform::OutputRouteKind::Window:
          route.windowSupported = step.supported;
          break;
        case deckboy::platform::OutputRouteKind::Stream:
          route.streamSupported = step.supported;
          break;
        case deckboy::platform::OutputRouteKind::Ndi:
          route.ndiSupported = step.supported;
          break;
        case deckboy::platform::OutputRouteKind::DeckLink:
          route.deckLinkSupported = step.supported;
          break;
        case deckboy::platform::OutputRouteKind::Spout:
          route.spoutSupported = step.supported;
          break;
      }
    }
    route.summary = wroteToken ? summary.str() : "none";
    return route;
  }

  std::string outputBackendRouteSummary(int outputIndex) const {
    return resolveOutputBackendRuntimeRoute(outputIndex).summary;
  }

  struct IntegrationBackendRuntimeRoute {
    bool atemEnabled = false;
    bool atemSupported = false;
    bool ndiTriggerEnabled = false;
    bool ndiTriggerSupported = false;
    bool nmcSyncEnabled = false;
    bool nmcSyncSupported = false;
    std::string nmcSyncMode;
    bool mtcIngestEnabled = false;
    bool mtcIngestSupported = false;
    bool ltcIngestEnabled = false;
    bool ltcIngestSupported = false;
    bool dmxArtNetEnabled = false;
    bool dmxArtNetSupported = false;
    std::string summary;
  };

  const deckboy::platform::IntegrationBackendCatalog& integrationBackendCatalog() const {
    static std::unique_ptr<deckboy::platform::IntegrationBackendCatalog> catalog =
      deckboy::platform::createIntegrationBackendCatalog();
    return *catalog;
  }

  deckboy::platform::IntegrationBackendRouteRequest integrationBackendRouteRequest() const {
    deckboy::platform::IntegrationBackendRouteRequest request;
    request.atemTriggerEnabled = project_.atemTriggerEnabled;
    request.ndiTriggerEnabled = project_.ndiTriggerEnabled;
    request.nmcSyncEnabled = project_.nmcSyncEnabled;
    request.mtcIngestEnabled = project_.mtcIngestEnabled;
    request.ltcIngestEnabled = project_.ltcIngestEnabled;
    request.dmxArtNetEnabled = project_.dmxArtNetEnabled;
    return request;
  }

  IntegrationBackendRuntimeRoute resolveIntegrationBackendRuntimeRoute() const {
    IntegrationBackendRuntimeRoute route;
    auto plan = deckboy::platform::planIntegrationBackendRoute(
      integrationBackendRouteRequest(),
      integrationBackendCatalog());
    std::ostringstream summary;
    bool wroteToken = false;
    for (const auto& step : plan.steps) {
      if (wroteToken) {
        summary << ',';
      }
      summary << step.backendId
              << '[' << (step.enabled ? "on" : "off") << ','
              << (step.supported ? "ok" : "stub");
      switch (step.kind) {
        case deckboy::platform::IntegrationBackendKind::AtemTrigger:
          route.atemEnabled = step.enabled;
          route.atemSupported = step.supported;
          break;
        case deckboy::platform::IntegrationBackendKind::NdiTrigger:
          route.ndiTriggerEnabled = step.enabled;
          route.ndiTriggerSupported = step.supported;
          break;
        case deckboy::platform::IntegrationBackendKind::NmcSync:
          route.nmcSyncEnabled = step.enabled;
          route.nmcSyncSupported = step.supported;
          route.nmcSyncMode = resolvedNmcSyncMode();
          if (step.enabled && step.supported) {
            summary << ',' << (route.nmcSyncMode == "output" ? "out" : "in");
          }
          break;
        case deckboy::platform::IntegrationBackendKind::MtcIngest:
          route.mtcIngestEnabled = step.enabled;
          route.mtcIngestSupported = step.supported;
          break;
        case deckboy::platform::IntegrationBackendKind::LtcIngest:
          route.ltcIngestEnabled = step.enabled;
          route.ltcIngestSupported = step.supported;
          break;
        case deckboy::platform::IntegrationBackendKind::DmxArtNet:
          route.dmxArtNetEnabled = step.enabled;
          route.dmxArtNetSupported = step.supported;
          break;
      }
      summary << ']';
      wroteToken = true;
    }
    route.summary = wroteToken ? summary.str() : "none";
    return route;
  }

  std::string integrationBackendRouteSummary() const {
    return resolveIntegrationBackendRuntimeRoute().summary;
  }

#include "app_output_egress.ipp"

  void destroyOutputRuntime(OutputRuntime& runtime) {
    if (runtime.outputRenderer) releaseScopesCapture(runtime.outputRenderer);
    stopOutputStreamRuntime(runtime);
    // The house overlay belongs to this output's renderer, so it dies with it.
    if (runtime.overlayTexture) {
      SDL_DestroyTexture(runtime.overlayTexture);
      runtime.overlayTexture = nullptr;
    }
    runtime.overlayTexturePath.clear();
#if defined(DECKBOY_HAS_NDI_SDK)
    if (runtime.ndiKeySender && ndiApi_.sendDestroyFn) {
      ndiApi_.sendDestroyFn(runtime.ndiKeySender);
      runtime.ndiKeySender = nullptr;
    }
    runtime.ndiKeySenderName.clear();
    runtime.ndiKeyFrameBuffer.clear();
    if (runtime.ndiSender && ndiApi_.sendDestroyFn) {
      ndiApi_.sendDestroyFn(runtime.ndiSender);
      runtime.ndiSender = nullptr;
    }
    runtime.ndiSenderName.clear();
    runtime.ndiTallySeen = false;
    runtime.ndiFrameBuffer.clear();
#endif
    runtime.ndiAudioReadSamplesByDeck.clear();
    runtime.ndiAudioSampleRemainder = 0.0;
    runtime.latestCapturedFrame = {};
    runtime.delayFrames.clear();
    for (auto& [sourceDeckIndex, texture] : runtime.layerBridgeTextures) {
      (void) sourceDeckIndex;
      if (texture) {
        SDL_DestroyTexture(texture);
      }
    }
    runtime.layerBridgeTextures.clear();
    runtime.layerBridgeTextureWidths.clear();
    runtime.layerBridgeTextureHeights.clear();
    runtime.layerBridgeTextureFormats.clear();
    runtime.layerBridgeFrameIndices.clear();
    runtime.layerBridgePixelPointers.clear();
    runtime.layerBridgeCueKeys.clear();
    for (auto& [overlayKey, texture] : runtime.overlayBridgeTextures) {
      (void) overlayKey;
      if (texture) {
        SDL_DestroyTexture(texture);
      }
    }
    runtime.overlayBridgeTextures.clear();
    runtime.overlayBridgeTextureWidths.clear();
    runtime.overlayBridgeTextureHeights.clear();
    runtime.overlayBridgeTextureFormats.clear();
    runtime.overlayBridgeFrameIndices.clear();
    runtime.overlayBridgeCueKeys.clear();
    // The render targets go the same way. A texture left behind when a runtime
    // is torn down outlives its renderer, and destroying it afterwards is a
    // use-after-free rather than a leak.
    for (auto& [targetKey, slot] : runtime.overlayBridgeTargets) {
      (void) targetKey;
      if (slot.texture) {
        SDL_DestroyTexture(slot.texture);
      }
    }
    runtime.overlayBridgeTargets.clear();
    runtime.transitionUploadStamps.clear();
    runtime.transitionCpuFrames.clear();
    runtime.layerLookFrames.clear();
    runtime.heldLookFrames.clear();
    runtime.layerBridgeScratchPixels.clear();
    runtime.layerFxShrinkUsed.clear();
    runtime.layerGpuFxTextures.clear();
    runtime.layerGpuLooks.clear();
    for (auto& [kept, texture] : runtime.heldGpuLookTextures) {
      (void) kept;
      if (texture) SDL_DestroyTexture(texture);
    }
    runtime.heldGpuLookTextures.clear();
    releaseTransitionGpuWraps(runtime);
    runtime.layerGpuFxRan.clear();
    runtime.gpuTransitionSlots.clear();
#if DECKBOY_INPROC_DECODE
    // The pixel-buffer wraps go too. They hold a Metal view of an IOSurface
    // the decoder owns; outliving this renderer is a use-after-free, and the
    // AVFrame ref keeping the surface alive is released when the frame is.
    for (auto& [pbDeckIndex, texture] : runtime.layerPixelBufferTextures) {
      (void) pbDeckIndex;
      if (texture) {
        SDL_DestroyTexture(texture);
      }
    }
    runtime.layerPixelBufferTextures.clear();
    runtime.layerPixelBufferFrameIndices.clear();
    for (auto& [gpuDeckIndex, texture] : runtime.layerGpuTextures) {
      (void) gpuDeckIndex;
      if (texture) {
        SDL_DestroyTexture(texture);  // wrapped texture first…
      }
    }
    runtime.layerGpuTextures.clear();
    for (auto& [gpuDeckIndex, texture2D] : runtime.layerGpuTexture2Ds) {
      (void) gpuDeckIndex;
      deckboy::libav::releaseD3D11Texture(texture2D);  // …then its backing D3D11 texture
    }
    runtime.layerGpuTexture2Ds.clear();
    runtime.layerGpuTextureSizes.clear();
    runtime.layerGpuTextureFormats.clear();
    runtime.layerGpuFrameIndices.clear();
    runtime.gpuDownloadScratch = DecodedFrame{};
    if (runtime.rendererD3DDevice) {
      runtime.rendererD3DDevice = nullptr;
      // This device is going away — zero-copy decks bound to it must restart.
      scheduleDecodeDeviceReconcile();
    }
#endif
    if (runtime.compositorTexture) {
      SDL_DestroyTexture(runtime.compositorTexture);
      runtime.compositorTexture = nullptr;
    }
    releaseMaskTextures(runtime);
    if (runtime.testCardCanvas) {
      SDL_DestroyTexture(runtime.testCardCanvas);
      runtime.testCardCanvas = nullptr;
      runtime.testCardCanvasW = runtime.testCardCanvasH = 0;
    }
    if (runtime.testCardPatch) {
      SDL_DestroyTexture(runtime.testCardPatch);
      runtime.testCardPatch = nullptr;
      runtime.testCardPatchCell = 0;
    }
    releaseEgressGpu(runtime);
    if (runtime.hdrReadback) {
      deckboy::gpu::destroyStagingReadback(runtime.hdrReadback);
      runtime.hdrReadback = nullptr;
    }
    if (runtime.hdrP010Readback) {
      deckboy::gpu::destroyHdrP010Readback(runtime.hdrP010Readback);
      runtime.hdrP010Readback = nullptr;
    }
    if (runtime.hdrWireReadback) {
      deckboy::gpu::destroyHdrP010Readback(runtime.hdrWireReadback);
      runtime.hdrWireReadback = nullptr;
    }
    runtime.hdrWireUnavailable = false;
    runtime.hdrWireMisses = 0;
    runtime.hdrP010Unavailable = false;
    runtime.hdrP010Misses = 0;
    runtime.hdrReadbackUnavailable = false;
    runtime.hdrReadbackMisses = 0;
    // Outside the branch above: when the renderer had no asynchronous path
    // there is no handle to free, and clearing the latch only inside it would
    // mean a new renderer never got asked.
    runtime.egressReadbackUnavailable = false;
    runtime.egressPublished.reset();
    runtime.egressPublishedAtMs = 0;
    releaseOutputPreviewTap(runtime);
    runtime.compositorWidth = 0;
    runtime.compositorHeight = 0;
    runtime.compositorFormat = SDL_PIXELFORMAT_UNKNOWN;
    runtime.compositorBitDepth = 8;
    // Flush a final black frame before the window goes away so the physical
    // display — and capture dongles that latch the last signal they received —
    // clears to black instead of freezing on the last-shown frame. Only a
    // visible window has anything on screen; hidden/stream runtimes skip this.
    if (runtime.outputRenderer && runtime.outputWindow &&
        !(SDL_GetWindowFlags(runtime.outputWindow) & SDL_WINDOW_HIDDEN)) {
      SDL_SetRenderTarget(runtime.outputRenderer, nullptr);
      SDL_SetRenderDrawColor(runtime.outputRenderer, 0, 0, 0, 255);
      // Two swaps: double/triple-buffered chains need a couple of presents to
      // push black all the way to the scanout buffer the dongle samples.
      for (int i = 0; i < 2; ++i) {
        SDL_RenderClear(runtime.outputRenderer);
        SDL_RenderPresent(runtime.outputRenderer);
      }
    }
    if (runtime.outputRenderer) {
      // The GPU effects live on this renderer's device: they go first.
      deckboy::gpu::destroyGpuEffects(runtime.gpuEffects);
      runtime.gpuEffects = nullptr;
      runtime.gpuEffectsTried = false;
      runtime.layerGpuFxTextures.clear();
      runtime.layerGpuLooks.clear();
      for (auto& [kept, texture] : runtime.heldGpuLookTextures) {
        (void) kept;
        if (texture) SDL_DestroyTexture(texture);
      }
      runtime.heldGpuLookTextures.clear();
      releaseTransitionGpuWraps(runtime);
      runtime.layerGpuFxRan.clear();
      runtime.gpuTransitionSlots.clear();   // their slots went with the GPU effects
      releaseEgressGpuOn(runtime.outputRenderer);   // recordings reading this one's composite
      SDL_DestroyRenderer(runtime.outputRenderer);
      runtime.outputRenderer = nullptr;
    }
    if (runtime.outputWindow) {
      SDL_DestroyWindow(runtime.outputWindow);
      runtime.outputWindow = nullptr;
    }
    runtime.pendingDisplayRuntimeRebuild = false;
    runtime.pendingDisplayMoveFullscreen = false;
    runtime.displayMoveRetryAtMs = 0;
    runtime.suppressRecoveryUntilMs = 0;
    runtime.recoveryPausedByEscape = false;
    runtime.fullscreenIntended = false;
    runtime.lastFullscreenRequestMs = 0;
    runtime.lastRecoveryAttemptMs = 0;
    runtime.healthState = OutputHealthState::Off;
    runtime.healthReason.clear();
    runtime.healthUpdatedAtMs = 0;
    runtime.fpsSampleStartedAtMs = 0;
    runtime.fpsFrameCount = 0;
    runtime.fpsMeasured = 0.0;
    runtime.lastPresentNs = 0;
    runtime.presentsCounted = 0;
    runtime.presentHitches = 0;
    runtime.presentsMissed = 0;
    runtime.presentTargetHz = 0.0;
    runtime.worstPresentGapMs = 0.0;
    runtime.lastMissNs = 0;
    runtime.missWindowStartNs = 0;
    runtime.missedInWindow = 0;
    runtime.lastMissWarningMs = 0;
    runtime.lastWarnedMissed = 0;
    runtime.firstPresentNs = 0;
    // Its clock is measured afresh; the warning stays said for the session.
    runtime.pacedSumMs = 0.0;
    runtime.pacedCount = 0;
    runtime.pacedWindowStartNs = 0;
    runtime.presentPacedHz = 0.0;
    runtime.presentPath = {};
    runtime.presentClockSuspect = false;
    runtime.presentClockLogged.clear();
    runtime.onTop = false;
    runtime.onTopCheckedMs = 0;
    runtime.onTopRaises = 0;
  }

#if DECKBOY_INPROC_DECODE
  // The D3D11 device in-process decode should target: the first enabled
  // window-type output's renderer, so zero-copy frames land on the device
  // that composites the program output. Falls back to any output runtime
  // with a hardware renderer; null means CPU-output decode.
  void* primaryOutputDecodeDevice() {
    void* anyDevice = nullptr;
    for (size_t i = 0; i < outputRuntimes_.size() && i < project_.outputs.size(); ++i) {
      OutputRuntime& runtime = outputRuntimes_[i];
      if (!runtime.outputRenderer || !runtime.rendererD3DDevice) {
        continue;
      }
      const OutputTarget& output = project_.outputs[i];
      if (output.enabled && outputHasScreen(output)) {
        return runtime.rendererD3DDevice;
      }
      if (!anyDevice) {
        anyDevice = runtime.rendererD3DDevice;
      }
    }
    return anyDevice;
  }

  void scheduleDecodeDeviceReconcile() {
    decodeDeviceReconcilePending_ = true;
  }

  // After output topology changes, restart decode on decks whose zero-copy
  // frames are bound to the wrong (or a destroyed) device — and on decks
  // that decoded to CPU because no device existed yet. RGBA effects cues
  // never bind a device and their frames report RGBA, so they are skipped.
  void reconcileDecodeDevices() {
    if (!decodeDeviceReconcilePending_) {
      return;
    }
    decodeDeviceReconcilePending_ = false;
    void* wanted = primaryOutputDecodeDevice();
    for (size_t deckIndex = 0; deckIndex < deckRuntimes_.size(); ++deckIndex) {
      MediaEngine* engine = deckRuntimes_[deckIndex].mediaEngine.get();
      if (!engine || !engine->inprocDecodeActive()) {
        continue;
      }
      const Cue* cue = engine->activeCue();
      if (!cue || cue->kind != CueKind::Video) {
        continue;
      }
      if (engine->activeDecodeDevice() == wanted) {
        continue;
      }
      const DecodedFrame* frame = engine->currentFrame();
      if (frame && frame->format != FramePixelFormat::NV12 &&
          frame->format != FramePixelFormat::P010) {
        continue;  // RGBA effects path — device is irrelevant
      }
      engine->refreshActiveCueRuntime();
    }
  }
#endif

  // The live mode of the display the operator currently has the program
  // output on: first enabled window-type output's renderer size + that
  // display's refresh rate (the project's explicit refresh override wins).
  // Patterns build at this raster (pixel-precision instruments stay 1:1
  // with the physical display) and animate at this refresh rate, tracking
  // display switches automatically.
  MediaEngine::OutputModeHint primaryOutputMode() {
    MediaEngine::OutputModeHint fallback;
    for (size_t i = 0; i < outputRuntimes_.size() && i < project_.outputs.size(); ++i) {
      OutputRuntime& runtime = outputRuntimes_[i];
      if (!runtime.outputRenderer) {
        continue;
      }
      int rw = 0;
      int rh = 0;
      if (!SDL_GetCurrentRenderOutputSize(runtime.outputRenderer, &rw, &rh) || rw <= 0 || rh <= 0) {
        continue;
      }
      MediaEngine::OutputModeHint mode;
      mode.width = rw;
      mode.height = rh;
      if (project_.outputRefreshRateHz > 0.0) {
        mode.refreshHz = project_.outputRefreshRateHz;  // "unless otherwise set"
      } else if (runtime.outputWindow) {
        SDL_DisplayID display = SDL_GetDisplayForWindow(runtime.outputWindow);
        if (const SDL_DisplayMode* dm = SDL_GetCurrentDisplayMode(display)) {
          mode.refreshHz = dm->refresh_rate;
        }
      }
      const OutputTarget& output = project_.outputs[i];
      if (output.enabled && outputHasScreen(output)) {
        return mode;
      }
      if (fallback.width == 0) {
        fallback = mode;
      }
    }
    return fallback;
  }

  // Put each deck back on the device its operator asked for, whenever the set
  // of devices changes.
  //
  // Two directions, and both matter in a venue:
  //
  //   GONE   -- the interface a deck is playing through has been unplugged, or
  //             powered off, or its driver has restarted. The logical device is
  //             dead and SDL will not migrate it, so audio stops with nothing
  //             on screen to say why. Reopening lands on the system default,
  //             which is at least audible.
  //   BACK   -- the interface named in the show has appeared. That is the
  //             ordinary case of a rack powered on after the PC, and until now
  //             it needed a restart: the fallback was permanent for the run.
  //
  // A deck that asked for the system default is left alone. SDL follows the
  // system default on its own for a stream opened that way, and reopening it
  // would interrupt audio to achieve nothing.
  // ── THE SAMPLE RATE THE DESK RUNS AT ──────────────────────────────────────
  //
  // Changing it reopens every deck's audio device, because the rate is a
  // property of the open device and there is no way to change one in place.
  // Refused outright while anything is playing: reopening a device under a
  // live cue is a gap in the sound, and the operator asking for 96k in the
  // middle of a show has almost certainly clicked the wrong thing.
  // Returns false and fills `why` when it refused, so the remote verb can
  // answer ERR with a reason -- "understood but cannot act" is an error, not
  // an OK, and a script setting a rate needs to know which it got.
  bool setAudioSampleRate(int rate, std::string* why = nullptr) {
    static const int kRates[] = {44100, 48000, 88200, 96000, 192000};
    bool known = false;
    for (int candidate : kRates) {
      if (candidate == rate) { known = true; break; }
    }
    if (!known) {
      const std::string reason = std::to_string(rate) + " is not one of "
        "44100, 48000, 88200, 96000, 192000";
      if (why) *why = reason;
      triggerToast("sample rate: " + reason,
                   ToastKind::Warning, kToastReadableMs);
      return false;
    }
    if (project_.audioSampleRate == rate) {
      triggerToast("sample rate: " + std::to_string(rate) + " Hz");
      return true;   // already there is not a failure
    }
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      const MediaEngine* engine = mediaEngineForDeck(deckIndex);
      if (engine && engine->state() == TransportState::Playing) {
        const std::string reason = "not while a cue is playing";
        if (why) *why = reason;
        triggerToast("sample rate: " + reason,
                     ToastKind::Warning, kToastReadableMs);
        return false;
      }
    }
    project_.audioSampleRate = rate;
    // Every deck's engine, then the devices: the engine has to know the rate
    // before the device it will feed is opened at it.
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      if (MediaEngine* engine = mediaEngineForDeck(deckIndex)) {
        engine->setAudioRate(rate);
      }
    }
    // Hand every device back and let the reconcile reopen them at the new
    // rate. detachAudioDevice FIRST on each, for the reason destroyDeckRuntime
    // gives: the engine must not be holding a stream while it is destroyed.
    for (DeckRuntime& runtime : deckRuntimes_) {
      // A tail mid-fade is still on the old rate's streams; it ends now.
      finishOutgoingTail(runtime);
      if (runtime.mediaEngine) {
        runtime.mediaEngine->detachAudioDevice();
      }
      if (runtime.audioStream) {
        SDL_DestroyAudioStream(runtime.audioStream);
        runtime.audioStream = nullptr;
      }
      runtime.audioDeviceInUse.clear();
    }
    reconcileDeckAudioDevices();
    triggerToast("sample rate: " + std::to_string(rate) + " Hz");
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  void reconcileDeckAudioDevices() {
    std::vector<std::string> present;
    int count = 0;
    if (SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count)) {
      present.reserve(static_cast<std::size_t>(count));
      for (int i = 0; i < count; ++i) {
        if (const char* name = SDL_GetAudioDeviceName(ids[i])) {
          present.emplace_back(name);
        }
      }
      SDL_free(ids);
    }
    // An empty list is not the same as "every device went away" -- it is also
    // what a driver reports mid-restart. Acting on it would move every deck to
    // a default that is itself missing, so wait for the next event.
    if (present.empty()) {
      return;
    }
    auto isPresent = [&present](const std::string& name) {
      return std::find(present.begin(), present.end(), name) != present.end();
    };

    // Where the system's sound goes now (systemDefaultPlaybackTarget says why
    // this is asked rather than left to SDL). Unknown, or a device SDL has not
    // listed, and there is nothing a reopen could reach: leave things be.
    const std::string systemOutput = systemDefaultPlaybackName();
    const bool systemOutputKnown = !systemOutput.empty() && isPresent(systemOutput);
    const bool systemOutputMoved =
      systemOutputKnown && !systemOutputSeen_.empty() && systemOutput != systemOutputSeen_;
    if (systemOutputKnown) {
      systemOutputSeen_ = systemOutput;
    }
    bool followingSystemOutput = false;   // a deck's sound is on it after this pass

    for (std::size_t deckIndex = 0; deckIndex < project_.decks.size(); ++deckIndex) {
      DeckRuntime* runtime = runtimeForDeck(static_cast<int>(deckIndex));
      if (!runtime || !runtime->audioStream) {
        continue;
      }
      const std::string wanted = project_.decks[deckIndex].audioOutputDeviceName;
      if (runtime->audioDeviceInUse.empty()) {
        // ON THE SYSTEM OUTPUT -- asked for, or fallen back to while a named
        // device is away. SDL moves these when the system output changes;
        // this catches the times it does not.
        if (systemOutputKnown && audioStreamDeviceName(runtime->audioStream) != systemOutput &&
            runtime->audioFollowTried != systemOutput) {
          runtime->audioFollowTried = systemOutput;
          const std::string was = audioStreamDeviceName(runtime->audioStream);
          reopenDeckAudioOutput(static_cast<int>(deckIndex), wanted);
          const bool moved = audioStreamDeviceName(runtime->audioStream) == systemOutput;
          std::cerr << "audio: deck " << (deckIndex + 1) << " was still on "
                    << (was.empty() ? std::string("no device") : was)
                    << " after the system output moved to " << systemOutput << "; "
                    << (moved ? "moved it" : "it would not open there") << '\n';
          if (!moved) {
            triggerToast("audio: deck " + std::to_string(deckIndex + 1) + " could not move to " +
                           systemOutput,
                         ToastKind::Warning, kToastReadableMs);
          }
        }
        if (systemOutputKnown && audioStreamDeviceName(runtime->audioStream) == systemOutput) {
          runtime->audioFollowTried.clear();
          followingSystemOutput = true;
        }
        if (wanted.empty()) {
          continue;
        }
      }
      const std::string inUse = runtime->audioDeviceInUse;
      const bool onIt = (inUse == wanted);
      if (onIt && isPresent(wanted)) {
        continue;                       // where it should be, and it is there
      }
      if (!onIt && !isPresent(wanted)) {
        continue;                       // still absent; already on the fallback
      }
      if (reopenDeckAudioOutput(static_cast<int>(deckIndex), wanted) &&
          runtime->audioDeviceInUse == wanted) {
        triggerToast("audio: deck " + std::to_string(deckIndex + 1) + " back on " + wanted);
      }
    }

    // The desk's own sounds, by the same rule. Nothing but the main thread
    // writes to this stream, so it can simply be opened again -- the new one
    // first, because nothing else would ever reopen it if that failed.
    if (uiAudioStream_ && systemOutputKnown) {
      if (audioStreamDeviceName(uiAudioStream_) == systemOutput) {
        uiAudioFollowTried_.clear();
      } else if (uiAudioFollowTried_ != systemOutput) {
        uiAudioFollowTried_ = systemOutput;
        SDL_AudioStream* previous = uiAudioStream_;
        uiAudioStream_ = nullptr;
        if (ensureUiAudioDevice()) {
          SDL_DestroyAudioStream(previous);
          if (songStream_) {   // Caroline's song follows, reopened on its next tick
            SDL_DestroyAudioStream(songStream_);
            songStream_ = nullptr;
            songNext_ = -1;
          }
        } else {
          uiAudioStream_ = previous;
        }
      }
    }

    // Said whichever of SDL or the lines above did the moving, so the desk
    // reads the same every time the sound changes place. Not under ASIO,
    // where the show's sound is on the ASIO driver and did not move at all.
    if (systemOutputMoved && followingSystemOutput && !asioArmed()) {
      std::cerr << "audio: now on " << systemOutput << '\n';
      triggerToast("audio: now on " + systemOutput);
    }
  }

  // ── NAMED OUTPUTS AND THE PATCH ───────────────────────────────────────────
  //
  // Settings > Audio, OUTPUTS and PATCH. A named output is a channel or a pair
  // on an interface; a playlist with a crosspoint into any of them is in the
  // patch, and the patch, not the playlist's own device, decides where it
  // sounds. Each interface the names are on is opened once per patched
  // playlist, at that interface's own width, and the gains do the rest
  // (MediaEngine::setPatchRouting) -- so turning a crosspoint on or off, or
  // changing its level, never reopens anything.

  static constexpr const char* kAsioDevicePrefix = "ASIO: ";

  bool deckInPatch(const Deck& deck) const { return !deck.audioPatch.empty(); }

  const NamedAudioOutput* namedAudioOutput(const std::string& name) const {
    for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
      if (named.name == name) return &named;
    }
    return nullptr;
  }

  const AudioPatchPoint* audioPatchPoint(const Deck& deck, const std::string& output) const {
    for (const AudioPatchPoint& point : deck.audioPatch) {
      if (point.output == output) return &point;
    }
    return nullptr;
  }

  // An interface's own width: what SDL says the device runs at, which is what
  // a stream must be opened with for channel n to land on its out n. Eight at
  // most, SDL's own limit. DECKBOY_TEST_DEVICE_CHANNELS widens every device,
  // so a test machine with nothing but stereo outs can check a patch onto
  // channels 3 to 8 (SDL's dummy driver takes any width it is given).
  int playbackDeviceChannels(const std::string& deviceName) {
    const SDL_AudioDeviceID id = deviceName.empty() ? systemDefaultPlaybackTarget()
                                                    : audioPlaybackDeviceIdForName(deviceName);
    if (id == 0) return 0;
    SDL_AudioSpec spec {};
    int frames = 0;
    int channels = SDL_GetAudioDeviceFormat(id, &spec, &frames) ? spec.channels : 2;
    if (const char* wide = std::getenv("DECKBOY_TEST_DEVICE_CHANNELS"); wide && *wide) {
      channels = std::max(channels, std::atoi(wide));
    }
    return std::clamp(channels, 1, 8);
  }

  // Where a named output is right now, and if nowhere, why. The why is shown
  // on its row in OUTPUTS and over the wire: an output that cannot be reached
  // says so rather than going somewhere else.
  struct NamedOutputReach {
    bool reachable = false;
    bool asio = false;
    std::string device;     // the SDL device, empty being the system output
    int deviceChannels = 0;
    std::string why;
  };
  NamedOutputReach namedOutputReach(const NamedAudioOutput& named) {
    NamedOutputReach reach;
    const int lastChannel = named.firstChannel + std::max(1, named.width) - 1;
    const std::string prefix = kAsioDevicePrefix;
    if (named.deviceName.rfind(prefix, 0) == 0) {
      reach.asio = true;
#if defined(DECKBOY_HAS_ASIO)
      const std::string driver = named.deviceName.substr(prefix.size());
      if (!asioArmed()) {
        reach.why = "ASIO is off";
      } else if (driver != project_.asioDriverName) {
        reach.why = "ASIO is on " + project_.asioDriverName;
      } else if (lastChannel > asioOutput_->channels()) {
        reach.why = "channel " + std::to_string(lastChannel) + ", ASIO has " +
                    std::to_string(asioOutput_->channels()) + " (ASIO outs)";
      } else {
        reach.reachable = true;
        reach.deviceChannels = asioOutput_->channels();
      }
#else
      reach.why = "no ASIO in this build";
#endif
      return reach;
    }
    reach.device = named.deviceName;
#if defined(DECKBOY_HAS_ASIO)
    if (asioArmed()) {
      reach.why = "the show plays through ASIO";
      return reach;
    }
#endif
    reach.deviceChannels = playbackDeviceChannels(named.deviceName);
    if (reach.deviceChannels <= 0) {
      reach.why = "not connected";
    } else if (lastChannel > reach.deviceChannels) {
      reach.why = "channel " + std::to_string(lastChannel) + ", but it has " +
                  std::to_string(reach.deviceChannels);
    } else {
      reach.reachable = true;
    }
    return reach;
  }

  // What a playlist in the patch is opened on: every interface any name is
  // on, so a cue whose own matrix sends somewhere the playlist's crosspoints
  // do not still has a stream to go out on. Under ASIO there is one
  // destination, the driver.
  struct DeckPatchPlan {
    std::vector<std::string> devices;     // SDL device names, in order; destination 0 first
    std::vector<int> channels;
    MediaEngine::PatchRouting routing;
    std::string signature;
  };
  DeckPatchPlan deckPatchPlan(int deckIndex) {
    DeckPatchPlan plan;
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    plan.routing.active = deckInPatch(deck);
    if (!plan.routing.active) {
      return plan;
    }
#if defined(DECKBOY_HAS_ASIO)
    const bool viaAsio = asioArmed();
#else
    const bool viaAsio = false;
#endif
    for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
      MediaEngine::PatchRouting::Output out;
      out.name = named.name;
      out.firstChannel = named.firstChannel - 1;
      out.width = named.width;
      if (const AudioPatchPoint* point = audioPatchPoint(deck, named.name)) {
        out.on = true;
        out.gainDb = point->gainDb;
      }
      const NamedOutputReach reach = namedOutputReach(named);
      if (reach.reachable && viaAsio) {
        out.dest = 0;
        if (plan.channels.empty()) plan.channels.push_back(reach.deviceChannels);
      } else if (reach.reachable) {
        const auto found = std::find(plan.devices.begin(), plan.devices.end(), reach.device);
        if (found != plan.devices.end()) {
          out.dest = static_cast<int>(found - plan.devices.begin());
        } else if (static_cast<int>(plan.devices.size()) < MediaEngine::kMaxAudioDestinations) {
          out.dest = static_cast<int>(plan.devices.size());
          plan.devices.push_back(reach.device);
          plan.channels.push_back(reach.deviceChannels);
        }
      }
      plan.routing.outputs.push_back(out);
    }
    plan.routing.destChannels = plan.channels;
    plan.signature = viaAsio ? std::string("asio") : std::string("sdl");
    for (std::size_t i = 0; i < plan.channels.size(); ++i) {
      plan.signature += "|" + (i < plan.devices.size() ? plan.devices[i] : std::string()) + "#" +
                        std::to_string(plan.channels[i]);
    }
    return plan;
  }

  // ── EDITING THEM: one set of functions for the cards and the wire ────────

  static std::string namedOutputChannelsLabel(const NamedAudioOutput& named) {
    return named.width >= 2
      ? std::to_string(named.firstChannel) + "-" + std::to_string(named.firstChannel + 1)
      : std::to_string(named.firstChannel);
  }

  static std::string namedOutputDeviceLabel(const NamedAudioOutput& named) {
    return named.deviceName.empty() ? std::string("system output") : named.deviceName;
  }

  // "" when it was added; otherwise why not.
  std::string addNamedOutput(const std::string& rawName, const std::string& deviceName,
                             int firstChannel, int width) {
    const std::string name = cleanAudioOutputName(rawName);
    if (name.empty()) return "a name is needed";
    if (namedAudioOutput(name)) return name + " already exists";
    if (static_cast<int>(project_.namedAudioOutputs.size()) >= kMaxNamedAudioOutputs) {
      return "sixteen outputs at most";
    }
    NamedAudioOutput named;
    named.name = name;
    named.deviceName = deviceName;
    named.firstChannel = std::clamp(firstChannel, 1, kMaxAudioOutputs);
    named.width = width == 1 ? 1 : 2;
    project_.namedAudioOutputs.push_back(named);
    markProjectDirty();
    return {};
  }

  // Its crosspoints go with it: a patch point to a name that is not there
  // would sit in the show doing nothing. A cue's matrix keeps its points, so
  // an output removed by mistake and added back finds its cues as they were.
  void removeNamedOutput(const std::string& name) {
    auto& list = project_.namedAudioOutputs;
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const NamedAudioOutput& o) { return o.name == name; }),
               list.end());
    for (Deck& deck : project_.decks) {
      deck.audioPatch.erase(std::remove_if(deck.audioPatch.begin(), deck.audioPatch.end(),
                                           [&](const AudioPatchPoint& p) { return p.output == name; }),
                            deck.audioPatch.end());
    }
    markProjectDirty();
  }

  // A rename carries everything that sends to the name: the patch and every
  // cue's matrix.
  std::string renameNamedOutput(const std::string& from, const std::string& rawTo) {
    const std::string to = cleanAudioOutputName(rawTo);
    if (to.empty()) return "a name is needed";
    if (to == from) return {};
    if (namedAudioOutput(to)) return to + " already exists";
    bool found = false;
    for (NamedAudioOutput& named : project_.namedAudioOutputs) {
      if (named.name == from) { named.name = to; found = true; }
    }
    if (!found) return "no output called " + from;
    for (Deck& deck : project_.decks) {
      for (AudioPatchPoint& point : deck.audioPatch) {
        if (point.output == from) point.output = to;
      }
      for (Cue& cue : deck.cues) {
        for (AudioCrosspoint& p : cue.audioMatrix) {
          if (p.output == from) p.output = to;
        }
      }
    }
    markProjectDirty();
    return {};
  }

  // A crosspoint on, at a level, or (no level) off.
  void setAudioPatchPoint(int deckIndex, const std::string& output, std::optional<float> gainDb) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    auto& row = project_.decks[static_cast<std::size_t>(deckIndex)].audioPatch;
    auto it = std::find_if(row.begin(), row.end(),
                           [&](const AudioPatchPoint& p) { return p.output == output; });
    if (!gainDb) {
      if (it != row.end()) row.erase(it);
    } else if (it != row.end()) {
      it->gainDb = std::clamp(*gainDb, kAudioPatchMinDb, kAudioPatchMaxDb);
    } else {
      row.push_back(AudioPatchPoint {output, std::clamp(*gainDb, kAudioPatchMinDb, kAudioPatchMaxDb)});
    }
    markProjectDirty();
  }

  static std::string audioPatchLevelLabel(float gainDb) {
    char text[16];
    std::snprintf(text, sizeof(text), "%.0f", static_cast<double>(gainDb));
    return std::string(text) == "-0" ? std::string("0") : std::string(text);
  }

  // A playlist's patch row and its streams agree, or it is reopened. Run each
  // tick: an interface plugged in or out, an output moved to another device,
  // a playlist going into the patch or out of it all change what has to be
  // open. Comparing a string per deck costs nothing next to a reopen.
  std::string patchInputsKey_;            // what the plans were last worked out from
  Uint64 patchDevicesCheckedAtMs_ = 0;

  void servicePatchRouting() {
    // Worked out again when the outputs or a crosspoint change, and twice a
    // second anyway for an interface arriving or leaving. Asking SDL about
    // every device for every playlist sixty times a second would be the
    // costliest thing in the tick for no reason.
    std::string key;
    for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
      // Tabs and line breaks: the one thing a name cannot hold.
      key += named.name + '\t' + named.deviceName + '\t' + std::to_string(named.firstChannel) + ':' +
             std::to_string(named.width) + '\n';
    }
    for (const Deck& deck : project_.decks) {
      key += '|';
      for (const AudioPatchPoint& point : deck.audioPatch) {
        key += point.output + '=' + std::to_string(point.gainDb) + ';';
      }
    }
    const Uint64 now = SDL_GetTicks();
    if (key == patchInputsKey_ && now - patchDevicesCheckedAtMs_ < 500) {
      return;
    }
    patchInputsKey_ = key;
    patchDevicesCheckedAtMs_ = now;
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      DeckRuntime* runtime = runtimeForDeck(d);
      if (!runtime || !runtime->mediaEngine) continue;
      const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
      if (!deckInPatch(deck) && runtime->patchSignature.empty()) continue;
      const DeckPatchPlan plan = deckPatchPlan(d);
      if (plan.signature != runtime->patchSignature) {
        reopenDeckAudioOutput(d, deck.audioOutputDeviceName);
      } else if (plan.routing.active) {
        // Same streams; the levels and the crosspoints may have changed.
        runtime->mediaEngine->setPatchRouting(plan.routing);
      }
    }
  }

  // A LANE (per-cue output) opens its sound here too, under its lane index:
  // the playlist's own devices, patch and settings, its own streams and
  // engine, and its tap writes the ring under the lane's slot, so the output
  // it plays on records and sends that cue's sound.
  bool reopenDeckAudioOutput(int deckIndex, const std::string& preferredDeviceName) {
    Deck& deck = project_.decks[static_cast<std::size_t>(laneParentDeck(deckIndex))];
    DeckRuntime* runtime = runtimeForDeck(deckIndex);
    if (!runtime) {
      return false;
    }

    // IN THE PATCH, the patch opens the devices; under ASIO every playlist
    // plays through the driver whatever it is patched to, so there the patch
    // only routes inside it and the streams are opened the old way.
    DeckPatchPlan plan = deckPatchPlan(laneParentDeck(deckIndex));
#if defined(DECKBOY_HAS_ASIO)
    const bool openByPatch = plan.routing.active && !asioArmed();
#else
    const bool openByPatch = plan.routing.active;
#endif
    std::vector<SDL_AudioStream*> patchExtras;
    int mainChannels = deck.audioOutputChannels;
    std::string effectiveName;
    SDL_AudioStream* newMain = nullptr;
    if (openByPatch) {
      // Named or nothing, every one of them: a patch that fell back to the
      // system output would put a press feed into the PA.
      std::vector<int> openedChannels;
      std::vector<int> remap(plan.devices.size(), -1);
      for (std::size_t i = 0; i < plan.devices.size(); ++i) {
        std::string got;
        SDL_AudioStream* stream =
          openMainAudioDevice(plan.devices[i], got, plan.channels[i], true, true);
        if (stream && got != plan.devices[i]) {
          SDL_DestroyAudioStream(stream);
          stream = nullptr;
        }
        if (!stream) {
          triggerToast("audio: could not open " +
                       (plan.devices[i].empty() ? std::string("the system output") : plan.devices[i]) +
                       " for the patch", ToastKind::Warning, kToastReadableMs);
          continue;
        }
        remap[i] = static_cast<int>(openedChannels.size());
        openedChannels.push_back(plan.channels[i]);
        if (!newMain) {
          newMain = stream;
          effectiveName = plan.devices[i];
        } else {
          deckboySetAudioPaused(stream, false);   // the extras run; see below
          patchExtras.push_back(stream);
        }
      }
      for (auto& out : plan.routing.outputs) {
        out.dest = out.dest >= 0 && out.dest < static_cast<int>(remap.size()) ? remap[static_cast<std::size_t>(out.dest)] : -1;
      }
      plan.routing.destChannels = openedChannels;
      mainChannels = openedChannels.empty() ? 2 : openedChannels.front();
    } else {
      newMain = openMainAudioDevice(preferredDeviceName, effectiveName, deck.audioOutputChannels);
    }
    // NO DEVICE IS NOT NO DECK, and this used to return here -- which mattered
    // far more than it looks, because THE MEDIA ENGINE IS CREATED BELOW. A
    // machine with no sound card therefore got a deck with no engine, and a
    // deck with no engine cannot show a picture: TAKE answered OK and nothing
    // went up. Reported from a test runner with no audio, and it describes
    // every signage box, VM and rack rig there is.
    //
    // So the run continues with a null stream, which every audio path already
    // tolerates -- that is how a deck behaves while it is between devices --
    // and the function still returns false at the end so the CALLER can say
    // "no audio" once. False means "no sound", not "no deck".
    const bool haveDevice = newMain != nullptr;

    SDL_AudioStream* oldStream = runtime->audioStream;
    runtime->audioStream = newMain;

    // ── THE EXTRA DESTINATIONS ──────────────────────────────────────────
    //
    // Opened HERE, with the primary, because this is the one place a deck's
    // audio devices change and the engine's contract is that streams are
    // swapped from the main thread while it owns them. Opening them anywhere
    // else would mean a second lifecycle to keep in step with this one.
    std::vector<SDL_AudioStream*> oldExtras;
    oldExtras.swap(runtime->extraAudioStreams);
    std::vector<SDL_AudioStream*> newExtras = patchExtras;
    // In the patch the extras are the patch's other interfaces, opened above;
    // the playlist's own extra sends are what it does outside the patch.
    for (const std::string& name : openByPatch ? std::vector<std::string> {} : deck.extraAudioDeviceNames) {
      if (trim(name).empty()) {
        continue;
      }
      std::string gotName;
      SDL_AudioStream* extra = openMainAudioDevice(name, gotName, deck.audioOutputChannels);
      if (!extra) {
        triggerToast("audio: could not open " + name);
        continue;
      }
      // NAMED OR NOTHING. The primary falls back to the system default
      // because a deck with no sound at all is worse; an EXTRA destination
      // falling back would quietly double the sound onto a device the
      // operator never asked for, which is worse than silence.
      if (gotName != name) {
        triggerToast("audio: " + name + " not found - not sending there");
        SDL_DestroyAudioStream(extra);
        continue;
      }
      // STARTED. A device stream opens paused, and the engine's transport
      // drives only the main one, so every extra send sat paused and silent
      // from v0.99.374 -- with every gate and report saying it was sending.
      // Nothing reaches it except while the playlist plays, so running is
      // what silence between cues already looks like.
      deckboySetAudioPaused(extra, false);
      newExtras.push_back(extra);
    }
    runtime->extraAudioStreams = newExtras;

    // -- AND THE MONITOR ------------------------------------------------
    //
    // Opened for EVERY deck, not just the one being listened to, so that
    // choosing a different playlist to monitor is a store rather than a
    // device reopen. Reopening would click, and with the monitor following
    // the focused playlist it would click on every arrow key.
    //
    // Named or nothing, like the extras: a monitor that quietly fell back to
    // the system default would put the thing you are auditioning into the
    // room, which is the exact opposite of what a monitor is for.
    // HANDED OVER, NOT FREED HERE. The old stream is kept until after the
    // engine has been given the new one, exactly as oldExtras is: the audio
    // thread may be part way through a write to it, and freeing it while the
    // engine still points at it is a write to freed memory.
    SDL_AudioStream* oldMonitor = runtime->monitorAudioStream;
    runtime->monitorAudioStream = nullptr;
    const std::string monitorWanted = trim(project_.monitorDeviceName);
    if (!monitorWanted.empty() && monitorWanted != effectiveName) {
      std::string monitorGot;
      // Stereo in the patch: the monitor is the playlist's own sound,
      // whatever the patch spreads it across.
      SDL_AudioStream* monitor =
        openMainAudioDevice(monitorWanted, monitorGot, 2, false);
      if (monitor && monitorGot == monitorWanted) {
        deckboySetAudioPaused(monitor, false);   // see the extras above: paused, it was silent from v0.99.376
        runtime->monitorAudioStream = monitor;
      } else if (monitor) {
        SDL_DestroyAudioStream(monitor);
      }
    }
    // The REQUEST is kept, not the result.
    //
    // This used to store the effective name here, so a named interface that
    // was not present at open -- the rack powered on after the PC, a USB
    // device still enumerating, anything on a switched PDU -- silently
    // replaced the operator's routing with "system default", and the next save
    // wrote that away permanently. The request is what belongs in the show
    // file; what we actually got belongs to this run.
    deck.audioOutputDeviceName = preferredDeviceName;
    runtime->audioDeviceInUse = effectiveName;
    if (!openByPatch && haveDevice && !preferredDeviceName.empty() && effectiveName != preferredDeviceName) {
      triggerToast("audio: " + preferredDeviceName + " not found — using system default");
    }
    runtime->patchSignature = plan.routing.active ? plan.signature : std::string();
    if (runtime->mediaEngine) {
      // Hot-swap the output device on the existing engine so a device change
      // mid-cue keeps playing instead of tearing the engine down.
      runtime->mediaEngine->setAudioDevice(newMain, mainChannels);
      runtime->mediaEngine->setExtraAudioStreams(newExtras);
      runtime->mediaEngine->setPatchRouting(plan.routing);
      runtime->mediaEngine->setMonitorStream(runtime->monitorAudioStream);
      if (const char* capture = std::getenv("DECKBOY_PATCH_CAPTURE"); capture && *capture) {
        runtime->mediaEngine->setPatchCapture(std::string(capture) + "/deck" + std::to_string(deckIndex + 1));
      }
      // In the patch, "to the room" is what the crosspoints say.
      runtime->mediaEngine->setMainDeviceMuted(!openByPatch && !deck.audioToProgram);
    } else {
      runtime->mediaEngine = std::make_unique<MediaEngine>(
        runtime->outputRenderer,
        runtime->audioStream,
        // WHERE THIS PLAYLIST IS NOW, not where it was when the engine was
        // made: the slot moves when playlists do (reconcileDeckRuntimes).
        [this, slot = runtime->slot](const std::vector<std::int16_t>& samples) {
          deckAudioRing_.push(*slot, samples);
          // Capture samples for VU meter (only from focused deck)
          if (slot->load(std::memory_order_relaxed) == vuFocusedDeck_.load(std::memory_order_relaxed)) {
            {
              std::lock_guard<std::mutex> lock(vuSamplesMutex_);
              vuSamples_ = samples;
              vuSamplesUpdatedAtMs_ = SDL_GetTicks();
              // The ~ band shapes read the playlist's last 85 ms.
              if (lfoPlaylistHistoryWanted_.load(std::memory_order_relaxed)) {
                appendLfoHistory(lfoPlaylistHistory_, samples.data(), samples.size() / 2,
                                 kLfoPlaylistHistoryFrames);
              }
            }
            // The sound scopes keep EVERY sample, not the latest chunk: an
            // integrated loudness that skipped some would read wrong. Two
            // seconds' worth at most, in case the desk stops draining.
            if (soundScopeWanted_.load(std::memory_order_relaxed)) {
              std::lock_guard<std::mutex> lock(soundScopeMutex_);
              if (soundScopeFifo_.size() < static_cast<std::size_t>(kAudioRate) * 4) {
                soundScopeFifo_.insert(soundScopeFifo_.end(), samples.begin(), samples.end());
              }
            }
            // The A/V SYNC analyser: the same played sound, with WHEN it
            // played (the tap releases samples once the device has played them).
            if (avSyncWanted_.load(std::memory_order_relaxed)) {
              std::lock_guard<std::mutex> lock(avSyncMutex_);
              if (avSyncFifo_.size() < 400) avSyncFifo_.push_back({samples, SDL_GetTicksNS()});
            }
          }
        },
        [this](const Cue& cue) {
          return resolvedCueFilesystemPathString(cue, currentProjectFile_);
        },
#if DECKBOY_INPROC_DECODE
        // Deck engines decode zero-copy onto the program output's device.
        [this]() { return primaryOutputDecodeDevice(); },
#else
        MediaEngine::DecodeDeviceProvider {},
#endif
        // Patterns build pixel-mapped to the live program-output raster and
        // animate at its refresh rate (project override wins).
        [this]() { return primaryOutputMode(); }
      );
      // This deck's renderer belongs to a window created HIDDEN, purely as an
      // upload target -- so nothing else will ever present it, and without a
      // present the driver never frees what we upload. See uploadFrame.
      runtime->mediaEngine->setHiddenUploadTarget(true);
      runtime->mediaEngine->setAudioDeviceChannels(mainChannels);
      // Everything the hot-swap path installs, so a new engine starts with
      // the deck's whole routing rather than its main stream alone.
      runtime->mediaEngine->setExtraAudioStreams(newExtras);
      runtime->mediaEngine->setPatchRouting(plan.routing);
      runtime->mediaEngine->setMonitorStream(runtime->monitorAudioStream);
      runtime->mediaEngine->setMainDeviceMuted(!openByPatch && !deck.audioToProgram);
      if (const char* capture = std::getenv("DECKBOY_PATCH_CAPTURE"); capture && *capture) {
        runtime->mediaEngine->setPatchCapture(std::string(capture) + "/deck" + std::to_string(deckIndex + 1));
      }
      // An engine made while ASIO is armed -- a playlist added mid-show, or the
      // fresh engine a transition hands a deck (handOffToOutgoingTail) --
      // plays through ASIO like the rest, from a source of its own. Arming
      // only reached the engines that existed at the time, so these went to
      // the system device instead.
      if (asioArmed()) {
        runtime->mediaEngine->setExternalAudioSink(makeAsioSink());
      }
    }
    for (SDL_AudioStream* extra : oldExtras) {
      // After the engine has been given the new set, never before: the audio
      // thread may be part way through a write to one of these.
      if (extra) {
        SDL_DestroyAudioStream(extra);
      }
    }
    if (oldMonitor) {
      SDL_DestroyAudioStream(oldMonitor);   // same rule, same reason
    }
    if (oldStream) {
      SDL_DestroyAudioStream(oldStream);
    }
    // False means THERE IS NO SOUND, not that there is no deck: the
    // engine above exists either way and the picture plays.
    return haveDevice;
  }

#include "app_output_network.ipp"

  std::pair<int, int> fixedOutputRenderSize() const {
    int w = std::clamp(project_.outputRenderWidth, 320, 7680);
    int h = std::clamp(project_.outputRenderHeight, 180, 4320);
    return {w, h};
  }

  std::pair<int, int> displayNativeRenderSize(int displayIndex) const {
    int displayCount = deckboyGetNumVideoDisplays();
    if (displayCount <= 0) {
      return fixedOutputRenderSize();
    }
    int normalizedIndex = std::clamp(displayIndex, 0, displayCount - 1);

    SDL_DisplayMode desktopMode {};
    if (deckboyGetDesktopDisplayMode(normalizedIndex, &desktopMode) &&
        desktopMode.w > 0 && desktopMode.h > 0) {
      return {desktopMode.w, desktopMode.h};
    }

    SDL_Rect bounds {};
    if (deckboyGetDisplayBounds(normalizedIndex, &bounds) &&
        bounds.w > 0 && bounds.h > 0) {
      return {bounds.w, bounds.h};
    }
    return fixedOutputRenderSize();
  }

  int outputDisplayIndex(int outputIndex) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return 0;
    }
    return std::max(0, project_.outputs[outputIndex].displayIndex);
  }

  // THE RASTER AN OUTPUT DRAWS AT. Following the display means following the
  // screen the output is FULLSCREEN on, and that window's size is the screen's
  // own -- whatever display the show remembers. Everything that converts to or
  // from output pixels asks this one: the inspector's px, fit and fill, text,
  // browser and PiP cues, the decoders, the egress. They asked the remembered
  // display, so when that went stale -- still naming the 4K desk monitor while
  // the output was fullscreen on a 1280x720 screen -- a cue had to be
  // "3840x2160" to fill it, and every frame was decoded at 4K to be shrunk.
  //
  // ONLY then. A fixed raster (VIDEO 640x360) is delivered at that size
  // whatever the window is, and an output escaped to a window keeps its
  // screen's raster rather than changing resolution under its receivers.
  std::pair<int, int> outputRenderSizeForOutput(int outputIndex) const {
    if (project_.outputFollowDisplay && !project_.outputCanvasEnabled &&
        outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size()) &&
        outputHasScreen(project_.outputs[outputIndex])) {
      if (const OutputRuntime* runtime = runtimeForOutput(outputIndex);
          runtime && runtime->outputWindow &&
          (SDL_GetWindowFlags(runtime->outputWindow) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_FULLSCREEN)) ==
            SDL_WINDOW_FULLSCREEN) {
        int w = 0;
        int h = 0;
        if (SDL_GetWindowSize(runtime->outputWindow, &w, &h) && w > 0 && h > 0) {
          return {w, h};
        }
      }
    }
    return outputRequestedRenderSize(outputIndex);
  }

  // THE RASTER AN OUTPUT ASKS FOR: its display's native size, or the fixed
  // raster. What a window is sized to when it is made or moved, and what a
  // display mode is chosen against -- before the window can say what it is.
  std::pair<int, int> outputRequestedRenderSize(int outputIndex) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return fixedOutputRenderSize();
    }
    // A RECORDING composites at its DELIVERY raster, never the display's. It
    // has no display, and "follow display" made it build the full programme
    // raster only to scale that down again for readback -- so with a programme
    // output also armed the app composited 4K TWICE per loop. MEASURED: that
    // pinned the loop at 15-23fps and put every rate above 30 out of reach.
    // Compositing straight to 1080 is a quarter of the pixels and skips the
    // scale entirely.
    const OutputTarget& recOut = project_.outputs[outputIndex];
    // NO SCREEN: its own raster.
    if (recOut.noScreen && normalizeOutputType(recOut.outputType) != "stream") {
      return {std::max(16, recOut.noScreenWidth), std::max(16, recOut.noScreenHeight)};
    }
    if (project_.recordingWidth > 0 && project_.recordingHeight > 0 &&
        normalizeOutputType(recOut.outputType) == "stream" &&
        outputStreamProtocolIsFile(
          normalizeOutputStreamProtocol(recOut.streamProtocol))) {
      return {project_.recordingWidth, project_.recordingHeight};
    }
    if (project_.outputFollowDisplay) {
      return displayNativeRenderSize(outputDisplayIndex(outputIndex));
    }
    return fixedOutputRenderSize();
  }

  std::pair<int, int> outputRenderSizeForDeck(int deckIndex) const {
    auto outputIndex = primaryOutputIndexForDeck(deckIndex);
    if (!outputIndex) {
      return fixedOutputRenderSize();
    }
    return outputRenderSizeForOutput(*outputIndex);
  }

  std::string outputResolutionLabelForOutput(int outputIndex) const {
    auto [w, h] = outputRenderSizeForOutput(outputIndex);
    return std::to_string(w) + "x" + std::to_string(h);
  }

  // For the toast that answers a display or raster pick. The window has not
  // moved yet when it is raised, so its size is still the old screen's.
  std::string outputRequestedResolutionLabel(int outputIndex) const {
    auto [w, h] = outputRequestedRenderSize(outputIndex);
    return std::to_string(w) + "x" + std::to_string(h);
  }

  std::string outputResolutionLabel(int deckIndex) const {
    auto outputIndex = primaryOutputIndexForDeck(deckIndex);
    if (!outputIndex) {
      return outputResolutionLabelForOutput(project_.focusedOutputIndex);
    }
    return outputResolutionLabelForOutput(*outputIndex);
  }

  std::string outputSizingModeLabel() const {
    return project_.outputFollowDisplay ? "display native" : "fixed";
  }

  std::string formatRefreshRateLabel(double hz) const {
    if (!std::isfinite(hz) || hz <= 0.0) {
      return "auto";
    }
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(hz < 100.0 ? 2 : 1) << hz;
    std::string text = ss.str();
    while (!text.empty() && text.back() == '0') text.pop_back();
    if (!text.empty() && text.back() == '.') text.pop_back();
    return text + " Hz";
  }

  // AUTO follows the display, so say what the display is actually running:
  // "auto" alone left 59.94 and 60 indistinguishable from the control screen.
  std::string outputRefreshRateLabel() const {
    if (project_.outputRefreshRateHz <= 0.0) {
      int displayCount = deckboyGetNumVideoDisplays();
      if (displayCount > 0) {
        int displayIndex = std::clamp(outputDisplayIndex(project_.focusedOutputIndex), 0, displayCount - 1);
        if (const SDL_DisplayMode* mode =
              SDL_GetCurrentDisplayMode(deckboyDisplayIdFromIndex(displayIndex))) {
          if (mode->refresh_rate > 0.0f) {
            return "auto (" + formatRefreshRateLabel(mode->refresh_rate) + ")";
          }
        }
      }
    }
    return formatRefreshRateLabel(project_.outputRefreshRateHz);
  }

  static bool isTenBitFormat(Uint32 format) {
    return format == SDL_PIXELFORMAT_ARGB2101010;
  }

  static int normalizeOutputBitDepthMode(int mode) {
    if (mode == 8 || mode == 10) {
      return mode;
    }
    return 0;
  }

  std::string outputBitDepthModeLabel() const {
    int mode = normalizeOutputBitDepthMode(project_.outputBitDepth);
    if (mode == 8) return "8-bit";
    if (mode == 10) return "10-bit";
    return "auto";
  }

  std::string outputBitDepthActiveLabelForOutput(int outputIndex) const {
    const OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputRenderer) {
      return "n/a";
    }
    return std::to_string(runtime->compositorBitDepth) + "-bit";
  }

  std::string outputBitDepthActiveLabel(int deckIndex) const {
    auto outputIndex = primaryOutputIndexForDeck(deckIndex);
    return outputBitDepthActiveLabelForOutput(outputIndex ? *outputIndex : project_.focusedOutputIndex);
  }

  static bool rendererSupportsTextureFormat(SDL_Renderer* renderer, Uint32 format) {
    if (!renderer || format == SDL_PIXELFORMAT_UNKNOWN) {
      return false;
    }
    // SDL3: the supported-format list moved from SDL_RendererInfo to a
    // renderer property — an UNKNOWN-terminated SDL_PixelFormat array.
    const SDL_PixelFormat* formats = static_cast<const SDL_PixelFormat*>(
      SDL_GetPointerProperty(SDL_GetRendererProperties(renderer),
                             SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, nullptr));
    if (!formats) {
      return false;
    }
    for (int i = 0; formats[i] != SDL_PIXELFORMAT_UNKNOWN; ++i) {
      if (static_cast<Uint32>(formats[i]) == format) {
        return true;
      }
    }
    return false;
  }

  Uint32 preferredCompositorFormat(SDL_Renderer* renderer) const {
    if (!renderer) {
      return SDL_PIXELFORMAT_RGBA32;
    }
    int mode = normalizeOutputBitDepthMode(project_.outputBitDepth);
    bool supportsArgb2101010 = rendererSupportsTextureFormat(renderer, SDL_PIXELFORMAT_ARGB2101010);
    if (mode == 10) {
      if (supportsArgb2101010) return SDL_PIXELFORMAT_ARGB2101010;
      return SDL_PIXELFORMAT_RGBA32;
    }
    if (mode == 0) {
      if (supportsArgb2101010) return SDL_PIXELFORMAT_ARGB2101010;
    }
    return SDL_PIXELFORMAT_RGBA32;
  }

  bool configureOutputCompositor(int outputIndex, int width = -1, int height = -1) {
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputRenderer) {
      return false;
    }
    int targetW = width;
    int targetH = height;
    if (targetW <= 0 || targetH <= 0) {
      int windowW = 0;
      int windowH = 0;
      if (runtime->outputWindow) {
        SDL_GetWindowSize(runtime->outputWindow, &windowW, &windowH);
      }
      if (project_.outputCanvasEnabled) {
        auto [canvasW, canvasH] = outputCanvasRenderSize();
        targetW = canvasW;
        targetH = canvasH;
      } else {
        if (windowW <= 0 || windowH <= 0) {
          auto [rasterW, rasterH] = outputRenderSizeForOutput(outputIndex);
          windowW = rasterW;
          windowH = rasterH;
        }
        targetW = windowW;
        targetH = windowH;
      }
    }
    targetW = std::max(1, targetW);
    targetH = std::max(1, targetH);

    Uint32 format = runtime->hdr ? SDL_PIXELFORMAT_RGBA64_FLOAT
                                 : preferredCompositorFormat(runtime->outputRenderer);
    SDL_Texture* compositor = nullptr;
    if (runtime->hdr) {
      // Linear light, float: SDR content and HDR highlights in one picture.
      const SDL_PropertiesID props = SDL_CreateProperties();
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, format);
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_TARGET);
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, targetW);
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, targetH);
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB_LINEAR);
      // Headroom 1 tells SDL never to tonemap this texture. Otherwise every
      // copy into an 8-bit target (NDI, SDI, recording, the desk preview) went
      // through SDL's Chrome tonemap, which halves SDR white along with the
      // highlights: measured, white at 203 of 255 and 75% bars at 161. Now the
      // SDR copies are exact and highlights clip at SDR white; the HDR window
      // gets the values unaltered and the display clips at its own peak.
      SDL_SetFloatProperty(props, SDL_PROP_TEXTURE_CREATE_SDR_WHITE_POINT_FLOAT, 1.0f);
      SDL_SetFloatProperty(props, SDL_PROP_TEXTURE_CREATE_HDR_HEADROOM_FLOAT, 1.0f);
      compositor = SDL_CreateTextureWithProperties(runtime->outputRenderer, props);
      SDL_DestroyProperties(props);
      if (compositor) SDL_SetTextureScaleMode(compositor, SDL_SCALEMODE_NEAREST);
    } else {
      compositor = deckboyCreateTexture(
        runtime->outputRenderer,
        format,
        SDL_TEXTUREACCESS_TARGET,
        targetW,
        targetH
      );
    }
    if (!compositor && format != SDL_PIXELFORMAT_RGBA32) {
      format = SDL_PIXELFORMAT_RGBA32;
      compositor = deckboyCreateTexture(
        runtime->outputRenderer,
        format,
        SDL_TEXTUREACCESS_TARGET,
        targetW,
        targetH
      );
    }
    if (!compositor) {
      return false;
    }
    SDL_SetTextureBlendMode(compositor, SDL_BLENDMODE_BLEND);

    if (runtime->compositorTexture) {
      SDL_DestroyTexture(runtime->compositorTexture);
    }
    releaseMaskTextures(*runtime);   // the scratch must match the new compositor
    runtime->compositorTexture = compositor;
    runtime->compositorWidth = targetW;
    runtime->compositorHeight = targetH;
    runtime->compositorFormat = format;
    runtime->compositorBitDepth = runtime->hdr ? 16 : (isTenBitFormat(format) ? 10 : 8);
    runtime->delayFrames.clear();
    runtime->latestCapturedFrame = {};
    return true;
  }

  void applyOutputBitDepthAllOutputs() {
    for (int outputIndex = 0; outputIndex < static_cast<int>(outputRuntimes_.size()); ++outputIndex) {
      configureOutputCompositor(outputIndex);
    }
  }

  void setOutputBitDepthMode(int mode) {
    int normalized = normalizeOutputBitDepthMode(mode);
    bool changed = normalized != normalizeOutputBitDepthMode(project_.outputBitDepth);
    project_.outputBitDepth = normalized;
    applyOutputBitDepthAllOutputs();
    triggerToast("video depth: " + outputBitDepthModeLabel() + " (" + outputBitDepthActiveLabelForOutput(project_.focusedOutputIndex) + ")");
    playUiSound(UiSoundEffect::Toggle);
    if (changed) {
      markProjectDirty();
    }
  }

  std::pair<int, int> outputCanvasRenderSize() const {
    int w = std::clamp(project_.outputCanvasWidth, 320, 16384);
    int h = std::clamp(project_.outputCanvasHeight, 180, 16384);
    return {w, h};
  }

  void clampDeckCanvasViewToWindow(int deckIndex, int windowW, int windowH) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return;
    }
    Deck& deck = project_.decks[deckIndex];
    if (!project_.outputCanvasEnabled) {
      deck.canvasViewX = 0;
      deck.canvasViewY = 0;
      return;
    }
    auto [canvasW, canvasH] = outputCanvasRenderSize();
    int maxX = std::max(0, canvasW - std::max(1, windowW));
    int maxY = std::max(0, canvasH - std::max(1, windowH));
    deck.canvasViewX = std::clamp(deck.canvasViewX, 0, maxX);
    deck.canvasViewY = std::clamp(deck.canvasViewY, 0, maxY);
  }

  void setOutputCanvasMode(bool enabled, int width = 0, int height = 0) {
    bool changed = false;
    if (enabled) {
      int targetW = width;
      int targetH = height;
      if (targetW <= 0 || targetH <= 0) {
        auto [nativeW, nativeH] = displayNativeRenderSize(outputDisplayIndex(project_.focusedOutputIndex));
        targetW = std::max(nativeW * 2, nativeW);
        targetH = nativeH;
      }
      targetW = std::clamp(targetW, 320, 16384);
      targetH = std::clamp(targetH, 180, 16384);
      changed = !project_.outputCanvasEnabled
        || project_.outputCanvasWidth != targetW
        || project_.outputCanvasHeight != targetH;
      project_.outputCanvasEnabled = true;
      project_.outputCanvasWidth = targetW;
      project_.outputCanvasHeight = targetH;
    } else {
      changed = project_.outputCanvasEnabled;
      project_.outputCanvasEnabled = false;
      for (auto& deck : project_.decks) {
        deck.canvasViewX = 0;
        deck.canvasViewY = 0;
      }
    }

    applyOutputBitDepthAllOutputs();
    for (int outputIndex = 0; outputIndex < static_cast<int>(project_.outputs.size()); ++outputIndex) {
      OutputRuntime* runtime = runtimeForOutput(outputIndex);
      if (!runtime || !runtime->outputWindow) {
        continue;
      }
      int hostDeckIndex = std::clamp(project_.outputs[outputIndex].hostDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1);
      int ww = 0;
      int wh = 0;
      SDL_GetWindowSize(runtime->outputWindow, &ww, &wh);
      clampDeckCanvasViewToWindow(hostDeckIndex, ww, wh);
    }

    std::string label = project_.outputCanvasEnabled
      ? ("canvas " + std::to_string(project_.outputCanvasWidth) + "x" + std::to_string(project_.outputCanvasHeight))
      : "canvas off";
    triggerToast("video: " + label);
    playUiSound(UiSoundEffect::Toggle);
    if (changed) {
      markProjectDirty();
    }
  }

  void setFocusedDeckCanvasView(int x, int y) {
    if (!project_.outputCanvasEnabled) {
      triggerToast("canvas mode off");
      return;
    }
    Deck& deck = focusedDeckMutable();
    deck.canvasViewX = std::max(0, x);
    deck.canvasViewY = std::max(0, y);
    int outputIndex = primaryOutputIndexForDeck(project_.focusedDeckIndex).value_or(project_.focusedOutputIndex);
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (runtime && runtime->outputWindow) {
      int ww = 0;
      int wh = 0;
      SDL_GetWindowSize(runtime->outputWindow, &ww, &wh);
      clampDeckCanvasViewToWindow(project_.focusedDeckIndex, ww, wh);
    }
    triggerToast("view: " + std::to_string(deck.canvasViewX) + "," + std::to_string(deck.canvasViewY));
    markProjectDirty();
  }

  void nudgeFocusedDeckCanvasView(int dx, int dy) {
    const Deck& deck = focusedDeck();
    setFocusedDeckCanvasView(deck.canvasViewX + dx, deck.canvasViewY + dy);
  }

  void setFocusedDeckWarpEnabled(bool enabled) {
    OutputTarget& deck = focusedOutputMutable();
    if (deck.warpEnabled == enabled) {
      return;
    }
    deck.warpEnabled = enabled;
    if (deck.warpEnabled) {
      triggerToast("warp on (" + toLower(warpModeLabel(deck.warpMode)) + ")");
    } else {
      triggerToast("warp off");
    }
    markProjectDirty();
  }

  void toggleFocusedDeckWarpEnabled() {
    setFocusedDeckWarpEnabled(!focusedOutput().warpEnabled);
  }

  bool setFocusedDeckWarpMode(const std::string& modeToken) {
    OutputTarget& deck = focusedOutputMutable();
    std::string normalized = normalizeWarpMode(modeToken);
    if (deck.warpMode == normalized) {
      triggerToast("warp mode: " + toLower(warpModeLabel(normalized)));
      return false;
    }
    deck.warpMode = normalized;
    triggerToast("warp mode: " + toLower(warpModeLabel(deck.warpMode)));
    markProjectDirty();
    return true;
  }

  void cycleFocusedDeckWarpMode(int direction) {
    static constexpr std::array<const char*, 2> kModes {"linear", "perspective"};
    std::string current = normalizeWarpMode(focusedOutput().warpMode);
    int index = current == "perspective" ? 1 : 0;
    int step = direction < 0 ? -1 : 1;
    int next = (index + step + static_cast<int>(kModes.size())) % static_cast<int>(kModes.size());
    setFocusedDeckWarpMode(kModes[static_cast<size_t>(next)]);
  }

  void resetFocusedDeckWarp() {
    OutputTarget& deck = focusedOutputMutable();
    deck.warpTopLeftX = 0.0f;
    deck.warpTopLeftY = 0.0f;
    deck.warpTopRightX = 0.0f;
    deck.warpTopRightY = 0.0f;
    deck.warpBottomRightX = 0.0f;
    deck.warpBottomRightY = 0.0f;
    deck.warpBottomLeftX = 0.0f;
    deck.warpBottomLeftY = 0.0f;
    deck.edgeBlendLeft = 0.0f;
    deck.edgeBlendRight = 0.0f;
    deck.edgeBlendTop = 0.0f;
    deck.edgeBlendBottom = 0.0f;
    // The grid keeps its size -- the operator chose that -- and goes flat.
    std::fill(deck.warpGridOffsets.begin(), deck.warpGridOffsets.end(), 0.0f);
    triggerToast("warp/blend reset");
    markProjectDirty();
  }

  void adjustFocusedDeckWarpCorner(const std::string& cornerToken, float dx, float dy) {
    OutputTarget& deck = focusedOutputMutable();
    std::string corner = toUpper(cornerToken);
    if (corner == "TL" || corner == "TOPLEFT") {
      deck.warpTopLeftX += dx;
      deck.warpTopLeftY += dy;
    } else if (corner == "TR" || corner == "TOPRIGHT") {
      deck.warpTopRightX += dx;
      deck.warpTopRightY += dy;
    } else if (corner == "BR" || corner == "BOTTOMRIGHT") {
      deck.warpBottomRightX += dx;
      deck.warpBottomRightY += dy;
    } else if (corner == "BL" || corner == "BOTTOMLEFT") {
      deck.warpBottomLeftX += dx;
      deck.warpBottomLeftY += dy;
    } else {
      return;
    }
    // The OUTPUT's geometry is clamped by normalizeProjectOutputsAndLayers,
    // which is where every other per-output value is kept in range.
    normalizeProject(project_);
    triggerToast("warp " + corner + " " + std::to_string(static_cast<int>(std::lround(dx))) + "," + std::to_string(static_cast<int>(std::lround(dy))));
    markProjectDirty();
  }

  // ── THE WARP EDITOR'S TARGET ──────────────────────────────────────────
  //
  // The editor draws four handles and moves four corners; this says WHICH
  // four, and how a stored value turns into a place on the monitor. The
  // output's warp is in output pixels from the raster's own corners. A
  // layer's pin is in fractions of where that layer's picture lands, which
  // is cuePlacementFor -- the function the compositor draws it with, so the
  // handles sit on the picture, not on where it would be if it filled the frame.
  OutputLayer* focusedLayerPin() {
    if (project_.outputs.empty()) {
      return nullptr;
    }
    for (OutputLayer& layer : focusedOutputMutable().layerDecks) {
      if (layer.deckIndex == project_.focusedDeckIndex) {
        return &layer;
      }
    }
    return nullptr;
  }

  struct WarpEditTarget {
    OutputLayer* pin = nullptr;       // null: the output's own warp
    float* x[4] {};
    float* y[4] {};
    float baseX[4] {};                // monitor-space corners of the unwarped rect
    float baseY[4] {};
    float unitX = 1.0f;               // monitor pixels per stored unit
    float unitY = 1.0f;
    float snap = 10.0f;               // Shift-drag grid, in stored units
    float originX = 0.0f;             // the output raster's 0,0 on the monitor
    float originY = 0.0f;
  };

  // A grid point on the monitor: where the corner pin puts (s, t), plus its
  // nudge. `withNudge = false` is the spot a drag measures from.
  SDL_FPoint warpGridPointOnMonitor(const WarpEditTarget& wt, const OutputTarget& out,
                                    int col, int row, bool withNudge = true) const {
    SDL_FPoint c[4];
    for (int i = 0; i < 4; ++i) {
      c[i] = SDL_FPoint {wt.baseX[i] + *wt.x[i] * wt.unitX, wt.baseY[i] + *wt.y[i] * wt.unitY};
    }
    const float s = static_cast<float>(col) / static_cast<float>(std::max(1, out.warpGridCols - 1));
    const float t = static_cast<float>(row) / static_cast<float>(std::max(1, out.warpGridRows - 1));
    SDL_FPoint p = bilerpPoint(c[0], c[1], c[2], c[3], s, t);
    if (withNudge) {
      const SDL_FPoint n = warpGridPoint(out, col, row);
      p.x += n.x * wt.unitX;
      p.y += n.y * wt.unitY;
    }
    return p;
  }

  WarpEditTarget warpEditTarget(const SDL_Rect& mi) {
    WarpEditTarget t;
    const int focOutIdx = std::clamp(project_.focusedOutputIndex, 0,
                                     std::max(0, static_cast<int>(project_.outputs.size()) - 1));
    auto [outW, outH] = outputRenderSizeForOutput(focOutIdx);
    // THE PICTURE'S RECT, not the panel's. The monitor letterboxes the output
    // into whatever shape its panel is (renderTextureWithCueGeometry with no
    // cue), and handles mapped to the panel's corners sat off the picture by
    // the width of the bars -- plain to see once the monitor showed the warp.
    const SDL_Rect pic = cuePlacementFor(nullptr, std::max(1, outW), std::max(1, outH), mi).destination;
    const float sx = static_cast<float>(pic.w) / std::max(1.0f, static_cast<float>(outW));
    const float sy = static_cast<float>(pic.h) / std::max(1.0f, static_cast<float>(outH));
    t.originX = static_cast<float>(pic.x);
    t.originY = static_cast<float>(pic.y);
    OutputLayer* pin = warpEditLayer_ ? focusedLayerPin() : nullptr;
    SDL_FRect rect {static_cast<float>(pic.x), static_cast<float>(pic.y),
                    static_cast<float>(pic.w), static_cast<float>(pic.h)};
    if (pin) {
      t.pin = pin;
      const Cue* cue = activeCuePtr(pin->deckIndex);
      int frameW = outW, frameH = outH;
      if (DeckRuntime* rt = runtimeForDeck(pin->deckIndex); rt && rt->mediaEngine) {
        if (const DecodedFrame* f = rt->mediaEngine->currentFrame(); f && f->width > 0 && f->height > 0) {
          frameW = f->width;
          frameH = f->height;
        }
      }
      const SDL_Rect dest = cuePlacementFor(cue, frameW, frameH, SDL_Rect {0, 0, outW, outH}).destination;
      rect = SDL_FRect {pic.x + dest.x * sx, pic.y + dest.y * sy, dest.w * sx, dest.h * sy};
      t.unitX = rect.w;
      t.unitY = rect.h;
      t.snap = 0.01f;
      t.x[0] = &pin->warpTopLeftX;     t.y[0] = &pin->warpTopLeftY;
      t.x[1] = &pin->warpTopRightX;    t.y[1] = &pin->warpTopRightY;
      t.x[2] = &pin->warpBottomRightX; t.y[2] = &pin->warpBottomRightY;
      t.x[3] = &pin->warpBottomLeftX;  t.y[3] = &pin->warpBottomLeftY;
    } else {
      OutputTarget& out = focusedOutputMutable();
      t.unitX = sx;
      t.unitY = sy;
      t.x[0] = &out.warpTopLeftX;     t.y[0] = &out.warpTopLeftY;
      t.x[1] = &out.warpTopRightX;    t.y[1] = &out.warpTopRightY;
      t.x[2] = &out.warpBottomRightX; t.y[2] = &out.warpBottomRightY;
      t.x[3] = &out.warpBottomLeftX;  t.y[3] = &out.warpBottomLeftY;
    }
    const float xs[4] = {rect.x, rect.x + rect.w, rect.x + rect.w, rect.x};
    const float ys[4] = {rect.y, rect.y, rect.y + rect.h, rect.y + rect.h};
    for (int i = 0; i < 4; ++i) {
      t.baseX[i] = xs[i];
      t.baseY[i] = ys[i];
    }
    return t;
  }

  // THE SELECTED POINT, IN THE UNITS AN OPERATOR TYPES. For the output's warp
  // that is where the point sits on the raster, in output pixels -- a corner
  // at 1907,4, not "an offset of -13,4" -- because that is the number a pixel
  // map or a projector's test pattern gives you. A layer's pin is stored as a
  // fraction of its picture, so it reads and types as a percent offset.
  bool warpSelectedPointValue(float& vx, float& vy, std::string* name = nullptr,
                              bool* percent = nullptr) {
    if (warpSelPoint_ < 0 || !warpEditMode_ || warpMonitorInner_.w <= 0) {
      return false;
    }
    const WarpEditTarget wt = warpEditTarget(warpMonitorInner_);
    if (percent) *percent = wt.pin != nullptr;
    if (warpSelPoint_ < 4) {
      const int c = warpSelPoint_;
      static const char* kNames[] = {"TL", "TR", "BR", "BL"};
      if (name) *name = kNames[c];
      if (wt.pin) {
        vx = *wt.x[c] * 100.0f;
        vy = *wt.y[c] * 100.0f;
      } else {
        vx = (wt.baseX[c] - wt.originX) / std::max(1.0e-3f, wt.unitX) + *wt.x[c];
        vy = (wt.baseY[c] - wt.originY) / std::max(1.0e-3f, wt.unitY) + *wt.y[c];
      }
      return true;
    }
    const OutputTarget& out = focusedOutput();
    const int idx = warpSelPoint_ - 100;
    if (wt.pin || !warpGridActive(out) || idx < 0 ||
        idx >= out.warpGridCols * out.warpGridRows) {
      return false;
    }
    const int col = idx % out.warpGridCols;
    const int row = idx / out.warpGridCols;
    if (name) *name = "point " + std::to_string(col + 1) + "," + std::to_string(row + 1);
    const SDL_FPoint p = warpGridPointOnMonitor(wt, out, col, row);
    vx = (p.x - wt.originX) / std::max(1.0e-3f, wt.unitX);
    vy = (p.y - wt.originY) / std::max(1.0e-3f, wt.unitY);
    return true;
  }

  // Put the selected point at (vx, vy) in those same units. Applied as a
  // change from where it is, so one path serves corners, grid nudges and pins.
  bool setWarpSelectedPointValue(float vx, float vy) {
    float cx = 0.0f;
    float cy = 0.0f;
    if (!warpSelectedPointValue(cx, cy)) {
      return false;
    }
    const WarpEditTarget wt = warpEditTarget(warpMonitorInner_);
    if (warpSelPoint_ < 4) {
      const int c = warpSelPoint_;
      if (wt.pin) {
        *wt.x[c] = std::clamp(*wt.x[c] + (vx - cx) / 100.0f, -2.0f, 2.0f);
        *wt.y[c] = std::clamp(*wt.y[c] + (vy - cy) / 100.0f, -2.0f, 2.0f);
        wt.pin->warpEnabled = true;
      } else {
        *wt.x[c] += vx - cx;
        *wt.y[c] += vy - cy;
      }
    } else {
      OutputTarget& out = focusedOutputMutable();
      const std::size_t i = static_cast<std::size_t>(warpSelPoint_ - 100) * 2;
      if (i + 1 >= out.warpGridOffsets.size()) {
        return false;
      }
      out.warpGridOffsets[i] += vx - cx;
      out.warpGridOffsets[i + 1] += vy - cy;
    }
    markProjectDirty();
    return true;
  }

  // THE MONITOR SHOWS THE WARP while the editor is open on this output's own
  // warp (see captureOutputPreviewTap). Not for a layer's pin: its handles are
  // in the flat composite's space, and the output's warp on top would move the
  // picture out from under them.
  bool previewTapShowsWarp(int outputIndex) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return false;
    }
    const int focused = std::clamp(project_.focusedOutputIndex, 0,
                                   static_cast<int>(project_.outputs.size()) - 1);
    return outputIndex == focused && warpEditorVisible() &&
           !(warpEditLayer_ && focusedLayerPin());
  }

  // Whether the editor has anything to show: an armed output warp, or a pin
  // target that exists (a pin with no warp yet is still editable -- the first
  // drag arms it).
  bool warpEditorVisible() {
    if (!warpEditMode_) {
      return false;
    }
    if (warpEditLayer_ && focusedLayerPin()) {
      return true;
    }
    return !project_.outputs.empty() && focusedOutput().warpEnabled;
  }

  void setFocusedDeckEdgeBlend(const std::string& edgeToken, float value) {
    OutputTarget& deck = focusedOutputMutable();
    float v = std::clamp(value, 0.0f, 0.49f);
    std::string edge = toUpper(edgeToken);
    if (edge == "L" || edge == "LEFT") {
      deck.edgeBlendLeft = v;
    } else if (edge == "R" || edge == "RIGHT") {
      deck.edgeBlendRight = v;
    } else if (edge == "T" || edge == "TOP") {
      deck.edgeBlendTop = v;
    } else if (edge == "B" || edge == "BOTTOM") {
      deck.edgeBlendBottom = v;
    } else {
      return;
    }
    normalizeProject(project_);
    triggerToast("blend " + edge + " " + std::to_string(static_cast<int>(std::lround(v * 100.0f))) + "%");
    markProjectDirty();
  }

  // Refresh rates as the display reports them, to the hundredth. They used to
  // be rounded to whole numbers, which folded 59.94 into 60 (and 29.97 into
  // 30, 23.976 into 24): the broadcast rates could not be chosen at all, and
  // which one "60" landed on was up to the mode list's order.
  static double refreshChoiceKey(float hz) {
    return std::round(static_cast<double>(hz) * 100.0) / 100.0;
  }

  std::vector<double> refreshChoicesForOutput(int outputIndex) const {
    std::vector<double> refreshes;
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return refreshes;
    }
    int displayCount = deckboyGetNumVideoDisplays();
    if (displayCount <= 0) {
      return refreshes;
    }
    int displayIndex = std::clamp(outputDisplayIndex(outputIndex), 0, displayCount - 1);
    auto [targetW, targetH] = outputRequestedRenderSize(outputIndex);

    int modeCount = 0;
    if (SDL_DisplayMode** modes =
          SDL_GetFullscreenDisplayModes(deckboyDisplayIdFromIndex(displayIndex), &modeCount)) {
      for (int modeIndex = 0; modeIndex < modeCount; ++modeIndex) {
        const SDL_DisplayMode& mode = *modes[modeIndex];
        if (mode.w != targetW || mode.h != targetH) {
          continue;
        }
        if (mode.refresh_rate > 0.0f) {
          refreshes.push_back(refreshChoiceKey(mode.refresh_rate));
        }
      }
      SDL_free(modes);
    }
    std::sort(refreshes.begin(), refreshes.end());
    refreshes.erase(std::unique(refreshes.begin(), refreshes.end()), refreshes.end());
    return refreshes;
  }

  // Outputs already told their asked-for refresh is not on their screen.
  std::uint32_t refreshUnavailableWarned_ = 0;

  bool selectDisplayModeForOutput(int outputIndex, SDL_DisplayMode& selectedMode,
                                  bool* sizeAvailable = nullptr) const {
    if (sizeAvailable) *sizeAvailable = false;
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return false;
    }
    int displayCount = deckboyGetNumVideoDisplays();
    if (displayCount <= 0) {
      return false;
    }
    int displayIndex = std::clamp(outputDisplayIndex(outputIndex), 0, displayCount - 1);
    auto [targetW, targetH] = outputRenderSizeForOutput(outputIndex);
    double targetHz = project_.outputRefreshRateHz;

    SDL_DisplayMode desktopMode {};
    bool hasDesktop = deckboyGetDesktopDisplayMode(displayIndex, &desktopMode);
    if (targetHz <= 0.0 && hasDesktop && desktopMode.w == targetW && desktopMode.h == targetH) {
      selectedMode = desktopMode;
      return true;
    }

    bool found = false;
    SDL_DisplayMode best {};
    double bestScore = 1e9;

    int modeCount = 0;
    SDL_DisplayMode** modes =
      SDL_GetFullscreenDisplayModes(deckboyDisplayIdFromIndex(displayIndex), &modeCount);
    for (int modeIndex = 0; modes && modeIndex < modeCount; ++modeIndex) {
      const SDL_DisplayMode& mode = *modes[modeIndex];
      if (mode.w != targetW || mode.h != targetH) {
        continue;
      }
      if (sizeAvailable) *sizeAvailable = true;

      double hz = mode.refresh_rate > 0.0f ? static_cast<double>(mode.refresh_rate) : 60.0;
      double score = 0.0;
      if (targetHz > 0.0) {
        // THE ASKED RATE, OR A WHOLE MULTIPLE OF IT -- never merely the
        // nearest. Nearest put a show asking for 30 Hz on a screen's 50 Hz
        // mode (|50-30| < |60-30|): every frame held for 1 or 2 refreshes in
        // turn, the unsteady playback an example show gave on a 60 Hz 4K desk
        // monitor (2026-10-22). A multiple holds every frame equally (30 on
        // 60, 25 on 50, 24 on 48/72/120, 29.97 on 59.94); the smallest one
        // wins, the exact rate first. No such mode: not a candidate at all,
        // and the screen keeps its own mode (enableOutputFullscreen says so).
        //
        // AND THE SAME FAMILY: 30 is not 29.97. The two differ by 0.1%, less
        // than the tolerance a panel's own rounding needs (one reports 59.951
        // for 60), so a plain tolerance accepted 29.97 and 59.94 for a 30 Hz
        // request -- a frame dropped every 33 s -- and suppressed the warning
        // (Codex audit #4). A 1000/1001 rate is told apart by its rational
        // (the exact rate where SDL gives one) landing on a whole number x
        // 1000/1001 while missing every whole number.
        if (mode.refresh_rate_numerator > 0 && mode.refresh_rate_denominator > 0) {
          hz = static_cast<double>(mode.refresh_rate_numerator) / mode.refresh_rate_denominator;
        }
        auto ntsc = [](double rate) {
          const double lifted = rate * 1001.0 / 1000.0;
          return std::abs(lifted - std::round(lifted)) < 0.004 &&
                 std::abs(rate - std::round(rate)) > 0.02;
        };
        if (ntsc(hz) != ntsc(targetHz)) {
          continue;
        }
        const double multiple = hz / targetHz;
        const double whole = std::round(multiple);
        if (whole < 1.0 || whole > 8.0 || std::abs(hz - whole * targetHz) > 0.05 * whole) {
          continue;
        }
        score = whole * 1000.0 + std::abs(hz - whole * targetHz);
      } else {
        // Auto: prefer desktop refresh if available, then highest refresh.
        if (hasDesktop && desktopMode.w == targetW && desktopMode.h == targetH && desktopMode.refresh_rate > 0.0f) {
          score = std::abs(hz - static_cast<double>(desktopMode.refresh_rate));
        } else {
          score = -hz;
        }
      }

      if (!found || score < bestScore) {
        found = true;
        best = mode;
        bestScore = score;
      }
    }
    if (modes) {
      SDL_free(modes);
    }

    if (!found) {
      return false;
    }
    selectedMode = best;
    return true;
  }

  bool enableOutputFullscreen(int outputIndex, bool withToast) {
    // NO SCREEN: there is no screen to fill. Its hidden window stays as it is
    // (every automatic path -- enabling, display moves, recovery -- comes here).
    if (outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size()) &&
        !outputHasScreen(project_.outputs[static_cast<std::size_t>(outputIndex)])) {
      if (withToast) triggerToast("fullscreen: this output has no screen");
      return false;
    }
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputWindow) {
      if (outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size()) &&
          project_.outputs[outputIndex].enabled) {
        setOutputHealthState(outputIndex, OutputHealthState::Error, "output window unavailable");
      }
      return false;
    }
    if (outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size()) &&
        project_.outputs[outputIndex].enabled) {
      setOutputHealthState(outputIndex, OutputHealthState::Recovering, "entering fullscreen");
    }
    runtime->recoveryPausedByEscape = false;
    runtime->fullscreenIntended = true;
    runtime->lastFullscreenRequestMs = SDL_GetTicks();
#ifdef __APPLE__
    // LET macOS FINISH ANY FULLSCREEN SWITCH ALREADY UNDER WAY. It animates
    // into and out of fullscreen, and until that ends SDL can report the window
    // as not fullscreen -- so the display-move retry asked again mid-animation,
    // SDL rewrote the style mask, and AppKit killed the app ("NSWindowStyleMask-
    // FullScreen cleared on a window outside of a full screen transition"; seen
    // in CI, 2026-10-09). Returns at once when nothing is in flight.
    SDL_SyncWindow(runtime->outputWindow);
#endif

    // Exclusive fullscreen (a real display-mode switch) only when the operator
    // asked for a refresh rate (VIDEO HZ). A FIXED SIZE is
    // borderless like the default: the picture is scaled to the screen, as
    // the note at setFocusedOutputEnabled has always said it is (James,
    // 2026-12-10, "borderless, scaled"). Exclusive cost a mode switch --
    // screen blanking, unreliable placement on mixed-DPI setups -- and on
    // Windows it left full screen every time the desk took focus: recovery
    // put it back, focus returned to the desk, it dropped again, and after
    // three drops in 15 s recovery paused for 30 s with the projector showing
    // a framed window. Measured: a 1920x1080 output on a 4K screen and on a
    // 720p one both dropped on each focus change; borderless held through all.
    bool wantsExclusiveMode = project_.outputRefreshRateHz > 0.0;
    SDL_DisplayMode selectedMode {};
    bool sizeAvailable = false;
    if (wantsExclusiveMode && selectDisplayModeForOutput(outputIndex, selectedMode, &sizeAvailable)) {
      // SDL3: exclusive fullscreen = set an explicit mode, then fullscreen.
      SDL_SetWindowFullscreenMode(runtime->outputWindow, &selectedMode);
      if (SDL_SetWindowFullscreen(runtime->outputWindow, true)) {
        runtime->lastRecoveryAttemptMs = runtime->lastFullscreenRequestMs;
        setOutputHealthState(outputIndex, OutputHealthState::Live);
        if (withToast) {
          triggerToast("big screen @" + formatRefreshRateLabel(selectedMode.refresh_rate));
        }
        return true;
      }
    } else if (wantsExclusiveMode && sizeAvailable && project_.outputRefreshRateHz > 0.0 && outputIndex >= 0 &&
               outputIndex < 32 && !((refreshUnavailableWarned_ >> outputIndex) & 1u)) {
      // Asked for a rate this screen has neither exactly nor as a whole
      // multiple: the screen keeps its own mode, and the operator is told
      // rather than finding out from the picture.
      refreshUnavailableWarned_ |= 1u << outputIndex;
      SDL_Log("output %d: no %.3f Hz mode (or a whole multiple) on its screen; left at the screen's own rate",
              outputIndex + 1, project_.outputRefreshRateHz);
      triggerToast(outputLabel(outputIndex) + ": this screen has no " +
                   formatRefreshRateLabel(static_cast<float>(project_.outputRefreshRateHz)) +
                   " mode (or a multiple of it) - left at its own rate",
                   ToastKind::Warning, kToastReadableMs);
    }

    // SDL3: borderless fullscreen desktop = NULL mode, then fullscreen.
    SDL_SetWindowFullscreenMode(runtime->outputWindow, nullptr);
    if (SDL_SetWindowFullscreen(runtime->outputWindow, true)) {
      runtime->lastRecoveryAttemptMs = runtime->lastFullscreenRequestMs;
      setOutputHealthState(outputIndex, OutputHealthState::Live);
      if (withToast) {
        triggerToast("big screen");
      }
      return true;
    }
    if (outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size()) &&
        project_.outputs[outputIndex].enabled) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "fullscreen unavailable");
    }
    return false;
  }

  bool createDeckRuntime(int deckIndex) {
    Deck& deck = project_.decks[deckIndex];
    DeckRuntime& runtime = deckRuntimes_[deckIndex];
    destroyDeckRuntime(runtime);
    runtime.deckKey = deck.runtimeKey;
    runtime.slot->store(deckIndex, std::memory_order_relaxed);
    auto [targetW, targetH] = outputRenderSizeForDeck(deckIndex);
    targetW = std::max(1, targetW);
    targetH = std::max(1, targetH);

    // Hidden per-deck renderer used by the media engine decode/upload pipeline.
    std::string title = std::string("Deckboy Deck Runtime - ") + (deck.name.empty() ? deckDefaultName(deckIndex) : deck.name);
    runtime.outputWindow = SDL_CreateWindow(
      title.c_str(),
      targetW,
      targetH,
      SDL_WINDOW_HIDDEN
    );
    if (!runtime.outputWindow) {
      return false;
    }
    applyDeckboyWindowIcon(runtime.outputWindow);

    // NOT createOutputRenderer: this hidden renderer is the media engine's
    // decode/upload target, never an egress surface, so it has nothing to gain
    // from a backend chosen for asynchronous readback -- and on Windows it is
    // where zero-copy D3D11 decode lives, which a different backend would cost.
    // Same named order as an output renderer, and for the same reason: passing
    // null lets SDL fall through to its Direct3D 9 backend, which crashes in
    // the NVIDIA driver. This one still wants D3D11 FIRST regardless, because
    // it is where zero-copy decode lives.
    runtime.outputRenderer = deckboyCreateRenderer(runtime.outputWindow);
    if (!runtime.outputRenderer) {
      destroyDeckRuntime(runtime);
      return false;
    }

    if (!reopenDeckAudioOutput(deckIndex, deck.audioOutputDeviceName)) {
      // A MACHINE WITH NO SOUND CARD STILL HAS A SCREEN.
      //
      // This used to destroy the deck and fail the whole startup, so a box with
      // no audio device could not show a PICTURE either -- and that describes a
      // lot of the machines this application exists for: signage players, rack
      // rigs, VMs, a Pi driving a foyer screen. Reported from the AppImage
      // catalogue's test runner, which has no sound card: "Deck runtime
      // creation failed: ALSA: Couldn't open audio device", and then nothing.
      //
      // Deckboy already survives a NAMED device that has gone missing -- it
      // moves the deck to the default and says so. This is the same idea one
      // step further out: no devices at all is no audio, said once, and the
      // show carries on. Every audio path already tolerates a null stream,
      // because that is how a deck behaves between devices.
      runtime.audioDeviceInUse.clear();
      std::cerr << "audio: deck " << (deckIndex + 1)
                << " has no audio device (" << SDL_GetError()
                << ") -- the picture carries on without sound\n";
      triggerToast("no audio device — picture only on deck " +
                   deckDefaultName(deckIndex));
    }

    return true;
  }

  // ── A SPARE FOR THE FIRST STREAM OUTPUT ─────────────────────────────────
  // The first RECORD of a session built the recording's hidden window and
  // its renderer there and then, on the render thread: MEASURED 23 ms (the
  // window 4-5, the renderer 15-18) of an 84 ms first frame at 4K, with every
  // output frozen for it. Later takes keep their runtime and never paid it.
  // So one is built while Deckboy starts, exactly as createOutputRuntime
  // builds a stream output's, and the first SDR stream output -- a recording,
  // a stream, the Web Monitor -- adopts it. MEASURED with it: the first
  // take's first frame 70 ms, from 94-99. Most of the rest is the readback's
  // staging ring and its first synchronous read; building that ring off this
  // thread was tried, and a SCALED take then started on a placeholder of the
  // programme's raster and recorded garbage (record_avsync_check caught it).
  void prepareSpareStreamRenderer() {
    if (spareStreamWindow_) {
      return;
    }
    SDL_Window* window = SDL_CreateWindow(std::string(kOutputTitle).c_str(), 64, 64, SDL_WINDOW_HIDDEN);
    if (!window) {
      return;
    }
    SDL_Renderer* renderer = createOffscreenGpuRenderer(false);
    if (!renderer) {
      renderer = createOutputRenderer(window, false);
    }
    if (!renderer) {
      SDL_DestroyWindow(window);
      return;
    }
    spareStreamWindow_ = window;
    spareStreamRenderer_ = renderer;
  }

  void releaseSpareStreamRenderer() {
    if (spareStreamRenderer_) SDL_DestroyRenderer(spareStreamRenderer_);
    if (spareStreamWindow_) SDL_DestroyWindow(spareStreamWindow_);
    spareStreamRenderer_ = nullptr;
    spareStreamWindow_ = nullptr;
  }

  bool createOutputRuntime(int outputIndex) {
    OutputTarget& output = project_.outputs[outputIndex];
    OutputRuntime& runtime = outputRuntimes_[outputIndex];
    destroyOutputRuntime(runtime);
    output.outputType = normalizeOutputType(output.outputType);
    auto [targetW, targetH] = outputRequestedRenderSize(outputIndex);
    targetW = std::max(1, targetW);
    targetH = std::max(1, targetH);

    std::string label = output.name.empty() ? outputDefaultName(outputIndex) : output.name;
    bool streamType = output.outputType == "stream";
    // No screen (a stream, or NO SCREEN): the window stays hidden and is
    // never presented; the picture is drawn off-screen at the raster.
    const bool screenless = !outputHasScreen(output);
    std::string title = std::string(kOutputTitle) + " - " + label +
                        (streamType ? " [stream]" : screenless ? " [no screen]" : "");
    Uint32 windowFlags = screenless
      ? SDL_WINDOW_HIDDEN
      : (SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
    // A recording is a hidden stream output, so HDR applies to those too:
    // its float compositor is what an HDR recording is made from.
    const bool wantHdr = outputWantsHdr(outputIndex);
    if (screenless && !wantHdr && spareStreamWindow_) {
      // The one built while Deckboy started (prepareSpareStreamRenderer).
      runtime.outputWindow = spareStreamWindow_;
      runtime.outputRenderer = spareStreamRenderer_;
      spareStreamWindow_ = nullptr;
      spareStreamRenderer_ = nullptr;
      // Not resized: a stream output never presents its window, and its
      // picture is the compositor's size, set below.
      SDL_SetWindowTitle(runtime.outputWindow, title.c_str());
    } else {
      runtime.outputWindow = SDL_CreateWindow(
        title.c_str(),
        targetW,
        targetH,
        windowFlags
      );
    }
    if (!runtime.outputWindow) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "window create failed");
      return false;
    }
    // Initial position is applied by applyOutputDisplaySelection below, which
    // uses real display bounds coordinates. The window starts hidden so no
    // display assignment has been committed by the OS yet.
    applyDeckboyWindowIcon(runtime.outputWindow);

    if (!runtime.outputRenderer) {
      runtime.outputRenderer = screenless ? createOffscreenGpuRenderer(wantHdr) : nullptr;
    }
    if (!runtime.outputRenderer) {
      runtime.outputRenderer = createOutputRenderer(runtime.outputWindow, wantHdr);
    }
    runtime.hdr = wantHdr && runtime.outputRenderer &&
      SDL_GetNumberProperty(SDL_GetRendererProperties(runtime.outputRenderer),
                            SDL_PROP_RENDERER_OUTPUT_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB) ==
        SDL_COLORSPACE_SRGB_LINEAR;
    runtime.hdrUnavailable = wantHdr && !runtime.hdr;
    if (wantHdr && !runtime.hdr) {
      triggerToast(outputLabel(outputIndex) + ": HDR is not available on this renderer - running SDR",
                   ToastKind::Warning, kToastReadableMs);
    }
    if (runtime.outputRenderer && !screenless) {
      // Program output stays vsynced to its display; outputs with no screen
      // run unthrottled and are paced by their own rate (per-renderer vsync
      // is an SDL3 runtime property).
      SDL_SetRenderVSync(runtime.outputRenderer, 1);
    }
    if (!runtime.outputRenderer) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "renderer create failed");
      destroyOutputRuntime(runtime);
      return false;
    }
#if DECKBOY_INPROC_DECODE
    // Cache the renderer's D3D11 device for zero-copy decode targeting and
    // per-frame device-match checks (null for the software renderer).
    runtime.rendererD3DDevice = deckboy::libav::rendererD3D11Device(runtime.outputRenderer);
    // Output topology changed — decks decoding zero-copy against a previous
    // output device must restart onto the new one (or CPU mode) next tick.
    scheduleDecodeDeviceReconcile();
#endif

    if (!configureOutputCompositor(outputIndex)) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "compositor init failed");
      destroyOutputRuntime(runtime);
      return false;
    }

    applyOutputDisplaySelection(outputIndex);
    applyOutputNdiSettings(outputIndex, false);
    if (output.enabled && !screenless) {
      // Defer fullscreen by one event loop tick. On macOS, SDL_SetWindowFullscreen
      // goes fullscreen on NSWindow.screen, which is only committed after the run
      // loop processes the preceding SDL_SetWindowPosition / SDL_ShowWindow calls.
      // Calling fullscreen synchronously in the same tick therefore lands on the
      // wrong display when the output window was just created or recreated.
      runtime.fullscreenIntended = true;
      runtime.pendingDisplayMoveFullscreen = true;
      runtime.displayMoveRetryAtMs = SDL_GetTicks() + 100;
      runtime.lastRecoveryAttemptMs = SDL_GetTicks();
      setOutputHealthState(outputIndex, OutputHealthState::Recovering, "entering fullscreen");
    } else if (output.enabled) {
      setOutputHealthState(outputIndex, OutputHealthState::Armed);
    } else {
      setOutputHealthState(outputIndex, OutputHealthState::Off);
    }
    return true;
  }

  bool recreateOutputRuntime(int outputIndex) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return false;
    }
    if (outputIndex >= static_cast<int>(outputRuntimes_.size())) {
      return false;
    }
    return createOutputRuntime(outputIndex);
  }

  bool queueOutputDisplayRuntimeRebuild(int outputIndex, Uint64 now) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return false;
    }
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime) {
      return false;
    }
    runtime->pendingDisplayRuntimeRebuild = true;
    runtime->pendingDisplayMoveFullscreen = false;
    runtime->displayMoveRetryAtMs = now + 60;
    runtime->suppressRecoveryUntilMs = now + 1800;
    runtime->lastRecoveryAttemptMs = now;
    runtime->recoveryPausedByEscape = false;
    setOutputHealthState(outputIndex, OutputHealthState::Recovering, "switching display");
    return true;
  }

  bool rebuildDeckRuntimes() {
    normalizeProject(project_);
    for (auto& runtime : deckRuntimes_) {
      destroyDeckRuntime(runtime);
    }
    clearDeckStreamAudioBuffers();
    deckRuntimes_.clear();
    deckRuntimes_.resize(project_.decks.size());
    ensureTimecodeFollowerStateSize();

    for (size_t index = 0; index < project_.decks.size(); ++index) {
      if (!createDeckRuntime(static_cast<int>(index))) {
        return false;
      }
    }
    // THE ENGINES ARE NEW, SO THEY KNOW NOTHING. Every gate on them defaults
    // to 'audible in the room, silent on the monitor', which is right for a
    // fresh deck and wrong for one rebuilt from a show that had already said
    // otherwise. Without this a show REOPENED with a monitor set and a
    // playlist held out of the PA came back with neither in force -- the
    // fields round-tripped perfectly and did nothing, which is why MONITOR
    // reports the engines rather than the fields.
    applyAudioMonitorSelection();
    return true;
  }

  // GROWTH ONLY: a new playlist gets an engine of its own and every playlist
  // already running keeps playing.
  //
  // Adding a playlist used to go through rebuildDeckRuntimes, which tears
  // every engine down -- so putting a second playlist in to hold a LAYER took
  // the base off air at the very moment the operator was building the
  // composite, and the layer then sat over black. That reads as "layers do
  // not composite" until the base is taken again, and then it "suddenly
  // works". The toast said "(playback stopped)", which was honest and did not
  // make it any less of a trap.
  //
  // Safe to grow in place: a DeckRuntime owns its engine through a unique_ptr
  // and otherwise holds only SDL handles, so moving it when the vector grows
  // moves nothing the engine or its threads can see, and nothing keeps a
  // DeckRuntime's address across frames. The audio ring grows itself on push.
  bool growDeckRuntimes() {
    return reconcileDeckRuntimes();
  }

  // ── THE ENGINES FOLLOW THEIR PLAYLISTS ──────────────────────────────────
  //
  // Matched by key (Deck::runtimeKey), not by position. A playlist still in
  // the show keeps its engine, PLAYING, and moves to wherever the playlist is
  // now; only a playlist that is gone has its engine stopped; only a new one
  // gets a new engine. Removing playlist 2 of 4 used to rebuild all of them --
  // every playlist stopped, mid-show -- and undoing it, which only ever
  // appended, gave playlist 2 the engine that had been playing 3.
  //
  // Safe to move: a DeckRuntime owns its engine through a unique_ptr and
  // otherwise holds SDL handles, so moving it moves nothing the engine's
  // threads can see, and nothing keeps a DeckRuntime's address across frames.
  // What the engine's own callbacks know of its position is the slot, moved
  // under the audio ring's lock (permuteDeckIndexedState).
  bool reconcileDeckRuntimes() {
    normalizeProject(project_);
    const std::size_t had = deckRuntimes_.size();
    const std::size_t want = project_.decks.size();
    std::vector<int> oldToNew(had, -1);
    std::vector<int> newFromOld(want, -1);
    for (std::size_t o = 0; o < had; ++o) {
      const std::uint64_t key = deckRuntimes_[o].deckKey;
      if (key == 0) continue;
      for (std::size_t d = 0; d < want; ++d) {
        if (newFromOld[d] < 0 && project_.decks[d].runtimeKey == key) {
          oldToNew[o] = static_cast<int>(d);
          newFromOld[d] = static_cast<int>(o);
          break;
        }
      }
    }
    bool unchanged = had == want;
    for (std::size_t o = 0; o < had && unchanged; ++o) {
      unchanged = oldToNew[o] == static_cast<int>(o);
    }
    if (unchanged) {
      return true;
    }
    // GONE: only these stop.
    for (std::size_t o = 0; o < had; ++o) {
      if (oldToNew[o] < 0) {
        destroyDeckRuntime(deckRuntimes_[o]);
      }
    }
    // KEPT: still running, into their playlists' places.
    std::vector<DeckRuntime> next(want);
    for (std::size_t d = 0; d < want; ++d) {
      if (newFromOld[d] >= 0) {
        next[d] = std::move(deckRuntimes_[static_cast<std::size_t>(newFromOld[d])]);
      }
    }
    deckRuntimes_ = std::move(next);
    permuteDeckIndexedState(oldToNew, want);
    // NEW: an engine for each playlist that had none.
    for (std::size_t d = 0; d < want; ++d) {
      if (newFromOld[d] < 0 && !createDeckRuntime(static_cast<int>(d))) {
        return false;
      }
    }
    applyAudioMonitorSelection();
    return true;
  }

  template <typename T>
  static void permuteByDeck(std::vector<T>& values, const std::vector<int>& oldToNew,
                            std::size_t deckCount, const T& fill) {
    std::vector<T> next(deckCount, fill);
    for (std::size_t o = 0; o < values.size() && o < oldToNew.size(); ++o) {
      const int d = oldToNew[o];
      if (d >= 0 && static_cast<std::size_t>(d) < deckCount) {
        next[static_cast<std::size_t>(d)] = values[o];
      }
    }
    values.swap(next);
  }

  template <typename Map>
  static void remapDeckKeys(Map& byDeck, const std::vector<int>& oldToNew) {
    Map next;
    for (auto& entry : byDeck) {
      const int o = entry.first;
      if (o >= 0 && o < static_cast<int>(oldToNew.size()) && oldToNew[static_cast<std::size_t>(o)] >= 0) {
        next.emplace(oldToNew[static_cast<std::size_t>(o)], std::move(entry.second));
      }
    }
    byDeck.swap(next);
  }

  // EVERYTHING ELSE THAT REMEMBERS A PLAYLIST BY ITS NUMBER moves with it,
  // or a playlist that moved up would inherit its neighbour's fade, pending
  // take, opacity, timecode lock, scroll and preview -- and the removed one's
  // would pass to whichever moved into its place.
  void permuteDeckIndexedState(const std::vector<int>& oldToNew, std::size_t deckCount) {
    // Lanes end when the playlists change shape: their indices name a
    // playlist by number, and the ring below is cut to the new count.
    endAllLanes();
    // The sound the recorders, streams and NDI mix: each playlist's buffer and
    // every reader's place in it, with the engines' slots moved in the same
    // lock so no block lands between the two.
    deckAudioRing_.remap(oldToNew, deckCount, [&] {
      for (std::size_t d = 0; d < deckRuntimes_.size(); ++d) {
        deckRuntimes_[d].slot->store(static_cast<int>(d), std::memory_order_relaxed);
      }
    });
    for (OutputRuntime& output : outputRuntimes_) {
      remapDeckKeys(output.streamAudioReadSamplesByDeck, oldToNew);
      remapDeckKeys(output.ndiAudioReadSamplesByDeck, oldToNew);
      std::vector<int> decks;
      for (const int o : output.streamAudioDecks) {
        if (o >= 0 && o < static_cast<int>(oldToNew.size()) && oldToNew[static_cast<std::size_t>(o)] >= 0) {
          decks.push_back(oldToNew[static_cast<std::size_t>(o)]);
        }
      }
      output.streamAudioDecks.swap(decks);
    }
    remapDeckKeys(liveCaptionsRead_, oldToNew);
    remapDeckKeys(deckAudioTraceBuffers_, oldToNew);
    // A playlist's picture memory (feedback, motion puppet, the preview's own
    // copy), its effect cost, its timecode triggers and its presenter notes
    // are its own: left keyed by number, a playlist that moved up would read
    // its neighbour's echo and its neighbour's place in the notes.
    // A removed playlist's motion driver is closed, not just dropped from the
    // map: remapDeckKeys forgets it, and its decoder stayed open until quit.
    for (auto& [deckIndex, driver] : motionDrivers_) {
      const bool kept = deckIndex >= 0 && deckIndex < static_cast<int>(oldToNew.size()) &&
                        oldToNew[static_cast<std::size_t>(deckIndex)] >= 0;
      if (!kept && driver.handle) {
        deckboy::motion::closeMotionSource(driver.handle);
        driver.handle = nullptr;
      }
    }
    remapDeckKeys(motionDrivers_, oldToNew);
    remapDeckKeys(effectStateBuffers_, oldToNew);
    remapDeckKeys(previewEffectStateBuffers_, oldToNew);
    remapDeckKeys(effectChainCostMs_, oldToNew);
    remapDeckKeys(layerFxShrink_, oldToNew);
    remapDeckKeys(layerFxShrinkFrame_, oldToNew);
    remapDeckKeys(feedbackAdvancedFrame_, oldToNew);
    remapDeckKeys(timecodeTriggeredCueIds_, oldToNew);
    remapDeckKeys(presenterNoteStep_, oldToNew);
    remapDeckKeys(presenterPreviousCue_, oldToNew);
    remapDeckKeys(presenterNoteScroll_, oldToNew);
    remapDeckKeys(presenterNoteScrollClock_, oldToNew);
    remapDeckKeys(presenterNoteExtraRows_, oldToNew);
    remapDeckKeys(presenterNoteMetrics_, oldToNew);

    // A fade on a playlist that moved goes on, on it; one on a playlist that
    // is gone goes with it. The master dimmer's (no playlist) is untouched.
    fadeRuns_.erase(std::remove_if(fadeRuns_.begin(), fadeRuns_.end(), [&](FadeRun& run) {
                      if (run.deckIndex < 0) return false;
                      if (run.deckIndex >= static_cast<int>(oldToNew.size())) return true;
                      run.deckIndex = oldToNew[static_cast<std::size_t>(run.deckIndex)];
                      return run.deckIndex < 0;
                    }),
                    fadeRuns_.end());

    permuteByDeck(deckPendingTakes_, oldToNew, deckCount, PendingTake {});
    permuteByDeck(deckPlaylistOpacityTargets_, oldToNew, deckCount, 1.0f);
    permuteByDeck(lastGoMsByDeck_, oldToNew, deckCount, Uint64 {0});
    permuteByDeck(deckTimecodeLastExternalMs_, oldToNew, deckCount, Uint64 {0});
    permuteByDeck(deckTimecodeLastExternalSeconds_, oldToNew, deckCount, 0.0);
    {
      // vector<bool> has no element to take a reference to; through a copy.
      std::vector<char> has(deckTimecodeHasExternal_.begin(), deckTimecodeHasExternal_.end());
      permuteByDeck(has, oldToNew, deckCount, char {0});
      deckTimecodeHasExternal_.assign(has.begin(), has.end());
    }
    permuteByDeck(midiFileSentUpTo_, oldToNew, deckCount, -1.0);
    permuteByDeck(midiFilePortInUse_, oldToNew, deckCount, std::string {});
    permuteByDeck(midiFileSynth_, oldToNew, deckCount, MidiFileSynthState {});
    permuteByDeck(deckScrolls_, oldToNew, deckCount, 0);
    permuteByDeck(deckScrollMax_, oldToNew, deckCount, 0);
    permuteByDeck(deckFollowedActive_, oldToNew, deckCount, -1);
    permuteByDeck(deckScrollSettleMs_, oldToNew, deckCount, Uint64 {0});
    permuteByDeck(deckOverlayScrolls_, oldToNew, deckCount, 0);
    // The previews: a texture for a playlist that is gone is freed, not lost.
    for (std::size_t o = 0; o < deckPreviewTex_.size(); ++o) {
      if ((o >= oldToNew.size() || oldToNew[o] < 0) && deckPreviewTex_[o].tex) {
        SDL_DestroyTexture(deckPreviewTex_[o].tex);
        deckPreviewTex_[o].tex = nullptr;
      }
    }
    permuteByDeck(deckPreviewTex_, oldToNew, deckCount, DeckPreviewTex {});
    statusDeckSnapshots_.clear();
    // Mid-gesture on a playlist: let go rather than carry on with another one.
    deckRemoveArmedIndex_ = -1;
    deckOpacityDragIndex_ = -1;
    deckListScrollDragDeck_ = -1;
  }

  bool ensureOutputRuntimesSynced() {
    normalizeProject(project_);
    if (outputRuntimes_.size() == project_.outputs.size()) {
      return true;
    }
    
    // Growth: only create what's missing
    while (outputRuntimes_.size() < project_.outputs.size()) {
      outputRuntimes_.emplace_back();
      if (!createOutputRuntime(static_cast<int>(outputRuntimes_.size()) - 1)) {
        return false;
      }
    }
    
    // Shrinking: only destroy from the end
    while (outputRuntimes_.size() > project_.outputs.size()) {
      destroyOutputRuntime(outputRuntimes_.back());
      outputRuntimes_.pop_back();
    }
    
    return true;
  }

  // Legacy alias for compatibility during refactor
  bool rebuildOutputRuntimes() {
    return ensureOutputRuntimesSynced();
  }

  std::vector<std::string> outputAudioDeviceChoices() const {
    std::vector<std::string> names;
    names.push_back("");
    int deviceCount = 0;
    if (SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&deviceCount)) {
      for (int index = 0; index < deviceCount; ++index) {
        const char* name = SDL_GetAudioDeviceName(ids[index]);
        if (name && *name) {
          names.emplace_back(name);
        }
      }
      SDL_free(ids);
    }
    return names;
  }

  void cycleAudioOutputDevice(int direction) {
    auto choices = outputAudioDeviceChoices();
    if (choices.empty()) {
      return;
    }

    auto current = std::find(choices.begin(), choices.end(), focusedDeck().audioOutputDeviceName);
    int currentIndex = current == choices.end() ? 0 : static_cast<int>(std::distance(choices.begin(), current));
    int nextIndex = (currentIndex + direction + static_cast<int>(choices.size())) % static_cast<int>(choices.size());
    if (!reopenDeckAudioOutput(project_.focusedDeckIndex, choices[nextIndex])) {
      triggerToast("audio switch failed", ToastKind::Warning, kToastReadableMs);
      return;
    }
    triggerToast("audio: " + currentAudioOutputLabel());
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  void restartLiveBrowserCueIfNeeded(int deckIndex) {
    const Cue* active = activeCuePtr(deckIndex);
    if (!active || active->kind != CueKind::Browser) {
      return;
    }
    DeckRuntime* runtime = runtimeForDeck(deckIndex);
    if (!runtime || !runtime->browserCueLive) {
      return;
    }
    startBrowserCue(deckIndex, *active);
  }

  void tickPendingOutputDisplayTransitions(Uint64 now) {
    for (int outputIndex = 0; outputIndex < static_cast<int>(project_.outputs.size()); ++outputIndex) {
      OutputTarget& output = project_.outputs[outputIndex];
      OutputRuntime* runtime = runtimeForOutput(outputIndex);
      if (!runtime) {
        continue;
      }
      if (runtime->pendingDisplayRuntimeRebuild) {
        if (!output.enabled || normalizeOutputType(output.outputType) != "window") {
          runtime->pendingDisplayRuntimeRebuild = false;
          runtime->displayMoveRetryAtMs = 0;
          continue;
        }
        if (now < runtime->displayMoveRetryAtMs) {
          continue;
        }
        runtime->pendingDisplayRuntimeRebuild = false;
        runtime->displayMoveRetryAtMs = 0;
        if (!recreateOutputRuntime(outputIndex)) {
          OutputRuntime* failedRuntime = runtimeForOutput(outputIndex);
          if (failedRuntime) {
            failedRuntime->suppressRecoveryUntilMs = now + 1200;
          }
          setOutputHealthState(outputIndex, OutputHealthState::Error, "display switch failed");
          triggerToast("display switch failed");
          continue;
        }
        OutputRuntime* rebuiltRuntime = runtimeForOutput(outputIndex);
        if (rebuiltRuntime) {
          rebuiltRuntime->pendingDisplayRuntimeRebuild = false;
          // Do NOT clear pendingDisplayMoveFullscreen or displayMoveRetryAtMs here.
          // createOutputRuntime sets them to defer fullscreen entry by one tick so
          // the macOS compositor has time to assign the window to the correct
          // NSScreen before SDL_SetWindowFullscreen is called.
          rebuiltRuntime->suppressRecoveryUntilMs = now + 900;
          rebuiltRuntime->lastRecoveryAttemptMs = now;
        }
        continue;
      }
      if (!runtime->pendingDisplayMoveFullscreen) {
        continue;
      }
      if (runtime->recoveryPausedByEscape) {
        // Operator escaped to windowed while a display move was pending —
        // never re-enter fullscreen behind their back. Explicit re-arm
        // (F / VIDEO OUTPUT ON / a new display pick) clears the escape flag.
        runtime->pendingDisplayMoveFullscreen = false;
        continue;
      }
      if (!output.enabled || normalizeOutputType(output.outputType) != "window" ||
          !runtime->outputWindow) {
        runtime->pendingDisplayMoveFullscreen = false;
        continue;
      }
      if (now < runtime->displayMoveRetryAtMs) {
        continue;
      }

      SDL_WindowFlags flags = SDL_GetWindowFlags(runtime->outputWindow);
      bool fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
      if (fullscreen) {
        runtime->displayMoveRetryAtMs = now + 120;
        continue;
      }

      runtime->pendingDisplayMoveFullscreen = false;
      bool controlHadFocus = controlWindow_ && SDL_GetKeyboardFocus() == controlWindow_;
      applyOutputDisplaySelection(outputIndex, false, false);
      if (enableOutputFullscreen(outputIndex, false)) {
        runtime->suppressRecoveryUntilMs = now + 500;
        setOutputHealthState(outputIndex, OutputHealthState::Live);
      } else {
        runtime->suppressRecoveryUntilMs = now + 1200;
        setOutputHealthState(outputIndex, OutputHealthState::Error, "fullscreen unavailable");
      }
      if (controlHadFocus) {
        SDL_RaiseWindow(controlWindow_);  // don't strand the operator's keyboard on the output
      }
    }
  }

  // --- Screen identify overlay ---------------------------------------------
  // Shows a numbered badge window on every connected display for a couple of
  // seconds so the operator can match settings indices to physical screens.

  void closeDisplayIdentify() {
    for (auto& iw : identifyWindows_) {
      if (iw.renderer) SDL_DestroyRenderer(iw.renderer);
      if (iw.window) SDL_DestroyWindow(iw.window);
    }
    identifyWindows_.clear();
    identifyUntilMs_ = 0;
  }

  void showDisplayIdentify(Uint64 durationMs = 2500) {
    closeDisplayIdentify();
    bool controlHadFocus = controlWindow_ && SDL_GetKeyboardFocus() == controlWindow_;
    int displayCount = deckboyGetNumVideoDisplays();
    for (int di = 0; di < displayCount; ++di) {
      SDL_Rect bounds;
      if (!deckboyGetDisplayBounds(di, &bounds)) {
        continue;
      }
      int w = std::min(360, std::max(220, bounds.w / 6));
      int h = std::min(220, std::max(140, bounds.h / 6));
      SDL_Window* win = SDL_CreateWindow("Deckboy Display Identify",
        w, h,
        SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALWAYS_ON_TOP | SDL_WINDOW_UTILITY);
      if (!win) {
        continue;
      }
      SDL_SetWindowPosition(win,
        bounds.x + (bounds.w - w) / 2, bounds.y + (bounds.h - h) / 2);
      SDL_Renderer* ren = deckboyCreateRenderer(win);
      if (!ren) {
        SDL_DestroyWindow(win);
        continue;
      }
      SDL_SetRenderVSync(ren, 1);
      identifyWindows_.push_back({win, ren, di});
    }
    identifyUntilMs_ = SDL_GetTicks() + durationMs;
    if (controlHadFocus) {
      SDL_RaiseWindow(controlWindow_);  // creating the badges must not strand typing
    }
  }

  void renderDisplayIdentify() {
    if (identifyWindows_.empty()) {
      return;
    }
    if (SDL_GetTicks() > identifyUntilMs_) {
      closeDisplayIdentify();
      return;
    }
    // drawText helpers are bound to controlRenderer_ textures — render text
    // for these per-display renderers straight from TTF surfaces instead.
    auto blitText = [](SDL_Renderer* ren, TTF_Font* font, const std::string& text,
                       SDL_Color color, int centerX, int centerY, double maxScale, int maxW) {
      if (!font || text.empty()) return;
      SDL_Surface* surf = deckboy::render::shaping::renderText(font, text.c_str(), 0, color);
      if (!surf) return;
      if (SDL_Texture* tex = deckboyCreateTextureFromSurface(ren, surf)) {
        double scale = std::min(maxScale, static_cast<double>(maxW) / std::max(1, surf->w));
        scale = std::max(0.5, scale);
        int dw = static_cast<int>(surf->w * scale);
        int dh = static_cast<int>(surf->h * scale);
        SDL_Rect dst {centerX - dw / 2, centerY - dh / 2, dw, dh};
        SDL_RenderTexture(ren, tex, nullptr, &dst);
        SDL_DestroyTexture(tex);
      }
      SDL_DestroySurface(surf);
    };
    for (auto& iw : identifyWindows_) {
      if (!iw.renderer || !iw.window) {
        continue;
      }
      int winW = 0, winH = 0;
      SDL_GetWindowSize(iw.window, &winW, &winH);
      SDL_SetRenderDrawColor(iw.renderer, pal.deep.r, pal.deep.g, pal.deep.b, 255);
      SDL_RenderClear(iw.renderer);
      SDL_SetRenderDrawColor(iw.renderer, pal.light.r, pal.light.g, pal.light.b, 255);
      for (int border = 0; border < 3; ++border) {
        SDL_Rect frame {border, border, winW - border * 2, winH - border * 2};
        SDL_RenderRect(iw.renderer, &frame);
      }
      blitText(iw.renderer, fontLarge_, std::to_string(iw.displayIndex + 1), pal.light,
               winW / 2, winH / 2 - 16, 3.0, winW - 40);
      const char* dName = deckboyGetDisplayName(iw.displayIndex);
      std::string info = dName && *dName ? std::string(dName) : std::string();
      SDL_Rect dispBounds;
      if (deckboyGetDisplayBounds(iw.displayIndex, &dispBounds)) {
        info += (info.empty() ? "" : "  ") + std::to_string(dispBounds.w)
              + "x" + std::to_string(dispBounds.h);
      }
      blitText(iw.renderer, fontSmall_, info, pal.mid,
               winW / 2, winH - 26, 1.0, winW - 24);
      SDL_RenderPresent(iw.renderer);
    }
  }

  // Record the SDL display name for the output's current displayIndex.
  // Called on explicit operator display choices so topology changes can
  // re-match the intended physical display by name later.
  void recordOutputDisplayName(OutputTarget& output) {
    const char* name = deckboyGetDisplayName(output.displayIndex);
    output.displayName = (name && *name) ? name : std::string();
  }

  // Resolve which SDL display index an output should target right now.
  // SDL display indices are enumeration-order-dependent and shuffle on
  // hot-plug/reboot, so the persisted displayName is authoritative: keep the
  // current index if its name still matches, otherwise find the display
  // carrying that name. Falls back to a clamped index WITHOUT erasing
  // displayName — if the intended display comes back later, the next
  // resolve re-matches it.
  // HDR ON, or AUTO on a screen that is in HDR. A recording (a stream
  // output) has no screen of its own, so AUTO there stays SDR.
  bool outputWantsHdr(int outputIndex) const {
    if (outputIndex < 0 || outputIndex >= 32 || outputIndex >= static_cast<int>(project_.outputs.size())) return false;
    if ((project_.hdrOutputs >> outputIndex) & 1u) return true;
    if (!((project_.hdrAutoOutputs >> outputIndex) & 1u)) return false;
    const OutputTarget& output = project_.outputs[static_cast<std::size_t>(outputIndex)];
    if (!outputHasScreen(output)) return false;
    return outputScreenInHdr(outputIndex);
  }

  bool outputScreenInHdr(int outputIndex) const {
    const int count = deckboyGetNumVideoDisplays();
    if (count <= 0) return false;
    const int index = resolveOutputDisplayIndex(project_.outputs[static_cast<std::size_t>(outputIndex)], count);
    const SDL_DisplayID id = deckboyDisplayIdFromIndex(index);
    return id && SDL_GetBooleanProperty(SDL_GetDisplayProperties(id), SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN, false);
  }

  // AUTO follows the screen: every two seconds, an AUTO output whose screen
  // has gone into or out of HDR (Windows' switch, or a move to another
  // screen) is rebuilt to match. One that asked and could not stays SDR.
  Uint64 hdrAutoCheckedMs_ = 0;
  void serviceHdrAuto(Uint64 now) {
    if (!project_.hdrAutoOutputs || now - hdrAutoCheckedMs_ < 2000) return;
    hdrAutoCheckedMs_ = now;
    for (int i = 0; i < static_cast<int>(project_.outputs.size()) && i < 32; ++i) {
      if (!((project_.hdrAutoOutputs >> i) & 1u)) continue;
      OutputRuntime* rt = runtimeForOutput(i);
      if (!rt || !rt->outputWindow) continue;
      const bool want = outputWantsHdr(i);
      if (want != rt->hdr && !(want && rt->hdrUnavailable)) {
        triggerToast(outputLabel(i) + (want ? ": screen is in HDR - output now HDR" : ": screen is SDR - output now SDR"));
        recreateOutputRuntime(i);
      }
    }
  }

  int resolveOutputDisplayIndex(const OutputTarget& output, int displayCount) const {
    if (displayCount <= 0) {
      return 0;
    }
    int clamped = std::clamp(output.displayIndex, 0, displayCount - 1);
    if (output.displayName.empty()) {
      return clamped;
    }
    const char* currentName = deckboyGetDisplayName(clamped);
    if (currentName && output.displayName == currentName) {
      return clamped;
    }
    for (int index = 0; index < displayCount; ++index) {
      const char* name = deckboyGetDisplayName(index);
      if (name && output.displayName == name) {
        return index;
      }
    }
    return clamped;
  }

  void applyOutputDisplaySelection(int outputIndex,
                                   bool allowFullscreenTransition = false,
                                   bool reenterFullscreenAfterMove = false) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return;
    }
    OutputTarget& output = project_.outputs[outputIndex];
    output.outputType = normalizeOutputType(output.outputType);
    // No screen (a stream, or NO SCREEN): never shown, placed or fullscreened;
    // only its (hidden) window's size follows the raster.
    const bool screenless = !outputHasScreen(output);
    bool windowOutputEnabled = output.enabled && !screenless;
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputWindow) {
      return;
    }
    Uint64 now = SDL_GetTicks();

    int displayCount = deckboyGetNumVideoDisplays();
    bool haveDisplayBounds = false;
    SDL_Rect bounds {};
    if (displayCount > 0) {
      output.displayIndex = resolveOutputDisplayIndex(output, displayCount);
      haveDisplayBounds = (deckboyGetDisplayBounds(output.displayIndex, &bounds));
    } else {
      output.displayIndex = 0;
    }

    auto [targetW, targetH] = outputRequestedRenderSize(outputIndex);
    targetW = std::max(1, targetW);
    targetH = std::max(1, targetH);

    SDL_WindowFlags flags = SDL_GetWindowFlags(runtime->outputWindow);
    bool fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
    if (!screenless && fullscreen && allowFullscreenTransition) {
      SDL_SetWindowFullscreen(runtime->outputWindow, false);
      flags = SDL_GetWindowFlags(runtime->outputWindow);
      fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
    }

    // Only move/resize once SDL confirms the window is no longer fullscreen.
    // Trying to reposition a still-fullscreen output window is unstable on
    // some window managers and especially noisy on Windows multi-monitor hops.
    bool canApplyGeometry = !fullscreen;
    if (windowOutputEnabled && reenterFullscreenAfterMove) {
      runtime->pendingDisplayMoveFullscreen = true;
      runtime->displayMoveRetryAtMs = now + (canApplyGeometry ? 0 : 180);
      runtime->suppressRecoveryUntilMs = now + 1500;
      runtime->lastRecoveryAttemptMs = now;
      setOutputHealthState(outputIndex, OutputHealthState::Recovering, "switching display");
    }
    if (screenless || canApplyGeometry) {
      SDL_SetWindowSize(runtime->outputWindow, targetW, targetH);
    }
    if (!screenless && haveDisplayBounds && canApplyGeometry) {
      int x = bounds.x + std::max(0, (bounds.w - targetW) / 2) + outputIndex * 20;
      int y = bounds.y + std::max(0, (bounds.h - targetH) / 2) + outputIndex * 20;
      if (targetW > bounds.w) x = bounds.x + 20 + outputIndex * 20;
      if (targetH > bounds.h) y = bounds.y + 20 + outputIndex * 20;
      SDL_SetWindowPosition(runtime->outputWindow, x, y);
    }

    if (windowOutputEnabled) {
      showOutputWindow(runtime->outputWindow);
      SDL_RaiseWindow(runtime->outputWindow);
    } else {
      SDL_HideWindow(runtime->outputWindow);
    }
    configureOutputCompositor(outputIndex);

    if (!project_.decks.empty()) {  // std::clamp(x, 0, -1) is UB when decks is empty
      int hostDeckIndex = std::clamp(output.hostDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1);
      project_.decks[hostDeckIndex].outputDisplayIndex = output.displayIndex;
    }
    std::string titleLabel = output.name.empty() ? outputDefaultName(outputIndex) : output.name;
    std::string title = std::string(kOutputTitle) + " - " + titleLabel;
    SDL_SetWindowTitle(runtime->outputWindow, title.c_str());
  }

  void applyOutputDisplaySelectionAllOutputs(bool restartLiveBrowsers,
                                             bool allowFullscreenTransition = false) {
    for (int outputIndex = 0; outputIndex < static_cast<int>(project_.outputs.size()); ++outputIndex) {
      applyOutputDisplaySelection(outputIndex,
                                 allowFullscreenTransition,
                                 allowFullscreenTransition);
    }
    if (restartLiveBrowsers) {
      for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
        restartLiveBrowserCueIfNeeded(deckIndex);
      }
    }
  }

  void setOutputSizingModeDisplayNative() {
    bool changed = !project_.outputFollowDisplay;
    project_.outputFollowDisplay = true;
    applyOutputDisplaySelectionAllOutputs(true, true);
    triggerToast("video mode: native (" + currentDisplayLabel() + ")");
    playUiSound(UiSoundEffect::Toggle);
    if (changed) {
      markProjectDirty();
    }
  }

  void setOutputSizingModeFixed(int width, int height) {
    int w = std::clamp(width, 320, 7680);
    int h = std::clamp(height, 180, 4320);
    bool changed = project_.outputFollowDisplay
      || project_.outputRenderWidth != w
      || project_.outputRenderHeight != h;
    project_.outputFollowDisplay = false;
    project_.outputRenderWidth = w;
    project_.outputRenderHeight = h;
    applyOutputDisplaySelectionAllOutputs(true, true);
    triggerToast("video mode: fixed " + std::to_string(w) + "x" + std::to_string(h));
    playUiSound(UiSoundEffect::Toggle);
    if (changed) {
      markProjectDirty();
    }
  }

  void sizeFocusedOutputToSelectedDisplay() {
    applyOutputDisplaySelection(project_.focusedOutputIndex, true, true);
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      if (primaryOutputIndexForDeck(deckIndex) && *primaryOutputIndexForDeck(deckIndex) == project_.focusedOutputIndex) {
        restartLiveBrowserCueIfNeeded(deckIndex);
      }
    }
    triggerToast("output sized: " + outputRequestedResolutionLabel(project_.focusedOutputIndex));
    playUiSound(UiSoundEffect::Toggle);
  }

  void setOutputRefreshRate(double hz) {
    double normalized = (!std::isfinite(hz) || hz <= 0.0) ? 0.0 : std::clamp(hz, 1.0, 240.0);
    bool changed = std::abs(project_.outputRefreshRateHz - normalized) > 0.0001;
    project_.outputRefreshRateHz = normalized;
    applyOutputDisplaySelectionAllOutputs(false, true);
    triggerToast("video refresh: " + outputRefreshRateLabel());
    playUiSound(UiSoundEffect::Toggle);
    if (changed) {
      markProjectDirty();
    }
  }

  void cycleOutputRefreshRate(int direction) {
    auto choices = refreshChoicesForOutput(project_.focusedOutputIndex);
    if (choices.empty()) {
      triggerToast("no refresh choices for raster");
      return;
    }

    double current = project_.outputRefreshRateHz > 0.0 ? project_.outputRefreshRateHz : 0.0;

    int currentIndex = -1;
    for (int i = 0; i < static_cast<int>(choices.size()); ++i) {
      if (std::abs(choices[i] - current) < 0.005) {
        currentIndex = i;
        break;
      }
    }

    int nextIndex = 0;
    if (currentIndex >= 0) {
      nextIndex = (currentIndex + direction + static_cast<int>(choices.size())) % static_cast<int>(choices.size());
    } else if (current > 0.0) {
      int nearest = 0;
      double bestDelta = std::abs(choices[0] - current);
      for (int i = 1; i < static_cast<int>(choices.size()); ++i) {
        double delta = std::abs(choices[i] - current);
        if (delta < bestDelta) {
          bestDelta = delta;
          nearest = i;
        }
      }
      nextIndex = (nearest + direction + static_cast<int>(choices.size())) % static_cast<int>(choices.size());
    } else {
      nextIndex = direction >= 0 ? 0 : static_cast<int>(choices.size()) - 1;
    }

    setOutputRefreshRate(choices[nextIndex]);
  }

  void cycleOutputDisplay(int direction) {
    int displayCount = deckboyGetNumVideoDisplays();
    if (displayCount <= 0) {
      return;
    }
    // From NO SCREEN, the next display is a screen again.
    if (focusedOutput().noScreen) {
      setFocusedOutputNoScreen(false);
      return;
    }
    OutputTarget& output = focusedOutputMutable();
    output.displayIndex = (output.displayIndex + direction + displayCount) % displayCount;
    recordOutputDisplayName(output);
    // The video size stays as chosen (see setFocusedOutputEnabled).
    Uint64 now = SDL_GetTicks();
    bool queuedRuntimeRebuild = false;
    if (output.enabled && normalizeOutputType(output.outputType) == "window") {
      queuedRuntimeRebuild = queueOutputDisplayRuntimeRebuild(project_.focusedOutputIndex, now);
      if (!queuedRuntimeRebuild) {
        setOutputHealthState(project_.focusedOutputIndex, OutputHealthState::Error, "display switch failed");
        triggerToast("display switch failed");
        return;
      }
    } else {
      applyOutputDisplaySelection(project_.focusedOutputIndex, true, true);
    }
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      if (primaryOutputIndexForDeck(deckIndex) && *primaryOutputIndexForDeck(deckIndex) == project_.focusedOutputIndex) {
        restartLiveBrowserCueIfNeeded(deckIndex);
      }
    }
    const char* labelPtr = deckboyGetDisplayName(output.displayIndex);
    std::string label = (labelPtr && *labelPtr) ? labelPtr : "";
    triggerToast("display: "
      + (label.empty() ? std::to_string(output.displayIndex + 1) : label)
      + "  " + outputRequestedResolutionLabel(project_.focusedOutputIndex));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
  }

  // NO SCREEN on or off for the focused output (Hardware display's first
  // choice, DISPLAY NONE). The runtime is rebuilt: a hidden window and an
  // off-screen renderer, or a window on its display again.
  bool setFocusedOutputNoScreen(bool on) {
    normalizeProject(project_);
    if (project_.outputs.empty()) return false;
    const int outputIndex = std::clamp(project_.focusedOutputIndex, 0, static_cast<int>(project_.outputs.size()) - 1);
    OutputTarget& output = project_.outputs[static_cast<std::size_t>(outputIndex)];
    if (output.noScreen == on) return true;
    output.noScreen = on;
    if (OutputRuntime* rt = runtimeForOutput(outputIndex)) rt->noScreenDueNs = 0;
    if (!recreateOutputRuntime(outputIndex)) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, on ? "no screen failed" : "screen failed");
      triggerToast(on ? "no screen: failed" : "screen: failed", ToastKind::Warning, kToastReadableMs);
      return false;
    }
    triggerToast(on ? deckboy::core::i18n::format("{1}: no screen -- feeds only, at {2}",
                                   {outputLabel(outputIndex), formatRefreshRateLabel(noScreenRateHz(outputIndex))})
                    : deckboy::core::i18n::format("{1}: on its screen again", {outputLabel(outputIndex)}));
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  // A NO SCREEN output's own raster and rate (w/h <= 0 keep the size; hz < 0
  // keeps the rate, 0 = the show's or 60). Resized in place: the compositor
  // and the hidden window follow outputRequestedRenderSize.
  bool setFocusedNoScreenFormat(int width, int height, double hz) {
    normalizeProject(project_);
    if (project_.outputs.empty()) return false;
    const int outputIndex = std::clamp(project_.focusedOutputIndex, 0, static_cast<int>(project_.outputs.size()) - 1);
    OutputTarget& output = project_.outputs[static_cast<std::size_t>(outputIndex)];
    if (width > 0 && height > 0) {
      output.noScreenWidth = std::clamp(width, 16, 8192);
      output.noScreenHeight = std::clamp(height, 16, 8192);
    }
    if (hz >= 0.0) output.noScreenRateHz = hz > 1.0 ? std::clamp(hz, 1.0, 240.0) : 0.0;
    if (OutputRuntime* rt = runtimeForOutput(outputIndex)) rt->noScreenDueNs = 0;
    if (output.noScreen) applyOutputDisplaySelection(outputIndex);
    triggerToast(deckboy::core::i18n::format("{1}: {2}x{3} at {4}",
                                             {outputLabel(outputIndex), std::to_string(output.noScreenWidth),
                                              std::to_string(output.noScreenHeight),
                                              formatRefreshRateLabel(noScreenRateHz(output))}));
    markProjectDirty();
    return true;
  }

  bool setOutputDisplayIndex(int index) {
    int displayCount = deckboyGetNumVideoDisplays();
    if (displayCount <= 0 || index < 0 || index >= displayCount) {
      return false;
    }
    // A display chosen is a screen wanted: NO SCREEN goes off first.
    if (focusedOutput().noScreen && !setFocusedOutputNoScreen(false)) return false;
    OutputTarget& output = focusedOutputMutable();
    output.displayIndex = index;
    recordOutputDisplayName(output);
    // The video size stays as chosen (see setFocusedOutputEnabled).
    Uint64 now = SDL_GetTicks();
    bool queuedRuntimeRebuild = false;
    if (output.enabled && normalizeOutputType(output.outputType) == "window") {
      queuedRuntimeRebuild = queueOutputDisplayRuntimeRebuild(project_.focusedOutputIndex, now);
      if (!queuedRuntimeRebuild) {
        setOutputHealthState(project_.focusedOutputIndex, OutputHealthState::Error, "display switch failed");
        triggerToast("display switch failed");
        return false;
      }
    } else {
      applyOutputDisplaySelection(project_.focusedOutputIndex, true, true);
    }
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      if (primaryOutputIndexForDeck(deckIndex) && *primaryOutputIndexForDeck(deckIndex) == project_.focusedOutputIndex) {
        restartLiveBrowserCueIfNeeded(deckIndex);
      }
    }
    triggerToast("display: " + currentDisplayLabel() + "  "
      + outputRequestedResolutionLabel(project_.focusedOutputIndex));
    warnIfOutputMirrorsControl(project_.focusedOutputIndex);
    markProjectDirty();
    return true;
  }

  // One fingerprint per display: identity plus desktop placement. A monitor
  // that is unplugged and re-plugged, re-arranged, or switched to another
  // resolution all change this string, which is what the topology scan
  // compares against — SDL display indices alone are not stable enough.
  std::vector<std::string> currentDisplaySignatureEntries() const {
    int displayCount = deckboyGetNumVideoDisplays();
    std::vector<std::string> entries;
    entries.reserve(static_cast<std::size_t>(std::max(0, displayCount)));
    for (int index = 0; index < displayCount; ++index) {
      const char* name = deckboyGetDisplayName(index);
      SDL_Rect bounds {};
      std::string entry = name && *name ? name : ("display " + std::to_string(index + 1));
      entry += '@';
      if (deckboyGetDisplayBounds(index, &bounds)) {
        entry += std::to_string(bounds.x) + ',' + std::to_string(bounds.y) + ','
               + std::to_string(bounds.w) + ',' + std::to_string(bounds.h);
      } else {
        entry += "?";
      }
      entries.push_back(std::move(entry));
    }
    return entries;
  }

  // ── Mirrored vs extended ──────────────────────────────────────────────
  // SDL sees desktops, not screens: two mirrored screens are ONE display, and
  // the one SDL does not name simply vanishes from the list. These ask the OS
  // what is really behind each display, so the operator is told "mirrored"
  // instead of "disconnected", and is warned when the program feed lands on
  // the screen they are working on.
  const deckboy::platform::DisplayMirrorInfo* displayMirrorInfo(int displayIndex) const {
    int displayCount = deckboyGetNumVideoDisplays();
    if (displayIndex < 0 || displayIndex >= displayCount) {
      return nullptr;
    }
    if (static_cast<int>(displayMirrorInfo_.size()) != displayCount) {
      displayMirrorInfo_.assign(static_cast<std::size_t>(displayCount), {});
      for (int index = 0; index < displayCount; ++index) {
        SDL_Rect bounds {};
        if (deckboyGetDisplayBounds(index, &bounds)) {
          displayMirrorInfo_[static_cast<std::size_t>(index)] =
            deckboy::platform::queryDisplayMirrorInfo(bounds.x, bounds.y, bounds.w, bounds.h,
                                                      deckboyGetDisplayName(index));
        }
      }
    }
    return &displayMirrorInfo_[static_cast<std::size_t>(displayIndex)];
  }

  bool displayIsMirrored(int displayIndex) const {
    const auto* info = displayMirrorInfo(displayIndex);
    return info && info->known && info->panelCount > 1;
  }

  // "mirrored with DELL U2720Q", "extended", or "" when the OS cannot say
  // (Wayland). Short enough for a picker row.
  std::string displayArrangementLabel(int displayIndex) const {
    const auto* info = displayMirrorInfo(displayIndex);
    if (!info || !info->known) {
      return {};
    }
    if (info->panelCount <= 1) {
      return "extended";
    }
    std::string label = "mirrored with ";
    for (std::size_t i = 0; i < info->otherPanels.size(); ++i) {
      label += (i ? ", " : "") + info->otherPanels[i];
    }
    return label;
  }

  // The SDL display a vanished panel is now mirroring, or -1 if it really is
  // gone. Matched by name, the same identity outputs are pinned by.
  int displayHostingMirroredPanel(const std::string& panelName) const {
    if (panelName.empty()) {
      return -1;
    }
    int displayCount = deckboyGetNumVideoDisplays();
    for (int index = 0; index < displayCount; ++index) {
      const auto* info = displayMirrorInfo(index);
      if (info && std::find(info->otherPanels.begin(), info->otherPanels.end(), panelName) !=
                    info->otherPanels.end()) {
        return index;
      }
    }
    return -1;
  }

  // A fullscreen output on a mirrored display that also carries the control
  // window covers the operator's own screen. Allowed (a one-screen rig does it
  // on purpose) but never silent.
  void warnIfOutputMirrorsControl(int outputIndex) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size()) ||
        !controlWindow_) {
      return;
    }
    int displayIndex = outputDisplayIndex(outputIndex);
    if (!displayIsMirrored(displayIndex) ||
        deckboyGetWindowDisplayIndex(controlWindow_) != displayIndex) {
      return;
    }
    triggerToast("output " + std::to_string(outputIndex + 1) + " is on a MIRRORED display ("
                 + displayArrangementLabel(displayIndex)
                 + ") - it covers the control screen. Set displays to Extend.",
                 ToastKind::Warning, kToastReadableMs);
  }

  static std::string displayEntryName(const std::string& entry) {
    std::size_t at = entry.rfind('@');
    return at == std::string::npos ? entry : entry.substr(0, at);
  }

  void refreshDisplayTopology(bool withToast = false, bool forceRehome = false) {
    int displayCount = deckboyGetNumVideoDisplays();
    if (displayCount <= 0) {
      // Zero displays is a transient state (RDP handoff, driver reset).
      // Don't mutate persisted display targets over it — when displays
      // return, name matching restores the intended routing. The old
      // fingerprints are deliberately kept so the return scan still sees a
      // difference and re-homes the outputs.
      if (withToast) {
        triggerToast("display scan: no displays reported");
      }
      return;
    }

    std::vector<std::string> previousEntries = displaySignatureEntries_;
    std::vector<std::string> entries = currentDisplaySignatureEntries();
    bool firstScan = previousEntries.empty();
    displaySignatureEntries_ = entries;
    displayMirrorInfo_.clear();
    observedDisplayCount_ = displayCount;

    // Re-home only the outputs whose target display actually changed: either
    // name matching moved them to a different index, or the display sitting
    // at their index is not the one that was there before. A topology event
    // must never churn an unaffected output through a fullscreen
    // exit/re-enter (v0.76.19 regression: focus-stealing recovery fight).
    bool changed = false;
    std::vector<int> affected;
    for (int outputIndex = 0; outputIndex < static_cast<int>(project_.outputs.size()); ++outputIndex) {
      OutputTarget& output = project_.outputs[outputIndex];
      int previousIndex = output.displayIndex;
      int resolved = resolveOutputDisplayIndex(output, displayCount);
      if (previousIndex != resolved) {
        output.displayIndex = resolved;
        changed = true;
      }
      if (firstScan && !forceRehome) {
        continue;
      }
      if (forceRehome) {
        affected.push_back(outputIndex);
        continue;
      }
      bool displayMoved = previousIndex != resolved;
      bool panelSwapped =
        previousIndex < 0 || previousIndex >= static_cast<int>(previousEntries.size()) ||
        resolved < 0 || resolved >= static_cast<int>(entries.size()) ||
        previousEntries[static_cast<std::size_t>(previousIndex)] !=
          entries[static_cast<std::size_t>(resolved)];
      if (displayMoved || panelSwapped) {
        affected.push_back(outputIndex);
      }
    }
    if (changed) {
      markProjectDirty();
    }

    // An explicit hot-plug is the one moment a stable fullscreen output SHOULD
    // be moved: the per-tick recovery path deliberately ignores `wrongDisplay`
    // while fullscreen (SDL's reported display disagrees on mixed-DPI setups),
    // so without this a monitor connected mid-show never picks up its output.
    // This is one-shot per real topology change, not a poll.
    for (int outputIndex : affected) {
      OutputTarget& output = project_.outputs[outputIndex];
      if (!output.enabled || normalizeOutputType(output.outputType) != "window") {
        continue;
      }
      OutputRuntime* runtime = runtimeForOutput(outputIndex);
      if (!runtime || !runtime->outputWindow || runtime->recoveryPausedByEscape) {
        continue;
      }
      bool fullscreen = (SDL_GetWindowFlags(runtime->outputWindow) & SDL_WINDOW_FULLSCREEN) != 0;
      bool wantsFullscreen = fullscreen || runtime->fullscreenIntended;

      // The panel this output is pinned to is gone. Park it windowed rather
      // than re-homing the program feed onto a monitor the operator is
      // working on. fullscreenIntended survives, so the return trip is
      // automatic.
      if (!output.displayName.empty() &&
          std::none_of(entries.begin(), entries.end(), [&](const std::string& entry) {
            return displayEntryName(entry) == output.displayName;
          })) {
        runtime->awaitingDisplayReturn = true;
        if (fullscreen) {
          SDL_SetWindowFullscreen(runtime->outputWindow, false);
        }
        SDL_HideWindow(runtime->outputWindow);
        // Mirroring removes a screen from SDL's list exactly as unplugging
        // does. Say which one happened: the fix is a display setting, not a
        // cable.
        int mirrorHost = displayHostingMirroredPanel(output.displayName);
        if (mirrorHost >= 0) {
          const char* hostName = deckboyGetDisplayName(mirrorHost);
          std::string host = hostName && *hostName ? hostName : ("display " + std::to_string(mirrorHost + 1));
          setOutputHealthState(outputIndex, OutputHealthState::Error,
                               "display mirrored: " + output.displayName + " is mirroring " + host);
          triggerToast("output " + std::to_string(outputIndex + 1) + " parked - "
                       + output.displayName + " is MIRRORING " + host + ". Set displays to Extend.",
                       ToastKind::Warning, kToastReadableMs);
        } else {
          setOutputHealthState(outputIndex, OutputHealthState::Error,
                               "display missing: " + output.displayName);
          triggerToast("output " + std::to_string(outputIndex + 1) + " parked - "
                       + output.displayName + " disconnected");
        }
        continue;
      }
      if (runtime->awaitingDisplayReturn) {
        runtime->awaitingDisplayReturn = false;
        triggerToast("output " + std::to_string(outputIndex + 1) + " restored - "
                     + output.displayName + " reconnected");
      }

      // Clear the strike backoff: those strikes were counted against the old
      // topology, and a genuine hot-plug deserves a fresh attempt.
      runtime->recoveryStrikeWindowStartMs = 0;
      runtime->recoveryStrikeCount = 0;
      runtime->suppressRecoveryUntilMs = 0;
      bool controlHadFocus = controlWindow_ && SDL_GetKeyboardFocus() == controlWindow_;
      applyOutputDisplaySelection(outputIndex, true, wantsFullscreen);
      if (controlHadFocus) {
        SDL_RaiseWindow(controlWindow_);
      }
      warnIfOutputMirrorsControl(outputIndex);
    }

    // Heal everything else via the recovery path, which honors
    // recoveryPausedByEscape and fullscreenIntended.
    for (int outputIndex = 0; outputIndex < static_cast<int>(project_.outputs.size()); ++outputIndex) {
      if (std::find(affected.begin(), affected.end(), outputIndex) != affected.end()) {
        continue;  // already re-homed above; a second pass would fight it
      }
      recoverWindowOutputIfNeeded(outputIndex, false);
    }
    for (int deckIndex = 0; deckIndex < static_cast<int>(project_.decks.size()); ++deckIndex) {
      restartLiveBrowserCueIfNeeded(deckIndex);
    }
    if (withToast) {
      triggerToast(describeDisplayTopologyChange(previousEntries, entries, affected));
      playUiSound(UiSoundEffect::Toggle);
    }
  }

  // Operator-facing summary of what just happened to the desktop, so the
  // toast says "display connected: DELL U2720Q" instead of a bare count.
  std::string describeDisplayTopologyChange(const std::vector<std::string>& previousEntries,
                                            const std::vector<std::string>& entries,
                                            const std::vector<int>& affected) const {
    std::vector<std::string> previousNames;
    std::vector<std::string> currentNames;
    for (const auto& entry : previousEntries) previousNames.push_back(displayEntryName(entry));
    for (const auto& entry : entries) currentNames.push_back(displayEntryName(entry));

    auto missingFrom = [](const std::vector<std::string>& from,
                          const std::vector<std::string>& against) {
      std::vector<std::string> names = against;
      std::vector<std::string> result;
      for (const auto& name : from) {
        auto it = std::find(names.begin(), names.end(), name);
        if (it == names.end()) {
          result.push_back(name);
        } else {
          names.erase(it);  // consume, so duplicate panel names pair off
        }
      }
      return result;
    };
    std::vector<std::string> added = missingFrom(currentNames, previousNames);
    std::vector<std::string> removed = missingFrom(previousNames, currentNames);

    std::string summary;
    if (!added.empty()) {
      summary = "display connected: " + added.front();
      if (added.size() > 1) summary += " +" + std::to_string(added.size() - 1);
    } else if (!removed.empty()) {
      summary = "display disconnected: " + removed.front();
      if (removed.size() > 1) summary += " +" + std::to_string(removed.size() - 1);
    } else if (previousNames != currentNames || previousEntries != entries) {
      summary = "displays rearranged";
    } else {
      summary = "display scan";
    }
    summary += " (" + std::to_string(static_cast<int>(entries.size())) + " total)";
    if (!affected.empty()) {
      summary += " - " + std::to_string(static_cast<int>(affected.size()))
               + (affected.size() == 1 ? " output re-homed" : " outputs re-homed");
    }
    return summary;
  }

  bool setAudioOutputDevice(const std::string& deviceName) {
    if (!reopenDeckAudioOutput(project_.focusedDeckIndex, deviceName)) {
      triggerToast("audio switch failed", ToastKind::Warning, kToastReadableMs);
      return false;
    }
    triggerToast("audio: " + currentAudioOutputLabel());
    playUiSound(UiSoundEffect::Toggle);
    markProjectDirty();
    return true;
  }

  bool recoverWindowOutputIfNeeded(int outputIndex, bool withToast = false) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return false;
    }
    OutputTarget& output = project_.outputs[outputIndex];
    // NO SCREEN has no window to recover: nothing to show, raise or fullscreen.
    if (!output.enabled || normalizeOutputType(output.outputType) != "window" || output.noScreen) {
      return false;
    }
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputWindow) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "output window unavailable");
      return false;
    }
    if (runtime->recoveryPausedByEscape) {
      setOutputHealthState(outputIndex, OutputHealthState::Armed, "escaped to windowed");
      return false;
    }
    if (runtime->awaitingDisplayReturn) {
      // Pinned display is unplugged. Don't re-assert fullscreen anywhere —
      // the topology scan un-parks this output when the panel comes back.
      setOutputHealthState(outputIndex, OutputHealthState::Error,
                           "display missing: " + output.displayName);
      return false;
    }
    Uint64 now = SDL_GetTicks();
    if (runtime->pendingDisplayRuntimeRebuild ||
        runtime->pendingDisplayMoveFullscreen ||
        now < runtime->suppressRecoveryUntilMs) {
      return false;
    }

    SDL_WindowFlags flags = SDL_GetWindowFlags(runtime->outputWindow);
    bool fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
    bool hidden = (flags & SDL_WINDOW_HIDDEN) != 0;
    bool minimized = (flags & SDL_WINDOW_MINIMIZED) != 0;

    int displayCount = deckboyGetNumVideoDisplays();
    int targetDisplay = displayCount > 0
      ? std::clamp(output.displayIndex, 0, displayCount - 1)
      : 0;
    int windowDisplay = deckboyGetWindowDisplayIndex(runtime->outputWindow);
    // SDL can report -1 transiently during fullscreen transitions.
    // Treat unknown index as non-actionable to avoid recovery loops.
    // Deliberately NOT checked while fullscreen: SDL's reported display for a
    // fullscreen window can persistently disagree with the target on
    // mixed-DPI multi-monitor setups, and acting on it here produced an
    // exit/move/re-enter/raise fight every recovery tick (v0.76.19
    // regression: focus-stealing churn, "trying to take over the wrong
    // screen"). A stable fullscreen window is left alone; wrong placement is
    // for the operator to correct via an explicit display pick.
    bool wrongDisplay = false;
    if (displayCount > 0 && !fullscreen && windowDisplay >= 0) {
      wrongDisplay = windowDisplay != targetDisplay;
    }

    // Re-assert fullscreen whenever the user intended it and the WM dropped it.
    // fullscreenIntended is set on explicit toggle-on and cleared on toggle-off/escape.
    bool needsFullscreenRecovery = (!fullscreen) && runtime->fullscreenIntended;
    bool needsRecovery = hidden || minimized || wrongDisplay || needsFullscreenRecovery;
    if (!needsRecovery) {
      return false;
    }
    if (runtime->lastRecoveryAttemptMs > 0 &&
        (now - runtime->lastRecoveryAttemptMs) < 1200) {
      return false;
    }
    // Strike backoff: a healthy output needs recovery rarely. If we're here
    // repeatedly in a short window, recovery itself is the problem (each
    // pass raises the output window, stealing keyboard focus from the
    // control window) — stop fighting and tell the operator.
    std::string recoverReason = hidden ? "window hidden"
      : (minimized ? "window minimized"
      : (wrongDisplay ? "wrong display"
      : "fullscreen dropped"));
    constexpr int kMaxRecoveryStrikes = 3;
    constexpr Uint64 kRecoveryStrikeWindowMs = 15000;
    if (runtime->recoveryStrikeWindowStartMs == 0 ||
        now - runtime->recoveryStrikeWindowStartMs > kRecoveryStrikeWindowMs) {
      runtime->recoveryStrikeWindowStartMs = now;
      runtime->recoveryStrikeCount = 0;
    }
    if (++runtime->recoveryStrikeCount > kMaxRecoveryStrikes) {
      runtime->suppressRecoveryUntilMs = now + 30000;
      runtime->recoveryStrikeWindowStartMs = 0;
      runtime->recoveryStrikeCount = 0;
      // Name the trigger — "unstable" alone hides what keeps firing.
      setOutputHealthState(outputIndex, OutputHealthState::Error,
                           "output unstable (" + recoverReason + ") - recovery paused 30s");
      triggerToast("output " + std::to_string(outputIndex + 1)
                   + " unstable (" + recoverReason + "): recovery paused 30s");
      return false;
    }
    runtime->lastRecoveryAttemptMs = now;
    setOutputHealthState(outputIndex, OutputHealthState::Recovering, recoverReason);

    // Raising the output window moves keyboard focus to it, where all keys
    // except Esc are ignored by design — restore focus to the control window
    // afterwards if the operator was working there ("typing becomes
    // difficult" regression).
    bool controlHadFocus = controlWindow_ && SDL_GetKeyboardFocus() == controlWindow_;
    applyOutputDisplaySelection(outputIndex, wrongDisplay);
    showOutputWindow(runtime->outputWindow);
    SDL_RaiseWindow(runtime->outputWindow);
    bool fullscreenOk = enableOutputFullscreen(outputIndex, false);
    if (controlHadFocus) {
      SDL_RaiseWindow(controlWindow_);
    }
    if (!fullscreenOk) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "fullscreen unavailable");
      if (withToast) {
        triggerToast("output recover failed: fullscreen unavailable");
      }
      return false;
    }
    setOutputHealthState(outputIndex, OutputHealthState::Live);
    if (withToast) {
      std::string displayLabel = "display " + std::to_string(targetDisplay + 1);
      if (displayCount > 0) {
        const char* displayName = deckboyGetDisplayName(targetDisplay);
        if (displayName && *displayName) {
          displayLabel = displayName;
        }
      }
      triggerToast("output recovered: " + outputLabel(outputIndex) + " -> " + displayLabel);
    }
    return true;
  }

  std::string currentDisplayLabel() const {
    const char* name = deckboyGetDisplayName(outputDisplayIndex(project_.focusedOutputIndex));
    if (name && *name) {
      return name;
    }
    return "display " + std::to_string(outputDisplayIndex(project_.focusedOutputIndex) + 1);
  }

  bool cueIsOverlayOnly(const Cue& cue) const {
    return cue.kind == CueKind::LowerThird || cue.kind == CueKind::Pip;
  }

  bool cueIndexMatchesOverlayRole(const Deck& deck, int cueIndex, bool overlayOnly) const {
    // A cue in a FOLDED group is not drawn or clicked in the list.
    return cueIndex >= 0 &&
           cueIndex < static_cast<int>(deck.cues.size()) &&
           !cueHiddenInFoldedGroup(deck.cues[static_cast<std::size_t>(cueIndex)]) &&
           cueIsOverlayOnly(deck.cues[cueIndex]) == overlayOnly;
  }

  // ...and one that can be STEPPED TO. A separator is a row in the list (the
  // drawing and the clicks use the predicate above) that nothing steps to:
  // first / last / adjacent -- and so GO, NEXT/PREV, auto-next, continues
  // and SKIP -- go over it.
  bool cueIndexSteppableInOverlayRole(const Deck& deck, int cueIndex, bool overlayOnly) const {
    // ...nor a cue IN a group: GO steps the group, which plays its cues.
    return cueIndexMatchesOverlayRole(deck, cueIndex, overlayOnly) &&
           !cueIsSeparator(deck.cues[static_cast<std::size_t>(cueIndex)]) &&
           deck.cues[static_cast<std::size_t>(cueIndex)].groupId.empty();
  }

  std::vector<int> cueIndicesForOverlayRole(const Deck& deck, bool overlayOnly) const {
    std::vector<int> indices;
    indices.reserve(deck.cues.size());
    for (int cueIndex = 0; cueIndex < static_cast<int>(deck.cues.size()); ++cueIndex) {
      if (cueIndexMatchesOverlayRole(deck, cueIndex, overlayOnly)) {
        indices.push_back(cueIndex);
      }
    }
    return indices;
  }

  int firstCueIndexForOverlayRole(const Deck& deck, bool overlayOnly) const {
    for (int cueIndex = 0; cueIndex < static_cast<int>(deck.cues.size()); ++cueIndex) {
      if (cueIndexSteppableInOverlayRole(deck, cueIndex, overlayOnly)) {
        return cueIndex;
      }
    }
    return -1;
  }

  int lastCueIndexForOverlayRole(const Deck& deck, bool overlayOnly) const {
    for (int cueIndex = static_cast<int>(deck.cues.size()) - 1; cueIndex >= 0; --cueIndex) {
      if (cueIndexSteppableInOverlayRole(deck, cueIndex, overlayOnly)) {
        return cueIndex;
      }
    }
    return -1;
  }

  int adjacentCueIndexForOverlayRole(const Deck& deck, int currentIndex, int direction,
                                     bool overlayOnly, bool wrap = false) const {
    if (deck.cues.empty() || direction == 0) {
      return -1;
    }
    if (currentIndex < 0 || currentIndex >= static_cast<int>(deck.cues.size())) {
      return direction > 0
        ? firstCueIndexForOverlayRole(deck, overlayOnly)
        : lastCueIndexForOverlayRole(deck, overlayOnly);
    }

    if (direction > 0) {
      for (int cueIndex = currentIndex + 1; cueIndex < static_cast<int>(deck.cues.size()); ++cueIndex) {
        if (cueIndexSteppableInOverlayRole(deck, cueIndex, overlayOnly)) {
          return cueIndex;
        }
      }
      if (wrap) {
        for (int cueIndex = 0; cueIndex < currentIndex; ++cueIndex) {
          if (cueIndexSteppableInOverlayRole(deck, cueIndex, overlayOnly)) {
            return cueIndex;
          }
        }
      }
    } else {
      for (int cueIndex = currentIndex - 1; cueIndex >= 0; --cueIndex) {
        if (cueIndexSteppableInOverlayRole(deck, cueIndex, overlayOnly)) {
          return cueIndex;
        }
      }
      if (wrap) {
        for (int cueIndex = static_cast<int>(deck.cues.size()) - 1; cueIndex > currentIndex; --cueIndex) {
          if (cueIndexSteppableInOverlayRole(deck, cueIndex, overlayOnly)) {
            return cueIndex;
          }
        }
      }
    }
    return -1;
  }

  int nextCueIndexForDeck(int deckIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return -1;
    }
    const Deck& deck = project_.decks[deckIndex];
    int cueCount = static_cast<int>(deck.cues.size());
    if (cueCount <= 0) {
      return -1;
    }
    // A separator selected: the next is the first real cue after it.
    if (deck.selectedIndex >= 0 && deck.selectedIndex < cueCount &&
        cueIsSeparator(deck.cues[deck.selectedIndex])) {
      return adjacentCueIndexForOverlayRole(deck, deck.selectedIndex, 1, false, deck.playlistLoop);
    }
    if (deck.selectedIndex >= 0 &&
        deck.selectedIndex < cueCount &&
        deck.selectedIndex != deck.activeIndex &&
        !cueIsOverlayOnly(deck.cues[deck.selectedIndex])) {
      return deck.selectedIndex;
    }
    // From the last cue taken on any output (runningOrderIndex: a lane's).
    if (const int from = runningOrderIndex(deck);
        from >= 0 && from < cueCount && !cueIsOverlayOnly(deck.cues[static_cast<std::size_t>(from)])) {
      int nextPlayable = adjacentCueIndexForOverlayRole(deck, from, 1, false, deck.playlistLoop);
      if (nextPlayable >= 0) {
        return nextPlayable;
      }
    }
    if (deck.selectedIndex >= 0 &&
        deck.selectedIndex < cueCount &&
        !cueIsOverlayOnly(deck.cues[deck.selectedIndex])) {
      return deck.selectedIndex;
    }
    return firstCueIndexForOverlayRole(deck, false);
  }

  void stopBrowserCue(int deckIndex) {
    DeckRuntime* runtime = runtimeForDeck(deckIndex);
    if (!runtime) {
      return;
    }
    // Stop x11grab capture in the media engine
    if (runtime->mediaEngine && runtime->mediaEngine->isBrowserCapturing()) {
      runtime->mediaEngine->stopBrowserCapture();
    }
    if (runtime->browserRenderer) {
      runtime->browserRenderer->stop();
      runtime->browserRenderer.reset();
    }
    runtime->browserCueLive = false;
    runtime->browserScrollbarNextMs = 0;
    runtime->browserScrollbarUntilMs = 0;
  }

  void stopBrowserCue() {
    stopBrowserCue(project_.focusedDeckIndex);
  }
  bool startBrowserCue(int deckIndex, const Cue& cue) {
    DeckRuntime* runtime = runtimeForDeck(deckIndex);
    if (!runtime) {
      return false;
    }
    std::string browserUrl = normalizeBrowserUrl(cue.path);
    stopBrowserCue(deckIndex);

    auto [targetW, targetH] = outputRenderSizeForDeck(deckIndex);
    int w = cue.width > 0 ? cue.width : targetW;
    int h = cue.height > 0 ? cue.height : targetH;
    bool legacyRaster = cue.width == kOutputWidth && cue.height == kOutputHeight;
    if (legacyRaster && (targetW != kOutputWidth || targetH != kOutputHeight)) {
      w = targetW;
      h = targetH;
    }
    runtime->browserRenderer = std::make_unique<deckboy::platform::browser::BrowserRenderer>();
    if (!runtime->browserRenderer->start(browserUrl, w, h)) {
      std::string lastError = runtime->browserRenderer->lastError();
      if (!lastError.empty()) {
        triggerToast("browser: " + lastError,
                     ToastKind::Warning, kToastReadableMs);
      }
      return false;
    }
    triggerToast("browser loading…");
    return true;
  }

  bool startBrowserCue(const Cue& cue) {
    return startBrowserCue(project_.focusedDeckIndex, cue);
  }

  // Called from App::update() to advance the phased browser startup.
  void tickBrowserStartup(int deckIndex) {
    DeckRuntime* runtime = runtimeForDeck(deckIndex);
    if (!runtime || !runtime->browserRenderer) {
      return;
    }

    std::string prevError = runtime->browserRenderer->lastError();
    runtime->browserRenderer->tick();

    // SCROLLBARS OFF, REPEATEDLY, FOR THE FIRST FEW SECONDS.
    //
    // A page can restyle itself whenever it likes -- a framework mounting,
    // fonts landing, a consent banner unlocking the body's overflow -- so one
    // injection at load is not enough: the bar comes back a moment later,
    // which is exactly how it was reported ("the raster opened with a scroll
    // bar"). Re-applied on a slow cadence while the page settles, then left
    // alone; the rule is !important and idempotent, so this is cheap.
    if (!project_.browserScrollbars && runtime->browserRenderer->isRunning()) {
      const Uint64 now = SDL_GetTicks();
      if (runtime->browserScrollbarNextMs == 0) {
        runtime->browserScrollbarNextMs = now;
        runtime->browserScrollbarUntilMs = now + 8000;
      }
      if (now >= runtime->browserScrollbarNextMs && now <= runtime->browserScrollbarUntilMs) {
        runtime->browserRenderer->setScrollbarsVisible(false);
        runtime->browserScrollbarNextMs = now + 700;
      }
    }
    std::string nowError = runtime->browserRenderer->lastError();
    if (!nowError.empty()) {
      if (prevError.empty()) {
        triggerToast("browser: " + nowError,
                     ToastKind::Warning, kToastReadableMs);
      }
      return;
    }

    MediaEngine* eng = runtime->mediaEngine.get();

    std::string captureSourceRef;
    int captureW = 0;
    int captureH = 0;
    if (!runtime->browserRenderer->consumeCaptureRequest(captureSourceRef, captureW, captureH)) {
      // Direct frame path (WebView2 offscreen rendering)
      deckboy::platform::browser::BrowserFrame frame;
      if (runtime->browserRenderer->grabFrame(frame) && frame.width > 0 && eng) {
        if (!runtime->browserCueLive) {
          const Deck& deck = project_.decks[deckIndex];
          double transSecs = deck.transitionSeconds;
          TransitionStyle transStyle = parseTransitionStyleToken(deck.transitionStyle);
          if (deck.activeIndex >= 0 && deck.activeIndex < (int)deck.cues.size()) {
            const Cue& ac = deck.cues[deck.activeIndex];
            if (ac.cueTransitionSeconds >= 0.0) transSecs = ac.cueTransitionSeconds;
            if (!ac.cueTransitionStyle.empty()) transStyle = parseTransitionStyleToken(ac.cueTransitionStyle);
          }
          eng->startBrowserFrameMode(frame.width, frame.height, transSecs, transStyle);
          runtime->browserCueLive = true;
          runtime->browserRenderer->markCaptureStarted();
          triggerToast("browser live");
        }
        eng->pushBrowserFrame(frame.rgba.data(), frame.width, frame.height);
      }
      runtime->browserCueLive = runtime->browserCueLive || runtime->browserRenderer->isLive();
      return;
    }

    if (!eng) {
      runtime->browserRenderer->markCaptureFailed("media engine unavailable");
      return;
    }

    const Deck& deck = project_.decks[deckIndex];
    double transSecs = deck.transitionSeconds;
    TransitionStyle transStyle = parseTransitionStyleToken(deck.transitionStyle);
    if (deck.activeIndex >= 0 && deck.activeIndex < static_cast<int>(deck.cues.size())) {
      const Cue& ac = deck.cues[deck.activeIndex];
      if (ac.cueTransitionSeconds >= 0.0) transSecs = ac.cueTransitionSeconds;
      if (!ac.cueTransitionStyle.empty()) transStyle = parseTransitionStyleToken(ac.cueTransitionStyle);
    }

    bool captureStarted = eng->startBrowserCapture(
      captureSourceRef,
      captureW,
      captureH,
      deck.activeIndex >= 0 ? deck.cues[deck.activeIndex].fadeInSeconds : 0.0,
      deck.activeIndex >= 0 ? deck.cues[deck.activeIndex].fadeOutSeconds : 0.0,
      transSecs,
      transStyle
    );
    if (!captureStarted) {
      runtime->browserRenderer->markCaptureFailed("capture start failed");
      triggerToast("browser capture failed");
      return;
    }
    runtime->browserRenderer->markCaptureStarted();
    runtime->browserCueLive = true;
    triggerToast("browser live");
  }
