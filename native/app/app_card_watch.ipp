// ============================================================================
// app_card_watch.ipp — the graphics card resets, or never answers.
//
// Included inside class App in main.cpp. Three things can happen to a card
// while a show runs, and each has its own way back:
//
//   1. A CLIP'S DECODER HANGS in the driver. Nothing here waits for it: every
//      decoder has a thread and a card connection of its own
//      (libav_decoder.cpp), so the desk and the outputs never notice. The clip
//      starts again on a new one (handleDecodeStall). This file only says so,
//      and ends the process properly at quit if a call never came back.
//   2. WINDOWS RESETS THE CARD (a "display driver stopped responding", a
//      driver update, a laptop changing cards). Every device in the process is
//      dead at once and says so. serviceCardReset() waits for the card to come
//      back, without stopping the main loop, then makes the desk, the outputs
//      and the clips' decoders again; the clips go on where they are by then.
//   3. THE DRAWING ITSELF HANGS and Windows does not reset the card. The thread
//      that would deal with it is the one that hangs, so another one watches it
//      (platform/draw_watch.hpp) and starts Deckboy again at its place:
//      the same show, the cues that were on, where they would be by then.
// ============================================================================

  // ── 1. The decoders ───────────────────────────────────────────────────────

#if DECKBOY_INPROC_DECODE
  int decodersStuckSaid_ = 0;

  void serviceStuckDecoders() {
    const int stuck = deckboy::libav::stuckDecoders();
    if (stuck <= decodersStuckSaid_) {
      decodersStuckSaid_ = stuck;   // one came back after all
      return;
    }
    decodersStuckSaid_ = stuck;
    const bool full = stuck >= deckboy::libav::mostStuckDecoders();
    renderDiagnosticLog("graphics driver: " + std::to_string(stuck) + " decoder call" + (stuck == 1 ? "" : "s") +
                        " never came back" + (full ? "; clips decode without the card from here on" : ""));
    showLog("DRIVER-HANG", std::to_string(stuck) + " decoder call" + (stuck == 1 ? "" : "s") + " in the graphics driver" +
                             (full ? "; clips decode without the card until Deckboy is started again" : ""));
    if (full) {
      triggerToast("The graphics driver keeps hanging. Clips play without the graphics card now.",
                   ToastKind::Warning, kToastReadableMs);
    }
  }
#else
  void serviceStuckDecoders() {}
