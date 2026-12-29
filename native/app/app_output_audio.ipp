// ============================================================================
// app_output_audio.ipp — the sound card side of the outputs.
//
// The system playback device, checked rather than trusted; the output limiter
// and the card's effects (one knob each); opening the main audio device; the
// LTC generator (timecode out); audio input; and LTC ingest (timecode in).
//
// Part of class App — included inside the class body by app_output_mgmt.ipp,
// at the place these functions used to stand. Do NOT compile it separately.
// ============================================================================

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
    bool effects = false;
    if (!bus->bypassAll.load(std::memory_order_relaxed)) {
      std::shared_ptr<const std::vector<deckboy::audiofx::AudioEffect>> chain;
      std::uint64_t shape = 0;
      {
        std::lock_guard<std::mutex> lock(bus->chainMutex);
        chain = bus->chain;
        shape = bus->chainShape;
      }
      effects = chain && !chain->empty();
      if (effects) {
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
    // Tests only: raw float frames after "DBLC", channels, rate. Not the block
    // or two between LIMITER OFF and the bus closing, which nothing treats.
    if (bus->capture && (limiting || effects)) {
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
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
    musicalRuntime_.invalidate(deckboy::experimental::musical::Feed::Live);
#endif
    if (!audioInputStream_) return;
    SDL_DestroyAudioStream(audioInputStream_);
    audioInputStream_ = nullptr;
    audioInputActiveDevice_.clear();
    isfLiveSpectrum_.clear();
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
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
    if (musicalRuntime_.wanted(deckboy::experimental::musical::Feed::Live)) {
      musicalRuntime_.push(deckboy::experimental::musical::Feed::Live, 1,
                           audioInputScratch_.data(), n / 2, SDL_GetTicks());
    }
#endif
    if (isfSpectrumCaptureWanted_.load(std::memory_order_relaxed)) {
      isfLiveSpectrum_.push(audioInputScratch_.data(), n / 2, 0, SDL_GetTicks());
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

