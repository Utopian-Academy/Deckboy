// SPDX-License-Identifier: GPL-3.0-or-later
// pocket_ndi.ipp -- Pocket's picture and sound over NDI. Included inside the
// Pocket class, after pocket_remote.ipp.
//
// NDI's library is NDI's own, closed and under NDI's licence, so Deckboy never
// ships it (README, native/extras/ndi-sdk/README.md): the operator adds it
// once, as on the desk. MENU > OUTPUT > NDI > ADD NDI LIBRARY picks the
// libndi.so from NDI's free SDK for Android (lib/arm64-v8a); Pocket checks it
// is a 64-bit ARM library, copies it into its own private folder (read only,
// as Android 14 asks of anything an app loads) and loads it from there, as
// the desk loads NDI's runtime (platform/ndi_api.hpp).
//
// Sending costs nothing while nobody is watching: the program is read back
// from the graphics card only while a receiver is connected. The read-back
// picture (1280x720 unless set; 1920x1080; or the program's own size) goes to
// a thread of its own, which hands it to NDI with the sound the phone played,
// so NDI's compression never holds up a frame on the phone. What goes out is
// what an output would show: black under BLACK, and black and silent while
// the phone is a backup that has not taken over. A receiver that puts Pocket
// on program or preview lights the tally on the phone.
//
// Remote: NDI [STATUS] | ON | OFF | NAME <name> | SIZE 720|1080|NATIVE |
// LIBRARY <path> (on the phone only) | REMOVE.

  struct NdiVideo { std::vector<std::uint8_t> rgba; int w = 0, h = 0; int rateN = 60000, rateD = 1000; };

  std::string ndiLibDir() const {
#if defined(SDL_PLATFORM_ANDROID)
    // App-private and internal: Android loads native code from here, and no
    // other app can change it.
    if (const char* internal = SDL_GetAndroidInternalStoragePath()) return joinPath(internal, "ndi");
#endif
    return statePath("ndi");
  }
  std::string ndiLibPath() const {
#if defined(_WIN32)
    return joinPath(ndiLibDir(), "Processing.NDI.Lib.x64.dll");
#elif defined(__APPLE__)
    return joinPath(ndiLibDir(), "libndi.dylib");
#else
    return joinPath(ndiLibDir(), "libndi.so");
#endif
  }
  bool ndiLibHere() const {
    std::error_code ec;
    return dbfs::exists(dbfs::path(ndiLibPath()), ec);
  }

  void loadNdiSettings() {
    size_t n = 0;
    char* saved = static_cast<char*>(SDL_LoadFile(statePath("pocket_ndi.txt").c_str(), &n));
    if (!saved) return;
    std::istringstream in(std::string(saved, n));
    SDL_free(saved);
    std::string line;
    bool on = false;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line == "on\t1") on = true;
      if (line.rfind("name\t", 0) == 0) ndiName_ = line.substr(5);
      if (line.rfind("size\t", 0) == 0) ndiSize_ = std::clamp(std::atoi(line.c_str() + 5), 0, 1080);
    }
    if (on) ndiStart(false);
  }

  void saveNdiSettings() {
    const std::string text = std::string("on\t") + (ndiWanted_ ? "1" : "0") + "\nname\t" + ndiName_ +
                             "\nsize\t" + std::to_string(ndiSize_) + "\n";
    SDL_SaveFile(statePath("pocket_ndi.txt").c_str(), text.data(), text.size());
  }

  std::string ndiSourceName() {
    if (!ndiName_.empty()) return ndiName_;
    return "Deckboy Pocket (" + phoneName() + ")";
  }

  // Is this file NDI's library for this phone? Its first bytes say: an ELF
  // shared library for 64-bit ARM on a phone (x86-64 on a desktop build).
  static std::string ndiLibraryProblem(const std::string& bytes) {
    if (bytes.size() < 64) return "That file is not a library.";
#if defined(_WIN32)
    if (bytes[0] != 'M' || bytes[1] != 'Z') return "That file is not a library.";
    return "";
#else
    if (bytes.compare(0, 4, "\x7f" "ELF") != 0) return "That file is not a library.";
    if (bytes[4] != 2) return "That library is 32-bit: pick the one in arm64-v8a.";
    const unsigned machine = static_cast<unsigned char>(bytes[18]) | (static_cast<unsigned char>(bytes[19]) << 8);
#if defined(__aarch64__)
    if (machine != 183) return "That library is not for this phone: pick the one in arm64-v8a.";
#elif defined(__x86_64__)
    if (machine != 62) return "That library is not for this computer (x86-64).";
#endif
    return "";
#endif
  }

  // A picked or named file becomes this phone's NDI library: checked, copied
  // in read-only, and loaded. "" when it worked, else what went wrong.
  std::string installNdiLibrary(const std::string& source) {
#if !defined(DECKBOY_HAS_NDI_SDK)
    (void) source;
    return "This Pocket was built without NDI.";
#else
    size_t n = 0;
    char* raw = static_cast<char*>(SDL_LoadFile(source.c_str(), &n));
    if (!raw) return "Could not read that file.";
    if (n > 128u * 1024u * 1024u) {
      SDL_free(raw);
      return "That file is too big to be NDI's library.";
    }
    std::string bytes(raw, n);
    SDL_free(raw);
    if (std::string problem = ndiLibraryProblem(bytes); !problem.empty()) return problem;

    std::error_code ec;
    dbfs::create_directories(dbfs::path(ndiLibDir()), ec);
    if (ec) return "Could not keep the library.";
    const std::string target = ndiLibPath();
    const std::string part = target + ".part";
    const auto readonly = dbfs::perms::owner_read | dbfs::perms::group_read | dbfs::perms::others_read;
    auto discard = [](const std::string& path) {
      if (path.empty()) return;
      std::error_code e;
      dbfs::permissions(dbfs::path(path), dbfs::perms::owner_write, dbfs::perm_options::add, e);
      dbfs::remove(dbfs::path(path), e);
    };
    discard(part);
    if (!SDL_SaveFile(part.c_str(), bytes.data(), bytes.size())) {
      discard(part);
      return "No room for it on this phone.";
    }
    // Android must be able to load the staged code as read-only too.
    dbfs::permissions(dbfs::path(part), readonly, dbfs::perm_options::replace, ec);
    if (ec) {
      discard(part);
      return "Could not keep the library.";
    }

    // Only now interrupt the existing runtime. Test the new file by its
    // exact path, before touching the old installed library. A candidate
    // with a valid ELF header can still be the wrong shared object.
    const bool wasOn = ndiWanted_;
    ndiStop(false);
    ndiApi_.shutdown();
    auto resumePrevious = [&](const std::string& reason) {
      ndiApi_.shutdown();
      ndiVersion_.clear();
      discard(part);
      if (ndiLibHere()) ndiLoad();
      if (wasOn) ndiStart(false);
      return reason;
    };
    if (!ndiLoad(part)) {
      const std::string why = ndiError_;
      return resumePrevious(deckboy::core::i18n::format("That is not NDI's library ({1}).", {why}));
    }
    ndiApi_.shutdown();   // Windows cannot replace a loaded library

    // Retain the previous file until the installed candidate actually
    // initializes. Do not delete the target to make a rename succeed.
    const bool hadOld = ndiLibHere();
    std::string previous;
    if (hadOld) {
      previous = target + ".previous-" + std::to_string(SDL_GetTicksNS());
      if (dbfs::exists(dbfs::path(previous), ec) || ec) {
        return resumePrevious("Could not keep the library.");
      }
      if (!dbfs::copy_file(dbfs::path(target), dbfs::path(previous), ec) || ec) {
        discard(previous);
        return resumePrevious("Could not keep the library.");
      }
#if defined(_WIN32)
      dbfs::permissions(dbfs::path(target), dbfs::perms::owner_write, dbfs::perm_options::add, ec);
      if (ec) {
        discard(previous);
        return resumePrevious("Could not keep the library.");
      }
#endif
    }
    dbfs::rename(dbfs::path(part), dbfs::path(target), ec);
    if (ec) {
      discard(previous);
      if (hadOld) dbfs::permissions(dbfs::path(target), readonly, dbfs::perm_options::replace, ec);
      return resumePrevious("Could not keep the library.");
    }
    if (!ndiLoad()) {
      const std::string why = ndiError_;
      ndiApi_.shutdown();
      if (hadOld) {
#if defined(_WIN32)
        dbfs::permissions(dbfs::path(target), dbfs::perms::owner_write, dbfs::perm_options::add, ec);
#endif
        dbfs::rename(dbfs::path(previous), dbfs::path(target), ec);
        if (ec) {
          // Never discard the only good copy if the rollback is held open.
          SDL_Log("pocket: previous NDI library kept at %s", previous.c_str());
          return resumePrevious("Could not keep the library.");
        }
        dbfs::permissions(dbfs::path(target), readonly, dbfs::perm_options::replace, ec);
      } else {
        discard(target);
      }
      return resumePrevious(deckboy::core::i18n::format("That is not NDI's library ({1}).", {why}));
    }
    discard(previous);
    SDL_Log("pocket: NDI library added (%s)", ndiVersion_.c_str());
    if (wasOn) ndiStart(false);
    return "";
#endif
  }

  void removeNdiLibrary() {
    ndiStop(false);
#if defined(DECKBOY_HAS_NDI_SDK)
    ndiApi_.shutdown();
#endif
    ndiVersion_.clear();
    std::error_code ec;
    dbfs::permissions(dbfs::path(ndiLibPath()), dbfs::perms::owner_write, dbfs::perm_options::add, ec);
    dbfs::remove(dbfs::path(ndiLibPath()), ec);
  }

  bool ndiLoad(const std::string& selectedPath = {}) {
#if defined(DECKBOY_HAS_NDI_SDK)
    if (ndiApi_.loaded) return true;
    if (selectedPath.empty() && !ndiLibHere()) { ndiError_ = "no NDI library on this phone"; return false; }
    ndiApi_.shutdown();   // a fresh attempt: the file may be new
    ndiVersion_.clear();
    const std::string path = selectedPath.empty() ? ndiLibPath() : selectedPath;
    if (!ndiApi_.ensureLoaded(path)) {
      ndiError_ = ndiApi_.loadError;
      return false;
    }
    if (auto version = ndiApi_.lib_.loadSymbol<const char* (*)()>("NDIlib_version")) {
      if (const char* v = version()) ndiVersion_ = v;
    }
    if (ndiVersion_.empty()) ndiVersion_ = "NDI";
    ndiError_.clear();
    return true;
#else
    (void) selectedPath;
    ndiError_ = "This Pocket was built without NDI.";
    return false;
#endif
  }

  // NDI ON: the sender, its thread, and (on Android) the network service and
  // the multicast lock NDI's discovery needs.
  bool ndiStart(bool say) {
    ndiWanted_ = true;
    saveNdiSettings();
#if defined(DECKBOY_HAS_NDI_SDK)
    if (ndiSender_) return true;
    if (!ndiLoad()) {
      if (say) { notice_ = deckboy::core::i18n::format("NDI: {1}", {deckboy::core::i18n::translate(ndiError_)}); noticeUntil_ = SDL_GetTicks() + 4000; }
      return false;
    }
#if defined(SDL_PLATFORM_ANDROID)
    bridgeString("ndiNetwork", "on");
#endif
    const std::string name = ndiSourceName();
    NDIlib_send_create_t create {};
    create.p_ndi_name = name.c_str();
    create.clock_video = false;
    create.clock_audio = false;
    ndiSender_ = ndiApi_.sendCreateFn(&create);
    if (!ndiSender_) {
      ndiError_ = "NDI could not make the sender";
      return false;
    }
    ndiSentName_ = name;
    ndiError_.clear();
    ndiQuit_ = false;
    ndiFrames_ = ndiAudioFrames_ = 0;
    ndiThread_ = std::thread([this] { ndiLoop(); });
    SDL_Log("pocket: sending over NDI as \"%s\"", name.c_str());
    return true;
#else
    ndiError_ = "This Pocket was built without NDI.";
    (void) say;
    return false;
#endif
  }

  void ndiStop(bool forget) {
    if (forget) {
      ndiWanted_ = false;
      saveNdiSettings();
    }
#if defined(DECKBOY_HAS_NDI_SDK)
    if (ndiThread_.joinable()) {
      {
        std::lock_guard<std::mutex> hold(ndiLock_);
        ndiQuit_ = true;
      }
      ndiCv_.notify_all();
      ndiThread_.join();
    }
    if (ndiSender_) {
      ndiApi_.sendDestroyFn(ndiSender_);
      ndiSender_ = nullptr;
#if defined(SDL_PLATFORM_ANDROID)
      bridgeString("ndiNetwork", "off");
#endif
    }
#endif
    ndiWatchers_ = 0;
    ndiWatched_ = false;
    ndiTally_.clear();
    {
      std::lock_guard<std::mutex> hold(ndiLock_);
      ndiAudio_.clear();
      ndiVideoReady_ = false;
    }
  }

  // The engine's played sound, on its thread: queued for NDI while someone
  // is watching (two seconds at most, so a stalled sender never grows it).
  void offerNdiSound(const std::vector<std::int16_t>& played) {
    if (!ndiWatched_.load(std::memory_order_relaxed)) return;
    std::lock_guard<std::mutex> hold(ndiLock_);
    if (ndiAudio_.size() > static_cast<std::size_t>(kAudioRate) * 2 * 2) return;
    if (ndiSilent_.load(std::memory_order_relaxed)) ndiAudio_.insert(ndiAudio_.end(), played.size(), 0);
    else ndiAudio_.insert(ndiAudio_.end(), played.begin(), played.end());
    ndiCv_.notify_all();
  }

  // NDI's own thread: the newest picture, and the sound that has come.
  void ndiLoop() {
#if defined(DECKBOY_HAS_NDI_SDK)
    NdiVideo frame;
    std::vector<std::int16_t> sound;
    for (;;) {
      bool haveFrame = false;
      {
        std::unique_lock<std::mutex> hold(ndiLock_);
        ndiCv_.wait_for(hold, std::chrono::milliseconds(50), [this] { return ndiQuit_ || ndiVideoReady_ || !ndiAudio_.empty(); });
        if (ndiQuit_) return;
        if (ndiVideoReady_) {
          std::swap(frame, ndiVideo_);
          ndiVideoReady_ = false;
          haveFrame = true;
        }
        sound.swap(ndiAudio_);
        ndiAudio_.clear();
      }
      if (haveFrame && frame.w > 0) {
        NDIlib_video_frame_v2_t v {};
        v.xres = frame.w;
        v.yres = frame.h;
        v.FourCC = NDIlib_FourCC_video_type_RGBX;
        v.frame_rate_N = frame.rateN;
        v.frame_rate_D = frame.rateD;
        v.picture_aspect_ratio = static_cast<float>(frame.w) / static_cast<float>(frame.h);
        v.frame_format_type = NDIlib_frame_format_type_progressive;
        v.timecode = NDIlib_send_timecode_synthesize;
        v.p_data = frame.rgba.data();
        v.line_stride_in_bytes = frame.w * 4;
        ndiApi_.sendVideoFn(ndiSender_, &v);
        ++ndiFrames_;
      }
      if (sound.size() >= 2) {
        NDIlib_audio_frame_interleaved_16s_t a {};
        a.sample_rate = kAudioRate;
        a.no_channels = 2;
        a.no_samples = static_cast<int>(sound.size() / 2);
        a.timecode = NDIlib_send_timecode_synthesize;
        a.reference_level = 0;
        a.p_data = sound.data();
        ndiApi_.sendAudioInterleaved16sFn(ndiSender_, &a);
        ++ndiAudioFrames_;
      }
    }
#endif
  }

  // Every frame, on the main thread, after the program is drawn.
  void serviceNdi() {
#if defined(DECKBOY_HAS_NDI_SDK)
    if (!ndiSender_) {
      // Wanted but not running (no library yet, or it failed): try now and
      // then, so a library added over USB is picked up without a restart.
      if (ndiWanted_ && ndiLibHere() && SDL_GetTicks() >= ndiRetryAt_) {
        ndiRetryAt_ = SDL_GetTicks() + 5000;
        ndiStart(false);
      }
      return;
    }
    const Uint64 now = SDL_GetTicks();
    if (now >= ndiPollAt_) {
      ndiPollAt_ = now + 250;
      ndiWatchers_ = ndiApi_.sendConnectionsFn(ndiSender_, 0);
      ndiTally_.clear();
      if (ndiApi_.sendTallyFn) {
        // The tally as it stands (a timeout of 0 returns at once, changed or not).
        NDIlib_tally_t tally {};
        ndiApi_.sendTallyFn(ndiSender_, &tally, 0);
        ndiTally_ = tally.on_program ? "program" : tally.on_preview ? "preview" : "";
      }
    }
    ndiWatched_ = ndiWatchers_ > 0;
    // Silence goes out with the dark picture of a backup that has not taken over.
    ndiSilent_ = outputDark();
    if (!ndiWatched_ || !programTex_) return;
    int w = programW_, h = programH_;
    if (ndiSize_ == 720) { w = 1280; h = 720; }
    else if (ndiSize_ == 1080) { w = 1920; h = 1080; }
    if (!ndiTex_ || ndiTexW_ != w || ndiTexH_ != h) {
      if (ndiTex_) SDL_DestroyTexture(ndiTex_);
      ndiTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h);
      ndiTexW_ = w;
      ndiTexH_ = h;
      if (!ndiTex_) return;
      SDL_SetTextureScaleMode(programTex_, SDL_SCALEMODE_LINEAR);
    }
    SDL_Texture* before = SDL_GetRenderTarget(renderer_);
    SDL_SetRenderTarget(renderer_, ndiTex_);
    SDL_SetRenderViewport(renderer_, nullptr);
    SDL_SetRenderClipRect(renderer_, nullptr);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    if (!black_ && !outputDark()) {
      // The program fitted into NDI's shape, bars where the shapes differ.
      const float k = std::min(static_cast<float>(w) / static_cast<float>(programW_), static_cast<float>(h) / static_cast<float>(programH_));
      const SDL_FRect dst {(w - programW_ * k) / 2, (h - programH_ * k) / 2, programW_ * k, programH_ * k};
      SDL_RenderTexture(renderer_, programTex_, nullptr, &dst);
    }
    SDL_Surface* shot = SDL_RenderReadPixels(renderer_, nullptr);
    SDL_SetRenderTarget(renderer_, before);
    if (!shot) return;
    SDL_Surface* rgba = shot->format == SDL_PIXELFORMAT_RGBA32 ? shot : SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGBA32);
    if (rgba && rgba->w == w && rgba->h == h) {
      std::lock_guard<std::mutex> hold(ndiLock_);
      ndiVideo_.w = w;
      ndiVideo_.h = h;
      // The program's own rate: 59.94 as 60000/1001, a whole rate as itself.
      const double hz = programHz_ > 1.0f ? static_cast<double>(programHz_) : 60.0;
      const double whole = std::round(hz);
      if (std::fabs(hz - whole * 1000.0 / 1001.0) < 0.01) { ndiVideo_.rateN = static_cast<int>(whole) * 1000; ndiVideo_.rateD = 1001; }
      else { ndiVideo_.rateN = static_cast<int>(std::lround(hz * 1000.0)); ndiVideo_.rateD = 1000; }
      ndiVideo_.rgba.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
      for (int y = 0; y < h; ++y) {
        std::memcpy(ndiVideo_.rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4,
                    static_cast<const std::uint8_t*>(rgba->pixels) + static_cast<std::size_t>(y) * static_cast<std::size_t>(rgba->pitch),
                    static_cast<std::size_t>(w) * 4);
      }
      ndiVideoReady_ = true;
      ndiCv_.notify_all();
    }
    if (rgba && rgba != shot) SDL_DestroySurface(rgba);
    SDL_DestroySurface(shot);