#endif

  // ── 2. The card was reset ─────────────────────────────────────────────────

  Uint64 cardLostMs_ = 0;               // when it was noticed; 0: the card is fine
  std::future<bool> cardBack_;          // is it back yet? asked off the main loop
  int cardResets_ = 0;

  // Every device the drawing has, asked. A property and a flag each: about a
  // microsecond for a whole show.
  bool anyRendererLost() {
    if (rendererLost(controlRenderer_) || rendererLost(monitorsRenderer_) || rendererLost(screensRenderer_) ||
        rendererLost(spareStreamRenderer_)) return true;
    for (const DeckRuntime& runtime : deckRuntimes_) if (rendererLost(runtime.outputRenderer)) return true;
    for (const OutputRuntime& runtime : outputRuntimes_) if (rendererLost(runtime.outputRenderer)) return true;
    return false;
  }
  static bool rendererLost(SDL_Renderer* renderer) {
#ifdef _WIN32
    return renderer && deckboy::platform::graphicsDeviceLost(SDL_GetPointerProperty(
      SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, nullptr));
#else
    (void) renderer;
    return false;
#endif
  }

  // SDL found out for itself, in a present, and has made its renderer a new
  // device; what was in its textures is gone either way (processEvents).
  void noteCardLost(const char* how) {
    if (cardLostMs_ != 0) return;
    cardLostMs_ = std::max<Uint64>(1, SDL_GetTicks());
    ++cardResets_;
    renderDiagnosticLog(std::string("graphics card: reset by Windows or its driver (") + how + ")");
    showLog("CARD-RESET", how);
  }

  // DECKBOY_TEST_CARD_RESET="seconds[,seconds...]": pretend, at those times.
  bool cardResetForTest() {
    static std::vector<double> times = [] {
      std::vector<double> out;
      if (const char* spec = std::getenv("DECKBOY_TEST_CARD_RESET")) {
        std::istringstream in(spec);
        std::string one;
        while (std::getline(in, one, ',')) out.push_back(deckboy::core::utils::finiteAtofD(one.c_str()));
      }
      return out;
    }();
    if (times.empty() || static_cast<double>(SDL_GetTicks()) / 1000.0 < times.front()) return false;
    times.erase(times.begin());
    return true;
  }

  // From update(). True while there is no card to draw with: render() sits out.
  bool serviceCardReset() {
    serviceStuckDecoders();
    if (cardLostMs_ == 0) {
      if (anyRendererLost()) noteCardLost("a device was removed");
      else if (cardResetForTest()) noteCardLost("a test");
      else {
        recoverLostDecoders();
        return false;
      }
    }
    // A card takes a moment to come back, and asking for a device meanwhile
    // can hold the thread that asks. Not this one.
    if (!cardBack_.valid()) {
      cardBack_ = std::async(std::launch::async, [] { return deckboy::platform::graphicsCardAnswers(); });
      return true;
    }
    if (cardBack_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return true;
    const bool back = cardBack_.get();
    const Uint64 waited = SDL_GetTicks() - cardLostMs_;
    // After twenty seconds without one, whatever draws without a card will do:
    // deckboyCreateRenderer goes down its list.
    if (!back && waited < 20000) return true;
    rebuildAfterCardReset(waited, back);
    cardLostMs_ = 0;
    return false;
  }

  // Only the decoders' own device went (a card set aside, a reset that spared
  // the drawing): each clip starts again on a new one.
  void recoverLostDecoders() {
#if DECKBOY_INPROC_DECODE
    for (int deck = 0; deck < static_cast<int>(deckRuntimes_.size()); ++deck) {
      eachEngineOf(deckRuntimes_[static_cast<std::size_t>(deck)], [&](MediaEngine& engine) {
        if (!engine.decoderCardLost()) return;
        renderDiagnosticLog("deck " + std::to_string(deck + 1) + ": its decoder lost the card; started again");
        if (!engine.recoverDecode(true)) handleDecodeStall(deck, engine);
      });
    }
#endif
  }

  template <typename Fn>
  static void eachEngineOf(DeckRuntime& runtime, Fn&& fn) {
    if (runtime.mediaEngine) fn(*runtime.mediaEngine);
    if (runtime.outgoingTail.engine) fn(*runtime.outgoingTail.engine);
    for (auto& entry : runtime.lanes) {
      if (entry.second.rt && entry.second.rt->mediaEngine) fn(*entry.second.rt->mediaEngine);
    }
  }

  // Everything drawn with the card, made again. The show's own state is not
  // touched: the engines keep their clocks and their sound throughout.
  void rebuildAfterCardReset(Uint64 waitedMs, bool cardBack) {
    const Uint64 began = SDL_GetTicks();
    drawWatch_.mark("the card reset");
    releaseScopesCapture();
    const bool screensWere = screensOpen_;
    shutdownScreens();
    closeColourLoupe();
    rebuildDeskRenderers();
    if (previewMediaEngine_) previewMediaEngine_->useRenderer(controlRenderer_);
    if (motionEngine_) motionEngine_->useRenderer(controlRenderer_);
    for (auto& entry : pipOverlayRuntimes_) {
      if (entry.second.mediaEngine) entry.second.mediaEngine->useRenderer(controlRenderer_);
    }
    for (DeckRuntime& runtime : deckRuntimes_) {
      if (!runtime.outputWindow) continue;
      eachEngineOf(runtime, [](MediaEngine& engine) { engine.useRenderer(nullptr); });
      if (runtime.outputRenderer) {
        releaseEgressGpuOn(runtime.outputRenderer);
        deckboy::gpu::forgetRenderer(runtime.outputRenderer);
        SDL_DestroyRenderer(runtime.outputRenderer);
      }
      runtime.outputRenderer = deckboyCreateRenderer(runtime.outputWindow);
      for (auto& entry : runtime.lanes) {
        if (entry.second.rt) entry.second.rt->outputRenderer = runtime.outputRenderer;   // shared, never its own
      }
      eachEngineOf(runtime, [&](MediaEngine& engine) { engine.useRenderer(runtime.outputRenderer); });
    }
    const bool hadSpare = spareStreamWindow_ != nullptr;
    releaseSpareStreamRenderer();
    if (hadSpare) prepareSpareStreamRenderer();
    int outputs = 0;
    for (int i = 0; i < static_cast<int>(outputRuntimes_.size()) && i < static_cast<int>(project_.outputs.size()); ++i) {
      if (!outputRuntimes_[static_cast<std::size_t>(i)].outputRenderer) continue;
      recreateOutputRuntime(i);
      ++outputs;
    }
    if (screensWere) setScreensVisible(true);
    int clips = 0;
#if DECKBOY_INPROC_DECODE
    deckboy::libav::prepareDecodeDevices(primaryOutputDecodeDevice());
    for (DeckRuntime& runtime : deckRuntimes_) {
      eachEngineOf(runtime, [&](MediaEngine& engine) {
        if ((engine.decoderCardLost() || (engine.inprocDecodeActive() && engine.activeDecodeZeroCopy())) &&
            engine.recoverDecode(true)) ++clips;
      });
    }
#endif
    drawWatch_.clear();
    const std::string said = "drawing again after " + std::to_string(waitedMs) + " ms" +
      (cardBack ? "" : " (no card came back; without one)") + ", rebuilt in " + std::to_string(SDL_GetTicks() - began) +
      " ms: " + std::to_string(outputs) + " output" + (outputs == 1 ? "" : "s") + ", " + std::to_string(clips) +
      " clip" + (clips == 1 ? "" : "s");
    renderDiagnosticLog("graphics card: " + said);
    showLog("CARD-RESET", said);
    triggerToast(cardBack ? "The graphics card was reset. The show goes on." : "The graphics card is gone. Drawing without it.",
                 ToastKind::Warning, kToastReadableMs);
  }

  // The control window's and the Monitors window's renderers, new, in the
  // windows they were in.
  void rebuildDeskRenderers() {
    releaseDeskTextures();
    if (monitorsRenderer_) {
      Primitives::forgetChromeRenderer(monitorsRenderer_);
      deckboy::gpu::forgetRenderer(monitorsRenderer_);
      SDL_DestroyRenderer(monitorsRenderer_);
      monitorsRenderer_ = deckboyCreateRenderer(monitorsWindow_);
    }
    if (controlRenderer_) {
      Primitives::forgetChromeRenderer(controlRenderer_);
      deckboy::gpu::forgetRenderer(controlRenderer_);
      SDL_DestroyRenderer(controlRenderer_);
    }
    controlRenderer_ = deckboyCreateRenderer(controlWindow_);
    controlVsyncApplied_ = -1;   // render() sets what it wants
    applyDeskFrameLatency();
    createScanlineOverlay();
  }

  // Every texture the desk holds on its renderer. Each is made again by
  // whatever draws it the next time it is wanted: a texture added to the desk
  // belongs in this list, and check_card_survival.py compares the desk before
  // and after.
  void releaseDeskTextures() {
    const auto drop = [](SDL_Texture*& texture) {
      if (texture) SDL_DestroyTexture(texture);
      texture = nullptr;
    };
    clearTextTextureCache();
    releasePreviewTransitionRuntime();
    drop(scanlineOverlay_);
    releaseUiAssets();
    for (auto& entry : busyCritterArt_) releaseUiImage(entry.second);
    for (SDL_Texture*& texture : monitorsOutputTextures_) drop(texture);
    monitorsOutputTextures_.clear();
    monitorsOutputTexW_.clear();
    monitorsOutputTexH_.clear();
    clearDeckPreviewTextures();   // and the outputs' tiles
    clearPreviewCueTexture();
    drop(controlPreviewTex_);
    controlPreviewTexW_ = controlPreviewTexH_ = 0;
    controlPreviewTexFormat_ = 0;
    controlPreviewFrameIdx_ = static_cast<std::uint64_t>(-1);
    for (int side = 0; side < 2; ++side) {
      drop(vjPreviewTex_[side]);
      vjPreviewTexW_[side] = vjPreviewTexH_[side] = 0;
      vjPreviewFrameIdx_[side] = UINT64_MAX;
    }
    clearSelectedThumbnail();
    clearTimelineStrip();
    for (auto& entry : rowThumbTex_) if (entry.second) SDL_DestroyTexture(entry.second);
    rowThumbTex_.clear();
    rowThumbOrder_.clear();
    drop(timerPreview_.tex);
    timerPreview_ = TimerPreviewTex {};
    drop(timerLogoThumb_.tex);
    timerLogoThumb_ = TimerLogoThumb {};
    drop(motionDriverThumbTex_);
    motionDriverThumbW_ = motionDriverThumbH_ = 0;
    motionDriverThumbFrame_ = UINT64_MAX;
    drop(motionTex_);
    drop(drawOnionTex_);
    drawOnionKey_.clear();
    drop(monitorMaskCoverTex_);
    monitorMaskCoverKey_.clear();
    drop(musicPreviewTex_);
    for (auto& entry : musicClipThumbTex_) if (entry.second) SDL_DestroyTexture(entry.second);
    musicClipThumbTex_.clear();
    drop(encoderBeforeTex_);
    drop(encoderAfterTex_);
    for (SDL_Texture*& texture : scopeTex_) drop(texture);
    scopesDrawnSerial_ = 0;
    drop(falseColourTex_);
    drop(spectrogramTex_);
    for (auto& entry : scopesBridgeTargets_) if (entry.second) SDL_DestroyTexture(entry.second);
    scopesBridgeTargets_.clear();
    scopesBridges_.clear();
    drop(nook_.pageTexture);
    nook_.textureItem = nook_.texturePage = -1;
    for (auto& entry : turntables_) dropTurntableTextures(*entry.second);
    for (SDL_Texture*& texture : pressingTextures_) drop(texture);
    pressingTextureSize_ = 0;
    deskTexturesDropped_ = true;
  }
  bool deskTexturesDropped_ = false;   // the ones made once, not on demand (restoreDeskTextures)

  // The encoder's two stills are shown when a trial ends, not while drawing.
  void restoreDeskTextures() {
    if (!deskTexturesDropped_ || !controlRenderer_) return;
    deskTexturesDropped_ = false;
    showEncoderStill(encoderBeforeTex_, encoderBeforeSize_, encoderTrial_.before);
    showEncoderStill(encoderAfterTex_, encoderAfterSize_, encoderTrial_.after);
  }

  // ── 3. The drawing hangs ──────────────────────────────────────────────────

  deckboy::platform::DrawWatch drawWatch_;
  std::mutex resumeMutex_;
  std::string resumeText_;              // the show as it is now, for resumeFile()
  Uint64 resumeTextMs_ = 0;
  std::vector<long long> resumeTimes_;  // when Deckboy was started again before, in seconds
  std::vector<std::string> resumeLines_;   // read at the start; empty once taken up
  int resumeStep_ = 0;
  Uint64 resumeStepMs_ = 0;
  std::atomic<bool> quitting_ {false};
  static constexpr long long kRestartWindowS = 1800;

  static fs::path resumeFile() { return Paths::stateDir() / "resume.txt"; }

  static long long wallMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
  }

  // On by itself on Windows, where the fault was seen. DECKBOY_HANG_RESTART=0
  // turns it off there and =1 on elsewhere; DECKBOY_HANG_RESTART_MS is for the
  // checks.
  void startDrawWatch() {
    const char* const said = std::getenv("DECKBOY_HANG_RESTART");
#ifdef _WIN32
    const bool on = !said || std::string(said) != "0";
#else
    const bool on = said && std::string(said) == "1";
#endif
    if (drawWatch_.running()) return;
    deckboy::platform::DrawWatch::Options options;
    // The long run counts faults; it is not to be started again behind its back.
    options.restart = on && !soakMode_;
#ifndef _WIN32
    if (!options.restart) return;   // the other half, where the loop is held, is Windows' alone
#endif
    if (const char* ms = std::getenv("DECKBOY_HANG_RESTART_MS")) options.limitMs = std::clamp(std::atoi(ms), 500, 60000);
    drawWatch_.start(options, [this](const std::string& where, double seconds, const std::string& stack) {
      restartAfterHang(where, seconds, stack);
    });
  }

  // Twice a second, on the main loop: what the watcher will need when this loop
  // no longer turns. The lines are the ones a backup desk follows (SYNC).
  void keepResumeText() {
    if (!drawWatch_.running() || SDL_GetTicks() - resumeTextMs_ < 500) return;
    resumeTextMs_ = SDL_GetTicks();
    std::ostringstream o;
    o << "clock " << SDL_GetTicksNS() << ' ' << wallMs() << '\n';
    o << "show " << currentProjectFile_.string() << '\n';
    o << "focus " << project_.focusedDeckIndex << ' ' << project_.focusedOutputIndex << '\n';
    o << "dimmer " << masterDimmerTarget_ << '\n';
    for (std::size_t i = 0; i < project_.outputs.size(); ++i) {
      if (project_.outputs[i].enabled) o << "output " << i << '\n';
    }
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) o << syncStateLine(d) << '\n';
    for (const auto& [id, timer] : timerRuntimes_) {
      o << "timer " << id << ' ' << (timer.running ? 1 : 0) << ' ' << timer.elapsedSeconds << ' ' << timer.chimedStage << '\n';
    }
    std::lock_guard<std::mutex> lock(resumeMutex_);
    resumeText_ = o.str();
  }

  // ON THE WATCHER'S THREAD, with the main loop inside a call that has not come
  // back for ten seconds. Nothing of the show may be touched from here but the
  // text above.
  void restartAfterHang(const std::string& where, double seconds, const std::string& stack) {
    char lasted[32];
    std::snprintf(lasted, sizeof(lasted), "%.0f s", seconds);
    const std::string what = "drawing " + where + " has not come back for " + lasted +
                             (stack.empty() ? std::string() : " (in " + stack + ")");
    if (quitting_.load()) {
      renderDiagnosticLog("graphics driver: " + what + ", while closing; ended there. The show was saved first");
      deckboy::platform::endNow(0);
    }
    const long long now = wallMs() / 1000;
    std::vector<long long> times;
    for (long long t : resumeTimes_) if (now - t < kRestartWindowS && t <= now) times.push_back(t);
    if (static_cast<int>(times.size()) >= kMostRestarts) {
      renderDiagnosticLog("graphics driver: " + what + "; Deckboy was started again " + std::to_string(times.size()) +
                          " times in the last half hour, so not again");
      return;
    }
    times.push_back(now);
    std::string text = "deckboy-resume 1\npid " + std::to_string(deckboy::platform::thisProcess()) + "\nwhy " + what + "\n";
    for (long long t : times) text += "again " + std::to_string(t) + "\n";
    {
      std::lock_guard<std::mutex> lock(resumeMutex_);
      text += resumeText_;
    }
    if (!deckboy::core::replaceFileAtomically(resumeFile(), text)) {
      renderDiagnosticLog("graphics driver: " + what + "; could not write where the show is, so Deckboy was not started again");
      return;
    }
    std::vector<std::string> args {"--resume-after-hang", std::to_string(deckboy::platform::thisProcess())};
    if (allowMultiInstanceArg()) args.push_back("--allow-multi-instance");
    if (!deckboy::platform::startAgain(args)) {
      renderDiagnosticLog("graphics driver: " + what + "; Deckboy could not be started again");
      return;
    }
    renderDiagnosticLog("graphics driver: " + what + "; Deckboy starts again at its place");
    deckboy::platform::endNow(75);
  }

 public:
  static constexpr int kMostRestarts = 3;   // in half an hour; the last draws without the card
  static bool& allowMultiInstanceArg() {
    static bool on = false;
    return on;
  }

  // Before init(), in the Deckboy that was started for it: what to take up, and
  // whether this one should draw without the card. Nothing if the file is not
  // the one written for this start.
  static std::vector<std::string> readResumeFile(long long pid) {
    std::vector<std::string> lines;
    std::ifstream in(resumeFile(), std::ios::binary);
    std::string line;
    bool ours = false;
    while (std::getline(in, line)) {
      if (line == "pid " + std::to_string(pid)) ours = true;
      lines.push_back(line);
    }
    in.close();
    std::error_code ec;
    fs::remove(resumeFile(), ec);   // once
    if (!ours || lines.empty() || lines.front() != "deckboy-resume 1") return {};
    return lines;
  }
  static fs::path resumedShow(const std::vector<std::string>& lines) {
    for (const std::string& line : lines) if (line.rfind("show ", 0) == 0) return fs::path(line.substr(5));
    return {};
  }
  static int resumedTimes(const std::vector<std::string>& lines) {
    return static_cast<int>(std::count_if(lines.begin(), lines.end(), [](const std::string& l) { return l.rfind("again ", 0) == 0; }));
  }

 public:
  void resumeAfterHang(std::vector<std::string> lines) {
    showStartupDialog_ = false;
    showSplashOverlay_ = false;
    for (const std::string& line : lines) {
      if (line.rfind("again ", 0) == 0) resumeTimes_.push_back(std::atoll(line.c_str() + 6));
      if (line.rfind("why ", 0) == 0) {
        renderDiagnosticLog("started again after a hang (process " + std::to_string(deckboy::platform::thisProcess()) +
                            "): " + line.substr(4));
        showLog("HANG-RESTART", line.substr(4));
      }
    }
    computersMayAsk_ = false;   // nobody opened this one
    resumeLines_ = std::move(lines);
    resumeStep_ = 1;
    // Its newer autosave without the question: that is the show as it was.
    if (!pendingProjectRecoveryFile_.empty() && readProjectRecovery()) {
      settleIncomingShow();
      applyProjectNetworkSettings();
    }
  }

 private:
  // From update(): the outputs first, then, with their cards known to the
  // decoders, the cues.
  void serviceResume() {
    quitForTest();
    catchUpAfterHang();
    if (resumeStep_ == 0) return;
    const Uint64 now = SDL_GetTicks();
    if (resumeStep_ == 1) {
      int focus = project_.focusedOutputIndex;
      for (const std::string& line : resumeLines_) {
        std::istringstream in(line);
        std::string what;
        in >> what;
        if (what == "dimmer") {
          double level = 1.0;
          if (in >> level) project_.masterDimmer = masterDimmerTarget_ = std::clamp(level, 0.0, 1.0);
        } else if (what == "focus") {
          int deck = 0;
          if (in >> deck >> focus) project_.focusedDeckIndex = std::clamp(deck, 0, std::max(0, static_cast<int>(project_.decks.size()) - 1));
        } else if (what == "output") {
          int index = -1;
          if (!(in >> index) || index < 0 || index >= static_cast<int>(project_.outputs.size())) continue;
          project_.focusedOutputIndex = index;
          setFocusedOutputEnabled(true);
        }
      }
      project_.focusedOutputIndex = std::clamp(focus, 0, std::max(0, static_cast<int>(project_.outputs.size()) - 1));
      resumeStep_ = 2;
      resumeStepMs_ = now;
      return;
    }
    if (now - resumeStepMs_ < 50) return;
    long long ticksThen = 0, wallThen = 0;
    int cues = 0;
    for (const std::string& line : resumeLines_) {
      std::istringstream in(line);
      std::string what;
      in >> what;
      if (what == "clock") in >> ticksThen >> wallThen;
      if (what == "timer") {
        std::string id;
        int running = 0, chimed = 0;
        double elapsed = 0.0;
        if (!(in >> id >> running >> elapsed >> chimed)) continue;
        TimerRuntime& timer = timerRuntimes_[id];
        timer.running = running != 0;
        timer.chimedStage = chimed;
        timer.lastTickMs = 0;
        timer.elapsedSeconds = elapsed + (timer.running ? static_cast<double>(std::max(0LL, wallMs() - wallThen)) / 1000.0 : 0.0);
      }
      DeskSyncLine sync;
      if (what != "SYNC" || !parseDeskSyncLine(line, sync) || sync.cue == "-") continue;
      // Where it was then, on the clock on the wall: the two Deckboys' own
      // clocks have nothing to do with each other.
      const double since = static_cast<double>(std::max(0LL, wallMs() - wallThen)) / 1000.0 +
                           static_cast<double>(ticksThen - static_cast<long long>(sync.at)) / 1e9;
      if (resumeCue(sync, std::max(0.0, since))) ++cues;
    }
    resumeLines_.clear();
    resumeStep_ = 0;
    showLog("HANG-RESTART", "the show goes on: " + std::to_string(cues) + " playlist" + (cues == 1 ? "" : "s") + " on");
    triggerToast("The graphics driver hung. Deckboy started again and went on with the show.",
                 ToastKind::Warning, kToastReadableMs);
  }

  // A clip that is taken up again starts once its file is open, and in a Deckboy
  // that has only just started that took a slow Mac two and a half seconds: the
  // clip was that much late from there on. So when it is seen to play it is
  // moved to where it should be, and once more, by what that took, if it has to.
  struct ResumedClip {
    int deck;
    std::string cue;
    double at;        // where it was sent to, at `ms`
    double speed;
    double loops;     // its length when it goes round, else 0
    double sentTo;    // it has started once it is past this
    Uint64 ms;
    int moves;
  };
  std::vector<ResumedClip> resumedClips_;

  void catchUpAfterHang() {
    const Uint64 now = SDL_GetTicks();
    std::erase_if(resumedClips_, [&](ResumedClip& clip) {
      MediaEngine* const engine = mediaEngineForDeck(clip.deck);
      const Cue* const live = activeCuePtr(clip.deck);
      const double passed = static_cast<double>(now - clip.ms) / 1000.0;
      // Somebody has taken, paused or stopped it since: theirs.
      if (!engine || !live || live->id != clip.cue || engine->state() != TransportState::Playing || passed > 20.0) return true;
      const double length = engine->duration(), is = engine->position();
      if (is < clip.sentTo || is > clip.sentTo + 5.0) return true;   // moved by hand, or round again
      if (is < clip.sentTo + 0.1) return false;                      // not started yet
      double due = clip.at + passed * clip.speed;
      const double late = due - is;
      if (late < 0.3 || clip.moves >= 2) return true;
      if (clip.moves > 0) due += late;   // what the last move cost, this one will
      if (clip.loops > 0.0) due = std::fmod(due, clip.loops);
      if (due > length - 0.5) return true;
      char said[96];
      std::snprintf(said, sizeof(said), "playlist %d was %.1f s late and was moved up", clip.deck + 1, late);
      showLog("HANG-RESTART", said);
      engine->seek(due);
      clip.sentTo = due;
      ++clip.moves;
      return false;
    });
  }

  // One playlist, `since` seconds after it was at sync.pos. A clip that would
  // have ended meanwhile goes on to the next cue the way it would have.
  bool resumeCue(const DeskSyncLine& sync, double since) {
    const int d = sync.deck - 1;
    if (d < 0 || d >= static_cast<int>(project_.decks.size())) return false;
    Deck& deck = project_.decks[static_cast<std::size_t>(d)];
    int cue = deskLocalCueFor(deck, sync);
    if (cue < 0) return false;
    const bool playing = sync.state == "playing" || sync.state == "black";
    double at = sync.pos + (playing ? since * (sync.speed > 0 ? sync.speed : 1.0) : 0.0);
    const int focused = project_.focusedDeckIndex;
    project_.focusedDeckIndex = d;
    for (int hops = 0; hops < 50; ++hops) {
      selectCueInDeck(d, cue, false, false);
      takeSelected(playing, false, false, false);
      const Cue* live = activeCuePtr(d);
      MediaEngine* engine = mediaEngineForDeck(d);
      if (!live || !engine) break;
      const double length = engine->duration();
      const bool timed = live->kind == CueKind::Video || live->kind == CueKind::Audio;
      if (!timed || length <= 0.0) break;
      if (at >= length && live->loop) at = std::fmod(at, length);
      if (at >= length && playing && cueAdvancesWhenFinished(*live)) {
        const int child = sequenceNextChild(deck, cue);
        const int next = child >= 0 ? child : nextCueIndexForDeck(d);
        if (next >= 0 && next != cue) {
          at -= length;
          cue = next;
          continue;
        }
      }
      engine->seek(std::clamp(at, 0.0, std::max(0.0, length - 0.05)));
      if (playing) {
        resumedClips_.push_back({d, live->id, at, sync.speed > 0 ? sync.speed : 1.0, live->loop ? length : 0.0, at, SDL_GetTicks(), 0});
      }
      break;
    }
    project_.focusedDeckIndex = std::clamp(focused, 0, static_cast<int>(project_.decks.size()) - 1);
    return true;
  }

