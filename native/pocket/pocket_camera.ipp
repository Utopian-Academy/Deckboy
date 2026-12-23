// ============================================================================
// pocket_camera.ipp -- the phone's cameras and microphone as a cue.
//
// A camera cue's settings, the text cue's frame, finding and opening a camera
// (SDL's or the NDK's), the A/V sync page that measures through it, the
// microphone as the cue's sound, and adding a camera or a generator.
//
// Part of class Pocket -- included inside the class body by pocket_main.cpp,
// at the place this code used to stand. Do NOT compile it separately.
// ============================================================================

  // ── CAMERA: the phone's own cameras as a cue ──
  //
  // SDL3's camera (Camera2 on Android, Media Foundation / AVFoundation / V4L2
  // on a desktop). The engine holds a black picture for a camera cue
  // (forEngine) and Pocket brings it each new camera frame, with the cue's
  // look on it -- as it does for the synths. The camera is open only while a
  // camera cue is on air, so the phone's camera light means it is in use.
  // path: camera://back, camera://front, or camera://<the camera's name>.

  struct CamInfo { SDL_CameraID id; std::string key; std::string ndkId; };

  // A camera cue's settings, kept in its path so they are saved with the
  // show: camera://back?zoom=1.5&mf=1&focus=0.3&ev=-1&lock=1&light=0
  struct CamSettings {
    std::string key = "back";
    float zoom = 1.0f;
    bool manualFocus = false;
    float focus = 0.0f;   // 0 far .. 1 near
    float ev = 0.0f;      // exposure, in stops
    bool lock = false;
    bool flashlight = false;
    bool mic = true;      // the phone's microphone is the cue's sound
  };

  static CamSettings camSettings(const Cue& c) {
    CamSettings k;
    std::string rest = c.path.rfind("camera://", 0) == 0 ? c.path.substr(9) : std::string();
    const std::size_t q = rest.find('?');
    k.key = rest.substr(0, q);
    if (k.key.empty()) k.key = "back";
    if (q == std::string::npos) return k;
    std::string args = rest.substr(q + 1);
    std::size_t at = 0;
    while (at <= args.size()) {
      const std::size_t amp = args.find('&', at);
      const std::string pair = args.substr(at, amp == std::string::npos ? std::string::npos : amp - at);
      const std::size_t eq = pair.find('=');
      if (eq != std::string::npos) {
        const std::string name = pair.substr(0, eq);
        const float v = static_cast<float>(std::atof(pair.c_str() + eq + 1));
        if (name == "zoom") k.zoom = v;
        else if (name == "mf") k.manualFocus = v != 0;
        else if (name == "focus") k.focus = v;
        else if (name == "ev") k.ev = v;
        else if (name == "lock") k.lock = v != 0;
        else if (name == "light") k.flashlight = v != 0;
        else if (name == "mic") k.mic = v != 0;
      }
      if (amp == std::string::npos) break;
      at = amp + 1;
    }
    return k;
  }

  static void setCamSettings(Cue& c, const CamSettings& k) {
    char q[192];
    std::snprintf(q, sizeof q, "?zoom=%.2f&mf=%d&focus=%.2f&ev=%.2f&lock=%d&light=%d&mic=%d", static_cast<double>(k.zoom),
                  k.manualFocus ? 1 : 0, static_cast<double>(k.focus), static_cast<double>(k.ev), k.lock ? 1 : 0,
                  k.flashlight ? 1 : 0, k.mic ? 1 : 0);
    c.path = "camera://" + k.key + q;
  }

  static bool isCameraCue(const Cue& c) { return c.kind == CueKind::Camera; }

  const Cue& forEngine(const Cue& c) {
    if (c.kind == CueKind::Text) {   // drawn here (textCueFrame), shown by showTextCue
      engineTextCue_ = c;
      engineTextCue_.kind = CueKind::Pattern;
      engineTextCue_.path = "pattern://full-black";
      return engineTextCue_;
    }
    if (!isCameraCue(c)) return c;
    engineCamCue_ = c;
    engineCamCue_.kind = CueKind::Pattern;
    engineCamCue_.path = "pattern://full-black";
    return engineCamCue_;
  }

  // -- TEXT CUES --
  //
  // The desk's outputs draw a text cue's words; Pocket's engine only decodes,
  // so one played black here (a desk show's title card, the demo's greeting).
  // The words are drawn into a picture at the programme's size -- the cue's
  // lines, its size (a share of the height), alignment, ink and card -- and
  // handed to the engine as the camera's frames are, right after the take, so
  // a transition goes to them. Still: the desk's typewriter, fades and crawls
  // are not drawn here yet.
  void showTextCue(const Cue& c) {
    if (c.kind != CueKind::Text) return;
    DecodedFrame f = textCueFrame(c);
    if (f.width > 0) engine_->showBuiltFrame(f);
  }

  DecodedFrame textCueFrame(const Cue& c) {
    DecodedFrame f;
    const int W = std::max(16, programW_), H = std::max(16, programH_);
    const int lineH = std::max(8, static_cast<int>(H * std::clamp(c.textSizePct, 1.0, 100.0) / 100.0));
    if (!textCueFont_ || textCueFontPx_ != lineH) {
      if (textCueFont_) {
        deckboy::render::shaping::forgetFace(textCueFont_);
        TTF_CloseFont(textCueFont_);
      }
      const std::string face = dataDir_ + "fonts/LiberationSans-Regular.ttf";
      textCueFont_ = TTF_OpenFont(face.c_str(), lineH * 0.78f);   // the cap and descender inside the line
      textCueFontPx_ = lineH;
      if (textCueFont_) deckboy::render::shaping::registerFace(textCueFont_, face, lineH * 0.78f);
    }
    if (!textCueFont_) return f;
    f.width = W;
    f.height = H;
    f.format = FramePixelFormat::RGBA32;
    f.pixels.assign(static_cast<std::size_t>(W) * H * 4, 0);
    // nothing else is under it on the phone: "over the picture" is over black
    const std::uint8_t card = 0;
    for (std::size_t k = 0; k < f.pixels.size(); k += 4) {
      f.pixels[k] = f.pixels[k + 1] = f.pixels[k + 2] = card;
      f.pixels[k + 3] = 255;
    }
    std::vector<std::string> lines;
    {
      std::size_t at = 0;
      const std::string& body = c.textBody;
      while (at <= body.size()) {
        std::size_t nl = body.find('\n', at);
        if (nl == std::string::npos) nl = body.size();
        std::string line = body.substr(at, nl - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
        at = nl + 1;
      }
    }
    const double step = lineH * 1.18;
    const double top = (H - step * static_cast<double>(lines.size())) / 2.0;
    const SDL_Color ink = c.textColor;
    for (std::size_t li = 0; li < lines.size(); ++li) {
      if (lines[li].empty()) continue;
      SDL_Surface* rendered = deckboy::render::shaping::renderText(textCueFont_, lines[li].c_str(), 0, ink);
      SDL_Surface* rgba = rendered ? SDL_ConvertSurface(rendered, SDL_PIXELFORMAT_RGBA32) : nullptr;
      if (rendered) SDL_DestroySurface(rendered);
      if (!rgba) continue;
      const int x0 = c.textAlign == 0 ? W / 20 : c.textAlign == 2 ? W - W / 20 - rgba->w : (W - rgba->w) / 2;
      const int y0 = static_cast<int>(top + step * static_cast<double>(li) + (step - rgba->h) / 2.0);
      for (int y = 0; y < rgba->h; ++y) {
        const int py = y0 + y;
        if (py < 0 || py >= H) continue;
        const auto* srow = static_cast<const std::uint8_t*>(rgba->pixels) + static_cast<std::size_t>(y) * rgba->pitch;
        for (int x = 0; x < rgba->w; ++x) {
          const int px = x0 + x;
          if (px < 0 || px >= W) continue;
          const std::uint8_t* sp = srow + x * 4;
          std::uint8_t* dp = f.pixels.data() + (static_cast<std::size_t>(py) * W + px) * 4;
          const int a = sp[3];
          for (int ch = 0; ch < 3; ++ch) dp[ch] = static_cast<std::uint8_t>((sp[ch] * a + dp[ch] * (255 - a)) / 255);
        }
      }
      SDL_DestroySurface(rgba);
    }
    return f;
  }

  std::vector<CamInfo> cameras() {
    std::vector<CamInfo> out;
    if (pocketcam::available()) {
      for (const auto& k : pocketcam::cameras()) out.push_back({0, k.key, k.id});
      return out;
    }
    if (!camInit_) {
      camInit_ = true;
      if (!SDL_InitSubSystem(SDL_INIT_CAMERA)) SDL_Log("pocket: no camera subsystem: %s", SDL_GetError());
    }
    int n = 0;
    SDL_CameraID* ids = SDL_GetCameras(&n);
    if (!ids) return out;
    for (int k = 0; k < n; ++k) {
      std::string key;
      switch (SDL_GetCameraPosition(ids[k])) {
        case SDL_CAMERA_POSITION_BACK_FACING: key = "back"; break;
        case SDL_CAMERA_POSITION_FRONT_FACING: key = "front"; break;
        default: {
          const char* name = SDL_GetCameraName(ids[k]);
          key = name && *name ? name : "camera " + std::to_string(k + 1);
        }
      }
      int same = 1;   // a second back camera is "back 2", and so on
      for (const CamInfo& seen : out) if (seen.key == key || seen.key.rfind(key + " ", 0) == 0) ++same;
      if (same > 1) key += " " + std::to_string(same);
      out.push_back({ids[k], key, std::string()});
    }
    SDL_free(ids);
    return out;
  }

  static std::string cameraWanted(const Cue& c) { return camSettings(c).key; }

  SDL_CameraID cameraFor(const Cue& c) {
    const auto list = cameras();
    if (list.empty()) return 0;
    // DECKBOY_TEST_CAMERA=<part of a name>: a check's camera (a virtual one,
    // so testing never turns on the machine's own camera and its light).
    if (const char* test = SDL_getenv("DECKBOY_TEST_CAMERA")) {
      for (const CamInfo& k : list) {
        const char* name = SDL_GetCameraName(k.id);
        if (name && std::string(name).find(test) != std::string::npos) return k.id;
      }
    }
    const std::string want = cameraWanted(c);
    for (const CamInfo& k : list) if (k.key == want) return k.id;
    return list.front().id;   // not on this machine: the first there is
  }

  void closeCamera() {
    camPrerollHas_ = false;
    if (pocketcam::isOpen()) pocketcam::close();
    // SDL's close can block: on Windows, closing a camera that never sent
    // a frame did not return at all, and Pocket froze with it. Its own
    // thread, so the desk keeps drawing whatever happens there.
    if (cam_) {
      SDL_Camera* closing = cam_;
      std::thread([closing] { SDL_CloseCamera(closing); }).detach();
    }

    cam_ = nullptr;
    camId_ = 0;
  }

  // A format near 1280 x 720 (enough for a picture that is scaled anyway,
  // and light on the phone), else what the camera offers first.
  static SDL_CameraSpec cameraSpec(SDL_CameraID id, bool& found) {
    SDL_CameraSpec best {};
    found = false;
    int n = 0;
    SDL_CameraSpec** specs = SDL_GetCameraSupportedFormats(id, &n);
    if (!specs) return best;
    long bestScore = 0;
    for (int k = 0; k < n; ++k) {
      const SDL_CameraSpec& sp = *specs[k];
      const float fps = sp.framerate_denominator > 0 ? static_cast<float>(sp.framerate_numerator) / static_cast<float>(sp.framerate_denominator) : 0;
      const long score = std::labs(static_cast<long>(sp.width) * sp.height - 1280L * 720L) + (fps < 24.0f ? 4000000L : 0L);
      if (!found || score < bestScore) {
        best = sp;
        bestScore = score;
        found = true;
      }
    }
    SDL_free(specs);
    return best;
  }

  // TRANSITIONS INTO AND OUT OF A CAMERA (James 11-24: "transitions
  // definitely arent working to and from camera source"). A camera takes a
  // moment to open and to close, and both used to happen on the take:
  // the transition ran into the engine's black stand-in while the camera was
  // still opening (then the picture popped in), and out of it while the
  // close held the loop (on Android the capture session's close waits; on
  // Windows it could wait forever). So:
  //   - a camera cue STANDING BY (selected, not live) opens its camera and
  //     keeps its newest frame (camPreroll_), so the take crossfades from
  //     the last picture into a live one;
  //   - a take into a camera with no frame yet waits for its first (up to
  //     1.5 s, camTakePending_), then takes, with that frame on air;
  //   - the camera closes only after the transition out has finished.
  int camTakePending_ = -1;
  Uint64 camTakeAskedAt_ = 0;
  Uint64 camCloseAt_ = 0;   // 0: no close waiting
  DecodedFrame camPreroll_;
  bool camPrerollHas_ = false;
  std::string camPrerollPath_;

  const Cue* cameraCueWanted(bool* show) {
    auto at = [&](int i) -> const Cue* {
      return i >= 0 && i < static_cast<int>(cues_.size()) && isCameraCue(cues_[static_cast<std::size_t>(i)])
                 ? &cues_[static_cast<std::size_t>(i)] : nullptr;
    };
    *show = false;
    if (const Cue* live = at(active_)) {
      if (black_) return nullptr;
      *show = true;
      return live;
    }
    if (const Cue* asked = at(camTakePending_)) return asked;
    if (selected_ != active_) return at(selected_);   // standing by: warm
    return nullptr;
  }

  // A frame from the camera: on air when its cue is live, else kept for the take.
  // ── A/V SYNC ──
  bool avSyncLiveCamera() const {
    return active_ >= 0 && active_ < static_cast<int>(cues_.size()) && !black_ &&
           isCameraCue(cues_[static_cast<std::size_t>(active_)]);
  }
  bool avSyncRoomMeasuring() const { return avSyncWas_ && avSyncMode_ == 2; }
  bool avSyncSelfCheck() const {
    return active_ >= 0 && active_ < static_cast<int>(cues_.size()) &&
           cues_[static_cast<std::size_t>(active_)].kind == CueKind::Pattern &&
           stripPatternMotionSuffix(normalizePatternTypeId(cues_[static_cast<std::size_t>(active_)].path)) == "av-sync";
  }
  void resetAvSync() {
    {
      std::lock_guard<std::mutex> hold(avSyncLock_);
      avSyncFifo_.clear();
    }
    avSync_.reset();
    avSync_.setCalibration(show_.avSyncCalibrationMs);
    avSyncFrame_ = ~std::uint64_t {0};
  }
  void setAvSyncCalibration(double ms) {
    show_.avSyncCalibrationMs = ms;
    avSync_.setCalibration(ms);
    autosaveList();
  }
  void noteAvSyncCamera(const DecodedFrame& f) {
    if (!avSyncRoomMeasuring() || f.format != FramePixelFormat::RGBA32) return;
    float luma = 0.0f;
    if (deckboy::core::avSyncPictureLuma(f.pixels.data(), f.pixels.size(), f.width, f.height, false, luma)) {
      avSync_.addPicture(SDL_GetTicksNS(), luma);
    }
  }
  // Every tick, after the engine: hand the analyser what came.
  void serviceAvSync() {
    const bool want = avSyncArmed_ || (menuOpen_ && menuTab_ == 12);
    const int mode = avSyncLiveCamera() ? 2 : 1;
    avSyncTapOn_.store(want && mode == 1, std::memory_order_relaxed);
    if (!want) {
      if (avSyncWas_) resetAvSync();
      avSyncWas_ = false;
      return;
    }
    if (!avSyncWas_ || mode != avSyncMode_) {
      resetAvSync();
      avSyncMode_ = mode;
    }
    avSyncWas_ = true;
    if (avSync_.calibration() != show_.avSyncCalibrationMs) avSync_.setCalibration(show_.avSyncCalibrationMs);
    const Uint64 now = SDL_GetTicksNS();
    const Uint64 since = avSyncLookNs_ && now > avSyncLookNs_ && now - avSyncLookNs_ < 100000000ull ? now - avSyncLookNs_ : 0;
    avSyncLookNs_ = now;
    if (mode == 1) {
      // The picture as it goes up (stamped mid-tick), the sound as it played.
      if (const DecodedFrame* f = engine_->currentFrame(); f && f->index != avSyncFrame_) {
        avSyncFrame_ = f->index;
        float luma = 0.0f;
        if (!f->isGpu() && (f->format == FramePixelFormat::RGBA32 || f->format == FramePixelFormat::NV12) &&
            deckboy::core::avSyncPictureLuma(f->pixels.data(), f->pixels.size(), f->width, f->height,
                                             f->format == FramePixelFormat::NV12, luma)) {
          avSync_.addPicture(now - since / 2, luma);
        }
      }
      std::vector<std::pair<std::vector<std::int16_t>, Uint64>> chunks;
      {
        std::lock_guard<std::mutex> hold(avSyncLock_);
        chunks.swap(avSyncFifo_);
      }
      for (const auto& [samples, at] : chunks) avSync_.addSound(samples.data(), samples.size() / 2, at);
    }
    avSync_.pair(now);
  }

  // MENU > OUTPUT > A/V SYNC: the reading, the scale, and what it is measuring.
  void drawAvSyncPage(float lx, float lw, float& y) {
    SDL_Renderer* r = renderer_;
    const float u = unit_;
    namespace av = deckboy::core;
    const av::AvSyncAnalyser::Reading reading = avSync_.reading();
    const bool room = avSyncMode_ == 2, self = !room && avSyncSelfCheck();
    auto line = [&](const std::string& t, Ink ink = kDeep) {
      text_.draw(mono_, t, ink, {lx, y, lw, 4.5f * u});
      y += 5 * u;
    };
    line(room ? "THE ROOM: camera + microphone" : self ? "SELF-CHECK: Pocket's own card" : "THE LIVE CUE, as it plays",
         self ? kButton : kDeep);
    // The reading, large.
    std::string headline = "waiting for a flash and a beep";
    if (reading.count) {
      char ms[48];
      std::snprintf(ms, sizeof ms, "%+.0f MS", reading.median);
      headline = std::abs(reading.median) < 5.0 ? deckboy::core::i18n::format("{1} IN SYNC", {ms})
               : reading.median > 0 ? deckboy::core::i18n::format("{1} SOUND LATE", {ms})
                                    : deckboy::core::i18n::format("{1} SOUND EARLY", {ms});
    }
    text_.draw(pixel_, headline, reading.count && !av::AvSyncAnalyser::withinR37(reading.median) ? kButton : kDeep,
               {lx, y, lw, 6.5f * u});
    y += 8 * u;
    // The scale, -200..+200 ms: EBU R37 darkest, then ITU-R BT.1359's two bands.
    const SDL_FRect bar {lx, y, lw, 6 * u};
    auto at = [&](double ms) { return bar.x + static_cast<float>((std::clamp(ms, -200.0, 200.0) + 200.0) / 400.0) * bar.w; };
    auto band = [&](double a, double b, Ink c) { fillRect(r, c, {at(a), bar.y, at(b) - at(a), bar.h}); };
    // Pocket's four shades: outside the limits the page's own, then
    // BT.1359 acceptable, not detectable, and EBU R37 darkest.
    fillRect(r, kDark, {bar.x, bar.y - 0.2f * u, bar.w, bar.h + 0.4f * u});
    fillRect(r, kLight, {bar.x + 0.2f * u, bar.y, bar.w - 0.4f * u, bar.h});
    band(-90, 185, kMid);
    band(-45, 125, kDark);
    band(-40, 60, kDeep);
    fillRect(r, kButtonLit, {at(0) - 0.15f * u, bar.y - u, 0.3f * u, bar.h + 2 * u});
    for (double ms : avSync_.readings()) {
      const Ink dot = ms >= -45.0 && ms <= 125.0 ? kLight : kDeep;   // light on the dark bands, dark on the light
      fillRect(r, dot, {at(ms) - 0.4f * u, bar.y + bar.h / 2 - 0.4f * u, 0.8f * u, 0.8f * u});
    }
    if (reading.count) fillRect(r, kButtonLit, {at(reading.median) - 0.4f * u, bar.y - 1.2f * u, 0.8f * u, bar.h + 2.4f * u});
    y += bar.h + u;
    text_.draw(mono_, "-200", kDark, {lx, y, lw / 3, 4 * u});
    text_.draw(mono_, "0", kDark, {at(0) - 2 * u, y, 4 * u, 4 * u});
    text_.draw(mono_, "+200", kDark, {lx + lw - 9 * u, y, 9 * u, 4 * u});
    y += 5.5f * u;
    if (reading.count) {
      char stats[96];
      std::snprintf(stats, sizeof stats, "median %+.0f  last %+.0f  %d readings", reading.median, reading.last, reading.count);
      line(stats);
      line(av::AvSyncAnalyser::verdict(reading.median));
    }
    const Uint64 now = SDL_GetTicksNS();
    auto ago = [&](Uint64 when) {
      if (!when) return std::string("never");
      char t[24];
      std::snprintf(t, sizeof t, "%.1fs ago", static_cast<double>(now - std::min(now, when)) / 1e9);
      return std::string(t);
    };
    line(deckboy::core::i18n::format("flash {1}, beep {2}", {ago(avSync_.lastFlashNs()), ago(avSync_.lastBurstNs())}), kDark);
    const bool calibrated = std::abs(avSync_.calibration()) > 0.05;
    if (calibrated) {
      char cal[48];
      std::snprintf(cal, sizeof cal, "%+.0f ms", avSync_.calibration());
      line(deckboy::core::i18n::format("calibrated: {1} taken off", {cal}), kDark);
    }
    y += u;
    const float half = (lw - u) / 2;
    button({lx, y, half, 6 * u}, "MEASURE AGAIN", [this] { resetAvSync(); });
    button({lx + half + u, y, half, 6 * u}, calibrated ? "UNCALIBRATE" : "CALIBRATE", [this, calibrated] {
      if (calibrated) setAvSyncCalibration(0.0);
      else if (avSync_.calibrate()) setAvSyncCalibration(avSync_.calibration());
      else { notice_ = "Calibrating needs five readings first."; noticeUntil_ = SDL_GetTicks() + 2500; }
    }, true, calibrated);
    y += 7.5f * u;
    if (room) {
      line("Point the camera at the screen,", kDark);
      line("the phone at its speaker.", kDark);
      line("Calibrate once, close to a", kDark);
      line("source known to be in sync.", kDark);
    } else {
      line("To measure the room, take a", kDark);
      line("CAMERA cue and point it at a", kDark);
      line("screen and speaker showing", kDark);
      line("the A/V Sync card.", kDark);
    }
    line("+ is sound late. About 1 frame.", kDark);
  }

  void deliverCameraFrame(DecodedFrame& f, const Cue& c, bool show) {
    noteAvSyncCamera(f);   // the room measurement times each picture as the camera hands it over
    if (show) {
      cameraLookAndShow(f, c);
      return;
    }
    camPreroll_ = std::move(f);
    camPrerollHas_ = true;
    camPrerollPath_ = c.path;
    if (camTakePending_ >= 0 && camTakePending_ < static_cast<int>(cues_.size()) &&
        &cues_[static_cast<std::size_t>(camTakePending_)] == &c) {
      const int i = camTakePending_;
      camTakePending_ = -1;
      doTake(i);
    }
  }

  void serviceCamera() {
    bool show = false;
    const Cue* c = cameraCueWanted(&show);
    if (!c) {
      camPrerollHas_ = false;
      if (cam_ || pocketcam::isOpen()) {
        const Uint64 now = SDL_GetTicks();
        if (camCloseAt_ == 0) camCloseAt_ = now + 600;
        if (now >= camCloseAt_) {
          closeCamera();
          camCloseAt_ = 0;
        }
      }
      return;
    }
    camCloseAt_ = 0;
    if (camTakePending_ >= 0 && SDL_GetTicks() - camTakeAskedAt_ > 1500) {
      const int i = camTakePending_;   // the camera did not come in time: take it anyway
      camTakePending_ = -1;
      camNotice_ = "The camera has not sent a picture yet.";
      doTake(i);
      return;
    }
    if (pocketcam::available()) {
      serviceNdkCamera(*c, show);
      return;
    }
    const SDL_CameraID id = cameraFor(*c);
    if (!id) {
      camNotice_ = "No camera found.";
      return;
    }
    if (cam_ && camId_ != id) closeCamera();
    if (!cam_) {
      bool found = false;
      SDL_CameraSpec spec = cameraSpec(id, found);
      if (found) spec.format = SDL_PIXELFORMAT_RGBA32;   // SDL converts to what Pocket draws
      cam_ = SDL_OpenCamera(id, found ? &spec : nullptr);
      camId_ = id;
      if (!cam_) {
        camNotice_ = deckboy::core::i18n::format("The camera did not open: {1}", {SDL_GetError()});
        return;
      }
    }
    const int allowed = static_cast<int>(SDL_GetCameraPermissionState(cam_));
    if (allowed < 0) {
      camNotice_ = "Pocket may not use the camera. Allow it in the phone's settings.";
      return;
    }
    if (allowed == 0) {
      camNotice_ = "Waiting for you to allow the camera...";
      return;
    }
    Uint64 when = 0;
    SDL_Surface* got = SDL_AcquireCameraFrame(cam_, &when);
    if (!got) return;
    camNotice_.clear();
    // how far this frame must turn (clockwise) to stand upright: a phone's
    // sensor is mounted sideways, and the phone may be held either way
    const float turn = SDL_GetFloatProperty(SDL_GetSurfaceProperties(got), SDL_PROP_SURFACE_ROTATION_FLOAT, 0.0f);
    SDL_Surface* rgba = got->format == SDL_PIXELFORMAT_RGBA32 ? got : SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGBA32);
    if (rgba) {
      DecodedFrame f;
      f.width = rgba->w;
      f.height = rgba->h;
      f.format = FramePixelFormat::RGBA32;
      f.pixels.resize(static_cast<std::size_t>(rgba->w) * static_cast<std::size_t>(rgba->h) * 4u);
      for (int y = 0; y < rgba->h; ++y) {
        std::memcpy(f.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(rgba->w) * 4u,
                    static_cast<const std::uint8_t*>(rgba->pixels) + static_cast<std::size_t>(y) * static_cast<std::size_t>(rgba->pitch),
                    static_cast<std::size_t>(rgba->w) * 4u);
      }
      if (rgba != got) SDL_DestroySurface(rgba);
      SDL_ReleaseCameraFrame(cam_, got);
      got = nullptr;
      rotateRgba(f.pixels, f.width, f.height, static_cast<int>(std::lround(turn / 90.0f)) * 90);
      deliverCameraFrame(f, *c, show);
    }
    if (got) SDL_ReleaseCameraFrame(cam_, got);
  }

  // A camera frame with its cue's look, on the GPU where every effect has a
  // GPU version, else here; then on air.
  void cameraLookAndShow(DecodedFrame& f, const Cue& c) {
    camFrameW_ = f.width;
    camFrameH_ = f.height;
    const double scale = static_cast<double>(f.width) / std::max(1, programW_);
    ++camFrames_;
    if (deckboy::effects::cueEffectStackActive(c.effects)) {
      if (!gpuLook(f.pixels.data(), f.width, f.height, c, camFrames_, scale)) {
        if (fxState_.size() < c.effects.size()) fxState_.resize(c.effects.size());
        deckboy::effects::CueEffectContext ctx;
        ctx.width = f.width;
        ctx.height = f.height;
        ctx.frameIndex = camFrames_;
        ctx.seconds = static_cast<double>(SDL_GetTicksNS()) / 1e9;
        ctx.pixelScale = scale;
        ctx.effectState = &fxState_;
        std::vector<deckboy::effects::CueEffect> modulated;
        const deckboy::effects::LfoTakeScope onceFrom(c.id);
        const bool moving = deckboy::effects::modulateCueEffectStack(c.effects, ctx.seconds, ctx.seconds * 2.0, modulated,
                                                                     engine_->programAudioLevel01());
        deckboy::effects::applyCueEffectStack(f.pixels, moving ? modulated : c.effects, ctx);
      }
    } else {
      engine_->setLookTexture(nullptr, 0, 0);
    }
    engine_->showBuiltFrame(f);
  }

  // The phone's camera through Camera2, with the cue's controls.
  void serviceNdkCamera(const Cue& c, bool show) {
    const int allowed = pocketcam::permission();
    if (allowed < 0) {
      camNotice_ = "Pocket may not use the camera. Allow it in the phone's settings.";
      return;
    }
    if (allowed == 0) {
      camNotice_ = "Waiting for you to allow the camera...";
      return;
    }
    const CamSettings k = camSettings(c);
    std::string id;
    for (const CamInfo& cam : cameras()) {
      if (id.empty()) id = cam.ndkId;   // not on this phone: the first there is
      if (cam.key == k.key) {
        id = cam.ndkId;
        break;
      }
    }
    if (id.empty()) {
      camNotice_ = "No camera found.";
      return;
    }
    int deg = 0;
    switch (SDL_GetCurrentDisplayOrientation(SDL_GetDisplayForWindow(window_))) {
      case SDL_ORIENTATION_LANDSCAPE: deg = 90; break;
      case SDL_ORIENTATION_PORTRAIT_FLIPPED: deg = 180; break;
      case SDL_ORIENTATION_LANDSCAPE_FLIPPED: deg = 270; break;
      default: deg = 0;
    }
    pocketcam::setDisplayRotation(deg);
    if (!pocketcam::isOpen() || pocketcam::openId() != id) {
      if (!pocketcam::open(id, 1280, 720)) {
        camNotice_ = pocketcam::lastError();
        return;
      }
    }
    const pocketcam::Caps caps = pocketcam::caps();
    pocketcam::Controls ctl;
    ctl.zoom = k.zoom;
    ctl.manualFocus = k.manualFocus;
    ctl.focus = k.focus;
    ctl.exposure = caps.exposureStep > 0 ? static_cast<int>(std::lround(k.ev / caps.exposureStep)) : 0;
    ctl.lock = k.lock;
    ctl.flashlight = k.flashlight;
    pocketcam::setControls(ctl);
    DecodedFrame f;
    if (!pocketcam::takeFrame(f.pixels, f.width, f.height)) {
      const std::string e = pocketcam::lastError();
      if (!e.empty()) camNotice_ = e;
      return;
    }
    camNotice_.clear();
    f.format = FramePixelFormat::RGBA32;
    deliverCameraFrame(f, c, show);
  }

  // ── The camera's sound: the phone's microphone ──
  //
  // Open while camera sound or a live MIC LFO needs it. Camera audio
  // goes into the engine as the cue's sound (queueExternalAudio), so
  // the cue's level, fades, audio effects, mute and meters all apply. With
  // no TV connected the phone's own speaker is next to its microphone and
  // can howl: the cue's level is the first thing to turn down.

  void reportMicUnavailable(const std::string& message) {
    if (micNotice_ != message && liveUsesPhoneSource(deckboy::effects::LfoShape::Mic)) {
      notice_ = message;
      noticeUntil_ = SDL_GetTicks() + 4000;
    }
    micNotice_ = message;
  }

  void serviceMic() {
    const Cue* c = active_ >= 0 && active_ < static_cast<int>(cues_.size()) ? &cues_[static_cast<std::size_t>(active_)] : nullptr;
    const bool cameraSound = c && isCameraCue(*c) && !black_ && camSettings(*c).mic && (c->audioEnabled || !c->hasAudio);   // cues made before sound count as on
    const bool want = cameraSound || (!sensorOverride_ && liveUsesPhoneSource(deckboy::effects::LfoShape::Mic)) ||
                      avSyncRoomMeasuring();
    if (!want) {
      if (mic_) {
        SDL_DestroyAudioStream(mic_);
        mic_ = nullptr;
      }
      micPeak_ = 0;
      return;
    }
#if defined(SDL_PLATFORM_ANDROID)
    if (micAllowed_ == -2) {
      micAllowed_ = 0;
      if (!SDL_RequestAndroidPermission("android.permission.RECORD_AUDIO",
                                   [](void*, const char*, bool granted) { micPermission().store(granted ? 1 : -1); }, nullptr))
        micAllowed_ = -1;
    }
    if (micAllowed_ < 0) {
      reportMicUnavailable("Pocket may not use the microphone. Allow it in the phone's settings.");
      return;
    }
    if (micAllowed_ == 0) return;
#endif
    if (!mic_) {
      const SDL_AudioSpec spec {SDL_AUDIO_S16, 2, engine_->audioRate()};
      mic_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, nullptr, nullptr);
      if (!mic_) {
        reportMicUnavailable(std::string("The microphone did not open: ") + SDL_GetError());
        return;
      }
      SDL_ResumeAudioStreamDevice(mic_);
      micNotice_.clear();
    }
    const double micNow = static_cast<double>(SDL_GetTicksNS()) / 1e9;
    micPeak_ *= static_cast<float>(std::exp(-std::clamp(micNow - sensorTime_, 0.0, 0.1) / 0.16));
    const int ready = std::min(SDL_GetAudioStreamAvailable(mic_), engine_->audioRate() * 4);
    if (ready < 4) return;
    micBuf_.resize(static_cast<std::size_t>(ready) / sizeof(std::int16_t));
    const int got = SDL_GetAudioStreamData(mic_, micBuf_.data(), ready);
    if (got < 4) return;
    micBuf_.resize(static_cast<std::size_t>(got) / sizeof(std::int16_t) & ~std::size_t {1});
    int peak = 0;
    for (std::int16_t v : micBuf_) peak = std::max(peak, std::abs(static_cast<int>(v)));
    micPeak_ = std::max(micPeak_, static_cast<float>(peak) / 32768.0f);
    micFrames_ += micBuf_.size() / 2;
    // The room measurement hears the microphone as it heard (not as Pocket
    // would play it back): the newest sample was captured about now.
    if (avSyncRoomMeasuring()) avSync_.addSound(micBuf_.data(), micBuf_.size() / 2, SDL_GetTicksNS());
    if (cameraSound) engine_->queueExternalAudio(micBuf_);
  }

  // A tap on the picture while a phone camera is on air: focus there.
  bool cameraTap(float x, float y) {
    if (!pocketcam::isOpen() || active_ < 0 || !isCameraCue(cues_[static_cast<std::size_t>(active_)])) return false;
    if (!inside(picRect_, x, y) || camFrameW_ <= 0 || camFrameH_ <= 0) return false;
    if (sheet_ >= 0 && page_ == Page::Place) return false;   // PLACE uses the picture for gestures
    // where the camera's picture sits in the program, fitted
    const SDL_FRect pr = fitProgram(picRect_);
    const float fa = static_cast<float>(camFrameW_) / static_cast<float>(camFrameH_);
    float iw = pr.w, ih = pr.w / fa;
    if (ih > pr.h) { ih = pr.h; iw = pr.h * fa; }
    const float ix = pr.x + (pr.w - iw) / 2, iy = pr.y + (pr.h - ih) / 2;
    float nx = (x - ix) / iw, ny = (y - iy) / ih;
    if (nx < 0 || nx > 1 || ny < 0 || ny > 1) return false;
    if (cues_[static_cast<std::size_t>(active_)].flipHorizontal) nx = 1 - nx;   // mirrored on screen
    pocketcam::tapFocus(nx, ny);
    focusMarkX_ = x;
    focusMarkY_ = y;
    focusMarkUntil_ = SDL_GetTicks() + 1200;
    buzz("tap");
    return true;
  }

  // Turn an RGBA picture clockwise by 0, 90, 180 or 270 degrees.
  static void rotateRgba(std::vector<std::uint8_t>& px, int& w, int& h, int degrees) {
    const int d = ((degrees % 360) + 360) % 360;
    if (d == 0 || w <= 0 || h <= 0) return;
    std::vector<std::uint8_t> out(px.size());
    const auto* src = reinterpret_cast<const std::uint32_t*>(px.data());
    auto* dst = reinterpret_cast<std::uint32_t*>(out.data());
    const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    if (d == 180) {
      for (std::size_t i = 0; i < n; ++i) dst[n - 1 - i] = src[i];
    } else {
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          // 90: (x, y) -> (h-1-y, x) in an h-wide picture; 270: (y, w-1-x)
          const std::size_t to = d == 90 ? static_cast<std::size_t>(x) * static_cast<std::size_t>(h) + static_cast<std::size_t>(h - 1 - y)
                                         : static_cast<std::size_t>(w - 1 - x) * static_cast<std::size_t>(h) + static_cast<std::size_t>(y);
          dst[to] = src[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
        }
      }
      std::swap(w, h);
    }
    px.swap(out);
  }

  void addCamera(const std::string& which = "back") {
    Cue cue;
    cue.kind = CueKind::Camera;
    cue.path = "camera://" + which;
    cue.name = "Camera (" + which + ")";
    cue.width = programW_;
    cue.height = programH_;
    cue.color = {40, 90, 70, 255};
    cue.formatName = "live";
    cue.hasAudio = cue.audioEnabled = true;   // the microphone
    cue.pauseOnLastFrame = true;
    cue.stillDurationSeconds = 0.0;
    cue.id = "pocket-" + std::to_string(++nextId_);
    applyDefaults(cue);
    const int at = std::min(selected_ + 1, static_cast<int>(cues_.size()));
    cues_.insert(cues_.begin() + at, cue);
    if (active_ >= at) ++active_;
    select(at);
    notice_ = deckboy::core::i18n::format("Added {1}", {cue.name});
    noticeUntil_ = SDL_GetTicks() + 2500;
    landOnAdded(cue.id);
  }

  void addGenerator(const char* type) {
    Cue cue;
    cue.kind = CueKind::Pattern;
    cue.path = std::string("pattern://") + type;
    cue.name = sourceName(type);
    cue.width = programW_;
    cue.height = programH_;
    cue.formatName = "generated";
    cue.pauseOnLastFrame = true;
    cue.stillDurationSeconds = 0.0;
    cue.hasAudio = cue.audioEnabled = patternMakesSound(type);   // Pocket Test's pop, the A/V Sync card's burst
    // A SURF starts on a beach of its own.
    if (std::string(type) == "surf") cue.surf.seed = static_cast<std::uint32_t>(SDL_GetTicksNS() * 2654435761ull) | 1u;
    cue.id = "pocket-" + std::to_string(++nextId_);
    applyDefaults(cue);   // what new cues start with (MENU > SHOW)
    const int at = std::min(selected_ + 1, static_cast<int>(cues_.size()));
    cues_.insert(cues_.begin() + at, cue);
    if (active_ >= at) ++active_;
    select(at);
    notice_ = deckboy::core::i18n::format("Added {1}", {cue.name});
    landOnAdded(cue.id);
    noticeUntil_ = SDL_GetTicks() + 2500;
  }

