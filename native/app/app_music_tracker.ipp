// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// app_music_tracker.ipp -- THE TRACKER'S MUSIC MODE on the desk.
//
// James 2026-12-21: "I'd like deckboy's tracker to be both? (two modes?)",
// "the ability to trigger videos at parity with pooptracker", "Music would be
// nice too", "Would it work as a normal tracker with audio as well?".
//
// The dashboard's TRACKER tab has two modes now. SHOW is the show-control
// grid it always was, untouched. MUSIC is a FastTracker 2 style tracker whose
// samples are clips: every note plays a video (or a sound file) at the note's
// speed, the channels mix, and the picture is the clips tiled, as PoopTracker
// (github.com/miratcan/pooptracker, WTFPL) does it. The song is
// core/music_tracker.hpp, the player core/music_engine.hpp, and the one song
// that plays now core/music_live.hpp.
//
// WHAT THIS MUST NEVER DO is touch a show that does not use it. Nothing here
// runs until the music mode is opened, a "tracker" source is taken on a deck,
// or a MUSIC verb arrives; the desk's music sound is a stream of its own on the
// system output, never the programme's or a deck's; and a deck carrying the
// tracker source takes its sound through the same path Surf's song does.
//
// Clips are decoded by the ffmpeg tool, region by region (at most 8 seconds,
// as PoopTracker allows), into memory: the sound at 48 kHz, the picture at 30
// frames a second no larger than 512 pixels. Held in memory, a stutter or a
// retrigger lands exactly on its tick, which a file decoder seeking on demand
// cannot promise.

  // ---- state ---------------------------------------------------------------
  // One decoded window of a file: up to 8 s from `start`.
  struct MusicRawClip {
    bool loading = true;
    std::string error;
    double seconds = 0.0;
    std::shared_ptr<const std::vector<float>> pcm;            // stereo 48 kHz, normalised
    std::shared_ptr<const deckboy::music::Picture> picture;   // null: a sound file
  };
  std::map<std::string, MusicRawClip> musicRaw_;                                   // by file|start
  std::map<std::string, std::shared_ptr<const deckboy::music::Sound>> musicSounds_;   // by file|start|end|amp
  // A new instrument from a file takes its length and hit from the file when
  // it has been read: its video, and that it still has the provisional 8 s.
  std::vector<std::string> musicAutoFit_;
  SDL_AudioStream* musicStream_ = nullptr;
  SDL_Texture* musicPreviewTex_ = nullptr;
  int musicPreviewTexW_ = 0, musicPreviewTexH_ = 0;
  std::vector<std::uint8_t> musicPreviewPixels_;
  deckboy::music::PictureMemory musicPreviewMemory_;   // what this little picture's effects remember
  int musicPattern_ = 0;    // the pattern being edited
  int musicRow_ = 0;
  int musicCh_ = 0;
  int musicField_ = 0;      // 0 note, 1-2 instrument, 3-4 volume, 5 effect, 6-7 parameter
  int musicFirstCh_ = 0;    // the first channel shown when they do not all fit
  int musicInst_ = 1;       // the instrument the note keys play
  int musicOctave_ = 4;
  int musicStep_ = 1;
  bool musicEdit_ = false;
  bool musicFollow_ = true;
  int musicOrderPos_ = 0;
  bool musicSelecting_ = false;
  int musicSelR0_ = 0, musicSelC0_ = 0, musicSelR1_ = 0, musicSelC1_ = 0;
  std::vector<std::vector<deckboy::music::Cell>> musicClipboard_;
  std::map<SDL_Keycode, int> musicHeldKeys_;   // a note key held -> its channel
  std::uint64_t musicLastAudioMs_ = 0;
  std::uint64_t musicStreamRetryMs_ = 0;
  int musicPlays_ = 0;   // every start, song or pattern
  bool musicRendering_ = false;
  std::string musicRenderResult_;
  std::atomic<int> musicRenderPercent_ {-1};   // of the pictures; -1 until the first
  std::shared_ptr<deckboy::music::PluginRack> musicRenderRack_;   // the render's own plugins

  enum MusicBtn : int {
    kMbModeShow = 1, kMbModeMusic, kMbPlaySong, kMbPlayPattern, kMbStop, kMbEdit, kMbFollow,
    kMbBpmDec, kMbBpmInc, kMbBpmType, kMbSpeedDec, kMbSpeedInc, kMbOctDec, kMbOctInc, kMbStepDec, kMbStepInc,
    kMbPatPrev, kMbPatNext, kMbPatNew, kMbPatDup, kMbPatDel, kMbPatLen, kMbChanAdd, kMbChanDel,
    kMbChanMute, kMbChanSolo, kMbOrderSelect, kMbOrderIns, kMbOrderDel, kMbOrderUp, kMbOrderDown,
    kMbOrderPatDec, kMbOrderPatInc, kMbCell, kMbInstSelect, kMbInstNew, kMbInstLoad, kMbInstDel, kMbInstDup,
    kMbInstField, kMbInstAutoHit, kMbInstAutoTune, kMbInstFit, kMbInstPlayHit, kMbInstPlayStart, kMbImport, kMbDemo,
    kMbShape, kMbTitle, kMbRender,
    // the mix panel (app_music_mixer.ipp)
    kMbMixOpen, kMbMixStrip, kMbMixAddSend, kMbMixDelSend, kMbMixSendName, kMbMixAdd, kMbMixPlugin, kMbMixOn,
    kMbMixDel, kMbMixLeft, kMbMixRight, kMbMixGain, kMbMixSend, kMbMixKnob, kMbMixView, kMbMixFader, kMbMixPan, kMbMixFeed,
    kMbPicShow, kMbPicAdd, kMbPicOn, kMbPicDel, kMbPicLeft, kMbPicRight, kMbPicKnob, kMbPicChoice, kMbPicWave,
    kMbInstPlugin, kMbInstKnob,
  };
  enum MusicField : int {
    kMfName = 0, kMfFile, kMfTune, kMfVol, kMfRev, kMfStart, kMfEnd, kMfHit, kMfLoop, kMfLoopStart, kMfLoopEnd,
    kMfA, kMfD, kMfS, kMfR, kMfAv,
  };
  static int musicParam(int code, int value = 0) { return (code << 16) | (value & 0xFFFF); }

  // ---- the song --------------------------------------------------------------
  deckboy::music::Song& musicSong() { return project_.music; }

  bool musicTrackerOpen() const {
    return dashboardOverlayOpen_ && project_.dashboardMode == 1 && project_.trackerMusicMode;
  }
  bool musicTrackerHasKeys() const {
    return musicTrackerOpen() && !inlineEditor_.open && !settingsOpen_ && !dropdown_.open && !codeEditor_.open &&
           !shortcutsOverlayOpen_;
  }

  // Every pattern as wide as the channel list, at least one pattern, the
  // order inside the patterns, the cursor inside the song.
  void musicNormalise() {
    auto& s = musicSong();
    if (s.channels.empty()) s.channels.resize(1);
    if (s.channelCount() > deckboy::music::kMaxChannels) s.channels.resize(deckboy::music::kMaxChannels);
    if (s.patterns.empty()) s.patterns.push_back(deckboy::music::newPattern(64, s.channelCount()));
    deckboy::music::fitChannels(s);
    const int np = static_cast<int>(s.patterns.size());
    if (s.order.empty()) s.order.push_back(0);
    for (int& o : s.order) o = std::clamp(o, 0, np - 1);
    musicPattern_ = std::clamp(musicPattern_, 0, np - 1);
    const int rows = static_cast<int>(s.patterns[static_cast<std::size_t>(musicPattern_)].rows.size());
    musicRow_ = std::clamp(musicRow_, 0, std::max(0, rows - 1));
    musicCh_ = std::clamp(musicCh_, 0, s.channelCount() - 1);
    musicField_ = std::clamp(musicField_, 0, 7);
    musicOrderPos_ = std::clamp(musicOrderPos_, 0, static_cast<int>(s.order.size()) - 1);
    musicInst_ = std::clamp(musicInst_, 1, std::max(1, static_cast<int>(s.instruments.size())));
  }

  deckboy::music::Pattern& musicPat() {
    musicNormalise();
    return musicSong().patterns[static_cast<std::size_t>(musicPattern_)];
  }

  void musicChanged() {
    markProjectDirty();
    auto& live = deckboy::music::Live::get();
    std::lock_guard<std::mutex> lock(live.mutex());
    live.engine().tempoChanged();
  }

  // An instrument's file, as a path on this machine: relative to the show.
  std::string musicFilePath(const std::string& video) const {
    if (video.empty()) return {};
    fs::path p(video);
    if (p.is_relative() && !currentProjectFile_.empty()) p = currentProjectFile_.parent_path() / p;
    return p.string();
  }

  static std::string musicRawKey(const std::string& file, double start) {
    char b[48];
    std::snprintf(b, sizeof(b), "|%.3f", start);
    return file + b;
  }

  // ---- reading clips ---------------------------------------------------------
  // The window [start, start + 8 s] of a file, sound and picture, on a thread
  // of its own. The ffmpeg tool rather than the in-process decoder: it turns a
  // phone's portrait video upright, reads any format the desk can import, and
  // costs the show's own decoders nothing.
  void musicRequestRaw(const std::string& file, double start) {
    const std::string key = musicRawKey(file, start);
    if (musicRaw_.count(key)) return;
    musicRaw_[key] = MusicRawClip {};
    App* app = this;
    std::thread([app, key, file, start]() {
      MusicRawClip clip;
      clip.loading = false;
      char ss[32], len[32];
      std::snprintf(ss, sizeof(ss), "%.3f", start);
      std::snprintf(len, sizeof(len), "%.3f", deckboy::music::kMaxInstrumentSeconds);
      // The sound: stereo floats at 48 kHz.
      std::vector<float> pcm;
      {
        ChildProcess ff;
        if (spawnProcess(ff, {"ffmpeg", "-v", "error", "-ss", ss, "-t", len, "-i", file, "-vn", "-ac", "2", "-ar", "48000",
                              "-f", "f32le", "-"},
                         SpawnOptions::pipedStdout()) &&
            ff.readFd >= 0) {
          std::vector<std::uint8_t> bytes;
          std::uint8_t buf[65536];
          for (;;) {
            const int n = readSome(ff.readFd, buf, sizeof(buf));
            if (n <= 0) break;
            bytes.insert(bytes.end(), buf, buf + n);
            if (bytes.size() > 48000u * 8u * 10u) break;   // 10 s: more than any window
          }
          ff.finish(5000);
          pcm.resize(bytes.size() / 8 * 2);
          if (!pcm.empty()) std::memcpy(pcm.data(), bytes.data(), pcm.size() * sizeof(float));
        } else {
          clip.error = "could not start ffmpeg";
        }
      }
      // The picture: 30 frames a second, no side over 512, as PPM frames
      // (each says its own size, so no probe is needed first).
      auto picture = std::make_shared<deckboy::music::Picture>();
      if (!isAudioPath(fs::path(file))) {
        ChildProcess ff;
        if (spawnProcess(ff, {"ffmpeg", "-v", "error", "-ss", ss, "-t", len, "-i", file, "-an", "-vf",
                              "fps=30,scale=512:512:force_original_aspect_ratio=decrease", "-f", "image2pipe",
                              "-vcodec", "ppm", "-"},
                         SpawnOptions::pipedStdout()) &&
            ff.readFd >= 0) {
          std::vector<std::uint8_t> bytes;
          std::uint8_t buf[65536];
          std::size_t at = 0;
          int index = 0;
          bool reading = true;
          while (reading) {
            const int n = readSome(ff.readFd, buf, sizeof(buf));
            if (n <= 0) reading = false;
            else bytes.insert(bytes.end(), buf, buf + n);
            // Whole frames out of what has arrived.
            for (;;) {
              std::size_t p = at;
              int field[3] = {0, 0, 0};
              if (bytes.size() < p + 2 || bytes[p] != 'P' || bytes[p + 1] != '6') break;
              p += 2;
              bool ok = true;
              for (int f = 0; f < 3 && ok; ++f) {
                while (p < bytes.size() && std::isspace(bytes[p])) ++p;
                if (p >= bytes.size()) { ok = false; break; }
                if (!std::isdigit(bytes[p])) { reading = false; ok = false; break; }
                while (p < bytes.size() && std::isdigit(bytes[p])) field[f] = field[f] * 10 + (bytes[p++] - '0');
                if (p >= bytes.size()) ok = false;
              }
              if (!ok) break;
              ++p;   // the one white space before the pixels
              const std::size_t size = static_cast<std::size_t>(field[0]) * static_cast<std::size_t>(field[1]) * 3u;
              if (field[0] <= 0 || field[1] <= 0 || field[2] != 255) { reading = false; break; }
              if (bytes.size() < p + size) break;
              deckboy::music::Picture::Frame frame;
              frame.t = start + index / 30.0;
              frame.w = field[0];
              frame.h = field[1];
              frame.rgba.resize(static_cast<std::size_t>(frame.w) * static_cast<std::size_t>(frame.h) * 4u);
              for (std::size_t i = 0, j = p; i < static_cast<std::size_t>(frame.w) * static_cast<std::size_t>(frame.h); ++i, j += 3) {
                frame.rgba[i * 4] = bytes[j];
                frame.rgba[i * 4 + 1] = bytes[j + 1];
                frame.rgba[i * 4 + 2] = bytes[j + 2];
                frame.rgba[i * 4 + 3] = 255;
              }
              picture->frames.push_back(std::move(frame));
              ++index;
              at = p + size;
            }
            if (at > (1u << 22)) {   // drop what has been read
              bytes.erase(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
              at = 0;
            }
          }
          ff.finish(5000);
        }
      }
      clip.seconds = static_cast<double>(pcm.size() / 2) / 48000.0;
      if (clip.seconds <= 0.0 && !picture->frames.empty()) {
        // A video with no sound: silent, as long as its picture.
        clip.seconds = std::min(deckboy::music::kMaxInstrumentSeconds, picture->frames.size() / 30.0);
        pcm.assign(static_cast<std::size_t>(clip.seconds * 48000.0) * 2u, 0.0f);
      }
      if (clip.seconds <= 0.0 && clip.error.empty()) clip.error = "nothing could be read from it";
      deckboy::music::normalisePeak(pcm);
      clip.pcm = std::make_shared<const std::vector<float>>(std::move(pcm));
      if (!picture->frames.empty()) clip.picture = picture;
      std::lock_guard<std::mutex> lock(app->sdlDialogMutex_);
      app->sdlDialogActions_.emplace_back([app, key, clip]() { app->musicRawArrived(key, clip); });
    }).detach();
  }

  void musicRawArrived(const std::string& key, const MusicRawClip& clip) {
    musicRaw_[key] = clip;
    if (!clip.error.empty()) {
      triggerToast("tracker: " + clip.error, ToastKind::Warning, kToastReadableMs);
    }
    // A new instrument's length and hit, from the file.
    auto& s = musicSong();
    bool changed = false;
    for (auto it = musicAutoFit_.begin(); it != musicAutoFit_.end();) {
      bool done = false;
      for (auto& I : s.instruments) {
        if (I.video != *it || musicRawKey(musicFilePath(I.video), I.start) != key) continue;
        done = true;
        if (std::fabs(I.end - I.start - deckboy::music::kMaxInstrumentSeconds) > 0.0005 || clip.seconds <= 0.0) continue;
        I.end = std::round((I.start + std::max(0.001, clip.seconds - 0.0005)) * 1000.0) / 1000.0;
        if (clip.pcm) I.hit = std::round((I.start + deckboy::music::detectHit(*clip.pcm, 48000)) * 1000.0) / 1000.0;
        I.hit = std::clamp(I.hit, I.start, I.end);
        I.loopStart = I.hit;
        I.loopEnd = I.end;
        changed = true;
      }
      it = done ? musicAutoFit_.erase(it) : it + 1;
    }
    if (changed) markProjectDirty();
  }

  // What instrument n plays now: its region of the decoded window, amplified.
  deckboy::music::InstrumentMedia musicMediaFor(const deckboy::music::Instrument& I) {
    deckboy::music::InstrumentMedia m;
    const std::string file = musicFilePath(I.video);
    if (file.empty()) return m;
    const std::string rawKey = musicRawKey(file, I.start);
    auto raw = musicRaw_.find(rawKey);
    if (raw == musicRaw_.end()) {
      musicRequestRaw(file, I.start);
      return m;
    }
    if (raw->second.loading || !raw->second.pcm) return m;
    std::string key = rawKey;
    char b[32];
    std::snprintf(b, sizeof(b), "|%.3f", I.end);
    key += b;
    for (const auto& a : I.amp) key += "|" + std::to_string(a.a) + "-" + std::to_string(a.b);
    auto found = musicSounds_.find(key);
    if (found == musicSounds_.end()) {
      if (musicSounds_.size() > 128) musicSounds_.clear();
      auto sound = std::make_shared<deckboy::music::Sound>();
      sound->rate = 48000;
      const std::size_t frames = std::min(raw->second.pcm->size() / 2,
                                          static_cast<std::size_t>(std::max(0.0, I.end - I.start) * 48000.0 + 0.5));
      sound->pcm.assign(raw->second.pcm->begin(), raw->second.pcm->begin() + static_cast<std::ptrdiff_t>(frames * 2));
      deckboy::music::amplify(sound->pcm, I.amp);
      found = musicSounds_.emplace(key, sound).first;
    }
    m.sound = found->second;
    m.picture = raw->second.picture;
    return m;
  }

  // ---- the engine, once a tick --------------------------------------------------
  void serviceMusicTracker() {
    musicSyncMixer();
    if (musicRenderRack_ && !musicRendering_) musicRenderRack_.reset();   // its plugins close on this thread
    auto& live = deckboy::music::Live::get();
    const std::uint64_t now = SDL_GetTicks();
    std::lock_guard<std::mutex> lock(live.mutex());
    auto& engine = live.engine();
    // Nothing here runs for a show that never used the music mode.
    const bool inUse = musicTrackerOpen() || engine.playing() || live.deckListening(now) || engine.activeVoices() > 0 ||
                       engine.ringing() ||
                       musicStream_ != nullptr;
    if (!inUse) return;
    musicNormalise();
    engine.adoptSong(musicSong());
    live.setShape(project_.musicShape);
    const auto& s = musicSong();
    for (int i = 0; i < static_cast<int>(s.instruments.size()); ++i) {
      engine.setMedia(i + 1, musicMediaFor(s.instruments[static_cast<std::size_t>(i)]));
    }
    for (int ch = 0; ch < deckboy::music::kMaxChannels; ++ch) {
      // Mute belongs to the show's channels, kept on the song's channel name
      // list: the engine only follows.
      engine.setMuted(ch, ch < 32 && (project_.musicMuted & (1u << ch)) != 0u);
    }
    live.service(now);
    // THE DESK'S OWN SOUND, unless a deck is carrying the song.
    if (live.deckListening(now)) {
      if (musicStream_) SDL_ClearAudioStream(musicStream_);
      return;
    }
    const bool wantsSound = engine.playing() || engine.activeVoices() > 0 || engine.ringing();
    if (!wantsSound) {
      if (musicStream_ && !musicTrackerOpen() && now - musicLastAudioMs_ > 5000) {
        SDL_DestroyAudioStream(musicStream_);
        musicStream_ = nullptr;
      }
      return;
    }
    if (!musicStream_ && now < musicStreamRetryMs_) {
      live.advanceSilently(now);
      return;
    }
    if (!musicStream_) {
      SDL_AudioSpec spec {};
      spec.freq = 48000;
      spec.format = SDL_AUDIO_F32;
      spec.channels = 2;
      const SDL_AudioDeviceID target = systemDefaultPlaybackTarget();
      musicStream_ = SDL_OpenAudioDeviceStream(target, &spec, nullptr, nullptr);
      if (!musicStream_ && target != SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) {
        musicStream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
      }
      if (!musicStream_) {
        // No device to play it on: the song keeps time all the same, and the
        // device is asked for again in a couple of seconds, not every frame.
        musicStreamRetryMs_ = now + 2000;
        std::cerr << "music tracker: no sound device for the desk (" << SDL_GetError() << ")" << std::endl;
        live.advanceSilently(now);
        return;
      }
      deckboySetAudioPaused(musicStream_, false);
    }
    musicLastAudioMs_ = now;
    // A tenth of a second ahead: little enough that a key is heard at once,
    // enough that a slow frame does not starve the device.
    constexpr int kChunk = 512;
    std::vector<float> buf(kChunk * 2);
    double queued = SDL_GetAudioStreamQueued(musicStream_) / 8.0 / 48000.0;
    int guard = 0;
    while (queued < 0.1 && guard++ < 32) {
      live.pullForDesk(buf.data(), kChunk, queued, now);
      SDL_PutAudioStreamData(musicStream_, buf.data(), static_cast<int>(buf.size() * sizeof(float)));
      queued += static_cast<double>(kChunk) / 48000.0;
    }
  }

  // ---- transport ---------------------------------------------------------------
  void musicPlay(bool pattern, bool fromCursor = false) {
    musicNormalise();
    ++musicPlays_;   // the tracker lesson's "press > SONG" sees a new start
    auto& live = deckboy::music::Live::get();
    std::lock_guard<std::mutex> lock(live.mutex());
    live.clearStartedByDeck();
    auto& engine = live.engine();
    engine.adoptSong(musicSong());
    engine.setLoopPattern(musicPattern_);
    if (pattern) {
      engine.play(deckboy::music::Engine::Mode::Pattern, 0, fromCursor ? musicRow_ : 0);
    } else {
      int from = 0;
      if (fromCursor) {
        const auto& order = musicSong().order;
        for (int k = 0; k < static_cast<int>(order.size()); ++k) {
          if (order[static_cast<std::size_t>(k)] == musicPattern_) {
            from = k;
            break;
          }
        }
      }
      engine.play(deckboy::music::Engine::Mode::Song, from);
    }
  }

  void musicStop() {
    auto& live = deckboy::music::Live::get();
    std::lock_guard<std::mutex> lock(live.mutex());
    live.engine().stop();
    live.clearStartedByDeck();
  }

  bool musicPlaying() {
    auto& live = deckboy::music::Live::get();
    std::lock_guard<std::mutex> lock(live.mutex());
    return live.engine().playing();
  }

  // ---- editing -----------------------------------------------------------------
  deckboy::music::Cell& musicCell(int row, int ch) {
    auto& p = musicPat();
    row = std::clamp(row, 0, static_cast<int>(p.rows.size()) - 1);
    ch = std::clamp(ch, 0, musicSong().channelCount() - 1);
    return p.rows[static_cast<std::size_t>(row)][static_cast<std::size_t>(ch)];
  }

  void musicMoveRow(int by) {
    const int rows = static_cast<int>(musicPat().rows.size());
    musicRow_ = std::clamp(musicRow_ + by, 0, rows - 1);
  }

  void musicAdvance() {
    if (musicStep_ > 0) {
      const int rows = static_cast<int>(musicPat().rows.size());
      musicRow_ = (musicRow_ + musicStep_) % std::max(1, rows);
    }
  }

  void musicSetCell(int row, int ch, const deckboy::music::Cell& c) {
    pushUndoSnapshot();
    musicCell(row, ch) = c;
    musicChanged();
  }

  // A key's note from its place on the keyboard (FastTracker 2's layout, by
  // physical key so it is the same on every keyboard language). -1: not one.
  int musicNoteForKey(SDL_Keycode key) const {
    const SDL_Scancode sc = SDL_GetScancodeFromKey(key, nullptr);
    struct K {
      SDL_Scancode sc;
      int semi;
    };
    static const K lower[] = {
      {SDL_SCANCODE_Z, 0},      {SDL_SCANCODE_S, 1},     {SDL_SCANCODE_X, 2},      {SDL_SCANCODE_D, 3},
      {SDL_SCANCODE_C, 4},      {SDL_SCANCODE_V, 5},     {SDL_SCANCODE_G, 6},      {SDL_SCANCODE_B, 7},
      {SDL_SCANCODE_H, 8},      {SDL_SCANCODE_N, 9},     {SDL_SCANCODE_J, 10},     {SDL_SCANCODE_M, 11},
      {SDL_SCANCODE_COMMA, 12}, {SDL_SCANCODE_L, 13},    {SDL_SCANCODE_PERIOD, 14}, {SDL_SCANCODE_SEMICOLON, 15},
      {SDL_SCANCODE_SLASH, 16},
    };
    static const K upper[] = {
      {SDL_SCANCODE_Q, 0},  {SDL_SCANCODE_2, 1},  {SDL_SCANCODE_W, 2},  {SDL_SCANCODE_3, 3},
      {SDL_SCANCODE_E, 4},  {SDL_SCANCODE_R, 5},  {SDL_SCANCODE_5, 6},  {SDL_SCANCODE_T, 7},
      {SDL_SCANCODE_6, 8},  {SDL_SCANCODE_Y, 9},  {SDL_SCANCODE_7, 10}, {SDL_SCANCODE_U, 11},
      {SDL_SCANCODE_I, 12}, {SDL_SCANCODE_9, 13}, {SDL_SCANCODE_O, 14}, {SDL_SCANCODE_0, 15},
      {SDL_SCANCODE_P, 16}, {SDL_SCANCODE_LEFTBRACKET, 17}, {SDL_SCANCODE_EQUALS, 18},
      {SDL_SCANCODE_RIGHTBRACKET, 19},
    };
    for (const K& k : lower) {
      if (k.sc == sc) return std::clamp(musicOctave_ * 12 + k.semi, 0, deckboy::music::kTopNote);
    }
    for (const K& k : upper) {
      if (k.sc == sc) return std::clamp((musicOctave_ + 1) * 12 + k.semi, 0, deckboy::music::kTopNote);
    }
    return -1;
  }

  static int musicHexDigit(SDL_Keycode key) {
    if (key >= SDLK_0 && key <= SDLK_9) return static_cast<int>(key - SDLK_0);
    if (key >= SDLK_A && key <= SDLK_F) return 10 + static_cast<int>(key - SDLK_A);
    if (key >= SDLK_KP_1 && key <= SDLK_KP_9) return 1 + static_cast<int>(key - SDLK_KP_1);
    if (key == SDLK_KP_0) return 0;
    return -1;
  }

  void musicPreview(int note, int ch) {
    auto& live = deckboy::music::Live::get();
    std::lock_guard<std::mutex> lock(live.mutex());
    live.engine().adoptSong(musicSong());
    if (const auto* I = musicSong().instrument(musicInst_)) {
      live.engine().setMedia(musicInst_, musicMediaFor(*I));
    }
    live.engine().previewNote(musicInst_, ch, note);
  }

  bool musicInSelection(int r, int c) const {
    return musicSelecting_ && r >= std::min(musicSelR0_, musicSelR1_) && r <= std::max(musicSelR0_, musicSelR1_) &&
           c >= std::min(musicSelC0_, musicSelC1_) && c <= std::max(musicSelC0_, musicSelC1_);
  }

  void musicCopy(bool cut) {
    auto& p = musicPat();
    int r0 = musicRow_, r1 = musicRow_, c0 = musicCh_, c1 = musicCh_;
    if (musicSelecting_) {
      r0 = std::min(musicSelR0_, musicSelR1_);
      r1 = std::max(musicSelR0_, musicSelR1_);
      c0 = std::min(musicSelC0_, musicSelC1_);
      c1 = std::max(musicSelC0_, musicSelC1_);
    }
    musicClipboard_.clear();
    if (cut) pushUndoSnapshot();
    for (int r = r0; r <= r1 && r < static_cast<int>(p.rows.size()); ++r) {
      std::vector<deckboy::music::Cell> row;
      for (int c = c0; c <= c1 && c < musicSong().channelCount(); ++c) {
        row.push_back(p.rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)]);
        if (cut) p.rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] = deckboy::music::Cell {};
      }
      musicClipboard_.push_back(row);
    }
    if (cut) musicChanged();
    triggerToast(std::string(cut ? "cut " : "copied ") + std::to_string(musicClipboard_.size()) + " rows");
  }

  void musicPaste() {
    if (musicClipboard_.empty()) return;
    pushUndoSnapshot();
    auto& p = musicPat();
    for (std::size_t r = 0; r < musicClipboard_.size(); ++r) {
      const int row = musicRow_ + static_cast<int>(r);
      if (row >= static_cast<int>(p.rows.size())) break;
      for (std::size_t c = 0; c < musicClipboard_[r].size(); ++c) {
        const int ch = musicCh_ + static_cast<int>(c);
        if (ch >= musicSong().channelCount()) break;
        p.rows[static_cast<std::size_t>(row)][static_cast<std::size_t>(ch)] = musicClipboard_[r][c];
      }
    }
    musicChanged();
  }

  // ---- the keys -----------------------------------------------------------------
  bool handleMusicTrackerKey(SDL_Keycode key, Uint16 mod, bool keyRepeat) {
    using namespace deckboy::music;
    const bool ctrl = (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
    const bool shift = (mod & SDL_KMOD_SHIFT) != 0;
    const bool alt = (mod & SDL_KMOD_ALT) != 0;
    if (handleMusicClipKey(key, mod)) return true;
    musicNormalise();
    auto& s = musicSong();
    const int nch = s.channelCount();
    const int rows = static_cast<int>(musicPat().rows.size());
    // Ctrl: play a pattern, the block, and nothing else (undo is the desk's).
    if (ctrl) {
      if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        musicPlay(true, shift);
        return true;
      }
      if (key == SDLK_C) { musicCopy(false); return true; }
      if (key == SDLK_X) { musicCopy(true); return true; }
      if (key == SDLK_V) { musicPaste(); return true; }
      if (key == SDLK_I && musicSelecting_) {
        if (!musicSlide(musicPattern_, std::min(musicSelR0_, musicSelR1_), std::max(musicSelR0_, musicSelR1_),
                        std::min(musicSelC0_, musicSelC1_), std::max(musicSelC0_, musicSelC1_))) {
          triggerToast("to slide, the first and the last row need the same effect", ToastKind::Warning);
        }
        return true;
      }
      return false;
    }
    // Alt + arrows: a block.
    if (alt && (key == SDLK_UP || key == SDLK_DOWN || key == SDLK_LEFT || key == SDLK_RIGHT)) {
      if (!musicSelecting_) {
        musicSelecting_ = true;
        musicSelR0_ = musicSelR1_ = musicRow_;
        musicSelC0_ = musicSelC1_ = musicCh_;
      }
      if (key == SDLK_UP) musicMoveRow(-1);
      if (key == SDLK_DOWN) musicMoveRow(1);
      if (key == SDLK_LEFT) musicCh_ = std::max(0, musicCh_ - 1);
      if (key == SDLK_RIGHT) musicCh_ = std::min(nch - 1, musicCh_ + 1);
      musicSelR1_ = musicRow_;
      musicSelC1_ = musicCh_;
      return true;
    }
    switch (key) {
      case SDLK_UP:
        if (shift) {
          musicInst_ = std::max(1, musicInst_ - 1);
          return true;
        }
        musicMoveRow(-1);
        return true;
      case SDLK_DOWN:
        if (shift) {
          musicInst_ = std::min(std::max(1, static_cast<int>(s.instruments.size())), musicInst_ + 1);
          return true;
        }
        musicMoveRow(1);
        return true;
      case SDLK_PAGEUP: musicMoveRow(-16); return true;
      case SDLK_PAGEDOWN: musicMoveRow(16); return true;
      case SDLK_HOME: musicRow_ = 0; return true;
      case SDLK_END: musicRow_ = rows - 1; return true;
      case SDLK_F9: musicRow_ = 0; return true;
      case SDLK_F10: musicRow_ = rows / 4; return true;
      case SDLK_F11: musicRow_ = rows / 2; return true;
      case SDLK_F12: musicRow_ = rows * 3 / 4; return true;
      case SDLK_LEFT:
        if (shift) {
          musicOrderPos_ = std::max(0, musicOrderPos_ - 1);
          musicPattern_ = s.order[static_cast<std::size_t>(musicOrderPos_)];
          return true;
        }
        if (--musicField_ < 0) {
          musicField_ = 7;
          musicCh_ = (musicCh_ + nch - 1) % nch;
        }
        return true;
      case SDLK_RIGHT:
        if (shift) {
          musicOrderPos_ = std::min(static_cast<int>(s.order.size()) - 1, musicOrderPos_ + 1);
          musicPattern_ = s.order[static_cast<std::size_t>(musicOrderPos_)];
          return true;
        }
        if (++musicField_ > 7) {
          musicField_ = 0;
          musicCh_ = (musicCh_ + 1) % nch;
        }
        return true;
      case SDLK_TAB:
        musicCh_ = shift ? (musicCh_ + nch - 1) % nch : (musicCh_ + 1) % nch;
        musicField_ = 0;
        return true;
      case SDLK_SPACE:
        if (keyRepeat) return true;
        if (musicPlaying()) {
          musicStop();
        } else {
          musicEdit_ = !musicEdit_;
          playUiSound(UiSoundEffect::Toggle);
        }
        return true;
      case SDLK_RETURN:
      case SDLK_KP_ENTER:
        if (!keyRepeat) musicPlay(false, shift);
        return true;
      case SDLK_ESCAPE:
        if (musicSelecting_) {
          musicSelecting_ = false;
          return true;
        }
        return false;
      case SDLK_GRAVE:
        musicStep_ = (musicStep_ + (shift ? 15 : 1)) % 16;
        return true;
      default:
        break;
    }
    if (key >= SDLK_F1 && key <= SDLK_F8) {
      musicOctave_ = static_cast<int>(key - SDLK_F1);
      return true;
    }
    if (shift && key == SDLK_M) {
      project_.musicMuted ^= (1u << musicCh_);
      markProjectDirty();
      return true;
    }
    if (shift && key == SDLK_U) {
      project_.musicMuted = 0;
      markProjectDirty();
      return true;
    }
    // CLEARING, INSERTING, DELETING (EDIT on).
    if (key == SDLK_DELETE || key == SDLK_BACKSPACE || key == SDLK_INSERT) {
      if (!musicEdit_) return true;
      if (musicSelecting_ && key == SDLK_DELETE) {
        musicCopy(true);
        musicSelecting_ = false;
        return true;
      }
      auto& p = musicPat();
      pushUndoSnapshot();
      if (key == SDLK_INSERT || (key == SDLK_BACKSPACE && alt)) {
        // an empty row here; the rows below move down (all channels with Shift)
        for (int ch = 0; ch < nch; ++ch) {
          if (!shift && ch != musicCh_) continue;
          for (int r = rows - 1; r > musicRow_; --r) {
            p.rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(ch)] = p.rows[static_cast<std::size_t>(r - 1)][static_cast<std::size_t>(ch)];
          }
          p.rows[static_cast<std::size_t>(musicRow_)][static_cast<std::size_t>(ch)] = Cell {};
        }
      } else if (key == SDLK_BACKSPACE && shift) {
        // this row goes; the rows below move up
        for (int r = musicRow_; r < rows - 1; ++r) {
          p.rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(musicCh_)] = p.rows[static_cast<std::size_t>(r + 1)][static_cast<std::size_t>(musicCh_)];
        }
        p.rows[static_cast<std::size_t>(rows - 1)][static_cast<std::size_t>(musicCh_)] = Cell {};
      } else {
        Cell& c = musicCell(musicRow_, musicCh_);
        if (shift) {
          c = Cell {};
        } else if (musicField_ == 0) {
          c.note = kNoNote;
          c.inst = 0;
        } else if (musicField_ <= 2) {
          c.inst = 0;
        } else if (musicField_ <= 4) {
          c.vol = -1;
        } else {
          c.fx = -1;
          c.param = 0;
        }
        musicAdvance();
      }
      musicChanged();
      return true;
    }
    // NOTES: on the note column they write (EDIT on) and always sound.
    if (musicField_ == 0 && !alt) {
      if (key == SDLK_1 || key == SDLK_CAPSLOCK) {
        if (musicEdit_) {
          Cell c = musicCell(musicRow_, musicCh_);
          c.note = kKeyOff;
          c.inst = 0;
          musicSetCell(musicRow_, musicCh_, c);
          musicAdvance();
        }
        return true;
      }
      const int note = musicNoteForKey(key);
      if (note >= 0) {
        if (keyRepeat) return true;
        musicHeldKeys_[key] = musicCh_;
        musicPreview(note, musicCh_);
        if (musicEdit_) {
          Cell c = musicCell(musicRow_, musicCh_);
          c.note = note;
          c.inst = s.instruments.empty() ? 0 : musicInst_;
          musicSetCell(musicRow_, musicCh_, c);
          musicAdvance();
        }
        return true;
      }
    }
    // HEX: instrument, volume, effect and its parameter.
    if (musicEdit_ && musicField_ >= 1 && !alt) {
      Cell c = musicCell(musicRow_, musicCh_);
      if (musicField_ == 5) {
        // the effect letter: any key from 0-9 A-Z that is an effect here
        char letter = 0;
        if (key >= SDLK_0 && key <= SDLK_9) letter = static_cast<char>('0' + (key - SDLK_0));
        if (key >= SDLK_A && key <= SDLK_Z) letter = static_cast<char>('A' + (key - SDLK_A));
        if (!letter) return false;
        const int fx = fxIndex(letter);
        if (!fxAllowed(fx)) {
          triggerToast(deckboy::core::i18n::format("there is no {1}xx effect here", {std::string(1, letter)}),
                       ToastKind::Warning);
          return true;
        }
        c.fx = fx;
        musicSetCell(musicRow_, musicCh_, c);
        musicAdvance();
        return true;
      }
      const int d = musicHexDigit(key);
      if (d < 0) return false;
      if (musicField_ <= 2) {
        int v = c.inst;
        v = musicField_ == 1 ? (d << 4) | (v & 15) : (v & 0xF0) | d;
        if (v > static_cast<int>(s.instruments.size())) {
          triggerToast("there is no instrument " + hex2(v), ToastKind::Warning);
          return true;
        }
        c.inst = v;
      } else if (musicField_ <= 4) {
        int v = std::max(0, c.vol);
        v = musicField_ == 3 ? (d << 4) | (v & 15) : (v & 0xF0) | d;
        c.vol = std::min(64, v);
      } else {
        int v = c.param;
        v = musicField_ == 6 ? (d << 4) | (v & 15) : (v & 0xF0) | d;
        c.param = v;
        if (c.fx < 0) {
          triggerToast("a parameter needs an effect: type its letter first", ToastKind::Warning);
          return true;
        }
      }
      musicSetCell(musicRow_, musicCh_, c);
      musicAdvance();
      return true;
    }
    // Every other key stays here while the music mode is open (Esc aside):
    // a stray letter must not reach the show behind the dashboard.
    return musicNoteForKey(key) >= 0 || musicHexDigit(key) >= 0;
  }

  // A note key let go: its note releases (the envelope's R).
  bool handleMusicKeyUp(SDL_Keycode key) {
    auto found = musicHeldKeys_.find(key);
    if (found == musicHeldKeys_.end()) return false;
    const int ch = found->second;
    musicHeldKeys_.erase(found);
    auto& live = deckboy::music::Live::get();
    std::lock_guard<std::mutex> lock(live.mutex());
    live.engine().previewRelease(ch);
    return true;
  }

  void musicWheel(int wheelY) {
    if (musicClipWheel(wheelY)) return;
    musicMoveRow(-wheelY);
  }

  // ---- instruments ------------------------------------------------------------------
  // A file becomes an instrument: the whole of it up to 8 s, its hit found when
  // it has been read.
  int musicAddInstrument(const std::string& path) {
    auto& s = musicSong();
    if (static_cast<int>(s.instruments.size()) >= deckboy::music::kMaxInstruments) {
      triggerToast("a song has at most 255 instruments", ToastKind::Warning);
      return -1;
    }
    deckboy::music::Instrument I;
    std::string name = fs::path(path).stem().string();
    if (name.size() > 16) name.resize(16);
    I.name = name;
    I.video = path;
    // Inside the show's folder: kept relative, so the show moves with its media.
    if (!currentProjectFile_.empty()) {
      std::error_code ec;
      const fs::path rel = fs::relative(fs::path(path), currentProjectFile_.parent_path(), ec);
      if (!ec && !rel.empty() && rel.string().rfind("..", 0) != 0) I.video = rel.generic_string();
    }
    I.start = 0.0;
    I.end = deckboy::music::kMaxInstrumentSeconds;
    I.hit = 0.0;
    I.loopStart = 0.0;
    I.loopEnd = I.end;
    I.r = deckboy::music::EnvTime {5, false};
    pushUndoSnapshot();
    s.instruments.push_back(I);
    musicAutoFit_.push_back(I.video);
    musicInst_ = static_cast<int>(s.instruments.size());
    musicChanged();
    // The read starts now, not when the instrument is first played.
    musicRequestRaw(musicFilePath(I.video), 0.0);
    if (auto raw = musicRaw_.find(musicRawKey(musicFilePath(I.video), 0.0)); raw != musicRaw_.end() && !raw->second.loading) {
      musicRawArrived(raw->first, raw->second);   // read already: fit it now
    }
    return musicInst_;
  }

  bool musicIsMediaFile(const std::string& path) const {
    std::string ext = fs::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    static const std::set<std::string> kExt {".mp4", ".mov", ".m4v", ".mkv", ".avi", ".webm", ".mpg", ".mpeg", ".ts",
                                             ".wmv", ".flv", ".gif", ".wav", ".mp3", ".aac", ".m4a", ".flac", ".ogg",
                                             ".aiff", ".aif", ".opus"};
    return kExt.count(ext) != 0;
  }

  // Files dropped on the music mode: a .poop is a song, a clip an instrument.
  bool handleMusicDrop(const std::vector<std::string>& paths) {
    if (!musicTrackerOpen()) return false;
    int added = 0;
    for (const std::string& p : paths) {
      std::string ext = fs::path(p).extension().string();
      std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      if (ext == ".poop") {
        musicImportPoop(p);
      } else if (musicIsMediaFile(p)) {
        if (musicAddInstrument(p) > 0) ++added;
      }
    }
    if (added) triggerToast(std::to_string(added) + (added == 1 ? " instrument added" : " instruments added"));
    return true;
  }

  // A PoopTracker song: its videos go beside the show (or beside the .poop
  // when the show has never been saved), and the song replaces this one.
  // THE DEMO SONG (data/demos/tracker-demo.poop, tools/build_tracker_demo.py;
  // James, 2026-12-21: "Please do a demo song as well"). Opened like any
  // .poop, but its clips cannot go beside it -- the data folder is read-only,
  // and inside a Mac app bundle writing there breaks the signature -- so they
  // go beside the show, or, for a show never saved, where the example shows
  // go: Documents/Deckboy Examples.
  // file: which of data/demos' songs (the tracker lesson opens the Collage).
  bool musicOpenDemo(std::string* why = nullptr, const char* file = "tracker-demo.poop") {
    const fs::path demo = Paths::dataDir() / "demos" / file;
    std::error_code ec;
    if (!fs::exists(demo, ec)) {
      if (why) *why = "the demo song is not in this download";
      triggerToast("the demo song is not in this download", ToastKind::Warning, kToastReadableMs);
      return false;
    }
    fs::path base;
    if (!currentProjectFile_.empty()) {
      base = currentProjectFile_.parent_path();
    } else {
      if (const char* documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS)) base = fs::u8path(documents);
      if (base.empty() || !fs::is_directory(base, ec)) base = Paths::stateDir();
      base /= "Deckboy Examples";
    }
    return musicImportPoop(demo.string(), why, base);
  }

  bool musicImportPoop(const std::string& path, std::string* why = nullptr, const fs::path& mediaBase = {}) {
    std::ifstream in(fs::path(path), std::ios::binary);
    if (!in) {
      if (why) *why = "cannot read " + path;
      triggerToast("cannot read " + fs::path(path).filename().string(), ToastKind::Warning);
      return false;
    }
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    deckboy::music::PoopImport imp = deckboy::music::importPoop(bytes);
    if (!imp.parsed.ok()) {
      if (why) *why = imp.parsed.errors.front();
      triggerToast("not opened: " + imp.parsed.errors.front(), ToastKind::Warning, kToastReadableMs);
      return false;
    }
    const fs::path base = !mediaBase.empty() ? mediaBase
                          : currentProjectFile_.empty() ? fs::path(path).parent_path() : currentProjectFile_.parent_path();
    const fs::path folder = base / (fs::path(path).stem().string() + " tracker media");
    std::error_code ec;
    fs::create_directories(folder, ec);
    for (auto& [n, named] : imp.videos) {
      const fs::path out = folder / fs::path(named.first).filename();
      std::ofstream f(out, std::ios::binary);
      f.write(reinterpret_cast<const char*>(named.second.data()), static_cast<std::streamsize>(named.second.size()));
      auto& I = imp.parsed.song.instruments[static_cast<std::size_t>(n - 1)];
      I.video = out.string();
      if (!currentProjectFile_.empty()) {
        const fs::path rel = fs::relative(out, currentProjectFile_.parent_path(), ec);
        if (!ec && !rel.empty()) I.video = rel.generic_string();
      }
    }
    if (!imp.credits.empty()) {
      std::ofstream f(folder / "CREDITS.txt", std::ios::binary);
      f.write(imp.credits.data(), static_cast<std::streamsize>(imp.credits.size()));
    }
    {
      auto& live = deckboy::music::Live::get();
      std::lock_guard<std::mutex> lock(live.mutex());
      live.engine().forgetVoices();
      live.clearStartedByDeck();
    }
    musicPreviewMemory_ = {};
    pushUndoSnapshot();
    project_.music = imp.parsed.song;
    project_.musicMuted = 0;
    musicPattern_ = 0;
    musicRow_ = 0;
    musicOrderPos_ = 0;
    musicInst_ = 1;
    musicChanged();
    triggerToast("opened " + fs::path(path).filename().string() + ": " + std::to_string(project_.music.instruments.size()) +
                 " instruments, " + std::to_string(project_.music.patterns.size()) + " patterns");
    return true;
  }

  // A TURD1 field edit on an instrument: "hit=0.010;base=C-4". Checked as a
  // whole, so a bad value changes nothing.
  bool musicSetInstrumentFields(int n, const std::string& fields, std::string& why) {
    auto& s = musicSong();
    const deckboy::music::Instrument* cur = s.instrument(n);
    if (!cur) {
      why = "there is no instrument " + deckboy::music::hex2(n);
      return false;
    }
    std::string line = deckboy::music::formatInstrument(*cur, cur->video);
    // later keys replace earlier ones
    std::map<std::string, std::string> kv;
    std::vector<std::string> keys;
    const auto take = [&](const std::string& text) {
      std::stringstream ss(text);
      std::string part;
      while (std::getline(ss, part, ';')) {
        const std::size_t eq = part.find('=');
        if (eq == std::string::npos) continue;
        std::string k = part.substr(0, eq);
        for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        while (!k.empty() && std::isspace(static_cast<unsigned char>(k.back()))) k.pop_back();
        while (!k.empty() && std::isspace(static_cast<unsigned char>(k.front()))) k.erase(k.begin());
        if (!kv.count(k)) keys.push_back(k);
        kv[k] = part.substr(eq + 1);
      }
    };
    take(line.substr(line.find(';') + 1));
    take(fields);
    std::string rebuilt = deckboy::music::kTurdVersion;
    for (const auto& k : keys) rebuilt += ";" + k + "=" + kv[k];
    deckboy::music::Instrument next;
    if (!deckboy::music::parseInstrument(rebuilt, next, why)) return false;
    pushUndoSnapshot();
    s.instruments[static_cast<std::size_t>(n - 1)] = next;
    musicChanged();
    return true;
  }

  void musicDeleteInstrument(int n) {
    auto& s = musicSong();
    if (!s.instrument(n)) return;
    for (const auto& p : s.patterns) {
      for (const auto& row : p.rows) {
        for (const auto& c : row) {
          if (c.inst == n) {
            triggerToast("instrument " + deckboy::music::hex2(n) + " is used in a pattern", ToastKind::Warning);
            return;
          }
        }
      }
    }
    pushUndoSnapshot();
    deckboy::music::moveKnobs(s, 0, deckboy::music::KnobLink::Instrument, 0, musicWithout(s.instruments.size(), n - 1), false);
    s.instruments.erase(s.instruments.begin() + (n - 1));
    for (auto& p : s.patterns) {
      for (auto& row : p.rows) {
        for (auto& c : row) {
          if (c.inst > n) --c.inst;
        }
      }
    }
    musicChanged();
  }

  // ---- buttons --------------------------------------------------------------------
  void handleMusicButton(int param) {
    using namespace deckboy::music;
    const int code = param >> 16, value = param & 0xFFFF;
    musicNormalise();
    auto& s = musicSong();
    auto anchorFor = [&](int p) {
      for (const auto& b : dashButtons_) {
        if (b.action == QuickAction::TrackerMusic && b.param == p) return b.rect;
      }
      return SDL_Rect {0, 0, 0, 0};
    };
    auto typeNumber = [&](const std::string& title, int current, int lo, int hi, std::function<void(int)> set) {
      openInlineTextEditor("tracker.music.number", title, std::to_string(lo) + "-" + std::to_string(hi),
                           std::to_string(current), [this, lo, hi, set](const std::string& v) {
        char* end = nullptr;
        const long n = std::strtol(v.c_str(), &end, 10);
        if (v.empty() || (end && *end) || n < lo || n > hi) {
          triggerToast("not changed: " + std::to_string(lo) + " to " + std::to_string(hi), ToastKind::Warning);
          return;
        }
        pushUndoSnapshot();
        set(static_cast<int>(n));
        musicChanged();
      });
    };
    if (code >= kMcFirst) {   // the clip editor's (app_music_clip.ipp)
      handleMusicClipButton(code, value);
      return;
    }
    if (code >= kMbMixOpen) {
      handleMusicMixButton(code, value, lastInlineEditorAnchorRect_);
      return;
    }
    switch (code) {
      case kMbModeShow:
      case kMbModeMusic:
        project_.trackerMusicMode = code == kMbModeMusic;
        markProjectDirty();
        playUiSound(UiSoundEffect::Navigate);
        return;
      case kMbPlaySong: musicPlay(false); return;
      case kMbPlayPattern: musicPlay(true); return;
      case kMbStop: musicStop(); return;
      case kMbEdit:
        musicEdit_ = !musicEdit_;
        playUiSound(UiSoundEffect::Toggle);
        return;
      case kMbFollow: musicFollow_ = !musicFollow_; return;
      case kMbBpmDec: case kMbBpmInc:
        pushUndoSnapshot();
        s.bpm = std::clamp(s.bpm + (code == kMbBpmInc ? 1 : -1), 32, 255);
        musicChanged();
        return;
      case kMbBpmType: typeNumber("BPM", s.bpm, 32, 255, [this](int v) { musicSong().bpm = v; }); return;
      case kMbSpeedDec: case kMbSpeedInc:
        pushUndoSnapshot();
        s.speed = std::clamp(s.speed + (code == kMbSpeedInc ? 1 : -1), 1, 31);
        musicChanged();
        return;
      case kMbOctDec: musicOctave_ = std::max(0, musicOctave_ - 1); return;
      case kMbOctInc: musicOctave_ = std::min(7, musicOctave_ + 1); return;
      case kMbStepDec: musicStep_ = std::max(0, musicStep_ - 1); return;
      case kMbStepInc: musicStep_ = std::min(16, musicStep_ + 1); return;
      case kMbPatPrev: musicPattern_ = std::max(0, musicPattern_ - 1); return;
      case kMbPatNext: musicPattern_ = std::min(static_cast<int>(s.patterns.size()) - 1, musicPattern_ + 1); return;
      case kMbPatNew: case kMbPatDup:
        if (static_cast<int>(s.patterns.size()) >= kMaxPatterns) return;
        pushUndoSnapshot();
        s.patterns.push_back(code == kMbPatDup ? musicPat()
                                               : newPattern(static_cast<int>(musicPat().rows.size()), s.channelCount()));
        musicPattern_ = static_cast<int>(s.patterns.size()) - 1;
        musicChanged();
        return;
      case kMbPatDel: {
        for (int o : s.order) {
          if (o == musicPattern_) {
            triggerToast("pattern " + hex2(musicPattern_) + " is in the order", ToastKind::Warning);
            return;
          }
        }
        if (s.patterns.size() <= 1) return;
        pushUndoSnapshot();
        s.patterns.erase(s.patterns.begin() + musicPattern_);
        for (int& o : s.order) {
          if (o > musicPattern_) --o;
        }
        musicChanged();
        return;
      }
      case kMbPatLen:
        typeNumber("Rows in pattern " + hex2(musicPattern_), static_cast<int>(musicPat().rows.size()), 1, kMaxRows,
                   [this](int v) { musicPat().rows.resize(static_cast<std::size_t>(v), std::vector<Cell>(static_cast<std::size_t>(musicSong().channelCount()))); });
        return;
      case kMbChanAdd:
        if (s.channelCount() >= kMaxChannels) return;
        pushUndoSnapshot();
        s.channels.push_back(Channel {});
        fitChannels(s);
        musicChanged();
        return;
      case kMbChanDel: {
        if (s.channelCount() <= 1) return;
        const int last = s.channelCount() - 1;
        for (const auto& p : s.patterns) {
          for (const auto& row : p.rows) {
            const Cell& c = row[static_cast<std::size_t>(last)];
            if (c.note != kNoNote && c.note != kKeyOff) {
              triggerToast("channel " + std::to_string(last + 1) + " plays notes", ToastKind::Warning);
              return;
            }
          }
        }
        musicStop();
        pushUndoSnapshot();
        s.channels.pop_back();
        fitChannels(s);
        musicChanged();
        return;
      }
      case kMbChanMute:
        project_.musicMuted ^= (1u << value);
        markProjectDirty();
        return;
      case kMbChanSolo: {
        bool alone = true;
        for (int k = 0; k < s.channelCount(); ++k) {
          const bool m = (project_.musicMuted & (1u << k)) != 0u;
          if (m != (k != value)) alone = false;
        }
        project_.musicMuted = 0;
        if (!alone) {
          for (int k = 0; k < s.channelCount(); ++k) {
            if (k != value) project_.musicMuted |= (1u << k);
          }
        }
        markProjectDirty();
        return;
      }
      case kMbOrderSelect:
        musicOrderPos_ = value;
        musicNormalise();
        musicPattern_ = s.order[static_cast<std::size_t>(musicOrderPos_)];
        return;
      case kMbOrderIns:
        if (s.order.size() >= static_cast<std::size_t>(kMaxOrder)) return;
        pushUndoSnapshot();
        s.order.insert(s.order.begin() + musicOrderPos_ + 1, musicPattern_);
        ++musicOrderPos_;
        musicChanged();
        return;
      case kMbOrderDel:
        if (s.order.size() <= 1) return;
        pushUndoSnapshot();
        s.order.erase(s.order.begin() + musicOrderPos_);
        musicChanged();
        return;
      case kMbOrderUp: case kMbOrderDown: {
        const int to = musicOrderPos_ + (code == kMbOrderUp ? -1 : 1);
        if (to < 0 || to >= static_cast<int>(s.order.size())) return;
        pushUndoSnapshot();
        std::swap(s.order[static_cast<std::size_t>(to)], s.order[static_cast<std::size_t>(musicOrderPos_)]);
        musicOrderPos_ = to;
        musicChanged();
        return;
      }
      case kMbOrderPatDec: case kMbOrderPatInc: {
        int& o = s.order[static_cast<std::size_t>(musicOrderPos_)];
        const int to = std::clamp(o + (code == kMbOrderPatInc ? 1 : -1), 0, static_cast<int>(s.patterns.size()) - 1);
        if (to == o) return;
        pushUndoSnapshot();
        o = to;
        musicPattern_ = to;
        musicChanged();
        return;
      }
      case kMbCell:
        musicRow_ = value / 16;
        musicCh_ = value % 16;
        musicSelecting_ = false;
        return;
      case kMbInstSelect: musicInst_ = value; return;
      case kMbInstNew: case kMbInstLoad: {
        static const std::vector<SDL_DialogFileFilter> kClipFilters = {
          {"Clips and sounds", "mp4;mov;m4v;mkv;avi;webm;mpg;mpeg;ts;wmv;flv;gif;wav;mp3;aac;m4a;flac;ogg;aiff;aif;opus"},
          {"PoopTracker songs", "poop"},
          {"All files", "*"},
        };
        const bool replace = code == kMbInstLoad && s.instrument(musicInst_) != nullptr;
        const int target = musicInst_;
        showOpenFileDialog(kClipFilters, /*allowMany=*/!replace, [this, replace, target](std::vector<std::string> files) {
          if (files.empty()) return;
          if (!replace) {
            handleMusicDrop(files);
            return;
          }
          std::string ext = fs::path(files.front()).extension().string();
          std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
          if (ext == ".poop") {
            musicImportPoop(files.front());
            return;
          }
          // LOAD on an instrument: its file changes, how it sounds stays; the
          // region and the hit are found again in the new file.
          auto& song = musicSong();
          if (!song.instrument(target)) return;
          pushUndoSnapshot();
          auto& I = song.instruments[static_cast<std::size_t>(target - 1)];
          std::string video = files.front();
          if (!currentProjectFile_.empty()) {
            std::error_code ec;
            const fs::path rel = fs::relative(fs::path(video), currentProjectFile_.parent_path(), ec);
            if (!ec && !rel.empty() && rel.string().rfind("..", 0) != 0) video = rel.generic_string();
          }
          I.video = video;
          I.start = 0.0;
          I.end = kMaxInstrumentSeconds;
          I.hit = 0.0;
          I.loopStart = 0.0;
          I.loopEnd = I.end;
          I.focus.clear();
          musicAutoFit_.push_back(I.video);
          musicChanged();
          musicRequestRaw(musicFilePath(I.video), 0.0);
        });
        return;
      }
      case kMbInstDel: musicDeleteInstrument(musicInst_); return;
      case kMbInstDup:
        if (const Instrument* I = s.instrument(musicInst_)) {
          if (static_cast<int>(s.instruments.size()) >= kMaxInstruments) return;
          pushUndoSnapshot();
          const Instrument copy = *I;
          s.instruments.push_back(copy);
          musicInst_ = static_cast<int>(s.instruments.size());
          musicChanged();
        }
        return;
      case kMbInstField: musicEditInstrumentField(value, anchorFor(param)); return;
      case kMbInstAutoHit: case kMbInstAutoTune: {
        const Instrument* I = s.instrument(musicInst_);
        if (!I) return;
        const InstrumentMedia m = musicMediaFor(*I);
        if (!m.sound) {
          triggerToast("the instrument's file is still being read");
          return;
        }
        std::string why;
        if (code == kMbInstAutoHit) {
          char f[48];
          std::snprintf(f, sizeof(f), "hit=%.3f", I->start + detectHit(m.sound->pcm, m.sound->rate));
          if (!musicSetInstrumentFields(musicInst_, f, why)) triggerToast(why, ToastKind::Warning);
          return;
        }
        int base = 0, fine = 0;
        const double hz = detectPitch(m.sound->pcm, m.sound->rate, hitPos(*I));
        if (!tuneFor(hz, base, fine)) {
          triggerToast("no clear pitch in this sound: the tune stays as it is");
          return;
        }
        if (!musicSetInstrumentFields(musicInst_, "base=" + noteName(base) + ";fine=" + std::to_string(fine), why)) {
          triggerToast(why, ToastKind::Warning);
        } else {
          triggerToast("tuned to " + noteName(base) + (fine ? " " + std::to_string(fine) : std::string()));
        }
        return;
      }
      case kMbInstFit: {
        const Instrument* I = s.instrument(musicInst_);
        if (!I) return;
        int rows = 0, base = 0, fine = 0;
        if (!fitFor(I->end - I->start, s.bpm, s.speed, rows, base, fine)) {
          triggerToast("that would leave C-0 to B-7", ToastKind::Warning);
          return;
        }
        std::string why;
        if (musicSetInstrumentFields(musicInst_, "base=" + noteName(base) + ";fine=" + std::to_string(fine), why)) {
          triggerToast("fitted to " + std::to_string(rows) + " rows");
        }
        return;
      }
      case kMbInstPlayHit: case kMbInstPlayStart: {
        auto& live = Live::get();
        std::lock_guard<std::mutex> lock(live.mutex());
        if (const Instrument* I = s.instrument(musicInst_)) {
          live.engine().adoptSong(musicSong());
          live.engine().setMedia(musicInst_, musicMediaFor(*I));
          live.engine().previewNote(musicInst_, musicCh_, I->baseNote, code == kMbInstPlayStart);
        }
        return;
      }
      case kMbImport: {
        static const std::vector<SDL_DialogFileFilter> kPoop = {{"PoopTracker songs", "poop"}, {"All files", "*"}};
        showOpenFileDialog(kPoop, false, [this](std::vector<std::string> files) {
          if (!files.empty()) musicImportPoop(files.front());
        });
        return;
      }
      case kMbDemo:
        musicOpenDemo();
        return;
      case kMbShape:
        project_.musicShape = project_.musicShape == 0 ? 1 : 0;
        markProjectDirty();
        triggerToast(project_.musicShape == 0 ? "the tracker source is 9:16, as PoopTracker's video"
                                              : "the tracker source fills its output's shape");
        return;
      case kMbTitle:
        openInlineTextEditor("tracker.music.title", "Song title", "at most 64 characters", s.title,
                             [this](const std::string& v) {
          if (v.size() > 64) return;
          pushUndoSnapshot();
          musicSong().title = v;
          musicChanged();
        });
        return;
      case kMbRender: {
        static const std::vector<SDL_DialogFileFilter> kMp4 = {{"MP4 video", "mp4"}};
        showSaveFileDialog(kMp4, [this](std::vector<std::string> files) {
          if (files.empty()) return;
          std::string out = files.front();
          if (fs::path(out).extension().empty()) out += ".mp4";
          musicRenderToFile(out, 0.0, 1080, 1920);
        });
        return;
      }
      default:
        return;
    }
  }

  void musicEditInstrumentField(int field, const SDL_Rect& anchor) {
    using namespace deckboy::music;
    const Instrument* I = musicSong().instrument(musicInst_);
    if (!I) return;
    const int n = musicInst_;
    auto edit = [this, n](const std::string& title, const std::string& prompt, const std::string& value,
                          std::function<std::string(const std::string&)> toFields) {
      openInlineTextEditor("tracker.music.inst", title, prompt, value, [this, n, toFields](const std::string& v) {
        std::string why;
        if (!musicSetInstrumentFields(n, toFields(v), why)) triggerToast("not changed: " + why, ToastKind::Warning, kToastReadableMs);
      });
    };
    char b[64];
    switch (field) {
      case kMfName:
        edit("Instrument name", "at most 16 characters", I->name, [](const std::string& v) {
          std::string e;
          for (char c : v) e += c == ';' ? std::string("%3B") : c == '=' ? std::string("%3D") : c == '%' ? std::string("%25") : std::string(1, c);
          return "name=" + e;
        });
        return;
      case kMfFile: handleMusicButton(musicParam(kMbInstLoad)); return;
      case kMfTune:
        std::snprintf(b, sizeof(b), "%s %+d", noteName(I->baseNote).c_str(), I->fine);
        edit("Tune", "the clip's own pitch: base note and finetune, e.g. C-4 +0 or A#3 -12", b, [](const std::string& v) {
          std::stringstream ss(v);
          std::string note, fine;
          ss >> note >> fine;
          return "base=" + note + (fine.empty() ? std::string() : ";fine=" + fine);
        });
        return;
      case kMfVol:
        edit("Volume", "00-40 (hex)", hex2(I->vol), [](const std::string& v) { return "vol=" + v; });
        return;
      case kMfRev:
        edit("Reverb", "00-40 (hex): how much goes to the hall", hex2(I->reverb), [](const std::string& v) { return "rev=" + v; });
        return;
      case kMfStart: case kMfEnd: case kMfHit: case kMfLoopStart: case kMfLoopEnd: {
        const char* key = field == kMfStart ? "start" : field == kMfEnd ? "end" : field == kMfHit ? "hit" : field == kMfLoopStart ? "ls" : "le";
        const double v = field == kMfStart ? I->start : field == kMfEnd ? I->end : field == kMfHit ? I->hit
                       : field == kMfLoopStart ? I->loopStart : I->loopEnd;
        std::snprintf(b, sizeof(b), "%.3f", v);
        const std::string k = key;
        edit("Instrument " + k, "seconds on the file's timeline, e.g. 1.250", b, [k](const std::string& x) { return k + "=" + x; });
        return;
      }
      case kMfLoop: {
        std::vector<std::pair<std::string, std::string>> choices {
          {"none", "none: plays once"}, {"forward", "forward: loop start to end, again"},
          {"pingpong", "pingpong: start to end to start"}};
        const std::string cur = I->loop == LoopMode::Forward ? "forward" : I->loop == LoopMode::PingPong ? "pingpong" : "none";
        openDropdown("tracker.music.loop", anchor, choices, cur, [this, n](const std::string& v) {
          std::string why;
          if (!musicSetInstrumentFields(n, "loop=" + v, why)) triggerToast("not changed: " + why, ToastKind::Warning, kToastReadableMs);
        });
        return;
      }
      case kMfA: case kMfD: case kMfR: {
        const EnvTime& e = field == kMfA ? I->a : field == kMfD ? I->d : I->r;
        const std::string k = field == kMfA ? "a" : field == kMfD ? "d" : "r";
        edit(field == kMfA ? "Attack" : field == kMfD ? "Decay" : "Release",
             "with its unit: ticks follow the tempo (4t), ms stay fixed (800ms)",
             std::to_string(e.v) + (e.ms ? "ms" : "t"), [k](const std::string& x) { return k + "=" + x; });
        return;
      }
      case kMfS:
        edit("Sustain", "00-40 (hex): the level held until the key is let go", hex2(I->s),
             [](const std::string& v) { return "s=" + (v.size() == 1 ? "0" + v : v); });
        return;
      case kMfAv:
        edit("A/V offset", "milliseconds: a video whose sound is shifted against its picture", std::to_string(I->avOffsetMs),
             [](const std::string& v) { return "av=" + v; });
        return;
      default:
        return;
    }
  }

  // ---- the page ----------------------------------------------------------------------
  // SHOW | MUSIC beside the dashboard's TILES | TRACKER tabs.
  void renderTrackerModeSwitch(int rightEdge, int y, int h) {
    const int w = std::max({uiScaled(72), musicLabelW("SHOW"), musicLabelW("MUSIC")});
    const char* names[2] = {"SHOW", "MUSIC"};
    for (int i = 0; i < 2; ++i) {
      const bool lit = (i == 1) == project_.trackerMusicMode;
      SDL_Rect r {rightEdge - (2 - i) * w, y, w, h};
      drawUIPanel(r, paletteToggleFill(lit), pal.deep, pal.mid);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, r, names[i], paletteToggleInk(lit));
      if (!lit) {
        dashButtons_.push_back({r, QuickAction::TrackerMusic,
                                i == 0 ? "The show tracker: steps that fire cues on every playlist"
                                       : "The music tracker: notes that play clips, as PoopTracker",
                                musicParam(i == 0 ? kMbModeShow : kMbModeMusic)});
      }
    }
  }

  // localise false: the label is already in the operator's language (a word
  // the trackers say differently from the desk, i18n::translateFor).
  void musicButton(SDL_Rect r, const std::string& label, int code, int value, const char* tip, bool lit = false,
                   bool localise = true) {
    drawUIPanel(r, paletteToggleFill(lit), pal.deep, pal.mid);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, r, label, paletteToggleInk(lit), localise);
    dashButtons_.push_back({r, QuickAction::TrackerMusic, tip, musicParam(code, value)});
  }

  // The width a button's label asks for, in the language it is shown in.
  int musicLabelW(const std::string& label, bool localise = true) const {
    return (localise ? measuredTextWidth(fontSmall_, label) : measuredWidthIn(fontSmall_, label)) + uiScaled(18);
  }

  // A row shared by the length of each label, whatever the language, so that
  // one row reads in one size: equal boxes made LOAD smaller than DUP.
  std::vector<SDL_Rect> musicRow(const SDL_Rect& row, const std::vector<std::string>& labels, int gap) const {
    std::vector<int> want;
    int total = gap * std::max(0, static_cast<int>(labels.size()) - 1);
    for (const std::string& l : labels) total += want.emplace_back(musicLabelW(l));
    std::vector<SDL_Rect> out;
    const int n = std::max(1, static_cast<int>(labels.size()));
    int x = row.x, spare = row.w - total;
    for (int i = 0; i < static_cast<int>(want.size()); ++i) {
      const int w = std::max(1, spare >= 0 ? want[static_cast<std::size_t>(i)] + spare / n
                                           : want[static_cast<std::size_t>(i)] * row.w / std::max(1, total));
      out.push_back(SDL_Rect {x, row.y, std::min(w, std::max(1, row.x + row.w - x)), row.h});
      x += w + gap;
    }
    return out;
  }

  // The part of `text` in columns of the mono font, from exactly x: a letter
  // of the pattern stands under the one above, so it is never shrunk or cut
  // (drawTextSafe insets by up to 8 pixels, and a tight box made the notes
  // smaller than the dots round them, off the cursor's box).
  void musicGridText(TTF_Font* font, int x, int y, int h, const std::string& text, SDL_Color ink) {
    const int w = measuredWidthIn(font, text) + 120;
    drawTextSafe(controlRenderer_, font, SDL_Rect {x - 8, y, w, h}, text, ink, false);
  }

  void renderMusicTracker(const SDL_Rect& area) {
    using namespace deckboy::music;
    musicNormalise();
    const auto& s = musicSong();
    TTF_Font* mono = fontMono_ ? fontMono_ : fontSmall_;
    const SDL_Color white {255, 255, 255, 255};
    const SDL_Color gridBg = pal.deep;
    const SDL_Color gridBeat = paletteMix(pal.deep, pal.dark, 0.35);
    const SDL_Color gridHead = paletteMix(pal.deep, pal.dark, 0.75);
    const SDL_Color ink = pal.light;
    const SDL_Color inkPlay = paletteMix(pal.light, white, 0.6);
    const SDL_Color inkDim = paletteMix(pal.mid, pal.deep, 0.55);
    const SDL_Color rule = paletteMix(pal.deep, pal.mid, 0.3);
    const SDL_Color inkVideo {255, 120, 200, 255};   // the effects that change only the picture
    const SDL_Color cursorInk = musicEdit_ ? pal.deleteBezel : pal.light;
    const int gap = uiScaled(8);
    const int monoH = textLineHeight(mono);

    // What is heard now, for the play bar and the follow.
    bool playing = false;
    bool songMode = false;
    Engine::RowAt heard;
    bool haveHeard = false;
    int voices = 0;
    double heardT = 0.0;
    {
      auto& live = Live::get();
      std::lock_guard<std::mutex> lock(live.mutex());
      playing = live.engine().playing();
      songMode = live.engine().mode() == Engine::Mode::Song;
      heardT = live.heardTime(SDL_GetTicks());
      haveHeard = playing && live.engine().rowAt(heardT, heard);
      voices = live.engine().activeVoices();
    }
    if (haveHeard && musicFollow_) {
      musicPattern_ = heard.pattern;
      musicRow_ = heard.row;
      if (songMode) musicOrderPos_ = heard.order;
    }

    // -- THE TOP BAR -----------------------------------------------------------
    const int barH = std::max(uiScaled(30), textLineHeight(fontSmall_) + uiScaled(12));
    int bx = area.x;
    // Each box is as wide as its word needs in the language on screen. Where
    // the bar has no room for that, all the words give way alike.
    static constexpr const char* kPlay[5] = {"> SONG", "> PATTERN", "STOP", "EDIT", "FOLLOW"};
    static constexpr const char* kStep[4] = {"BPM", "SPD", "OCT", "STEP"};
    int words = 0;
    for (const char* w : kPlay) words += std::max(uiScaled(50), musicLabelW(w));
    for (const char* w : kStep) words += musicLabelW(w);
    const int boxes = uiScaled(4 * (22 + 40 + 22) + 21 * 4 + 8);
    const int titleW = uiScaled(90);
    const double give = std::min(1.0, std::max(0, area.w - boxes - titleW) / static_cast<double>(std::max(1, words)));
    auto placePx = [&](int w) {
      SDL_Rect r {bx, area.y, w, barH};
      bx += r.w + uiScaled(4);
      return r;
    };
    auto place = [&](int w) { return placePx(uiScaled(w)); };
    auto placeWord = [&](const char* word, int least) {
      return placePx(static_cast<int>(std::max(uiScaled(least), musicLabelW(word)) * give));
    };
    musicButton(placeWord(kPlay[0], 50), kPlay[0], kMbPlaySong, 0, "Play the song from the start (Enter)", playing && songMode);
    musicButton(placeWord(kPlay[1], 50), kPlay[1], kMbPlayPattern, 0, "Loop the pattern you are editing (Ctrl+Enter)", playing && !songMode);
    musicButton(placeWord(kPlay[2], 50), kPlay[2], kMbStop, 0, "Stop (Space while playing)");
    musicButton(placeWord(kPlay[3], 50), kPlay[3], kMbEdit, 0, "The keys write into the pattern (Space while stopped)", musicEdit_);
    musicButton(placeWord(kPlay[4], 50), kPlay[4], kMbFollow, 0, "The pattern follows the song while it plays", musicFollow_);
    bx += uiScaled(8);
    auto stepper = [&](const char* label, const std::string& value, int dec, int inc, int type, const char* tip) {
      SDL_Rect l = placeWord(label, 0);
      drawTextSafe(controlRenderer_, fontSmall_, l, label, pal.fg);
      musicButton(place(22), "-", dec, 0, tip);
      SDL_Rect v = place(40);
      drawCenteredTextSafe(controlRenderer_, mono, v, value, pal.fg, false);
      if (type) dashButtons_.push_back({v, QuickAction::TrackerMusic, tip, musicParam(type)});
      musicButton(place(22), "+", inc, 0, tip);
    };
    stepper(kStep[0], std::to_string(s.bpm), kMbBpmDec, kMbBpmInc, kMbBpmType, "Tempo: one tick is 2.5 / BPM seconds");
    stepper(kStep[1], std::to_string(s.speed), kMbSpeedDec, kMbSpeedInc, 0, "Ticks a row: lower plays the rows faster");
    stepper(kStep[2], std::to_string(musicOctave_), kMbOctDec, kMbOctInc, 0, "The note keys' octave (F1-F8)");
    stepper(kStep[3], std::to_string(musicStep_), kMbStepDec, kMbStepInc, 0, "Rows the cursor moves after a note (`)");
    {
      const int restW = std::max(0, area.x + area.w - bx);
      SDL_Rect r {bx, area.y, restW, barH};
      const std::string title = s.title.empty() ? std::string("untitled song") : s.title;
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {r.x + uiScaled(6), r.y, r.w - uiScaled(6), r.h},
                   ellipsizeToPixelWidth(fontSmall_, title, r.w - uiScaled(8)), pal.fgSoft, false);
      dashButtons_.push_back({r, QuickAction::TrackerMusic, "The song's title", musicParam(kMbTitle)});
    }

    // -- COLUMNS: order | pattern | instruments | output ----------------------------
    const int bodyY = area.y + barH + gap;
    const int bodyH = std::max(0, area.y + area.h - bodyY);
    const int orderW = std::clamp(musicLabelW("ORDER"), uiScaled(80), uiScaled(110));
    const int instW = uiScaled(256);
    int outH = std::max(uiScaled(200), bodyH - uiScaled(60));
    int outW = project_.musicShape == 0 ? outH * 9 / 16 : std::min(uiScaled(420), outH * 16 / 9);
    // The picture gives the pattern its room, down to 3/5 of its size: which
    // channels are in sight matters more than how big the monitor is.
    {
      const int need = uiScaled(34) + s.channelCount() * (measuredWidthIn(mono, "0") * 13 + uiScaled(10));
      const int have = area.w - orderW - instW - outW - gap * 3;
      const int less = musicView_ == MusicView::Mix ? 0 : std::clamp(need - have, 0, outW * 2 / 5);
      outH = outH * (outW - less) / std::max(1, outW);
      outW -= less;
    }
    SDL_Rect orderRect {area.x, bodyY, orderW, bodyH};
    SDL_Rect outRect {area.x + area.w - outW, bodyY, outW, outH};
    SDL_Rect instRect {outRect.x - gap - instW, bodyY, instW, bodyH};
    SDL_Rect grid {orderRect.x + orderRect.w + gap, bodyY, std::max(uiScaled(160), instRect.x - gap - (orderRect.x + orderRect.w + gap)), bodyH};

    // -- THE ORDER LIST ---------------------------------------------------------------
    if (musicView_ != MusicView::Mix && !musicClipOpen_) {
      Primitives::fillRect(controlRenderer_, orderRect, gridBg);
      const int lineH = monoH + uiScaled(4);
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {orderRect.x + uiScaled(6), orderRect.y + uiScaled(2), orderRect.w, lineH}, "ORDER", ink);
      const int btnH = uiScaled(22);
      const int btnY = orderRect.y + orderRect.h - btnH * 2 - uiScaled(4);
      const int listTop = orderRect.y + lineH + uiScaled(4);
      const int slots = std::max(1, (btnY - listTop) / lineH);
      const int first = std::clamp(musicOrderPos_ - slots / 2, 0, std::max(0, static_cast<int>(s.order.size()) - slots));
      for (int k = 0; k < slots && first + k < static_cast<int>(s.order.size()); ++k) {
        const int pos = first + k;
        SDL_Rect r {orderRect.x, listTop + k * lineH, orderRect.w, lineH};
        const bool heardHere = haveHeard && heard.order == pos && songMode;
        if (pos == musicOrderPos_) Primitives::fillRect(controlRenderer_, r, paletteMix(pal.dark, pal.mid, 0.45));
        else if (heardHere) Primitives::fillRect(controlRenderer_, r, gridBeat);
        drawTextSafe(controlRenderer_, mono, SDL_Rect {r.x + uiScaled(6), r.y, r.w - uiScaled(8), r.h},
                     hex2(pos) + " " + hex2(s.order[static_cast<std::size_t>(pos)]), heardHere ? inkPlay : ink, false);
        dashButtons_.push_back({r, QuickAction::TrackerMusic, "This position: the pattern it plays", musicParam(kMbOrderSelect, pos)});
      }
      const int bw = (orderRect.w - uiScaled(4)) / 3;
      const struct { const char* l; int code; const char* tip; } ob[6] = {
        {"+", kMbOrderIns, "Put the pattern you are editing after this position"}, {"-", kMbOrderDel, "Take this position out"},
        {"^", kMbOrderUp, "Move this position up"}, {"<", kMbOrderPatDec, "The pattern before, at this position"},
        {">", kMbOrderPatInc, "The pattern after, at this position"}, {"v", kMbOrderDown, "Move this position down"}};
      for (int i = 0; i < 6; ++i) {
        SDL_Rect r {orderRect.x + (i % 3) * (bw + uiScaled(2)), btnY + (i / 3) * (btnH + uiScaled(2)), bw, btnH};
        musicButton(r, ob[i].l, ob[i].code, 0, ob[i].tip);
      }
    }

    // A console wants the room: the mixer stands where the pattern, its order
    // and the instruments do.
    const bool mixer = musicView_ == MusicView::Mix;
    if (mixer) grid = SDL_Rect {area.x, bodyY, outRect.x - gap - area.x, bodyH};

    // -- THE MIX, under the pattern --------------------------------------------------
    musicMixBegin();
    if (const int mixH = musicClipOpen_ ? 0 : musicMixHeight(grid.h); mixH > 0) {
      grid.h -= mixH;
      renderMusicMix(SDL_Rect {grid.x, grid.y + grid.h, grid.w, mixH});
    }
    if (mixer) renderMusicStrips(grid);
    musicMixEnd();

    // -- THE CLIP EDITOR, where the order and the pattern were ---------------------------
    if (musicClipOpen_ && !mixer) renderMusicClip(SDL_Rect {area.x, bodyY, instRect.x - gap - area.x, bodyH});

    // -- THE PATTERN ------------------------------------------------------------------
    if (!mixer && !musicClipOpen_) {
      Primitives::fillRect(controlRenderer_, grid, gridBg);
      const Pattern& P = s.patterns[static_cast<std::size_t>(musicPattern_)];
      const int rows = static_cast<int>(P.rows.size());
      const int nch = s.channelCount();
      // pattern bar: < NN > NEW DUP DEL LEN, CHN + -
      const int pbH = uiScaled(24);
      int px = grid.x;
      const std::string len = "LEN " + std::to_string(rows);
      const std::array<std::string, 8> barWords {"NEW", "DUP", "DEL", len, "+ CHN", "- CHN", "FX", "MIX"};
      int barNeeds = uiScaled(22 * 2 + 64) + uiScaled(3) * 11;
      for (const std::string& w : barWords) barNeeds += musicLabelW(w);
      const double barGive = std::min(1.0, grid.w / static_cast<double>(std::max(1, barNeeds)));
      auto pplacePx = [&](int w) {
        SDL_Rect r {px, grid.y, static_cast<int>(w * barGive), pbH};
        px += r.w + uiScaled(3);
        return r;
      };
      auto pplace = [&](int w) { return pplacePx(uiScaled(w)); };
      auto pword = [&](std::size_t i) { return pplacePx(musicLabelW(barWords[i])); };
      musicButton(pplace(22), "<", kMbPatPrev, 0, "The pattern before");
      {
        SDL_Rect r = pplace(64);
        drawCenteredTextSafe(controlRenderer_, mono, r, "PAT " + hex2(musicPattern_), ink, false);
      }
      musicButton(pplace(22), ">", kMbPatNext, 0, "The pattern after");
      musicButton(pword(0), barWords[0], kMbPatNew, 0, "A new empty pattern of the same length");
      musicButton(pword(1), barWords[1], kMbPatDup, 0, "A copy of this pattern");
      musicButton(pword(2), barWords[2], kMbPatDel, 0, "Delete this pattern, if the order does not use it");
      musicButton(pword(3), barWords[3], kMbPatLen, 0, "Rows in this pattern, 1-256");
      musicButton(pword(4), barWords[4], kMbChanAdd, 0, "A channel at the end (up to 10)");
      musicButton(pword(5), barWords[5], kMbChanDel, 0, "Delete the last channel, if it plays nothing");
      musicButton(pword(6), barWords[6], kMbMixOpen, 0, "This channel's effects and plugins, under the pattern", musicView_ == MusicView::Fx);
      musicButton(pword(7), barWords[7], kMbMixView, 0, "The mixer: every channel's fader, pan, sends and effects, the sends and the master");

      const int top = grid.y + pbH + uiScaled(4);
      // The letters come down to 4/5 before a channel goes out of sight.
      TTF_Font* gridFont = mono;
      const auto columnW = [&](TTF_Font* f) { return measuredWidthIn(f, "0") * 13 + uiScaled(10); };
      if (const auto ladder = fontLadders_.find(mono); ladder != fontLadders_.end()) {
        const int full = ladder->second.baseSize;
        for (int size = full - 1; size >= std::max(9, full * 4 / 5); --size) {
          if (uiScaled(34) + nch * columnW(gridFont) <= grid.w) break;
          if (TTF_Font* smaller = fontAtSize(mono, size)) gridFont = smaller;
        }
      }
      const int gridH = textLineHeight(gridFont);
      const int numW = uiScaled(34);
      const int charW = std::max(1, measuredWidthIn(gridFont, "0"));
      // Room to spare goes between the channels.
      const int colW = std::clamp((grid.w - numW) / std::max(1, nch), columnW(gridFont), columnW(gridFont) + uiScaled(28));
      const int visibleCols = std::max(1, (grid.w - numW) / colW);
      if (musicCh_ < musicFirstCh_) musicFirstCh_ = musicCh_;
      if (musicCh_ >= musicFirstCh_ + visibleCols) musicFirstCh_ = musicCh_ - visibleCols + 1;
      musicFirstCh_ = std::clamp(musicFirstCh_, 0, std::max(0, nch - visibleCols));
      const int lastCh = std::min(nch, musicFirstCh_ + visibleCols);
      const int headH = gridH + uiScaled(8);
      Primitives::fillRect(controlRenderer_, SDL_Rect {grid.x, top, grid.w, headH}, gridHead);
      for (int c = musicFirstCh_; c < lastCh; ++c) {
        const SDL_Rect head {grid.x + numW + (c - musicFirstCh_) * colW, top, colW, headH};
        const bool muted = (project_.musicMuted & (1u << c)) != 0u;
        const std::string name = std::to_string(c + 1) + (s.channels[static_cast<std::size_t>(c)].name.empty() ? std::string() : " " + s.channels[static_cast<std::size_t>(c)].name);
        drawTextSafe(controlRenderer_, gridFont, SDL_Rect {head.x + uiScaled(6), head.y + uiScaled(4), head.w - uiScaled(56), gridH},
                     name, muted ? pal.deleteBezel : (c == musicCh_ ? inkPlay : ink), false);
        const int flagW = uiScaled(20);
        SDL_Rect mRect {head.x + head.w - flagW * 2 - uiScaled(6), head.y + uiScaled(3), flagW, gridH};
        SDL_Rect sRect {mRect.x + flagW + uiScaled(2), mRect.y, flagW, gridH};
        musicButton(mRect, "M", kMbChanMute, c, "Mute this channel (Shift+M)", muted);
        musicButton(sRect, "S", kMbChanSolo, c, "Hear only this channel; again: all");
      }
      const int bodyTop = top + headH;
      const int legendH = textLineHeight(fontSmall_) + uiScaled(8);
      const int bodyBottom = grid.y + grid.h - legendH;
      const int rowH = gridH + uiScaled(4);
      const int slots = std::max(1, (bodyBottom - bodyTop) / rowH);
      const int firstRow = musicRow_ - slots / 2;
      const int heardRow = haveHeard && heard.pattern == musicPattern_ ? heard.row : -1;
      const int beat = std::max(1, s.rowsPerBeat);
      for (int i = 0; i < slots; ++i) {
        const int r = firstRow + i;
        if (r < 0 || r >= rows) continue;
        const int y = bodyTop + i * rowH;
        const SDL_Rect rowRect {grid.x, y, grid.w, rowH};
        if (r == heardRow) Primitives::fillRect(controlRenderer_, rowRect, paletteMix(pal.dark, pal.mid, 0.45));
        else if (r % beat == 0) Primitives::fillRect(controlRenderer_, rowRect, gridBeat);
        musicGridText(gridFont, grid.x + uiScaled(6), y, rowH, hex2(r), r == heardRow ? inkPlay : pal.mid);
        for (int c = musicFirstCh_; c < lastCh; ++c) {
          const SDL_Rect cell {grid.x + numW + (c - musicFirstCh_) * colW, y, colW, rowH};
          Primitives::fillRect(controlRenderer_, SDL_Rect {cell.x, cell.y, 1, cell.h}, rule);
          if (musicInSelection(r, c)) Primitives::fillRect(controlRenderer_, cell, paletteMix(pal.deep, pal.mid, 0.4));
          const Cell& cl = P.rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)];
          const std::string text = formatCell(cl);
          const SDL_Color rowInk = r == heardRow ? inkPlay : ink;
          // the note, instrument and volume, then the effect in its own colour
          musicGridText(gridFont, cell.x + uiScaled(6), y, rowH, text.substr(0, 10), cl.empty() ? inkDim : rowInk);
          musicGridText(gridFont, cell.x + uiScaled(6) + charW * 10, y, rowH, text.substr(10),
                        cl.fx < 0 ? inkDim : fxIsVideo(cl.fx) ? inkVideo : rowInk);
          dashButtons_.push_back({cell, QuickAction::TrackerMusic, "Put the cursor here", musicParam(kMbCell, r * 16 + c)});
          if (r == musicRow_ && c == musicCh_) {
            static const int kStart[8] = {0, 4, 5, 7, 8, 10, 11, 12};
            static const int kLen[8] = {3, 1, 1, 1, 1, 1, 1, 1};
            const SDL_Rect f {cell.x + uiScaled(6) + charW * kStart[musicField_] - 1, y, charW * kLen[musicField_] + 2, rowH};
            Primitives::strokeRect(controlRenderer_, f, cursorInk);
          }
        }
        if (r == musicRow_) Primitives::strokeRect(controlRenderer_, rowRect, cursorInk);
      }
      // A red frame while the keys write notes, seen from across the room (as in Renoise).
      if (musicEdit_) {
        for (int k = 0; k < uiScaled(2); ++k) {
          Primitives::strokeRect(controlRenderer_, SDL_Rect {grid.x + k, top + k, grid.w - k * 2, grid.y + grid.h - top - k * 2}, pal.deleteBezel);
        }
      }
      if (nch > visibleCols) {
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {grid.x + uiScaled(2), top + uiScaled(4), numW, gridH},
                     std::to_string(musicFirstCh_ + 1) + "+", inkDim, false);
      }
      // -- the legend
      const SDL_Rect legend {grid.x, bodyBottom, grid.w, legendH};
      Primitives::fillRect(controlRenderer_, SDL_Rect {legend.x, legend.y, legend.w, 1}, rule);
      // Playing, the position takes the whole line; stopped, half of it, and
      // the other half says what the keys do.
      std::string where = playing ? (haveHeard ? "POS " + hex2(heard.order) + " PAT " + hex2(heard.pattern) + " ROW " + hex2(heard.row)
                                               : std::string("PLAYING"))
                                  : std::string("STOPPED");
      where += "  " + std::to_string(voices) + " VOICES";
      // On a knob letter, stopped, the line says which knob it turns.
      const Cell& under = P.rows[static_cast<std::size_t>(std::clamp(musicRow_, 0, rows - 1))][static_cast<std::size_t>(musicCh_)];
      if (!playing && musicField_ >= 5 && knobLetterIndex(under.fx) >= 0) {
        const KnobLink* link = knobAt(s.channels[static_cast<std::size_t>(musicCh_)], fxLetter(under.fx));
        where = std::string(1, fxLetter(under.fx)) + "xx: " + (link ? musicKnobLinkName(*link, musicCh_) : std::string("-"));
      }
      const int whereW = playing ? legend.w - uiScaled(16) : legend.w / 2;
      drawTextSafe(controlRenderer_, mono, SDL_Rect {legend.x + uiScaled(8), legend.y + uiScaled(4), whereW, legendH}, where, pal.fg, false);
      if (!playing) {
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {legend.x + legend.w / 2, legend.y + uiScaled(4), legend.w / 2 - uiScaled(8), legendH},
                     musicEdit_ ? "EDIT is on: the keys write notes" : "Z S X D C... play notes - Space: EDIT",
                     musicEdit_ ? pal.deleteBezel : inkDim);
      }
    }

    // -- INSTRUMENTS --------------------------------------------------------------------
    if (!mixer) {
      Primitives::fillRect(controlRenderer_, instRect, gridBg);
      const int lineH = textLineHeight(fontSmall_) + uiScaled(6);
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {instRect.x + uiScaled(6), instRect.y + uiScaled(2), instRect.w, lineH}, "INSTRUMENTS", ink);
      const int listTop = instRect.y + lineH + uiScaled(2);
      const int listSlots = 7;
      const int ni = static_cast<int>(s.instruments.size());
      const int first = std::clamp(musicInst_ - 1 - listSlots / 2, 0, std::max(0, ni - listSlots));
      for (int k = 0; k < listSlots; ++k) {
        const int n = first + k + 1;
        SDL_Rect r {instRect.x, listTop + k * lineH, instRect.w, lineH};
        if (n > ni) {
          if (n == ni + 1) {
            drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {r.x + uiScaled(6), r.y, r.w - uiScaled(8), r.h},
                         ni == 0 ? "drop a video or a sound here" : "", inkDim);
          }
          continue;
        }
        const Instrument& I = s.instruments[static_cast<std::size_t>(n - 1)];
        if (n == musicInst_) Primitives::fillRect(controlRenderer_, r, paletteMix(pal.dark, pal.mid, 0.45));
        std::string label = hex2(n) + " " + (I.name.empty() ? fs::path(I.video).stem().string() : I.name);
        const auto raw = musicRaw_.find(musicRawKey(musicFilePath(I.video), I.start));
        const bool noFile = I.video.empty() && !I.plugin.empty();
        const bool loading = !noFile && (raw == musicRaw_.end() || raw->second.loading);
        const bool failed = (!noFile && raw != musicRaw_.end() && !raw->second.loading && !raw->second.error.empty()) || musicInstrumentFailed(n);
        if (loading) label += "  ...";
        drawTextSafe(controlRenderer_, mono, SDL_Rect {r.x + uiScaled(6), r.y, r.w - uiScaled(8), r.h},
                     ellipsizeToPixelWidth(mono, label, r.w - uiScaled(10)), failed ? pal.deleteBezel : ink, false);
        dashButtons_.push_back({r, QuickAction::TrackerMusic, "The instrument the note keys play (Shift+Up/Down)", musicParam(kMbInstSelect, n)});
      }
      int y = listTop + listSlots * lineH + uiScaled(2);
      const struct { const char* l; int code; const char* tip; } ib[5] = {
        {"VST", kMbInstPlugin, "A new instrument played by a VST3 on this computer"},
        {"NEW", kMbInstNew, "New instruments from clips or sounds (or drop them here)"},
        {"LOAD", kMbInstLoad, "Another file for this instrument; how it sounds stays"},
        {"DUP", kMbInstDup, "Another instrument from the same file, to take another region"},
        {"DEL", kMbInstDel, "Delete this instrument, if no pattern uses it"}};
      const auto ibAt = musicRow(SDL_Rect {instRect.x + uiScaled(2), y, instRect.w - uiScaled(4), uiScaled(22)},
                                 {ib[0].l, ib[1].l, ib[2].l, ib[3].l, ib[4].l}, uiScaled(2));
      for (std::size_t i = 0; i < 5; ++i) musicButton(ibAt[i], ib[i].l, ib[i].code, 0, ib[i].tip);
      y += uiScaled(26);
      if (const Instrument* I = s.instrument(musicInst_); I && !I->plugin.empty()) {
        renderMusicPluginInstrument(SDL_Rect {instRect.x, y, instRect.w, instRect.y + instRect.h - uiScaled(28) - y}, lineH);
      } else if (I) {
        char b[64];
        // As wide as the longest word needs, so the words are one size.
        int wordW = uiScaled(50);
        for (const char* w : {"NAME", "FILE", "TUNE", "REGION", "LOOP", "ADSR", "DECAY", "SUSTAIN", "RELEASE", "A/V MS"}) {
          wordW = std::max(wordW, musicLabelW(w));
        }
        wordW = std::min(wordW, instRect.w * 2 / 5);
        const auto pair = [&](const SDL_Rect& r, const char* label, const std::string& value) {
          drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {r.x + uiScaled(2), r.y, wordW, r.h}, label, pal.fgSoft);
          drawTextSafe(controlRenderer_, mono, SDL_Rect {r.x + uiScaled(2) + wordW, r.y, r.w - wordW - uiScaled(4), r.h}, value, ink, false);
        };
        const auto row = [&](const char* label, const std::string& value, int field, const char* tip) {
          SDL_Rect r {instRect.x, y, instRect.w, lineH};
          pair(r, label, value);
          dashButtons_.push_back({r, QuickAction::TrackerMusic, tip, musicParam(kMbInstField, field)});
          y += lineH;
        };
        row("NAME", I->name, kMfName, "The instrument's name, shown on its tile");
        row("FILE", fs::path(I->video).filename().string(), kMfFile, "Another file for this instrument");
        std::snprintf(b, sizeof(b), "%s %+d", noteName(I->baseNote).c_str(), I->fine);
        row("TUNE", b, kMfTune, "At the base note the clip plays at its own speed");
        row("VOL", hex2(I->vol), kMfVol, "The loudest this instrument gets, 00-40");
        row("REV", hex2(I->reverb), kMfRev, "How much goes into the shared hall, 00-40");
        std::snprintf(b, sizeof(b), "%.3f-%.3f", I->start, I->end);
        // The region opens the clip editor (app_music_clip.ipp), where it is
        // seen and dragged; its numbers can still be typed there.
        {
          SDL_Rect r {instRect.x, y, instRect.w, lineH};
          pair(r, "REGION", std::string(b) + " >");
          dashButtons_.push_back({r, QuickAction::TrackerMusic,
                                  "The part of the file it plays: open the clip editor to see it, drag it, find the notes in it", musicParam(kMcOpen)});
          y += lineH;
        }
        std::snprintf(b, sizeof(b), "%.3f", I->hit);
        row("HIT", b, kMfHit, "Where the sound hits: a note's hit lands on its row");
        if (I->loop == LoopMode::None) std::snprintf(b, sizeof(b), "none");   // its points are not used
        else std::snprintf(b, sizeof(b), "%s %.3f-%.3f", I->loop == LoopMode::Forward ? "fwd" : "pp", I->loopStart, I->loopEnd);
        row("LOOP", b, kMfLoop, "none, forward or pingpong");
        std::snprintf(b, sizeof(b), "%d%s %d%s %s %d%s", I->a.v, I->a.ms ? "ms" : "t", I->d.v, I->d.ms ? "ms" : "t", hex2(I->s).c_str(),
                      I->r.v, I->r.ms ? "ms" : "t");
        row("ADSR", b, kMfA, "Attack, decay, sustain level and release");
        const struct { const char* l; int code; const char* tip; } ab[4] = {
          {"> HIT", kMbInstPlayHit, "Play it from its hit"}, {"AUTO", kMbInstAutoHit, "Find the hit in its sound"},
          {"TUNE", kMbInstAutoTune, "Find its pitch, so the notes sound as written"},
          {"FIT", kMbInstFit, "A loop that lasts a whole number of rows at C-4"}};
        // One row, or two of two where the named are long and there is room.
        const SDL_Rect abRow {instRect.x + uiScaled(2), y + uiScaled(2), instRect.w - uiScaled(4), uiScaled(22)};
        int abW = uiScaled(6);
        for (const auto& button : ab) abW += musicLabelW(button.l);
        const std::size_t perRow = abW > abRow.w && y + lineH * 4 + uiScaled(52) < instRect.y + instRect.h - uiScaled(28) ? 2 : 4;
        for (std::size_t from = 0; from < 4; from += perRow) {
          std::vector<std::string> named;
          for (std::size_t i = from; i < from + perRow; ++i) named.push_back(ab[i].l);
          const auto at = musicRow(SDL_Rect {abRow.x, y + uiScaled(2), abRow.w, abRow.h}, named, uiScaled(2));
          for (std::size_t i = 0; i < perRow; ++i) musicButton(at[i], ab[from + i].l, ab[from + i].code, 0, ab[from + i].tip);
          y += uiScaled(perRow == 4 || from == 2 ? 28 : 24);
        }
        // the envelope's other three, and the A/V offset, a row each when there is room
        if (y + lineH * 4 < instRect.y + instRect.h - uiScaled(28)) {
          std::snprintf(b, sizeof(b), "%d%s", I->d.v, I->d.ms ? "ms" : "t");
          row("DECAY", b, kMfD, "How long it falls to the sustain level");
          row("SUSTAIN", hex2(I->s), kMfS, "The level it stays at until a key-off");
          std::snprintf(b, sizeof(b), "%d%s", I->r.v, I->r.ms ? "ms" : "t");
          row("RELEASE", b, kMfR, "How long it fades after a key-off");
          row("A/V MS", std::to_string(I->avOffsetMs), kMfAv, "A video whose sound is shifted against its picture");
        }
      }
      // the song's own buttons, at the foot of the column
      const int fy = instRect.y + instRect.h - uiScaled(24);
      const auto footAt = musicRow(SDL_Rect {instRect.x + uiScaled(2), fy, instRect.w - uiScaled(4), uiScaled(22)},
                                   {"OPEN", "DEMO", "RENDER", project_.musicShape == 0 ? "9:16" : "FILL"}, uiScaled(2));
      const auto foot = [&](std::size_t i) { return footAt[i]; };
      musicButton(foot(0), "OPEN", kMbImport, 0, "Open a PoopTracker song (.poop), or drop it here");
      musicButton(foot(1), "DEMO", kMbDemo, 0, "Open the demo song that comes with Deckboy");
      // A long song at full size takes minutes: the button counts them down.
      const int done = musicRendering_ ? musicRenderPercent_.load() : -1;
      musicButton(foot(2), done < 0 ? "RENDER" : std::to_string(done) + "%", kMbRender, 0, "The song as a video file",
                  musicRendering_, done < 0);
      musicButton(foot(3), project_.musicShape == 0 ? "9:16" : "FILL", kMbShape, 0,
                  "The tracker source's shape on an output: 9:16, or the output's own");
    }

    // -- THE OUTPUT ----------------------------------------------------------------------
    {
      Primitives::fillRect(controlRenderer_, outRect, SDL_Color {0, 0, 0, 255});
      // drawn at half the box on a big desk: it is a monitor, not the output
      const int pw = std::max(64, std::min(outRect.w, 360));
      const int ph = std::max(64, pw * outRect.h / std::max(1, outRect.w));
      if (!musicPreviewTex_ || musicPreviewTexW_ != pw || musicPreviewTexH_ != ph) {
        if (musicPreviewTex_) SDL_DestroyTexture(musicPreviewTex_);
        musicPreviewTex_ = deckboyCreateTexture(controlRenderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, pw, ph);
        musicPreviewTexW_ = pw;
        musicPreviewTexH_ = ph;
      }
      musicPreviewPixels_.resize(static_cast<std::size_t>(pw) * static_cast<std::size_t>(ph) * 4u);
      std::vector<Engine::Tile> tiles;
      {
        auto& live = Live::get();
        std::lock_guard<std::mutex> lock(live.mutex());
        ComposeOptions opt;
        opt.accent = (static_cast<std::uint32_t>(pal.mid.r) << 16) | (static_cast<std::uint32_t>(pal.mid.g) << 8) | pal.mid.b;
        opt.memory = &musicPreviewMemory_;
        live.engine().compose(heardT, musicPreviewPixels_.data(), pw, ph, pw * 4, opt);
        tiles = live.engine().tiles(heardT, pw, ph);
        for (auto& t : tiles) {
          const Engine::ChannelView cv = live.engine().channelView(t.ch, heardT);
          // the label: channel, instrument, note
          const Instrument* I = musicSong().instrument(cv.inst);
          const std::string label = std::to_string(t.ch + 1) + (I ? " " + I->name + " " + noteName(cv.note) : std::string());
          const SDL_Rect r {outRect.x + t.x * outRect.w / pw, outRect.y + t.y * outRect.h / ph, t.w * outRect.w / pw, t.h * outRect.h / ph};
          musicTileLabels_.push_back({r, label});
        }
      }
      if (musicPreviewTex_) {
        SDL_UpdateTexture(musicPreviewTex_, nullptr, musicPreviewPixels_.data(), pw * 4);
        const SDL_FRect dst = deckboyToFRect(outRect);
        SDL_RenderTexture(controlRenderer_, musicPreviewTex_, nullptr, &dst);
      }
      // One size for every tile's label: the largest at which the longest fits.
      TTF_Font* tagFont = mono;
      if (const auto ladder = fontLadders_.find(mono); ladder != fontLadders_.end()) {
        const auto allFit = [&]() {
          return std::all_of(musicTileLabels_.begin(), musicTileLabels_.end(), [&](const auto& t) {
            return measuredWidthIn(tagFont, t.second) + 16 <= t.first.w - uiScaled(8);
          });
        };
        for (int size = ladder->second.baseSize - 1; size >= std::max(9, ladder->second.baseSize * 4 / 5) && !allFit(); --size) {
          if (TTF_Font* smaller = fontAtSize(mono, size)) tagFont = smaller;
        }
      }
      const int tagH = textLineHeight(tagFont);
      for (auto& [r, label] : musicTileLabels_) {
        // Still too long: the name gives way, the note stays.
        const std::size_t note = label.rfind(' ');
        while (note != std::string::npos && label.size() > 8 && measuredWidthIn(tagFont, label) + 16 > r.w - uiScaled(8)) {
          std::size_t at = label.rfind(' ');
          if (at <= 3) break;
          do { label.erase(--at, 1); } while (at > 0 && (static_cast<unsigned char>(label[at - 1]) & 0xC0) == 0x80);
        }
        const SDL_Rect tag {r.x + uiScaled(4), r.y + r.h - tagH - uiScaled(6), std::min(r.w - uiScaled(8), measuredWidthIn(tagFont, label) + 16), tagH + uiScaled(2)};
        Primitives::fillRect(controlRenderer_, tag, SDL_Color {0, 0, 0, 160});
        drawTextSafe(controlRenderer_, tagFont, tag, label, white, false);
      }
      musicTileLabels_.clear();
      Primitives::strokeRect(controlRenderer_, outRect, pal.mid);
      int captionY = outRect.y + outRect.h + uiScaled(4);
      for (const std::string& l : onTwoLines(fontSmall_, shownText("a deck plays this as the Tracker source"), outRect.w - 16)) {
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {outRect.x, captionY, outRect.w, textLineHeight(fontSmall_)}, l, inkDim, false);
        captionY += textLineHeight(fontSmall_);
      }
    }
  }
  std::vector<std::pair<SDL_Rect, std::string>> musicTileLabels_;


  // ---- the song as a video file --------------------------------------------------------
  // Played twice, offline, by an engine of its own: once for the sound (into a
  // file beside the video), once for the picture (into ffmpeg), so the two are
  // the same performance sample for sample.
  double musicSongSeconds() const {
    const auto& s = project_.music;
    int bpm = s.bpm, speed = s.speed;
    double t = 0.0;
    for (int pat : s.order) {
      if (pat < 0 || pat >= static_cast<int>(s.patterns.size())) continue;
      for (const auto& row : s.patterns[static_cast<std::size_t>(pat)].rows) {
        for (const auto& c : row) {
          if (c.fx == deckboy::music::fxIndex('F') && c.param > 0) {
            if (c.param < 32) speed = c.param;
            else bpm = c.param;
          }
        }
        t += speed * deckboy::music::tickSeconds(bpm);
      }
      if (t > 600.0) break;
    }
    return std::min(600.0, t);
  }

  bool musicRenderToFile(const std::string& out, double seconds, int w, int h, std::string* why = nullptr) {
    if (musicRendering_) {
      if (why) *why = "a render is already running";
      return false;
    }
    // Everything it needs, copied now: the song may be edited while it renders.
    musicCapturePlugins();
    auto song = std::make_shared<deckboy::music::Song>(project_.music);
    std::vector<deckboy::music::InstrumentMedia> media;
    for (const auto& I : song->instruments) media.push_back(musicMediaFor(I));
    for (std::size_t i = 0; i < media.size(); ++i) {
      if (!media[i].sound && !(song->instruments[i].video.empty() && !song->instruments[i].plugin.empty())) {
        if (why) *why = "instrument " + deckboy::music::hex2(static_cast<int>(i + 1)) + " is still being read";
        triggerToast("render: an instrument is still being read", ToastKind::Warning);
        return false;
      }
    }
    if (seconds <= 0.0) seconds = musicSongSeconds() + 2.0;   // the song once, and its last notes ringing out
    seconds = std::clamp(seconds, 0.5, 600.0);
    w = std::clamp(w, 64, 3840) & ~1;
    h = std::clamp(h, 64, 3840) & ~1;
    const int shape = project_.musicShape;
    // Plugins of its own, opened here and told there is no clock to keep up
    // with, so the song on air does not share an echo with the file.
    musicRenderRack_ = std::make_shared<deckboy::music::PluginRack>(48000.0, true);
    musicRendering_ = true;
    musicRenderPercent_ = -1;
    bool plugged = song->plugged();
    deckboy::music::forEachStrip(*song, [&](deckboy::music::StripRef, const deckboy::music::Strip& strip) {
      for (const auto& fx : strip.fx) plugged = plugged || !fx.pluginId.empty();
    });
    musicRenderResult_ = plugged ? "rendering: opening its plugins" : "rendering";
    if (!plugged) triggerToast("rendering the song: " + std::to_string(static_cast<int>(seconds)) + " s");
    App* app = this;
    std::thread([app, song, media, seconds, w, h, out, shape, plugged, controls = musicWaitingControls_, rack = musicRenderRack_]() mutable {
      // THE PLUGINS OPEN HERE, not on the desk's thread, and are waited for,
      // though not for ever: one that is waiting on a window of its own never
      // opens, and the song is then made without it, which is said.
      const char* const limit = std::getenv("DECKBOY_RENDER_PLUGIN_WAIT_S");
      const auto say = [app](std::function<void()> what) {
        std::lock_guard<std::mutex> lock(app->sdlDialogMutex_);
        app->sdlDialogActions_.emplace_back(std::move(what));
      };
      const double wait = limit ? deckboy::core::utils::finiteStrtod(limit, nullptr) : 60.0;
      const auto late = [&](const std::string& id) {
        say([app, id]() {
          app->triggerToastTranslated(deckboy::core::i18n::format("{1} has not opened: the render goes on without it", {pluginFileLabel(id)}),
                                      ToastKind::Warning, kToastReadableMs);
        });
      };
      std::shared_ptr<deckboy::music::Rig> rig = rack->buildWaiting(*song, wait, late);
      // Controls the show's own plugins were still to be given.
      if (musicTurnWaiting(controls, *song, *rack)) {
        rack->settle();
        rig = rack->build(*song);
      }
      std::string without;
      for (const std::string& id : rack->takeMissing()) {
        const std::size_t slash = id.find_last_of("/\\");
        without += (without.empty() ? " without " : ", ") + (slash == std::string::npos ? id : id.substr(slash + 1));
      }
      rack.reset();   // the desk closes its plugins, on its own thread
      say([app, without, plugged, seconds]() {
        app->musicRenderResult_ = "rendering" + without;
        if (plugged) app->triggerToast("rendering the song: " + std::to_string(static_cast<int>(seconds)) + " s");
      });
      // From here on it takes only the time the show leaves over; its ffmpeg
      // does the same. After the plugins: a thread of theirs, started from
      // this one, would stay at this priority on Linux.
      SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
      std::string error;
      const auto makeEngine = [&](deckboy::music::Engine& e) {
        e.setSong(song.get());
        for (std::size_t i = 0; i < media.size(); ++i) e.setMedia(static_cast<int>(i + 1), media[i]);
        e.playOnce(true);   // the file ends where the song does, not a second into its start
        e.play(deckboy::music::Engine::Mode::Song);
      };
      // the sound
      const fs::path audio = fs::path(out).replace_extension(".tracker-audio.f32");
      {
        deckboy::music::Engine e(48000);
        // The plugins' look-ahead is cut off the front, so the first note is
        // where the picture has it.
        int early = rig->latency;
        e.mixer().setRig(std::move(rig));
        makeEngine(e);
        std::ofstream f(audio, std::ios::binary);
        std::vector<float> buf(4800 * 2);
        for (int done = 0; done < static_cast<int>(seconds * 48000.0);) {
          e.render(buf.data(), 4800);
          const int skip = std::min(early, 4800);
          early -= skip;
          done += 4800 - skip;
          f.write(reinterpret_cast<const char*>(buf.data() + skip * 2), static_cast<std::streamsize>(static_cast<std::size_t>(4800 - skip) * 2 * sizeof(float)));
        }
        if (!f) error = "could not write the sound";
      }
      // the picture
      if (error.empty()) {
        const std::string size = std::to_string(w) + "x" + std::to_string(h);
        ChildProcess ff;
        bool ok = spawnProcess(ff, {"ffmpeg", "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgba", "-s", size, "-framerate", "30",
                                    "-i", "-", "-f", "f32le", "-ar", "48000", "-ac", "2", "-i", audio.string(), "-c:v", "libx264",
                                    "-pix_fmt", "yuv420p", "-crf", "18", "-preset", "veryfast", "-c:a", "aac", "-b:a", "192k",
                                    "-shortest", "-movflags", "+faststart", out},
                               SpawnOptions::pipedStdinInBackground()) &&
                  ff.writeFd >= 0;
        if (!ok) error = "could not start ffmpeg";
        deckboy::music::Engine e(48000);
        makeEngine(e);
        std::vector<float> sink(1600 * 2);
        std::vector<std::uint8_t> frame(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
        const int frames = static_cast<int>(seconds * 30.0);
        deckboy::music::PictureMemory memory;
        deckboy::music::ComposeOptions picture;
        picture.memory = &memory;
        for (int f = 0; f < frames && ok; ++f) {
          app->musicRenderPercent_ = static_cast<int>(100LL * f / std::max(1, frames));
          e.render(sink.data(), 1600);   // one frame's sound: 48000 / 30
          const double t = f / 30.0;
          std::fill(frame.begin(), frame.end(), 0);
          for (std::size_t i = 3; i < frame.size(); i += 4) frame[i] = 255;
          int x = 0, y = 0, fw = w, fh = h;
          if (shape == 0) deckboy::music::fitNineSixteen(w, h, x, y, fw, fh);
          e.compose(t, frame.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u, fw, fh, w * 4, picture);
          ok = writeAllToFd(ff.writeFd, frame.data(), frame.size());
          if (!ok) error = "ffmpeg stopped taking frames";
        }
        ff.finish(120000);
        std::error_code ec;
        if (ok && !(fs::exists(fs::path(out), ec) && fs::file_size(fs::path(out), ec) > 0)) error = "ffmpeg made no file";
      }
      std::error_code ec;
      fs::remove(audio, ec);
      std::lock_guard<std::mutex> lock(app->sdlDialogMutex_);
      app->sdlDialogActions_.emplace_back([app, error, out, without]() mutable {
        app->musicRendering_ = false;
        for (const auto& [name, state] : app->musicRenderRack_->takeFailed()) {
          without += (without.empty() ? " without " : ", ") + name + (state == deckboy::music::PluginRack::State::Crashed ? " (crashed)" : "");
        }
        app->musicRenderResult_ = error.empty() ? "rendered " + out + without : "failed: " + error;
        if (error.empty()) app->triggerToast("song rendered: " + fs::path(out).filename().string());
        else app->triggerToast("render failed: " + error, ToastKind::Warning, kToastReadableMs);
      });
    }).detach();
    return true;
  }

  // ---- the remote -------------------------------------------------------------------------
  //   MUSIC                              -> where it stands
  //   MUSIC MODE SHOW|MUSIC              -> which tracker the dashboard shows (also TRACKER MODE)
  //   MUSIC PLAY [SONG|PATTERN] | STOP
  //   MUSIC BPM <n> | SPEED <n> | CHANNELS <n> | TITLE <text>
  //   MUSIC INST ADD <file> | INST <n> SET <key=value;...> | INST <n> DEL
  //   MUSIC CELL <pattern> <row> <channel> <note> <inst> <vol> <effect>   (hex numbers, as the pattern shows)
  //   MUSIC PATTERN ADD [rows] | PATTERN <n> ROWS <rows> | ORDER <hex> <hex> ...
  //   MUSIC MUTE <channel> [ON|OFF] | SOLO <channel>
  //   MUSIC IMPORT <file.poop> | MUSIC RENDER <out.mp4> [seconds] [WxH]
  //   MUSIC SHAPE 916|FILL | MUSIC LOADED | MUSIC NEW
  void handleMusicRemoteCommand(const std::vector<std::string>& parts) {
    using namespace deckboy::music;
    const auto up = [](std::string v) {
      for (char& c : v) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      return v;
    };
    const std::string sub = parts.size() > 1 ? up(parts[1]) : std::string();
    musicNormalise();
    auto& s = musicSong();
    const auto num = [&](std::size_t i, int base, int& out) {
      if (i >= parts.size()) return false;
      char* end = nullptr;
      const long v = std::strtol(parts[i].c_str(), &end, base);
      if (end == parts[i].c_str() || (end && *end)) return false;
      out = static_cast<int>(v);
      return true;
    };
    if (sub.empty()) {
      auto& live = Live::get();
      std::lock_guard<std::mutex> lock(live.mutex());
      const auto& e = live.engine();
      Engine::RowAt at;
      const bool have = e.playing() && e.rowAt(live.heardTime(SDL_GetTicks()), at);
      int loaded = 0;
      for (const auto& I : s.instruments) {
        const auto raw = musicRaw_.find(musicRawKey(musicFilePath(I.video), I.start));
        if (I.video.empty() && !I.plugin.empty()) ++loaded;
        else if (raw != musicRaw_.end() && !raw->second.loading && raw->second.pcm) ++loaded;
      }
      remoteCommandDetail_ = std::string("mode=") + (project_.trackerMusicMode ? "music" : "show") +
                             " state=" + (e.playing() ? (e.mode() == Engine::Mode::Song ? "song" : "pattern") : "stopped") +
                             " bpm=" + std::to_string(e.currentBpm()) + " speed=" + std::to_string(e.currentSpeed()) +
                             " channels=" + std::to_string(s.channelCount()) + " patterns=" + std::to_string(s.patterns.size()) +
                             " instruments=" + std::to_string(s.instruments.size()) + " loaded=" + std::to_string(loaded) +
                             " voices=" + std::to_string(e.activeVoices()) +
                             (have ? " order=" + hex2(at.order) + " pattern=" + hex2(at.pattern) + " row=" + hex2(at.row) : std::string()) +
                             " deck=" + (live.deckListening(SDL_GetTicks()) ? "1" : "0") +
                             " deckseen=" + std::to_string(live.deckSeen().flags.load()) + "/" +
                             std::to_string(live.deckSeen().asks.load()) + "/" + std::to_string(live.deckSeen().pulls.load()) +
                             " cue_fx_late_ms=" + std::to_string(live.deckSeen().lateUs.load() / 1000) +
                             " desk_audio=" + (musicStream_ ? "1" : "0") +
                             " latency=" + std::to_string(e.mixer().latencyFrames()) +
                             " render=\"" + musicRenderResult_ +
                             (musicRendering_ && musicRenderPercent_ >= 0 ? " " + std::to_string(musicRenderPercent_.load()) + "%" : std::string()) + "\"";
      return;
    }
    if (sub == "CLIP") {
      handleMusicClipCommand(parts);
      return;
    }
    if (handleMusicMixCommand(sub, parts)) return;
    if (sub == "MODE") {
      const std::string v = parts.size() > 2 ? up(parts[2]) : std::string();
      if (v != "SHOW" && v != "MUSIC") {
        failRemoteCommand("MUSIC MODE: SHOW or MUSIC");
        return;
      }
      project_.trackerMusicMode = v == "MUSIC";
      markProjectDirty();
      remoteCommandDetail_ = "tracker mode " + std::string(project_.trackerMusicMode ? "music" : "show");
      return;
    }
    if (sub == "NEW") {
      musicStop();
      pushUndoSnapshot();
      project_.music = newSong();
      project_.musicMuted = 0;
      musicChanged();
      remoteCommandDetail_ = "a new song";
      return;
    }
    if (sub == "PLAY") {
      const std::string v = parts.size() > 2 ? up(parts[2]) : std::string("SONG");
      musicPlay(v == "PATTERN");
      remoteCommandDetail_ = "playing " + std::string(v == "PATTERN" ? "the pattern" : "the song");
      return;
    }
    if (sub == "STOP") {
      musicStop();
      remoteCommandDetail_ = "stopped";
      return;
    }
    if (sub == "BPM" || sub == "SPEED" || sub == "CHANNELS") {
      int v = 0;
      const int lo = sub == "BPM" ? 32 : 1, hi = sub == "BPM" ? 255 : sub == "SPEED" ? 31 : kMaxChannels;
      if (!num(2, 10, v) || v < lo || v > hi) {
        failRemoteCommand("MUSIC " + sub + ": " + std::to_string(lo) + "-" + std::to_string(hi));
        return;
      }
      pushUndoSnapshot();
      if (sub == "BPM") s.bpm = v;
      else if (sub == "SPEED") s.speed = v;
      else {
        musicStop();
        s.channels.resize(static_cast<std::size_t>(v));
        fitChannels(s);
      }
      musicChanged();
      remoteCommandDetail_ = up(sub) + " " + std::to_string(v);
      return;
    }
    if (sub == "TITLE") {
      std::string t;
      for (std::size_t i = 2; i < parts.size(); ++i) t += (i > 2 ? " " : "") + parts[i];
      if (t.size() > 64) {
        failRemoteCommand("MUSIC TITLE: at most 64 characters");
        return;
      }
      pushUndoSnapshot();
      s.title = t;
      musicChanged();
      remoteCommandDetail_ = "title " + t;
      return;
    }
    if (sub == "INST") {
      const std::string a = parts.size() > 2 ? up(parts[2]) : std::string();
      if (musicPluginInstrumentCommand(parts)) return;
      if (a == "ADD") {
        std::string path;
        for (std::size_t i = 3; i < parts.size(); ++i) path += (i > 3 ? " " : "") + parts[i];
        if (path.empty() || !deckboy::pathExists(fs::path(path))) {
          failRemoteCommand("MUSIC INST ADD: no such file");
          return;
        }
        const int n = musicAddInstrument(path);
        if (n <= 0) {
          failRemoteCommand("MUSIC INST ADD: no room for another instrument");
          return;
        }
        remoteCommandDetail_ = "instrument " + hex2(n);
        return;
      }
      int n = 0;
      if (!num(2, 16, n) || !s.instrument(n)) {
        failRemoteCommand("MUSIC INST: no such instrument");
        return;
      }
      const std::string verb = parts.size() > 3 ? up(parts[3]) : std::string();
      if (verb == "DEL") {
        const std::size_t before = s.instruments.size();
        musicDeleteInstrument(n);
        if (s.instruments.size() == before) {
          failRemoteCommand("MUSIC INST DEL: instrument " + hex2(n) + " is used in a pattern");
          return;
        }
        remoteCommandDetail_ = "deleted instrument " + hex2(n);
        return;
      }
      if (verb == "SET") {
        std::string fields;
        for (std::size_t i = 4; i < parts.size(); ++i) fields += (i > 4 ? " " : "") + parts[i];
        std::string why;
        if (!musicSetInstrumentFields(n, fields, why)) {
          failRemoteCommand("MUSIC INST SET: " + why);
          return;
        }
        remoteCommandDetail_ = formatInstrument(*s.instrument(n), s.instrument(n)->video);
        return;
      }
      remoteCommandDetail_ = formatInstrument(*s.instrument(n), s.instrument(n)->video);
      return;
    }
    if (sub == "CELL") {
      int p = 0, r = 0, ch = 0;
      if (!num(2, 16, p) || !num(3, 16, r) || !num(4, 10, ch) || p < 0 || p >= static_cast<int>(s.patterns.size())) {
        failRemoteCommand("MUSIC CELL <pattern> <row> <channel> <note> <inst> <vol> <effect>");
        return;
      }
      auto& P = s.patterns[static_cast<std::size_t>(p)];
      if (r < 0 || r >= static_cast<int>(P.rows.size()) || ch < 1 || ch > s.channelCount()) {
        failRemoteCommand("MUSIC CELL: no such row or channel");
        return;
      }
      std::string text;
      for (std::size_t i = 5; i < parts.size(); ++i) text += (i > 5 ? " " : "") + parts[i];
      Cell c;
      std::string why;
      if (!parseCell(text, c, why)) {
        failRemoteCommand("MUSIC CELL: " + why);
        return;
      }
      if (const std::string e = checkCell(c, static_cast<int>(s.instruments.size())); !e.empty()) {
        failRemoteCommand("MUSIC CELL: " + e);
        return;
      }
      pushUndoSnapshot();
      P.rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(ch - 1)] = c;
      musicChanged();
      remoteCommandDetail_ = hex2(p) + " " + hex2(r) + " " + std::to_string(ch) + " " + formatCell(c);
      return;
    }
    if (sub == "PATTERN") {
      const std::string a = parts.size() > 2 ? up(parts[2]) : std::string();
      if (a == "ADD") {
        int rows = 64;
        if (parts.size() > 3 && (!num(3, 10, rows) || rows < 1 || rows > kMaxRows)) {
          failRemoteCommand("MUSIC PATTERN ADD: 1-256 rows");
          return;
        }
        if (static_cast<int>(s.patterns.size()) >= kMaxPatterns) {
          failRemoteCommand("MUSIC PATTERN ADD: at most 256 patterns");
          return;
        }
        pushUndoSnapshot();
        s.patterns.push_back(newPattern(rows, s.channelCount()));
        musicChanged();
        remoteCommandDetail_ = "pattern " + hex2(static_cast<int>(s.patterns.size()) - 1);
        return;
      }
      int p = 0, rows = 0;
      if (!num(2, 16, p) || p < 0 || p >= static_cast<int>(s.patterns.size()) || parts.size() < 5 || up(parts[3]) != "ROWS" ||
          !num(4, 10, rows) || rows < 1 || rows > kMaxRows) {
        failRemoteCommand("MUSIC PATTERN ADD [rows] | MUSIC PATTERN <n> ROWS <rows>");
        return;
      }
      pushUndoSnapshot();
      s.patterns[static_cast<std::size_t>(p)].rows.resize(static_cast<std::size_t>(rows), std::vector<Cell>(static_cast<std::size_t>(s.channelCount())));
      musicChanged();
      remoteCommandDetail_ = "pattern " + hex2(p) + " has " + std::to_string(rows) + " rows";
      return;
    }
    if (sub == "ORDER") {
      std::vector<int> order;
      for (std::size_t i = 2; i < parts.size(); ++i) {
        int v = 0;
        if (!num(i, 16, v)) {
          failRemoteCommand("MUSIC ORDER: hex pattern numbers, e.g. 00 01 00");
          return;
        }
        order.push_back(v);
      }
      if (const std::string e = checkOrder(order, static_cast<int>(s.patterns.size())); !e.empty()) {
        failRemoteCommand("MUSIC ORDER: " + e);
        return;
      }
      pushUndoSnapshot();
      s.order = order;
      musicChanged();
      remoteCommandDetail_ = "order of " + std::to_string(order.size());
      return;
    }
    if (sub == "MUTE" || sub == "SOLO") {
      int ch = 0;
      if (!num(2, 10, ch) || ch < 1 || ch > s.channelCount()) {
        failRemoteCommand("MUSIC " + sub + " <channel>");
        return;
      }
      if (sub == "SOLO") {
        handleMusicButton(musicParam(kMbChanSolo, ch - 1));
      } else {
        const bool want = parts.size() > 3 ? up(parts[3]) != "OFF" : (project_.musicMuted & (1u << (ch - 1))) == 0u;
        if (want) project_.musicMuted |= (1u << (ch - 1));
        else project_.musicMuted &= ~(1u << (ch - 1));
        markProjectDirty();
      }
      remoteCommandDetail_ = "muted " + std::to_string(project_.musicMuted);
      return;
    }
    if (sub == "IMPORT") {
      std::string path;
      for (std::size_t i = 2; i < parts.size(); ++i) path += (i > 2 ? " " : "") + parts[i];
      std::string why;
      if (!musicImportPoop(path, &why)) {
        failRemoteCommand("MUSIC IMPORT: " + why);
        return;
      }
      remoteCommandDetail_ = "imported " + std::to_string(s.instruments.size()) + " instruments";
      return;
    }
    if (sub == "RENDER") {
      if (parts.size() < 3) {
        failRemoteCommand("MUSIC RENDER <out.mp4> [seconds] [WxH]");
        return;
      }
      double seconds = 0.0;
      int w = 1080, h = 1920;
      if (parts.size() > 3) seconds = deckboy::core::utils::finiteAtofD(parts[3].c_str());
      if (parts.size() > 4) {
        const std::size_t x = parts[4].find('x');
        if (x != std::string::npos) {
          w = std::atoi(parts[4].substr(0, x).c_str());
          h = std::atoi(parts[4].substr(x + 1).c_str());
        }
      }
      std::string why;
      if (!musicRenderToFile(parts[2], seconds, w, h, &why)) {
        failRemoteCommand("MUSIC RENDER: " + why);
        return;
      }
      remoteCommandDetail_ = "rendering " + parts[2];
      return;
    }
    if (sub == "SHAPE") {
      const std::string v = parts.size() > 2 ? up(parts[2]) : std::string();
      if (v != "916" && v != "9:16" && v != "FILL") {
        failRemoteCommand("MUSIC SHAPE 916|FILL");
        return;
      }
      project_.musicShape = v == "FILL" ? 1 : 0;
      markProjectDirty();
      remoteCommandDetail_ = std::string("shape ") + (project_.musicShape ? "fill" : "9:16");
      return;
    }
    if (sub == "LOADED") {
      int loaded = 0, failed = 0;
      for (const auto& I : s.instruments) {
        if (I.video.empty() && !I.plugin.empty()) {   // a plugin and no picture: there is no file
          ++loaded;
          continue;
        }
        const auto raw = musicRaw_.find(musicRawKey(musicFilePath(I.video), I.start));
        if (raw == musicRaw_.end()) musicRequestRaw(musicFilePath(I.video), I.start);
        else if (!raw->second.loading && raw->second.pcm && raw->second.error.empty()) ++loaded;
        else if (!raw->second.loading) ++failed;
      }
      remoteCommandDetail_ = "loaded=" + std::to_string(loaded) + " failed=" + std::to_string(failed) + " of " +
                             std::to_string(s.instruments.size());
      return;
    }
    if (sub == "DEMO") {
      std::string why;
      if (!musicOpenDemo(&why)) {
        failRemoteCommand("MUSIC DEMO: " + why);
        return;
      }
      remoteCommandDetail_ = "the demo song: " + std::to_string(s.instruments.size()) + " instruments";
      return;
    }
    if (sub == "SONG") {
      // One line: a reply ends at its first newline, so the song's lines are
      // joined with " // " (no line of the format contains it).
      std::string text = formatSong(s);
      std::string line;
      for (char ch : text) {
        if (ch == '\r') continue;
        line += ch == '\n' ? std::string(" // ") : std::string(1, ch);
      }
      remoteCommandDetail_ = line;
      return;
    }
    failRemoteCommand("MUSIC: PLAY STOP MODE BPM SPEED CHANNELS TITLE INST CELL PATTERN ORDER MUTE SOLO IMPORT DEMO RENDER SHAPE LOADED SONG NEW");
  }