#if defined(_WIN32) && DECKBOY_INPROC_DECODE
  // ── May the card make a clip's pictures? ──────────────────────────────────
  //
  // Asked in a process of its own (Deckboy --card-check), once for each card
  // and driver: the call it is wary of once took the driver down, and a show
  // must not be what finds out. Until the answer is in, and where it is no, the
  // processor converts a phone's HDR clip as it always did.
  void checkCardPictures(const std::string& adapter) {
    if (std::getenv("DECKBOY_CARD_PICTURES")) return;   // decided there
    const fs::path kept = Paths::stateDir() / "card-pictures.txt";
    const std::string about = std::string(deckboy::core::version::kVersionTag) + " " + adapter;
    {
      std::ifstream in(kept);
      std::string line, answer;
      if (std::getline(in, line) && std::getline(in, answer) && line == about && (answer == "yes" || answer == "no")) {
        deckboy::cardpicture::trustedFlag().store(answer == "yes");
        renderDiagnosticLog("graphics: the card makes HDR and turned clips' pictures itself: " + answer);
        return;
      }
    }
    const std::string self = Paths::executablePath().string();
    if (self.empty()) return;
    std::thread([self, kept, about] {
      const ProcessCapture said = runCaptured({self, "--card-check"}, 30000);
      const bool yes = said.ok();
      std::ofstream(kept, std::ios::trunc) << about << '\n' << (yes ? "yes" : "no") << '\n';
      deckboy::cardpicture::trustedFlag().store(yes);
      std::cerr << "graphics: the card makes HDR and turned clips' pictures itself: " << (yes ? "yes" : "no") << std::endl;
      if (!yes) std::cerr << "graphics: the check said (" << said.exitCode << ") " << said.output << std::endl;
    }).detach();
  }
