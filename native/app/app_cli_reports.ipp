// Part of class App — included inside the class body in main.cpp.
// Do NOT compile this file separately.
//
// ═══════════════════════════════════════════════════════════════════════════════
// app_cli_reports.ipp — command-line reports and probes
// ═══════════════════════════════════════════════════════════════════════════════
//
// What the machine and the build can see, printed without starting the desk:
// --update-check, --plugins, --plugin-chain-check, --device-report and
// --sync-pop-test. Moved out of app_smoke.ipp unchanged.
// ═══════════════════════════════════════════════════════════════════════════════

  // ---------------------------------------------------------------------------
  // runSyncPopTest — `--sync-pop-test`
  //
  // Drives the real MediaEngine pocket-test sync-pop path against the real
  // default audio device for ~2.5 s and reports whether samples flowed
  // (audible as the once-per-second pop). Diagnoses "no audio from the test
  // card" reports: PASS here means the engine path works and the problem is
  // the cue's audio toggle / device routing; FAIL means the synth path is
  // broken in code.
  // ---------------------------------------------------------------------------
  // What hardware does this machine actually offer?
  //
  // Written because a show file names its audio interface as a STRING, and a
  // name that does not match what the driver reports is indistinguishable, from
  // inside the app, from a device that is not plugged in. This prints the names
  // exactly as SDL spells them, which is what the show file has to contain.
  //
  // It is also the first thing to ask of a venue machine that "has no sound" or
  // "will not go full screen", because it separates a Deckboy fault from a
  // machine that genuinely cannot see the hardware.
  // Ask GitHub what the newest release is and say so, without starting the
  // application. The check the app does at startup is the same call; this is
  // how it gets tested, and how an operator on a locked-down machine can find
  // out whether the network path works at all.
  static int runUpdateCheckReport() {
    App probe;
    std::string error;
    UpdateInfo info = probe.fetchLatestRelease(error);
    std::cout << "running: " << deckboy::core::version::kVersionTag << '\n';
    if (!error.empty()) {
      std::cout << "result:  " << error << '\n';
      return 1;
    }
    if (info.version.empty()) {
      std::cout << "result:  up to date" << '\n';
      return 0;
    }
    std::cout << "result:  " << info.version << " is available" << '\n';
    std::cout << "asset:   " << info.assetName
              << "  (" << (info.assetSize / (1024 * 1024)) << " MB)" << '\n';
    std::cout << "url:     " << info.assetUrl << '\n';
    return 0;
  }

  // ── runPluginReport — `--plugins` ─────────────────────────────────────────
  //
  // The same job --devices does for hardware: say what this machine offers and
  // where it was found, so "Deckboy cannot see my reverb" is answerable without
  // guessing. Prints the folders FIRST, because the usual cause is a plugin
  // installed somewhere the format does not name.
  // `--plugins load` asks for the slow, thorough version.
  static bool deckboyPluginLoadProbeRequested() {
    const char* env = std::getenv("DECKBOY_PLUGIN_LOAD");
    return env && *env == '1';
  }

  static int runPluginReport() {
    namespace ap = deckboy::platform::audioplugin;
    std::cout << "plugin support: "
              << (ap::audioPluginsSupported()
                    ? "vst3 (this build can load them)"
                    : "SCAN ONLY (this build has no VST3 host)")
              << '\n';
    // A build with VST2 turned on says so, every time it is asked. An
    // operator handed a binary should be able to find out what it is.
#if defined(DECKBOY_HAS_VST2)
    std::cout << "vst2: ON in this build. Somebody flipped the switch with\n"
                 "their own SDK licence -- this is their binary, not a\n"
                 "Deckboy release, and should not be passed off as one.\n";
#endif
    std::cout << "searched:\n";
    for (const auto& path : ap::audioPluginSearchPaths()) {
      std::cout << "  " << path << '\n';
    }
    const auto found = ap::scanAudioPlugins();
    std::cout << "found: " << found.size() << '\n';
    // A sentinel rather than an empty string: the first group's vendor IS empty
    // (the plugins sitting at the top of the folder), so starting empty skipped
    // its heading and those plugins looked like they belonged to nobody.
    std::string vendor = "\x01";
    for (const auto& p : found) {
      if (p.vendor != vendor) {
        vendor = p.vendor;
        std::cout << "  " << (vendor.empty() ? std::string("(no vendor folder)") : vendor)
                  << ":\n";
      }
      std::cout << "    " << p.name << '\n';
    }
    if (found.empty()) {
      std::cout << "  nothing in those folders -- a plugin installed elsewhere is\n"
                   "  invisible to every host, not just this one\n";
    }
    // `--plugins load` OPENS every one of them. Slow, and the only honest way
    // to know what this machine can actually host: a plugin that scans and
    // will not load is the failure an operator meets at the worst moment.
    if (ap::audioPluginsSupported() && deckboyPluginLoadProbeRequested()) {
      std::cout << "\nloading each (this takes a moment):\n";
      // NAME IT BEFORE OPENING IT, and flush. Loading somebody else's code can
      // crash or simply never return -- both happened on the machine this was
      // written on, opening a library of 124 -- and buffered output means the
      // last thing printed is the plugin BEFORE the one that did it. Naming it
      // first costs a flush per plugin and turns "it died somewhere" into "it
      // died on this one".
      std::cout << "  (each is named before it is opened, so if this stops, "
                   "the last name is the plugin that stopped it)\n";
      int ok = 0, failed = 0, params = 0;
      for (const auto& p : found) {
        std::cout << "  ... " << p.name << std::flush;
        auto instance = ap::openAudioPlugin(p.id, 48000.0, 1024);
        std::cout << "\r" << std::string(p.name.size() + 6, ' ') << "\r";
        if (instance) {
          ++ok;
          params += static_cast<int>(instance->parameters().size());
          std::cout << "  ok    " << p.name << "  ("
                    << instance->parameters().size() << " parameters)\n";
        } else {
          ++failed;
          std::cout << "  FAIL  " << p.name << '\n';
        }
      }
      std::cout << "loaded " << ok << ", refused " << failed
                << ", " << params << " parameters in total\n";
    }
    return 0;
  }

  // ── runPluginChainCheck — `--plugin-chain-check [id-or-name]` ─────────────
  //
  // --audio-fx-check asks "does this effect do anything" of Deckboy's own
  // twenty-two. This asks it of a PLUGIN SLOT, which is a different question
  // in three ways worth a separate harness:
  //
  //   Does the chain reach it at all? A Plugin slot is the only kind whose
  //   work happens outside audio_effects.hpp, through a host callback. A slot
  //   that silently passes audio through is indistinguishable, from the
  //   operator's chair, from a plugin that is doing nothing.
  //
  //   Do the four mapped controls move the sound? VST3 parameters reach the
  //   PROCESSOR only through the block's parameter changes -- setting them on
  //   the controller moves the plugin's own UI and nothing else. That bug
  //   sounds exactly like a plugin working normally, which is why it gets its
  //   own measurement rather than a code comment.
  //
  //   Does its state survive a save? A show that reopens with the plugin at
  //   its defaults has lost work the operator did.
  //
  // With no argument it takes the first plugin that loads on this machine.
  // ---------------------------------------------------------------------------
  static int runPluginChainCheck(const std::string& wanted) {
    namespace afx = deckboy::audiofx;
    namespace ap = deckboy::platform::audioplugin;
    if (!ap::audioPluginsSupported()) {
      std::cout << "plugin-chain-check: this build has no plugin host\n";
      return 1;
    }
    // Pick one: an exact id, a name containing the argument, or the first that
    // opens. Matching on the NAME is what makes this runnable by hand.
    const std::vector<ap::PluginDescriptor> found = ap::scanAudioPlugins();
    std::unique_ptr<ap::AudioPluginInstance> instance;
    std::string chosen;
    for (const auto& d : found) {
      const bool matches =
        wanted.empty() || d.id == wanted ||
        d.name.find(wanted) != std::string::npos;
      if (!matches) {
        continue;
      }
      auto candidate = ap::openAudioPlugin(d.id, 48000.0, 2048);
      if (!candidate) {
        if (!wanted.empty()) {
          std::cout << "plugin-chain-check: " << d.name << " refused to load\n";
          return 1;
        }
        continue;
      }
      // A NAMED plugin is the one asked about, whatever it is. An unnamed run
      // is looking for a subject that can answer the questions: an instrument
      // with no notes correctly outputs silence, and a plugin with no
      // parameters has no knobs to sweep, so neither can tell us whether the
      // chain and the parameter route work.
      const bool usable = !candidate->descriptor().isInstrument &&
                          !candidate->parameters().empty();
      if (!wanted.empty() || usable) {
        instance = std::move(candidate);
        chosen = d.name;
        break;
      }
      if (!instance) {
        instance = std::move(candidate);   // keep the first as a fallback
        chosen = d.name;
      }
    }
    if (!instance) {
      std::cout << "plugin-chain-check: no plugin "
                << (wanted.empty() ? "loaded" : ("matched \"" + wanted + "\""))
                << '\n';
      return 1;
    }
    const bool isInstrument = instance->descriptor().isInstrument;
    std::cout << "plugin-chain-check: " << chosen << ", "
              << instance->parameters().size() << " parameters"
              << (isInstrument ? ", INSTRUMENT (silent without notes)" : "")
              << '\n';

    // The host, standing in for MediaEngine's. Same contract: whole slot,
    // dry/wet included, audio left alone when the plugin declines the block.
    struct Host : afx::AudioEffectHost {
      ap::AudioPluginInstance* plugin = nullptr;
      std::vector<float> scratch;
      int processed = 0;
      // THE ENGINE'S OWN IMPLEMENTATION, called rather than copied.
      //
      // This used to be a second copy of the unit conversion and the mix, with
      // a comment proudly calling it "deliberately duplicated" -- and that is
      // precisely why this check reported zero failures across a release in
      // which the engine drove every plugin 32768x too hot. The check was
      // exercising its own correct copy. A gate that does not run the shipped
      // code path is not testing the shipped code path.
      double inputPeak = 0.0;   // the loudest thing the plugin was handed
      bool processPluginSlot(std::size_t, const afx::AudioEffect& fx,
                             double* samples, std::size_t frames) override {
        double peak = 0.0;
        if (!ap::applyPluginSlot(*plugin, static_cast<double>(fx.amount),
                                 samples, frames, scratch, 2048, &peak)) {
          return false;
        }
        if (peak > inputPeak) {
          inputPeak = peak;
        }
        ++processed;
        return true;
      }
    };
    Host host;
    host.plugin = instance.get();

    constexpr int kRate = 48000;
    constexpr int kFrames = kRate / 2;
    constexpr double kPi = 3.141592653589793;
    auto makeSignal = [&]() {
      std::vector<double> s(static_cast<std::size_t>(kFrames) * 2, 0.0);
      std::uint32_t rng = 9931u;
      for (int f = 0; f < kFrames; ++f) {
        const double t = static_cast<double>(f) / kRate;
        rng = rng * 1664525u + 1013904223u;
        const double noise = static_cast<double>(rng >> 8) / 8388608.0 - 1.0;
        // AT THE ENGINE'S SCALE (int16-valued doubles), so the conversion in
        // the host above is exercised rather than bypassed. A ±1.0 signal here
        // is what let a unit mismatch pass this check for an afternoon.
        const double v = 32768.0 * (0.4 * std::sin(2.0 * kPi * 220.0 * t) +
                                    0.2 * std::sin(2.0 * kPi * 3500.0 * t) +
                                    0.05 * noise);
        s[static_cast<std::size_t>(f) * 2] = v;
        s[static_cast<std::size_t>(f) * 2 + 1] = v;
      }
      return s;
    };
    auto rms = [](const std::vector<double>& s) {
      double sum = 0.0;
      for (const double v : s) {
        sum += v * v;
      }
      return s.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(s.size()));
    };
    // How far apart two renders are, as a fraction of the signal. This is the
    // number that answers "did the knob do anything", and it has to be a
    // DIFFERENCE rather than a level: a filter and a pan both change the sound
    // without necessarily changing its RMS.
    auto difference = [](const std::vector<double>& a,
                         const std::vector<double>& b) {
      double sum = 0.0, ref = 0.0;
      for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        sum += (a[i] - b[i]) * (a[i] - b[i]);
        ref += a[i] * a[i];
      }
      return ref > 0.0 ? std::sqrt(sum / ref) : 0.0;
    };

    // Run the chain in 512-frame blocks, as the engine does -- a plugin with
    // any memory at all behaves differently given one long buffer.
    auto render = [&](const afx::AudioEffect& fx) {
      std::vector<double> signal = makeSignal();
      afx::AudioEffectState state;
      afx::AudioEffectContext ctx;
      ctx.host = &host;
      const std::vector<afx::AudioEffect> stack {fx};
      const std::size_t block = 512;
      std::vector<double> chunk;
      for (std::size_t at = 0; at < signal.size(); at += block * 2) {
        const std::size_t take = std::min(block * 2, signal.size() - at);
        chunk.assign(signal.begin() + static_cast<std::ptrdiff_t>(at),
                     signal.begin() + static_cast<std::ptrdiff_t>(at + take));
        afx::applyAudioEffectStack(chunk, stack, state, ctx);
        std::copy(chunk.begin(), chunk.end(),
                  signal.begin() + static_cast<std::ptrdiff_t>(at));
      }
      return signal;
    };

    const std::vector<double> dry = makeSignal();
    afx::AudioEffect fx = afx::audioEffectDefaults(afx::AudioEffectKind::Plugin);
    const std::vector<double> wet = render(fx);

    int failures = 0;
    std::cout << "  blocks processed: " << host.processed << '\n';
    if (host.processed == 0) {
      std::cout << "  FAIL the chain never reached the plugin\n";
      ++failures;
    }
    bool finite = true;
    for (const double v : wet) {
      finite = finite && std::isfinite(v);
    }
    if (!finite) {
      std::cout << "  FAIL non-finite samples out of the plugin\n";
      ++failures;
    }
    // ── ABSOLUTE FACTS, BECAUSE A RATIO CANNOT SEE A SCALE ERROR ────────────
    //
    // `difference` is normalised, so it divides out exactly the fault it looks
    // like it is testing. Run on the defective v0.99.370 and the fixed
    // v0.99.371 it prints the SAME 0.550813, and the same four control sweeps
    // to six figures, and "0 failures" on both -- while the plugin in one of
    // them is being driven 32768x past full scale into a square wave. Only the
    // rms scale moved, by exactly that factor.
    //
    // So the check now states three things a ratio cannot: how much of the
    // output is pinned to the rail, and what the wet level is against the dry
    // one IN THE SAME UNITS. Either would have failed that release loudly.
    auto railedFraction = [](const std::vector<double>& s) {
      if (s.empty()) {
        return 0.0;
      }
      std::size_t railed = 0;
      for (const double v : s) {
        if (std::fabs(v) >= 32767.0 * 0.999) {
          ++railed;
        }
      }
      return static_cast<double>(railed) / static_cast<double>(s.size());
    };
    const double dryRms = rms(dry);
    const double wetRms = rms(wet);
    const double railed = railedFraction(wet);
    const double levelRatio = dryRms > 0.0 ? wetRms / dryRms : 0.0;
    std::cout << "  dry rms " << dryRms << "  wet rms " << wetRms
              << "  difference " << difference(dry, wet) << '\n';
    std::cout << "  wet/dry level " << levelRatio
              << "   railed " << (railed * 100.0) << "%\n";
    // WHAT THE PLUGIN WAS HANDED. The single number that names the v0.99.370
    // fault outright, and the only one that works for every plugin: a plugin
    // that clips its output betrays an overdriven input, and one that does not
    // hides it completely. Programme material converts to something near 1.0.
    std::cout << "  level handed to the plugin: peak " << host.inputPeak << '\n';
    if (host.inputPeak > 4.0) {
      std::cout << "  FAIL the plugin is being handed peaks of "
                << host.inputPeak
                << " -- the host is in different units from the plugin\n";
      ++failures;
    }
    // A plugin pinned to the rail is not processing, it is clipping. One
    // sample in a hundred is generous for programme material that peaks well
    // below full scale.
    if (railed > 0.01) {
      std::cout << "  FAIL " << (railed * 100.0)
                << "% of the output is at full scale -- the plugin is being "
                   "driven past its range\n";
      ++failures;
    }
    // And a wet signal orders of magnitude from the dry one means the two
    // sides disagree about what full scale IS. An instrument is exempt: it
    // ignores the input, so its level has no relationship to the dry one.
    if (!isInstrument && dryRms > 0.0 && (levelRatio > 8.0 || levelRatio < 0.02)) {
      std::cout << "  FAIL wet is " << levelRatio
                << "x the dry level -- host and plugin disagree about full "
                   "scale\n";
      ++failures;
    }
    // A plugin that emits nothing at all in half a second is not necessarily
    // broken -- a long time-stretcher fills several seconds of buffer before
    // anything comes out, and an instrument has had no note. It does mean the
    // knob sweep below cannot answer anything, so it is reported and not
    // counted: a check that fails a plugin for being slow to speak is a check
    // nobody will trust.
    const bool silent = wetRms < 1e-9;
    if (silent) {
      std::cout << "  note  no output in this window -- nothing to hear a "
                   "control change in\n";
    }

    // CAN IT BE PLAYED? An instrument that loads and processes but makes no
    // sound when a note arrives is exactly what Deckboy shipped in v0.99.370:
    // hosting was real, note delivery was a stub, and nothing said so. Silence
    // in, a note, and silence out is the whole test.
    if (isInstrument) {
      instance->noteOn(0, 60, 0.8);          // middle C, firmly
      std::vector<double> played = render(fx);
      const double playedRms = rms(played);
      // A soft synth may take a block or two to start, and an attack envelope
      // can be slower than half a second of test signal, so give it a second
      // pass before believing the silence.
      if (playedRms < 1e-6) {
        played = render(fx);
      }
      instance->noteOff(0, 60);
      const double afterRms = rms(render(fx));
      std::cout << "  played a note: rms " << rms(played)
                << "   after note-off: rms " << afterRms << '\n';
      // IN THE ENGINE'S UNITS. This threshold was 1e-6, written when the
      // harness worked at ±1.0, and never moved when it moved to int16 scale.
      // With the unit bug in place an instrument returns rms 0.4 -- which is
      // not zero, so the check passed, and which is -98 dBFS, which is
      // silence. A threshold has to be in the same units as the thing it
      // judges. About -80 dBFS: far below anything audible, far above nothing.
      constexpr double kAudibleRms = 32768.0 * 0.0001;
      if (rms(played) < kAudibleRms) {
        std::cout << "  FAIL an instrument was sent a note and made no sound "
                     "(rms " << rms(played) << ", silence at this scale)\n";
        ++failures;
      }
    }

    // THE KNOBS. Sweep each mapped parameter end to end and see whether the
    // rendered audio moves. A plugin whose first four automatable parameters
    // are genuinely inaudible (some are labels or meters) is reported rather
    // than failed -- but all four silent means the parameter route is broken,
    // which is the bug this check was written for.
    int moved = 0;
    for (int slot = 0; slot < 4; ++slot) {
      afx::AudioEffect low = fx;
      afx::AudioEffect high = fx;
      float* lowP = slot == 0 ? &low.paramA : slot == 1 ? &low.paramB
                  : slot == 2 ? &low.paramC : &low.paramD;
      float* highP = slot == 0 ? &high.paramA : slot == 1 ? &high.paramB
                   : slot == 2 ? &high.paramC : &high.paramD;
      *lowP = 0.0f;
      *highP = 1.0f;
      // Through the same route the app uses: the mapped parameters are pushed
      // onto the instance, not passed in the effect.
      auto push = [&](float value) {
        int taken = 0;
        for (const auto& p : instance->parameters()) {
          if (!p.automatable) {
            continue;
          }
          if (taken == slot) {
            instance->setParameter(p.id, static_cast<double>(value));
            return;
          }
          if (++taken > 3) {
            return;
          }
        }
      };
      push(0.0f);
      const std::vector<double> atLow = render(low);
      push(1.0f);
      const std::vector<double> atHigh = render(high);
      const double delta = difference(atLow, atHigh);
      std::cout << "  control " << (slot + 1) << " sweep difference " << delta
                << (delta > 1e-4 ? "" : "   (inaudible)") << '\n';
      if (delta > 1e-4) {
        ++moved;
      }
      push(0.5f);
    }
    if (moved == 0 && !isInstrument && !silent && !instance->parameters().empty()) {
      std::cout << "  FAIL none of the four mapped controls changed the audio\n";
      ++failures;
    }

    // STATE. Save, move everything, load it back, and the sound has to return.
    const std::string saved = instance->saveState();
    std::cout << "  state: " << saved.size() << " bytes\n";
    if (saved.empty()) {
      std::cout << "  note  this plugin gave no state to save\n";
    } else {
      const std::vector<double> before = render(fx);
      for (const auto& p : instance->parameters()) {
        if (p.automatable) {
          instance->setParameter(p.id, 1.0);
        }
      }
      // A RENDER IN BETWEEN, deliberately. Parameter changes reach the
      // processor on the next block, so loading the state first and rendering
      // once would deliver the queued changes ON TOP of the restored state and
      // measure the harness rather than the plugin. That is exactly what the
      // first version of this check did, and it reported a drift of 1.0.
      (void)render(fx);
      const bool restored = instance->loadState(saved);
      const std::vector<double> after = render(fx);
      const double drift = difference(before, after);
      std::cout << "  state round-trip: " << (restored ? "loaded" : "REFUSED")
                << ", drift " << drift << '\n';
      if (!restored) {
        std::cout << "  FAIL the plugin refused the state it had just given us\n";
        ++failures;
      }
      // The base64 the show file carries has to come back byte for byte, or
      // the plugin is handed something its author never wrote.
      const std::string roundTrip =
        afx::detail::base64Decode(afx::detail::base64Encode(saved));
      if (roundTrip != saved) {
        std::cout << "  FAIL base64 round-trip changed the state\n";
        ++failures;
      }
    }

    std::cout << "plugin-chain-check: " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
  }

  static int runDeviceReport() {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
      std::cout << "devices: SDL init failed: " << SDL_GetError() << '\n';
      return 1;
    }
    std::cout << "audio driver: "
              << (SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "(none)")
              << '\n';
    for (int recording = 0; recording < 2; ++recording) {
      int count = 0;
      SDL_AudioDeviceID* ids = recording ? SDL_GetAudioRecordingDevices(&count)
                                         : SDL_GetAudioPlaybackDevices(&count);
      std::cout << (recording ? "audio in:  " : "audio out: ") << count << '\n';
      if (ids) {
        for (int i = 0; i < count; ++i) {
          const char* name = SDL_GetAudioDeviceName(ids[i]);
          std::cout << "  " << (name ? name : "(unnamed)");
          SDL_AudioSpec spec {};
          int frames = 0;
          if (SDL_GetAudioDeviceFormat(ids[i], &spec, &frames)) {
            std::cout << "  [" << spec.freq << " Hz, " << static_cast<int>(spec.channels)
                      << " ch, " << frames << " frame buffer]";
          }
          std::cout << '\n';
        }
        SDL_free(ids);
      }
      if (!recording) {
        // SDL's default and, where it can be asked, the OS's. They disagree
        // when SDL has missed a change of output, which is the fault the
        // reconcile in app_output_mgmt.ipp exists for.
        const std::string sdlDefault = sdlDefaultPlaybackName();
        const std::string osDefault = osDefaultPlaybackName();
        std::cout << "audio out default: " << (sdlDefault.empty() ? "(none)" : sdlDefault);
        if (!osDefault.empty() && osDefault != sdlDefault) {
          std::cout << "  (the OS says " << osDefault << ")";
        }
        std::cout << '\n';
      }
    }

    std::cout << "video driver: "
              << (SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "(none)")
              << '\n';
    int displayCount = 0;
    int displayCount2 = 0;
    std::vector<SDL_DisplayID> probeDisplays;
    if (SDL_DisplayID* displays = SDL_GetDisplays(&displayCount)) {
      probeDisplays.assign(displays, displays + displayCount);
      displayCount2 = displayCount;
      std::cout << "displays: " << displayCount << '\n';
      for (int i = 0; i < displayCount; ++i) {
        const char* name = SDL_GetDisplayName(displays[i]);
        std::cout << "  " << (name ? name : "(unnamed)");
        if (const SDL_DisplayMode* dm = SDL_GetCurrentDisplayMode(displays[i])) {
          // The refresh rate is the number that matters: a 50 Hz projector and
          // a 144 Hz monitor are both ordinary and neither is 60.
          std::cout << "  " << dm->w << "x" << dm->h << " @ " << dm->refresh_rate << " Hz";
        }
        std::cout << "  scale " << SDL_GetDisplayContentScale(displays[i]);
        // Whether the OS has the screen in HDR -- the first question for any
        // HDR report, and one nothing else here could answer.
        std::cout << (SDL_GetBooleanProperty(SDL_GetDisplayProperties(displays[i]),
                                             SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN, false)
                        ? "  HDR on" : "  HDR off");
        // Mirrored screens are ONE display to SDL; only the OS can say so.
        SDL_Rect bounds {};
        if (SDL_GetDisplayBounds(displays[i], &bounds)) {
          auto mirror = deckboy::platform::queryDisplayMirrorInfo(bounds.x, bounds.y, bounds.w,
                                                                  bounds.h, name);
          std::cout << "  at " << bounds.x << "," << bounds.y << "  ";
          if (!mirror.known) {
            std::cout << "arrangement unknown";
          } else if (mirror.panelCount <= 1) {
            std::cout << "extended";
          } else {
            std::cout << "MIRRORED with";
            for (const auto& panel : mirror.otherPanels) std::cout << " [" << panel << "]";
          }
        }
        std::cout << '\n';
      }
      SDL_free(displays);
    }

    // What a window on this display ACTUALLY gets.
    //
    // A display's mode is in pixels and its content scale is separate, so a
    // 4K panel at 150% reports 3840x2160 and 1.5. What matters for output
    // quality is whether a window there is backed by as many pixels as it
    // covers: if the size in points and the size in pixels differ, the
    // programme is being rendered at the smaller one and scaled up by the
    // compositor, and the operator sees a soft picture with no setting to
    // explain it. Measured with a HIDDEN window so nothing appears on a screen
    // that may be showing a programme.
    for (int i = 0; i < displayCount2; ++i) {
      SDL_Window* probe = SDL_CreateWindow("Deckboy device probe", 1280, 720,
                                           SDL_WINDOW_HIDDEN);
      if (!probe) {
        continue;
      }
      SDL_SetWindowPosition(probe, SDL_WINDOWPOS_CENTERED_DISPLAY(probeDisplays[i]),
                            SDL_WINDOWPOS_CENTERED_DISPLAY(probeDisplays[i]));
      int pointsW = 0, pointsH = 0, pixelsW = 0, pixelsH = 0;
      SDL_GetWindowSize(probe, &pointsW, &pointsH);
      SDL_GetWindowSizeInPixels(probe, &pixelsW, &pixelsH);
      const char* dispName = SDL_GetDisplayName(probeDisplays[i]);
      // The size that comes back is not always the size asked for -- a window
      // centred on a display the same size as itself can be adjusted by the
      // window manager -- so both are printed. What matters here is the ratio
      // between the two, not either number.
      std::cout << "  window on " << (dispName ? dispName : "?") << ": asked 1280x720, got "
                << pointsW << "x" << pointsH << " points, "
                << pixelsW << "x" << pixelsH << " pixels"
                << ((pointsW == pixelsW && pointsH == pixelsH) ? "  (1:1)"
                                                              : "  (SCALED -- output renders at the point size)");
      {
        // Where SDR white sits in this window and how far above it HDR can go
        // (SDL reports both per window; headroom 1 means no HDR at all).
        const SDL_PropertiesID wp = SDL_GetWindowProperties(probe);
        std::cout << "  SDR white " << SDL_GetFloatProperty(wp, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 1.0f)
                  << "  headroom " << SDL_GetFloatProperty(wp, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f);
      }
      std::cout << '\n';
      SDL_DestroyWindow(probe);
    }

    // MIDI, because a control surface is hardware too and the show names its
    // port as a string exactly like the audio device does. The ORDER matters
    // here: with no name configured the app opens the first port in this list.
