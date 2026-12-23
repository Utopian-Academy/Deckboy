  // ── THE SPOKEN COUNTDOWN ────────────────────────────────────────────────
  //
  // The time left on the cue on air, said aloud on a sound device of its own
  // ("thirty ... ten ... five, four, three, two, one"), for a stage manager
  // or a presenter on headphones. James, 2026-11-28 (in-chat): the quick
  // ON/OFF is a chip beside the OUTPUT chip; the voice is our tract voice (a
  // lesson character or CUSTOM) or one of the computer's own; the setup is
  // the MACHINE's, in <state dir>/spoken-countdown.txt, never in a show.
  //
  // What it counts is what the countdown plate shows: the focused playlist's
  // cue on air, its length less its position. The numbers are rendered once
  // per voice on a worker thread and kept, so saying one is a copy.

  struct SpokenClips {
    std::atomic<bool> ready {false};
    std::map<int, std::vector<float>> clips;   // mono, kAudioRate
    std::string why;                           // set when the voice could not speak
  };

  deckboy::countdown::Settings spoken_;
  bool spokenLoaded_ = false;
  SDL_AudioStream* spokenStream_ = nullptr;
  std::string spokenStreamDevice_;          // the device asked for when it was opened
  bool spokenDeviceMissing_ = false;        // asked for a device that is not here
  std::shared_ptr<SpokenClips> spokenClips_;
  std::string spokenClipsKey_;
  double spokenLastRemaining_ = -1.0;
  const void* spokenLastEngine_ = nullptr;
  const void* spokenLastCue_ = nullptr;
  int spokenLastSaid_ = 0;
  int spokenSaidCount_ = 0;
  // The computer's voices, listed once on a worker thread (it can take a moment).
  struct SpokenVoiceList {
    std::atomic<bool> ready {false};
    std::vector<deckboy::platform::SystemVoice> voices;
  };
  std::shared_ptr<SpokenVoiceList> spokenVoiceList_;

  static fs::path spokenSettingsPath() { return Paths::stateDir() / "spoken-countdown.txt"; }

  deckboy::countdown::Settings& spokenSettings() {
    if (!spokenLoaded_) {
      spokenLoaded_ = true;
      std::ifstream in(spokenSettingsPath(), std::ios::binary);
      if (in) {
        std::stringstream text;
        text << in.rdbuf();
        spoken_ = deckboy::countdown::parse(text.str());
      }
    }
    return spoken_;
  }

  void saveSpokenSettings() {
    std::error_code ec;
    fs::create_directories(Paths::stateDir(), ec);
    std::ofstream out(spokenSettingsPath(), std::ios::binary | std::ios::trunc);
    if (!out) {
      triggerToast("spoken countdown: couldn't save its setup", ToastKind::Warning, kToastReadableMs);
      return;
    }
    out << deckboy::countdown::serialize(spoken_);
  }

  // The voice's name as the operator sees it.
  std::string spokenVoiceLabel() {
    const std::string& v = spokenSettings().voice;
    if (!deckboy::countdown::isSystemVoice(v)) return v;
    const std::string id = v.substr(7);
    if (spokenVoiceList_ && spokenVoiceList_->ready.load()) {
      for (const auto& sv : spokenVoiceList_->voices) {
        if (sv.id == id) return sv.language.empty() ? sv.name : sv.name + " (" + sv.language + ")";
      }
    }
    return id;
  }

  void listSpokenSystemVoices() {
    if (spokenVoiceList_) return;
    auto list = std::make_shared<SpokenVoiceList>();
    spokenVoiceList_ = list;
    std::thread([list] {
      list->voices = deckboy::platform::systemVoices();
      list->ready.store(true);
    }).detach();
  }

  // Render every number in the current voice, when the voice or the numbers change.
  void refreshSpokenClips() {
    const auto& s = spokenSettings();
    const std::string key = s.voice + "|" + std::to_string(s.pitchHz) + "|" + std::to_string(s.size) + "|" +
                            std::to_string(s.breath) + "|" + deckboy::countdown::numbersText(s.numbers);
    if (key == spokenClipsKey_ && spokenClips_) return;
    spokenClipsKey_ = key;
    auto clips = std::make_shared<SpokenClips>();
    spokenClips_ = clips;
    const deckboy::countdown::Settings settings = s;
    std::thread([clips, settings] {
      try {
        if (deckboy::countdown::isSystemVoice(settings.voice)) {
          // A system voice reads the digits in its own language.
          for (int n : settings.numbers) {
            std::vector<float> samples;
            std::string why;
            if (!deckboy::platform::renderSystemVoice(settings.voice.substr(7), std::to_string(n), kAudioRate,
                                                      samples, why)) {
              clips->why = why;
              break;
            }
            deckboy::countdown::trimSilence(samples, kAudioRate);
            clips->clips[n] = std::move(samples);
          }
        } else {
          const deckboy::voice::VoiceParams vp = spokenTractVoice(settings);
          for (int n : settings.numbers) {
            std::vector<float> samples = deckboy::voice::speak(deckboy::countdown::englishWords(n), vp, kAudioRate).samples;
            deckboy::countdown::trimSilence(samples, kAudioRate);
            clips->clips[n] = std::move(samples);
          }
        }
      } catch (const std::exception& e) {
        clips->why = e.what();
      }
      clips->ready.store(true);
    }).detach();
  }

  void closeSpokenStream() {
    if (spokenStream_) {
      SDL_DestroyAudioStream(spokenStream_);
      spokenStream_ = nullptr;
    }
    spokenStreamDevice_.clear();
  }

  // Its own stream, on its own device: never the programme's, never the
  // desk sounds'. A device that is not here plays on the system output and
  // the Settings card says so.
  bool ensureSpokenStream() {
    const std::string& want = spokenSettings().device;
    if (spokenStream_ && spokenStreamDevice_ == want) return true;
    closeSpokenStream();
    SDL_AudioSpec spec {};
    spec.freq = kAudioRate;
    spec.format = SDL_AUDIO_F32;
    spec.channels = 1;
    SDL_AudioDeviceID target = audioPlaybackDeviceIdForName(want);
    spokenDeviceMissing_ = target == 0;
    if (target == 0) target = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    spokenStream_ = SDL_OpenAudioDeviceStream(target, &spec, nullptr, nullptr);
    if (!spokenStream_ && target != SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) {
      spokenDeviceMissing_ = true;
      spokenStream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    }
    spokenStreamDevice_ = want;
    return spokenStream_ != nullptr;
  }

  // Say one number now. A new number cuts off the one before: "four" is
  // never late because "five" was still talking.
  bool saySpokenNumber(int n) {
    ++spokenNumbersSaid_;
    refreshSpokenClips();
    if (!spokenClips_ || !spokenClips_->ready.load()) return false;
    const auto found = spokenClips_->clips.find(n);
    if (found == spokenClips_->clips.end() || found->second.empty()) return false;
    if (!ensureSpokenStream()) return false;
    const float gain = static_cast<float>(std::clamp(spokenSettings().volume, 0, 100)) / 100.0f;
    std::vector<float> pcm(found->second.size());
    for (std::size_t i = 0; i < pcm.size(); ++i) pcm[i] = std::clamp(found->second[i] * gain, -1.0f, 1.0f);
    SDL_ClearAudioStream(spokenStream_);
    SDL_PutAudioStreamData(spokenStream_, pcm.data(), static_cast<int>(pcm.size() * sizeof(float)));
    deckboySetAudioPaused(spokenStream_, false);
    spokenLastSaid_ = n;
    ++spokenSaidCount_;
    // For tools/check_spoken_countdown.py: what was said, and when.
    if (const char* log = std::getenv("DECKBOY_SPOKEN_LOG"); log && *log) {
      if (std::FILE* f = std::fopen(log, "ab")) {
        std::fprintf(f, "said %d remaining %.3f samples %zu gain %.2f ms %llu\n", n, spokenLastRemaining_,
                     pcm.size(), static_cast<double>(gain), static_cast<unsigned long long>(SDL_GetTicks()));
        std::fclose(f);
      }
    }
    return true;
  }

  // Once a tick, from the update loop.
  void serviceSpokenCountdown() {
    serviceSpokenTry();
    auto& s = spokenSettings();
    if (!s.on) {
      // Off: let go of the device once whatever TRY IT queued has played.
      if (spokenStream_ && !spokenTry_ && SDL_GetAudioStreamQueued(spokenStream_) <= 0) closeSpokenStream();
      spokenLastRemaining_ = -1.0;
      return;
    }
    refreshSpokenClips();
    const MediaEngine* engine = focusedMediaEngine();
    const Cue* cue = activeCuePtr();
    const double duration = engine ? engine->duration() : 0.0;
    if (!engine || !cue || duration <= 0.0) {
      spokenLastRemaining_ = -1.0;
      spokenLastEngine_ = nullptr;
      spokenLastCue_ = nullptr;
      return;
    }
    // In the room's seconds, not the file's: a cue at 2x says "five" five
    // real seconds before it ends (measured: before this it said all five
    // numbers in the last 2.5 s).
    const double remaining = engine->roomSecondsLeft(duration, engine->position());
    // A new cue (or a new engine: the deck hands its engine to the outgoing
    // tail on a take) starts the count again rather than comparing with the old one.
    if (engine != spokenLastEngine_ || cue != spokenLastCue_) {
      spokenLastEngine_ = engine;
      spokenLastCue_ = cue;
      spokenLastRemaining_ = remaining;
      return;
    }
    const double before = spokenLastRemaining_;
    spokenLastRemaining_ = deckboy::countdown::nextBefore(before, remaining);
    if (before < 0.0) return;
    if (const auto n = deckboy::countdown::due(before, remaining, s.numbers)) saySpokenNumber(*n);
  }

  void setSpokenOn(bool on) {
    spokenSettings().on = on;
    saveSpokenSettings();
    spokenLastRemaining_ = -1.0;
    if (on) refreshSpokenClips();
    triggerToast(on ? "spoken countdown on" : "spoken countdown off");
    playUiSound(UiSoundEffect::Toggle);
  }

  // What the Settings card and SPOKEN STATUS say under the rows.
  std::string spokenStatusText() {
    const auto& s = spokenSettings();
    if (spokenClips_ && spokenClips_->ready.load() && !spokenClips_->why.empty()) {
      return deckboy::core::i18n::format("the voice can't speak: {1}", {spokenClips_->why});
    }
    if (s.numbers.empty()) return "no numbers to say";
    if (s.on && spokenDeviceMissing_ && !s.device.empty()) {
      return deckboy::core::i18n::format("{1} is not connected: on the system output", {s.device});
    }
    return deckboy::core::i18n::format("says {1} as the cue on air runs out",
                                       {deckboy::countdown::numbersText(s.numbers)});
  }

  // The tract voice as set: a cast character, or CUSTOM's three numbers.
  static deckboy::voice::VoiceParams spokenTractVoice(const deckboy::countdown::Settings& settings) {
    if (settings.voice != "CUSTOM") return deckboy::voice::castVoice(settings.voice);
    deckboy::voice::VoiceParams vp;
    vp.pitchHz = settings.pitchHz;
    vp.tractScale = settings.size;
    vp.tenseness = 1.0 - settings.breath;
    return vp;
  }

  // TRY IT: "three, two, one" in the voice as set, on the device as set,
  // whether or not the countdown is on -- so the operator hears the choice.
  std::shared_ptr<SpokenClips> spokenTry_;
  int spokenTriesMade_ = 0;     // TRY IT presses this session (its lesson waits for one)
  int spokenNumbersSaid_ = 0;   // numbers said aloud this session (its lesson listens for one)

  void trySpokenVoice() {
    ++spokenTriesMade_;
    auto clips = std::make_shared<SpokenClips>();
    spokenTry_ = clips;
    const deckboy::countdown::Settings settings = spokenSettings();
    std::thread([clips, settings] {
      std::vector<float> all;
      const int gap = kAudioRate / 4;
      for (int n : {3, 2, 1}) {
        std::vector<float> samples;
        if (deckboy::countdown::isSystemVoice(settings.voice)) {
          std::string why;
          if (!deckboy::platform::renderSystemVoice(settings.voice.substr(7), std::to_string(n), kAudioRate,
                                                    samples, why)) {
            clips->why = why;
            break;
          }
        } else {
          samples = deckboy::voice::speak(deckboy::countdown::englishWords(n), spokenTractVoice(settings),
                                          kAudioRate).samples;
        }
        deckboy::countdown::trimSilence(samples, kAudioRate);
        all.insert(all.end(), samples.begin(), samples.end());
        all.insert(all.end(), static_cast<std::size_t>(gap), 0.0f);
      }
      clips->clips[0] = std::move(all);
      clips->ready.store(true);
    }).detach();
  }

  // Each tick: play TRY IT once it is rendered.
  void serviceSpokenTry() {
    if (!spokenTry_ || !spokenTry_->ready.load()) return;
    std::shared_ptr<SpokenClips> done = std::move(spokenTry_);
    spokenTry_.reset();
    if (!done->why.empty()) {
      triggerToast(deckboy::core::i18n::format("the voice can't speak: {1}", {done->why}), ToastKind::Warning,
                   kToastReadableMs);
      return;
    }
    if (!ensureSpokenStream()) {
      triggerToast("spoken countdown: no sound device", ToastKind::Warning, kToastReadableMs);
      return;
    }
    const std::vector<float>& line = done->clips[0];
    const float gain = static_cast<float>(std::clamp(spokenSettings().volume, 0, 100)) / 100.0f;
    std::vector<float> pcm(line.size());
    for (std::size_t i = 0; i < pcm.size(); ++i) pcm[i] = std::clamp(line[i] * gain, -1.0f, 1.0f);
    SDL_ClearAudioStream(spokenStream_);
    SDL_PutAudioStreamData(spokenStream_, pcm.data(), static_cast<int>(pcm.size() * sizeof(float)));
    deckboySetAudioPaused(spokenStream_, false);
    if (const char* log = std::getenv("DECKBOY_SPOKEN_LOG"); log && *log) {
      if (std::FILE* f = std::fopen(log, "ab")) {
        std::fprintf(f, "try samples %zu gain %.2f\n", pcm.size(), static_cast<double>(gain));
        std::fclose(f);
      }
    }
  }

  // The voices the Voice row offers: the cast, CUSTOM, then this computer's.
  std::vector<std::pair<std::string, std::string>> spokenVoiceChoices() {
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::string& name : voiceCastNames()) out.push_back({name, name});
    if (spokenVoiceList_ && spokenVoiceList_->ready.load()) {
      for (const auto& sv : spokenVoiceList_->voices) {
        out.push_back({"system:" + sv.id, sv.language.empty() ? sv.name : sv.name + " (" + sv.language + ")"});
      }
    }
    return out;
  }

  void setSpokenVoice(const std::string& voice) {
    spokenSettings().voice = voice;
    saveSpokenSettings();
    refreshSpokenClips();
  }

  void setSpokenNumber(double deckboy::countdown::Settings::*field, double value) {
    spokenSettings().*field = value;
    saveSpokenSettings();
    refreshSpokenClips();
  }

  // The card's rows. False for any other action, so the settings chain goes on.
  bool handleSpokenSettingsClick(int action, const SDL_Rect& rect) {
    auto& s = spokenSettings();
    using Choices = std::vector<std::pair<std::string, std::string>>;
    if (action == kSettingsActionSpokenToggle) {
      setSpokenOn(!s.on);
    } else if (action == kSettingsActionSpokenVoice) {
      listSpokenSystemVoices();
      openDropdown("settings.spoken_voice", rect, spokenVoiceChoices(), s.voice,
                   [this](const std::string& value) { setSpokenVoice(value); });
    } else if (action == kSettingsActionSpokenDevice) {
      Choices choices;
      for (const auto& name : outputAudioDeviceChoices()) {
        choices.push_back({name, name.empty() ? std::string("(system default)") : name});
      }
      openDropdown("settings.spoken_device", rect, choices, s.device, [this](const std::string& value) {
        spokenSettings().device = value;
        saveSpokenSettings();
        closeSpokenStream();   // opened again on the new device when next needed
      });
    } else if (action == kSettingsActionSpokenVolume) {
      Choices choices;
      for (int v = 100; v >= 10; v -= 10) choices.push_back({std::to_string(v), std::to_string(v) + "%"});
      openDropdown("settings.spoken_volume", rect, choices, std::to_string(s.volume),
                   [this](const std::string& value) {
                     spokenSettings().volume = std::clamp(std::atoi(value.c_str()), 0, 100);
                     saveSpokenSettings();
                   });
    } else if (action == kSettingsActionSpokenNumbers) {
      openInlineTextEditor("settings.spoken_numbers", "Numbers to say",
                           "Seconds left to say, largest first, e.g. 30 10 5 4 3 2 1",
                           deckboy::countdown::numbersText(s.numbers), [this](const std::string& value) {
                             spokenSettings().numbers = deckboy::countdown::parseNumbers(value);
                             saveSpokenSettings();
                             refreshSpokenClips();
                           });
    } else if (action == kSettingsActionSpokenTry) {
      trySpokenVoice();
    } else if (action == kSettingsActionSpokenPitch) {
      Choices choices;
      for (int hz : {70, 90, 110, 140, 170, 200, 240, 300}) {
        choices.push_back({std::to_string(hz), std::to_string(hz) + " Hz"});
      }
      openDropdown("settings.spoken_pitch", rect, choices, std::to_string(static_cast<int>(std::lround(s.pitchHz))),
                   [this](const std::string& value) {
                     setSpokenNumber(&deckboy::countdown::Settings::pitchHz,
                                     std::clamp(deckboy::core::utils::finiteAtofD(value.c_str()), 50.0, 400.0));
                   });
    } else if (action == kSettingsActionSpokenSize) {
      Choices choices;
      for (const char* v : {"0.80", "0.90", "1.00", "1.10", "1.25"}) choices.push_back({v, v});
      openDropdown("settings.spoken_size", rect, choices, fmtFloat(s.size, 2), [this](const std::string& value) {
        setSpokenNumber(&deckboy::countdown::Settings::size, std::clamp(deckboy::core::utils::finiteAtofD(value.c_str()), 0.8, 1.25));
      });
    } else if (action == kSettingsActionSpokenBreath) {
      Choices choices;
      for (int v = 0; v <= 100; v += 20) choices.push_back({std::to_string(v), std::to_string(v) + "%"});
      openDropdown("settings.spoken_breath", rect, choices,
                   std::to_string(static_cast<int>(std::lround(s.breath * 100.0))),
                   [this](const std::string& value) {
                     setSpokenNumber(&deckboy::countdown::Settings::breath,
                                     std::clamp(deckboy::core::utils::finiteAtofD(value.c_str()) / 100.0, 0.0, 1.0));
                   });
    } else {
      return false;
    }
    return true;
  }

  // SPOKEN -- the spoken countdown over the remote (Companion, TCP).
  void handleSpokenCommand(const std::vector<std::string>& parts) {
    auto& s = spokenSettings();
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
    // Everything after the sub-command, as typed: device and voice names have spaces.
    std::string rest;
    for (std::size_t i = 2; i < parts.size(); ++i) rest += (rest.empty() ? "" : " ") + parts[i];
    auto number = [&](double lo, double hi, double& out) {
      try {
        std::size_t used = 0;
        out = deckboy::core::utils::finiteStod(rest, &used);
        return used == rest.size() && std::isfinite(out) && out >= lo && out <= hi;
      } catch (...) {
        return false;
      }
    };
    if (sub == "STATUS") {
      const bool ready = spokenClips_ && spokenClips_->ready.load();
      remoteCommandDetail_ = std::string(s.on ? "on" : "off") + " voice=\"" + s.voice + "\" device=\"" + s.device +
                             "\" volume=" + std::to_string(s.volume) + " numbers=\"" +
                             deckboy::countdown::numbersText(s.numbers) + "\" ready=" + (ready ? "1" : "0") +
                             " said=" + std::to_string(spokenSaidCount_) + " last=" + std::to_string(spokenLastSaid_) +
                             " status=\"" + spokenStatusText() + "\"";
      return;
    }
    if (sub == "ON" || sub == "OFF") {
      setSpokenOn(sub == "ON");
      remoteCommandDetail_ = sub == "ON" ? "on" : "off";
      return;
    }
    if (sub == "VOICES") {
      listSpokenSystemVoices();
      if (!spokenVoiceList_->ready.load()) {
        remoteCommandDetail_ = "listing; ask again";
        return;
      }
      std::string list = std::to_string(spokenVoiceList_->voices.size()) + " system voices";
      for (const auto& sv : spokenVoiceList_->voices) list += "; system:" + sv.id + " = " + sv.name;
      remoteCommandDetail_ = list;
      return;
    }
    if (sub == "VOICE") {
      std::string voice = voiceCastMatch(rest);
      if (voice.empty() && rest.rfind("system:", 0) == 0 && rest.size() > 7) voice = rest;
      if (voice.empty()) {
        failRemoteCommand("SPOKEN: VOICE expects a character, CUSTOM, or system:<id> (SPOKEN VOICES lists them)");
        return;
      }
      setSpokenVoice(voice);
      remoteCommandDetail_ = "voice " + voice;
      return;
    }
    if (sub == "DEVICE") {
      const std::string device = toUpper(rest) == "DEFAULT" ? std::string() : rest;
      if (!device.empty() && audioPlaybackDeviceIdForName(device) == 0) {
        failRemoteCommand("SPOKEN: no sound device called " + device);
        return;
      }
      s.device = device;
      saveSpokenSettings();
      closeSpokenStream();
      remoteCommandDetail_ = device.empty() ? "the system output" : device;
      return;
    }
    if (sub == "VOLUME") {
      double v = 0.0;
      if (!number(0.0, 100.0, v)) {
        failRemoteCommand("SPOKEN: VOLUME expects 0-100");
        return;
      }
      s.volume = static_cast<int>(std::lround(v));
      saveSpokenSettings();
      remoteCommandDetail_ = "volume " + std::to_string(s.volume);
      return;
    }
    if (sub == "NUMBERS") {
      const std::vector<int> numbers = deckboy::countdown::parseNumbers(rest);
      if (numbers.empty()) {
        failRemoteCommand("SPOKEN: NUMBERS expects seconds to say, e.g. 30 10 5 4 3 2 1");
        return;
      }
      s.numbers = numbers;
      saveSpokenSettings();
      refreshSpokenClips();
      remoteCommandDetail_ = "numbers " + deckboy::countdown::numbersText(numbers);
      return;
    }
    if (sub == "PITCH" || sub == "SIZE" || sub == "BREATH") {
      double v = 0.0;
      const bool ok = sub == "PITCH" ? number(50.0, 400.0, v) : sub == "SIZE" ? number(0.8, 1.25, v)
                                                                              : number(0.0, 100.0, v);
      if (!ok) {
        failRemoteCommand(sub == "PITCH" ? "SPOKEN: PITCH expects 50-400 Hz"
                          : sub == "SIZE" ? "SPOKEN: SIZE expects 0.8-1.25"
                                          : "SPOKEN: BREATH expects 0-100");
        return;
      }
      if (sub == "PITCH") setSpokenNumber(&deckboy::countdown::Settings::pitchHz, v);
      else if (sub == "SIZE") setSpokenNumber(&deckboy::countdown::Settings::size, v);
      else setSpokenNumber(&deckboy::countdown::Settings::breath, v / 100.0);
      remoteCommandDetail_ = toLower(sub) + " " + rest + (s.voice == "CUSTOM" ? "" : " (used with VOICE CUSTOM)");
      return;
    }
    if (sub == "TRY") {
      trySpokenVoice();
      remoteCommandDetail_ = "saying 3 2 1";
      return;
    }
    failRemoteCommand("SPOKEN: STATUS | ON | OFF | VOICE <name> | VOICES | DEVICE <name>|DEFAULT | VOLUME <0-100> | "
                      "NUMBERS <seconds> | PITCH | SIZE | BREATH | TRY");
  }