#else
  void checkCardPictures(const std::string&) {}
#endif

  // ── The screens, kept for the show ────────────────────────────────────────

  void serviceScreensForShow() {
    const Uint64 now = SDL_GetTicks();
    if (now - screensKeptMs_ < 2000) return;
    screensKeptMs_ = now;
    bool on = false;
    for (const OutputTarget& output : project_.outputs) on = on || (output.enabled && outputHasScreen(output));
    // Not from the checks' own desktop: nothing there is anybody's screen.
    const std::string did = deckboy::platform::keepScreensForShow(on && !windowsHiddenForMeasurement());
    if (did.empty()) return;
    renderDiagnosticLog("screens: " + did);
    showLog("SCREENS", did);
  }
  Uint64 screensKeptMs_ = 0;

  // DECKBOY_TEST_QUIT_FILE: close, as the window's X does, once that file is
  // there. A check has no window to click on Windows' private desktop.
  void quitForTest() {
    static const char* const file = std::getenv("DECKBOY_TEST_QUIT_FILE");
    if (!file || SDL_GetTicks() - quitAskedMs_ < 200) return;
    quitAskedMs_ = SDL_GetTicks();
    if (deckboy::pathExists(fs::path(file))) gShouldQuit.store(true);
  }
  Uint64 quitAskedMs_ = 0;

  // DECKBOY_TEST_DRAW_WEDGE="seconds:how": the output's drawing never comes
  // back from that moment on. how: "driver" (Windows: inside Direct3D, on a
  // lock nobody gives back), "sleep" (anywhere, not in a driver), or
  // "sleep=N", back after N seconds. Only in the first Deckboy, not the one
  // it starts, unless "again" follows.
  void drawWedgeForTest() {
    static const char* const spec = std::getenv("DECKBOY_TEST_DRAW_WEDGE");
    static bool done = spec == nullptr;
    if (done) return;
    const std::string how = std::strchr(spec, ':') ? std::strchr(spec, ':') + 1 : "driver";
    if (!resumeTimes_.empty() && how.find("again") == std::string::npos) { done = true; return; }
    if (static_cast<double>(SDL_GetTicks()) / 1000.0 < deckboy::core::utils::finiteAtofD(spec)) return;
    done = true;
    std::cerr << "test: the output's drawing hangs (" << how << ")" << std::endl;
    if (how.rfind("sleep", 0) == 0) {
      const std::size_t eq = how.find('=');
      const double seconds = eq == std::string::npos ? 1e9 : deckboy::core::utils::finiteAtofD(how.c_str() + eq + 1);
      std::this_thread::sleep_for(std::chrono::duration<double>(std::min(seconds, 86400.0)));
      return;
    }
    deckboy::platform::hangInDirect3DForTest();
  }