#if defined(DECKBOY_HAS_MIDI)
    {
      auto midiDevices = deckboy::platform::midi::MidiInput::listDevices();
      std::cout << "midi in:   " << midiDevices.size() << '\n';
      for (const auto& dev : midiDevices) {
        std::cout << "  [" << dev.id << "] " << dev.name << '\n';
      }
      // AND THE OUTPUTS, now that cues can send. These are a DIFFERENT list
      // from the inputs -- an interface often offers one and not the other --
      // and a MIDI cue names one of these, so printing only the inputs would
      // hand somebody the wrong name to type.
      auto midiOuts = deckboy::platform::midi::MidiOutput::listDevices();
      std::cout << "midi out:  " << midiOuts.size() << '\n';
      for (const auto& dev : midiOuts) {
        std::cout << "  [" << dev.id << "] " << dev.name << '\n';
      }
    }
#else
    // midi.cpp is only compiled when ENABLE_MIDI is on, so this has to be
    // guarded rather than merely returning an empty list -- calling it in a
    // build without it is a LINK error, which the Windows dev build (MIDI on)
    // never sees. Saying so is more useful than printing "0 ports" and letting
    // someone conclude their controller is broken.
    std::cout << "midi in:   (this build has no MIDI support)" << '\n';
    std::cout << "midi out:  (this build has no MIDI support)" << '\n';