#endif
  }

  // The headline's outputs: the screen, and NDI while it sends.
  std::string outputsLabel() const {
    if (!ndiSender_) return outputLabel_;
    const std::string ndi = ndiTally_ == "program" ? "NDI ON PROGRAM" : "NDI";
    return outputLabel_.empty() ? ndi : outputLabel_ + " + " + ndi;
  }

  std::string ndiStatusFields() const {
    std::ostringstream o;
    o << "library=" << (ndiLibHere() ? "yes" : "no") << " version=\"" << ndiVersion_ << "\""
      << " on=" << (ndiSender_ ? "yes" : ndiWanted_ ? "waiting" : "no") << " name=\"" << (ndiSender_ ? ndiSentName_ : std::string()) << "\""
      << " size=" << (ndiSize_ == 720 ? "1280x720" : ndiSize_ == 1080 ? "1920x1080" : "native")
      << " receivers=" << ndiWatchers_ << " tally=" << (ndiTally_.empty() ? "-" : ndiTally_)
      << " frames=" << ndiFrames_.load() << " sound=" << ndiAudioFrames_.load()
      << " error=\"" << ndiError_ << "\"";
    return o.str();
  }

  std::string ndiCommand(const std::string& rest) {
    std::istringstream args(rest);
    std::string sub;
    args >> sub;
    sub = upper(sub);
    auto ok = [] { return std::string("OK NDI\n"); };
    auto err = [](const std::string& why) { return "ERR NDI: " + why + "\n"; };
    if (sub.empty() || sub == "STATUS") return "OK NDI: " + ndiStatusFields() + "\n";
    if (sub == "ON") return ndiStart(false) ? ok() : err(ndiError_);
    if (sub == "OFF") { ndiStop(true); return ok(); }
    if (sub == "NAME") {
      std::string name;
      std::getline(args, name);
      while (!name.empty() && name.front() == ' ') name.erase(name.begin());
      if (name.empty() || name.size() > 100) return err("NDI NAME <a name, 1 to 100 characters>");
      ndiName_ = name;
      saveNdiSettings();
      if (ndiSender_) { ndiStop(false); ndiStart(false); }   // receivers see the new name
      return ok();
    }
    if (sub == "SIZE") {
      std::string size;
      args >> size;
      size = upper(size);
      if (size == "720") ndiSize_ = 720;
      else if (size == "1080") ndiSize_ = 1080;
      else if (size == "NATIVE") ndiSize_ = 0;
      else return err("NDI SIZE 720, 1080 or NATIVE");
      saveNdiSettings();
      return ok();
    }
    if (sub == "LIBRARY") {
      if (!remoteCallerLocal_) return err("local connections only");
      std::string path;
      std::getline(args, path);
      while (!path.empty() && path.front() == ' ') path.erase(path.begin());
      if (path.empty()) return err("NDI LIBRARY <path to NDI's library>");
      const std::string problem = installNdiLibrary(path);
      return problem.empty() ? ok() : err(problem);
    }
    if (sub == "REMOVE") {
      if (!remoteCallerLocal_) return err("local connections only");
      removeNdiLibrary();
      return ok();
    }
    return err("NDI [STATUS] | ON | OFF | NAME <name> | SIZE 720|1080|NATIVE | LIBRARY <path> | REMOVE");
  }

  void openNdiPicker() {
    {
      std::lock_guard<std::mutex> hold(pickLock_);
      if (pickerOpen_) return;
      pickerOpen_ = true;
      pickingNdi_ = true;
    }
    SDL_ShowOpenFileDialog(&Pocket::picked, this, window_, nullptr, 0, nullptr, false);
  }

  // MENU > OUTPUT: NDI.
  void drawNdiRows(float lx, float lw, float& y) {
    const float u = unit_;
    const Ink red {170, 40, 30};
    auto line = [&](const std::string& t, Ink ink) { wrappedLine(t, ink, lx, lw, y); };
    y += u;
    text_.draw(pixelSmall_, "NDI", kDark, {lx, y, lw, 3.5f * u});
    y += 4.2f * u;
#if !defined(DECKBOY_HAS_NDI_SDK)
    line("This Pocket was built without NDI.", kDeep);
    return;
#endif
    if (!ndiLibHere()) {
      line("Send the picture and sound over NDI. Add NDI's library once: get NDI's free SDK for Android from ndi.video, then pick libndi.so from its arm64-v8a folder.", kDeep);
      button({lx, y, lw, 5 * u}, "ADD NDI LIBRARY", [this] { openNdiPicker(); });
      y += 6.5f * u;
      if (!ndiError_.empty() && ndiError_ != "no NDI library on this phone") line(ndiError_, red);
    } else {
      const float bw = (lw - u) / 2;
      button({lx, y, bw, 5 * u}, ndiSender_ ? "NDI: ON" : "NDI: OFF", [this] {
        if (ndiSender_) ndiStop(true);
        else ndiStart(true);
      }, true, ndiSender_ != nullptr);
      button({lx + bw + u, y, bw, 5 * u}, ndiSize_ == 720 ? "SIZE 1280x720" : ndiSize_ == 1080 ? "SIZE 1920x1080" : "SIZE AS PROGRAM", [this] {
        ndiSize_ = ndiSize_ == 720 ? 1080 : ndiSize_ == 1080 ? 0 : 720;
        saveNdiSettings();
      });
      y += 6.5f * u;
      if (ndiSender_) {
        line(deckboy::core::i18n::format("Sending as \"{1}\"", {ndiSentName_}), kDeep);
        if (ndiWatchers_ <= 0) line("No receiver yet: nothing is read back until one connects.", kDeep);
        else if (ndiTally_ == "program") line(deckboy::core::i18n::format("{1} watching, ON PROGRAM", {std::to_string(ndiWatchers_)}), red);
        else if (ndiTally_ == "preview") line(deckboy::core::i18n::format("{1} watching, on preview", {std::to_string(ndiWatchers_)}), kDeep);
        else line(deckboy::core::i18n::format("{1} watching", {std::to_string(ndiWatchers_)}), kDeep);
      } else if (!ndiError_.empty()) {
        line(ndiError_, red);
      }
      line(deckboy::core::i18n::format("Library: {1}", {ndiVersion_.empty() ? deckboy::core::i18n::translate("added") : ndiVersion_}), kDark);
      button({lx, y, lw, 5 * u}, "REPLACE NDI LIBRARY", [this] { openNdiPicker(); });
      y += 6.5f * u;
    }
    line("NDI® is a registered trademark of Vizrt NDI AB.", kDark);
  }