#endif

    int renderCount = SDL_GetNumRenderDrivers();
    std::cout << "render drivers: ";
    for (int i = 0; i < renderCount; ++i) {
      const char* name = SDL_GetRenderDriver(i);
      std::cout << (i ? ", " : "") << (name ? name : "?");
    }
    std::cout << '\n';

    // ---- WHICH TYPEFACES THIS MACHINE ACTUALLY RESOLVED --------------------
    //
    // The app looked different on every platform for a long time and nobody
    // could see why, because the font search silently falls back: it names a
    // bundled face first, then the machine's own. If the bundled one is not
    // there the app still runs, just wearing a different face -- and the only
    // way to tell was to look at it.
    //
    // So it says. "bundled" means the face travelled with the app and every
    // platform will look the same; "system" means this machine substituted its
    // own and will not.
    {
      const auto dataDir = deckboy::core::Paths::dataDir();
      auto report = [&](const char* label, deckboy::core::Paths::FontName which) {
        const auto path = deckboy::core::Paths::fontPath(which);
        std::error_code ec;
        const bool exists = dbfs::exists(path, ec);
        // Bundled == inside the app's own data directory.
        const auto pathStr = path.string();
        const auto dataStr = dataDir.string();
        const bool bundled = !dataStr.empty() && pathStr.rfind(dataStr, 0) == 0;
        std::cout << "  " << label << ": " << pathStr
                  << (exists ? (bundled ? "  [bundled]" : "  [SYSTEM - this machine will not match the others]")
                             : "  [MISSING - falling back further]")
                  << '\n';
      };
      std::cout << "fonts:\n";
      report("sans ", deckboy::core::Paths::FontName::Sans);
      report("mono ", deckboy::core::Paths::FontName::Mono);
      report("pixel", deckboy::core::Paths::FontName::Pixel);
    }
    {
      std::cout << "presentation converters:\n";
      std::istringstream lines(deckboy::platform::presentationConvertersReport());
      for (std::string line; std::getline(lines, line);) std::cout << "  " << line << '\n';
    }
    SDL_Quit();
    return 0;
  }

  static int runSyncPopTest() {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
      std::cout << "sync-pop-test: SDL init failed: " << SDL_GetError() << '\n';
      return 1;
    }
    SDL_AudioSpec spec {};
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    spec.freq = 48000;
    SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(
      SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!stream) {
      std::cout << "sync-pop-test: no audio device: " << SDL_GetError() << '\n';
      SDL_Quit();
      return 1;
    }
    std::size_t tapSamples = 0;
    MediaEngine engine(nullptr, stream,
                       [&tapSamples](const std::vector<std::int16_t>& samples) {
                         tapSamples += samples.size();
                       });
    Cue cue;
    cue.kind = CueKind::Pattern;
    cue.name = "sync-pop-test";
    cue.path = "pattern://pocket-test";
    cue.width = 320;
    cue.height = 180;
    cue.audioEnabled = true;
    engine.loadCue(&cue, true);
    int maxQueued = 0;
    Uint64 start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 2500) {
      engine.update();
      maxQueued = std::max(maxQueued, SDL_GetAudioStreamQueued(stream));
      SDL_Delay(4);
    }
    engine.stopAll();
    SDL_DestroyAudioStream(stream);
    SDL_Quit();
    std::cout << "sync-pop-test: tap-samples=" << tapSamples
              << " max-queued-bytes=" << maxQueued
              << " => " << ((tapSamples > 0 && maxQueued > 0) ? "PASS (pop path works)"
                                                              : "FAIL (synth path broken)")
              << '\n';
    return (tapSamples > 0 && maxQueued > 0) ? 0 : 1;
  }
