// ============================================================================
// pocket_face.ipp -- the face, the Magic 8 Ball and the splash.
//
// The desk's face in the empty picture (its lines, pokes and moods), the
// phone's sensors as an LFO source, shaking him, the Magic 8 Ball, and the
// splash art and list shown while Pocket wakes.
//
// Part of class Pocket -- included inside the class body by pocket_main.cpp,
// at the place this code used to stand. Do NOT compile it separately.
// ============================================================================

  // ── The face: the desk's (core/face.hpp), in the empty picture ──
  //
  // Whenever nothing is on air, as on the desk. Poke her and she answers;
  // keep at it and she watches your finger, then edges away, then leaves
  // (and comes back a minute later). Left alone for 45 s she dozes, which
  // lets the phone draw ten times a second instead of sixty.

  bool faceShown() const { return active_ < 0 && !splashing(); }
  // Asleep after five minutes without a touch (was 45 s; James 11-25: "it falls
  // asleep too quickly").
  static constexpr Uint64 kFaceSleepMs = 5 * 60 * 1000;
  bool faceAsleep() const { return SDL_GetTicks() - lastInputMs_ > kFaceSleepMs && facePokes_.fleeStartedMs == 0; }

  // ── Shake him (James 11-20) ──
  //
  // Shake the phone hard and the face comes apart: every piece flies off,
  // tumbles while the shaking goes on, then springs back into place. Then
  // his eyes spin for a while, and then he is cross. The accelerometer is
  // read only while the face is up, and by polling once a tick (its events
  // are switched off), so it never wakes an idle phone by itself.

  bool liveUsesPhoneSource(deckboy::effects::LfoShape shape) const {
    if (black_ || active_ < 0 || active_ >= static_cast<int>(cues_.size())) return false;
    const Cue& cue = cues_[static_cast<std::size_t>(active_)];
    auto uses = [shape](const auto& list) {
      for (const auto& lfo : list) if (lfo.on && lfo.shape == shape) return true;
      return false;
    };
    if (uses(cue.geometryLfo)) return true;
    if (cue.kind == CueKind::Pattern) {
      const std::string type = normalizePatternTypeId(cue.path);
      if (type == "moire-field" && uses(cue.moire.lfo)) return true;
      if (type == "illusion" && uses(cue.illusion.lfo)) return true;
      if (type == "lumia" && uses(cue.lumia.lfo)) return true;
    }
    if (deckboy::params::generalParamLfoKind(cue))
      for (const auto& entry : cue.paramLfo) if (entry.second.on && entry.second.shape == shape) return true;
    for (const auto& fx : cue.effects) if (!fx.bypassed && uses(fx.lfo)) return true;
    if (cue.kind == CueKind::Pattern && normalizePatternTypeId(cue.path) == "isf")
      for (const auto& setting : cue.isf) if (setting.lfo.on && setting.lfo.shape == shape) return true;
    return false;
  }

  void servicePhoneLfo() {
    using deckboy::effects::LfoShape;
    const double now = static_cast<double>(SDL_GetTicksNS()) / 1e9;
    const float dt = static_cast<float>(std::clamp(now - sensorTime_, 0.0, 0.1));
    sensorTime_ = now;
    if (!sensorOverride_) {
      const bool moving = liveUsesPhoneSource(LfoShape::Tilt) || liveUsesPhoneSource(LfoShape::Turn) || liveUsesPhoneSource(LfoShape::Shake);
      if (moving) openPhoneSensors();
      // James 11-27, tried on the phone: "it all seems quite erratic". The
      // log showed why: tilt read the accelerometer raw, so moving the phone
      // read as leaning (and a frame with no reading snapped it to the
      // middle); shake fired on ordinary handling (0.5 m/s2); turn hit its
      // +/-90 degree ends at once. Now: tilt is the ANGLE of gravity, taken
      // only while the phone is not being flung about (within 12% of 1 g)
      // and held otherwise, +/-45 degrees across the range; shake counts
      // jolts beyond 3 m/s2; turn spans +/-180 degrees.
      const float blend = 1.0f - std::exp(-dt / 0.12f);
      const float tiltBlend = 1.0f - std::exp(-dt / 0.06f);   // the gravity estimate is smooth already: only a touch
      sensorValues_[2] *= std::exp(-dt / 0.35f);
      if (moving) {
        SDL_UpdateSensors();
        float a[3] {}, w[3] {};
        const bool haveA = accel_ && SDL_GetSensorData(accel_, a, 3);
        const bool haveW = gyro_ && SDL_GetSensorData(gyro_, w, 3);
        // WHERE "DOWN" IS, carried by the gyroscope (James 11-27: "it could
        // feel smoother and more fluid"). The accelerometer alone froze the
        // lean while the phone moved and jumped when it stopped. Each frame
        // the estimate turns with the phone (dg/dt = -w x g, in the phone's
        // own axes), and the accelerometer pulls it back slowly -- firmly
        // while the phone is steady, hardly at all while it is flung -- so it
        // cannot drift and cannot jolt.
        if (haveA && !gravSeeded_) {
          grav_ = {a[0], a[1], a[2]};
          gravSeeded_ = true;
        }
        if (haveW && gravSeeded_) {
          const float gx = grav_[0], gy = grav_[1], gz = grav_[2];
          grav_[0] -= (w[1] * gz - w[2] * gy) * dt;
          grav_[1] -= (w[2] * gx - w[0] * gz) * dt;
          grav_[2] -= (w[0] * gy - w[1] * gx) * dt;
        }
        if (haveA) {
          const float magnitude = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
          const bool steady = magnitude > 0.9f * SDL_STANDARD_GRAVITY && magnitude < 1.1f * SDL_STANDARD_GRAVITY;
          const float pull = haveW ? 1.0f - std::exp(-dt / (steady ? 0.5f : 4.0f))
                                   : (steady ? 1.0f - std::exp(-dt / 0.15f) : 0.0f);   // no gyroscope: as before
          for (int k = 0; k < 3; ++k) grav_[static_cast<std::size_t>(k)] += (a[k] - grav_[static_cast<std::size_t>(k)]) * pull;
          const float shake = std::clamp((std::abs(magnitude - SDL_STANDARD_GRAVITY) - 3.0f) / 12.0f, 0.0f, 1.0f);
          sensorValues_[2] = std::max(sensorValues_[2], shake);
        }
        if (gravSeeded_) {
          // SDL axes stay in the device's natural orientation. Rotate gravity
          // into the displayed screen's axes before measuring left-right tilt.
          const SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
          auto quarterTurns = [](SDL_DisplayOrientation orientation) {
            switch (orientation) {
              case SDL_ORIENTATION_LANDSCAPE: return 1;
              case SDL_ORIENTATION_PORTRAIT_FLIPPED: return 2;
              case SDL_ORIENTATION_LANDSCAPE_FLIPPED: return 3;
              default: return 0;
            }
          };
          const int rotation = (quarterTurns(SDL_GetCurrentDisplayOrientation(display)) -
                                quarterTurns(SDL_GetNaturalDisplayOrientation(display)) + 4) % 4;
          float horizontal = grav_[0];
          if (rotation == 1) horizontal = -grav_[1];
          else if (rotation == 3) horizontal = grav_[1];
          else if (rotation == 2) horizontal = -grav_[0];
          const float length = std::sqrt(grav_[0] * grav_[0] + grav_[1] * grav_[1] + grav_[2] * grav_[2]);
          if (length > 0.1f) {
            const float lean = std::asin(std::clamp(horizontal / length, -1.0f, 1.0f));   // radians, + to the right
            sensorTiltTarget_ = std::clamp(0.5f + lean / 1.5707963f, 0.0f, 1.0f);        // +/-45 degrees end to end
          }
        }
        // Relative turn about the screen normal, +/- 180 degrees. Small gyro
        // noise is ignored; stopping keeps the heading.
        if (haveW && std::abs(w[2]) > 0.05f) sensorTurn_ = std::clamp(sensorTurn_ + w[2] * dt, -3.1415926f, 3.1415926f);
      } else {
        sensorTurn_ = 0.0f;
        sensorTiltTarget_ = 0.5f;
        gravSeeded_ = false;
      }
      sensorValues_[0] += (sensorTiltTarget_ - sensorValues_[0]) * tiltBlend;
      const float turn = 0.5f + sensorTurn_ / 6.2831853f;
      sensorValues_[1] += (turn - sensorValues_[1]) * blend;
      const float mic = liveUsesPhoneSource(LfoShape::Mic) ? micPeak_ : 0.0f;
      const float micBlend = 1.0f - std::exp(-dt / (mic > sensorValues_[3] ? 0.025f : 0.2f));
      sensorValues_[3] += (mic - sensorValues_[3]) * micBlend;
    }
    deckboy::effects::publishPhoneLfo(sensorValues_[0], sensorValues_[1], sensorValues_[2], sensorValues_[3]);
  }

  void openPhoneSensors() {
    if (!shakeTried_) {
      shakeTried_ = true;
      if (SDL_InitSubSystem(SDL_INIT_SENSOR)) {
        SDL_SetEventEnabled(SDL_EVENT_SENSOR_UPDATE, false);
        int n = 0;
        if (SDL_SensorID* ids = SDL_GetSensors(&n)) {
          for (int i = 0; i < n; ++i) {
            if (!accel_ && SDL_GetSensorTypeForID(ids[i]) == SDL_SENSOR_ACCEL) accel_ = SDL_OpenSensor(ids[i]);
            if (!gyro_ && SDL_GetSensorTypeForID(ids[i]) == SDL_SENSOR_GYRO) gyro_ = SDL_OpenSensor(ids[i]);
          }
          SDL_free(ids);
        }
      }
    }
  }

  // ── The Magic 8 Ball (James 11-27 / 12-05, Pocket only: the phone is what
  // you shake). Shaking while it is live, or taking it, asks again: a new
  // answer, never the last one, and the ball churns from the start.
  static bool isEightBall(const Cue& c) {
    return c.kind == CueKind::Pattern && stripPatternMotionSuffix(normalizePatternTypeId(c.path)) == "magic-8-ball";
  }
  bool eightBallLive() const {
    return !black_ && active_ >= 0 && active_ < static_cast<int>(cues_.size()) &&
           isEightBall(cues_[static_cast<std::size_t>(active_)]);
  }
  void askEightBall() {
    const Uint64 ns = SDL_GetTicksNS();
    eightPick_ = deckboy::core::eightball::nextPick(eightPick_, ns);
    eightAt_ = static_cast<double>(ns) / 1e9;
    eightAsked_ = true;
  }

  void serviceShake() {
    const bool ball = !faceShown() && eightBallLive();
    if (!faceShown() && !ball) return;
    openPhoneSensors();
    if (!accel_) return;
    SDL_UpdateSensors();
    float a[3] = {0, 0, 0};
    if (!SDL_GetSensorData(accel_, a, 3)) return;
    const float jolt = std::fabs(std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]) - SDL_STANDARD_GRAVITY);
    const Uint64 now = SDL_GetTicks();
    // The ball asks for an ordinary shake (James 12-06: "a bit hard to
    // shake"): two firm flicks; the face still wants a hard one, three times.
    if (jolt > (ball ? 6.0f : 12.0f) && now - lastJolt_ > 80) {   // a flick, counted once
      lastJolt_ = now;
      jolts_.push_back(now);
    }
    while (!jolts_.empty() && now - jolts_.front() > 900) jolts_.erase(jolts_.begin());
    // three flicks inside a second is a shake; still shaking keeps him apart
    if (jolts_.size() >= (ball ? 2u : 3u)) {
      if (ball) {
        // still churning from the last shake: more of the same shake
        if (static_cast<double>(SDL_GetTicksNS()) / 1e9 - eightAt_ > deckboy::core::eightball::kRiseEnd) {
          askEightBall();
          buzz("go");
        }
        lastInputMs_ = SDL_GetTicks();
      } else {
        shakeFace();
      }
      jolts_.clear();
    }
  }

  void shakeFace() {
    const Uint64 now = SDL_GetTicks();
    if (faceShakeAt_ == 0 || now - faceShakeAt_ > 1200) {   // a new shake, not more of the same one
      ++faceShakes_;
      faceShakeSeed_ = static_cast<std::uint32_t>(now * 2654435761u) | 1u;
      buzz("go");
    }
    faceShakeAt_ = now;
    lastInputMs_ = now;   // wide awake now
  }

  // 1 just after a shake, fading over about seven seconds once the spinning stops
  float faceCross(Uint64 now) const {
    if (faceShakeAt_ == 0) return 0;
    const float s = static_cast<float>(now - faceShakeAt_) / 1000.0f;
    if (s > 10.0f) return 0;
    return s < 3.0f ? 1.0f : std::clamp(1.0f - (s - 3.0f) / 7.0f, 0.0f, 1.0f);
  }

  // The face's pieces, flown apart and coming back, and the eyes spinning.
  std::vector<deckboy::face::Box> shakenPieces(const deckboy::face::Frame& f, const deckboy::face::Box& area, Uint64 now) const {
    std::vector<deckboy::face::Box> out = f.solid;
    if (faceShakeAt_ == 0 || now - faceShakeAt_ > 4000) return out;
    const float tau = static_cast<float>(now - faceShakeAt_) / 1000.0f;
    // out fast, then a spring home with an overshoot or two
    const float spread = tau < 0.15f ? tau / 0.15f : std::exp(-2.6f * (tau - 0.15f)) * std::cos(5.5f * (tau - 0.15f));
    const float t = static_cast<float>(now) / 1000.0f;
    auto hash = [](std::uint32_t x) {
      x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
      return static_cast<float>(x & 0xffff) / 65535.0f;
    };
    const float reach = static_cast<float>(std::min(area.w, area.h)) * 0.42f;
    for (std::size_t i = 0; i < out.size(); ++i) {
      const std::uint32_t k = faceShakeSeed_ + static_cast<std::uint32_t>(i) * 0x9e3779b9u;
      const float ang = hash(k) * 6.2832f;
      const float dist = reach * (0.35f + 0.65f * hash(k ^ 0x51ed27u));
      // tumbling while it flies
      const float wob = std::sin(t * (7.0f + 6.0f * hash(k ^ 0x1234u)) + static_cast<float>(i)) * static_cast<float>(f.unit) * 0.4f;
      out[i].x += static_cast<int>(std::lround((std::cos(ang) * dist + wob) * spread));
      out[i].y += static_cast<int>(std::lround((std::sin(ang) * dist - wob) * spread));
    }
    // dizzy: once he is back together, the eyes are spirals going round
    const float dizzy = tau < 0.6f ? 0.0f : std::clamp(1.0f - (tau - 2.8f) / 1.2f, 0.0f, 1.0f);
    if (dizzy > 0.05f && out.size() >= 2) {
      std::vector<deckboy::face::Box> eyes;
      for (int e = 0; e < 2; ++e) {
        const deckboy::face::Box& b = out[static_cast<std::size_t>(e)];
        const float cx = static_cast<float>(b.x) + static_cast<float>(b.w) / 2;
        const float cy = static_cast<float>(f.cy) - static_cast<float>(f.unit) + (static_cast<float>(b.y + b.h / 2) - (static_cast<float>(f.cy) - static_cast<float>(f.unit)));
        const float dir = e == 0 ? 1.0f : -1.0f;
        const float rmax = static_cast<float>(f.unit) * 0.75f;
        const int dot = std::max(3, f.thick * 3 / 4);
        for (int j = 0; j < 9; ++j) {
          const float a = dir * t * 9.0f + static_cast<float>(j) * 0.85f;
          const float rr = rmax * (static_cast<float>(j) + 1.0f) / 9.0f;
          eyes.push_back({static_cast<int>(std::lround(cx + std::cos(a) * rr)) - dot / 2,
                          static_cast<int>(std::lround(cy + std::sin(a) * rr)) - dot / 2, dot, dot});
        }
      }
      out.erase(out.begin(), out.begin() + 2);
      out.insert(out.end(), eyes.begin(), eyes.end());
    }
    return out;
  }

  void facePoke(float x, float y) {
    if (sheet_ >= 0 || menuOpen_ || !faceShown() || faceR_ <= 0 || facePokes_.fleeStartedMs != 0) return;
    facePokes_.pointerX = static_cast<int>(x);
    facePokes_.pointerY = static_cast<int>(y);
    const double dx = x - faceCx_, dy = y - faceCy_, r = faceR_;
    if (dx * dx + dy * dy > r * r) return;
    const Uint64 now = SDL_GetTicks();
    if (faceLastPokeMs_ != 0 && now - faceLastPokeMs_ > 4000) facePokes_.count = 0;   // in a row means in a row
    faceLastPokeMs_ = now;
    facePokes_.dx = dx / r;
    facePokes_.dy = dy / r;
    facePokes_.atMs = now;
    ++facePokes_.count;
    if (facePokes_.count >= deckboy::face::kFleeAfterPokes) facePokes_.fleeStartedMs = now;
    buzz("tap");
  }

  // What she says now (typed so far), and the whole line in `full`, so the
  // wrap is worked out once and a line does not jump as it is typed.
  // EVERY LINE IN POCKET'S OWN LANGUAGE. A line is translated WHOLE, here,
  // before it is typed out letter by letter: the draw cannot, because it only
  // ever sees part of a sentence, and no catalogue has half a sentence. They
  // all reached the screen untranslated, so a Spanish Pocket's face spoke
  // English (James 2026-11-29).
  static std::string faceSays(const char* line) { return deckboy::core::i18n::translate(line); }

  std::string faceLine(Uint64 now, const deckboy::face::Mood& mood, std::string& full) const {
    if (facePokes_.fleeStartedMs != 0) return full = faceSays(deckboy::face::kFleeLine);
    if (faceShakeAt_ != 0 && now - faceShakeAt_ < 9000) {   // shaken: dizzy, then cross
      static const char* kDizzy[] = {"WHOA. Whoa. Whoa.", "Stop shaking me!", "I am not a bloody snow globe!",
                                     "Everything is spinning.", "Which way is up?", "Put. Me. Down.",
                                     "My pixels are all over the place!", "I think I am going to be sick."};
      static const char* kCross[] = {"Rude.", "Was that really necessary?", "Do that again and I quit.",
                                     "Some of us have a show to run.", "I am not talking to you.",
                                     "I am telling the operator. Oh. You ARE the operator.", "Unbelievable.",
                                     "I had all my pixels in a row."};
      const bool dizzy = now - faceShakeAt_ < 3500;
      const int k = faceShakes_ - 1;
      full = faceSays(dizzy ? kDizzy[k % 8] : kCross[k % 8]);
      return dizzy ? full : deckboy::face::typed(full, now - faceShakeAt_ - 3500, 38, now);
    }
    if (facePokes_.count > 0 && facePokes_.atMs != 0 && now - facePokes_.atMs < 1800) return full = faceSays(deckboy::face::pokeLine(facePokes_.count));
    if (mood.asleep) {
      full = faceSays("Zzz...");
      return deckboy::face::typed(full, (now / 1000) % 4 * 1000, 600, now);
    }
    constexpr Uint64 kLineMs = 6200, kMsPerChar = 38;
    const Uint64 since = now - faceSince_;
    const int turn = static_cast<int>(since / kLineMs);
    // hello first; then Pocket's lines, dealt from a deck shuffled once a
    // session, so none repeats until every one has been said
    static const std::vector<int> kOrder = [] {
      std::vector<int> order;
      for (int i = 0; i < deckboy::core::kPocketFaceLineCount; ++i) order.push_back(i);
      std::shuffle(order.begin(), order.end(), std::mt19937(std::random_device {}()));
      return order;
    }();
    // greeted as a telephone once was (James 11-26), or as the language's own
    // catalogue greets (@hello), as the desk does
    const std::string ownHello = deckboy::core::i18n::translate("@hello");
    full = turn == 0 ? (!ownHello.empty() && ownHello != "@hello" ? ownHello : faceSays("Ahoy hoy, it's Deckboy!"))
                                 : faceSays(deckboy::core::kPocketFaceLines[kOrder[static_cast<std::size_t>(faceDealt_ + turn - 1) % kOrder.size()]]);
    if (turn > 0 && mood.level > 0.0 && (turn % 10) < static_cast<int>(2 + 6 * mood.level)) full = faceSays(deckboy::face::moodLine(mood, turn / 10));
    return deckboy::face::typed(full, since % kLineMs, kMsPerChar, now);
  }

  // Words onto rows no wider than `maxW` (at most three; the third is cut
  // with dots if even three will not hold it).
  static std::vector<std::string> wrapText(TTF_Font* font, const std::string& s, float maxW) {
    std::vector<std::string> rows;
    std::string row;
    auto fits = [&](const std::string& t) {
      int w = 0;
      if (!font || !deckboy::render::shaping::textSize(font, t.c_str(), 0, &w, nullptr)) return t.size() < 40;
      return static_cast<float>(w) <= maxW;
    };
    std::size_t i = 0;
    while (i < s.size()) {
      const std::size_t sp = s.find(' ', i);
      const std::string word = s.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
      const std::string tryRow = row.empty() ? word : row + " " + word;
      if (row.empty() || fits(tryRow)) {
        row = tryRow;
      } else {
        rows.push_back(row);
        row = word;
      }
      if (sp == std::string::npos) break;
      i = sp + 1;
    }
    if (!row.empty() || rows.empty()) rows.push_back(row);
    if (rows.size() > 3) {
      rows.resize(3);
      rows[2] += "...";
    }
    return rows;
  }

  void drawFace(const SDL_FRect& pic) {
    const Uint64 now = SDL_GetTicks();
    if (!faceWasShown_) {   // each appearance starts with hello, then carries on through the deck
      faceWasShown_ = true;
      if (faceSince_ != 0) faceDealt_ += static_cast<int>((now - faceSince_) / 6200);
      faceSince_ = now;
    }
    if (facePokes_.fleeStartedMs != 0 && now - facePokes_.fleeStartedMs > 60000) {   // back again
      facePokes_ = {};
      faceSince_ = now;
    }
    deckboy::face::Mood mood = deckboy::face::moodFor(static_cast<double>(now) / 3600000.0, false);
    mood.asleep = faceAsleep();
    // shaken: cross for a while (the desk's stressed face: brows, frown, sweat)
    const float cross = faceCross(now);
    if (cross > 0) {
      mood.stress = std::max(mood.stress, static_cast<double>(cross));
      mood.cheek = 0;
      mood.asleep = false;
    }
    const deckboy::face::Box area {static_cast<int>(pic.x), static_cast<int>(pic.y), static_cast<int>(pic.w), static_cast<int>(pic.h)};
    // a little smaller than the desk's share of the box (James 11-20)
    const int unitMax = std::max(18, std::min(area.w, area.h) / 8);
    // The line first: wrapped to the picture's width (James: "getting cut
    // off"). Its rows sit three face-units below the face's centre, but no
    // lower than the picture's bottom; three rows were pushed up under the
    // mouth (James 11-27: "the mouth just gets a bit close to the text").
    // Then, whenever the text stands higher than that, the face scrunches up
    // into the room above it (James 11-27: "have the face scrunch up if text
    // goes higher for whatever reason, so the mouth doesn't go under the
    // text"): laid out in a shorter box, so smaller and higher, a tenth at a
    // time until the gap holds.
    const float u = unit_, lineH = 4.2f * u;
    std::string full;
    const std::string shown = faceLine(now, mood, full);
    const std::vector<std::string> rows = wrapText(mono_, full, pic.w - 4 * u);
    const float blockH = lineH * static_cast<float>(rows.size());
    const float textCap = pic.y + pic.h - blockH - 0.5f * u;
    deckboy::face::Frame f = deckboy::face::layout(area, now, mood, facePokes_, 12, unitMax);
    for (deckboy::face::Box room = area; !f.gone && static_cast<float>(f.cy + f.unit * 3) > textCap && room.h > area.h / 3;) {
      room.h = room.h * 9 / 10;
      f = deckboy::face::layout(room, now, mood, facePokes_, 12, std::max(18, std::min(room.w, room.h) / 8));
    }
    // warm amber phosphor, glowing against the green tube (James 11-20:
    // "a complementary glowing colour", not white)
    const Ink glow {255, 186, 96};
    const SDL_Rect clip {area.x, area.y, area.w, area.h};
    SDL_SetRenderClipRect(renderer_, &clip);
    drawFaceBackdrop(pic, now, mood.asleep);
    if (f.gone) {
      faceR_ = 0;
      drawCrtOver(pic, now);
      SDL_SetRenderClipRect(renderer_, nullptr);
      return;
    }
    std::vector<deckboy::face::Box> pieces = shakenPieces(f, area, now);
    // CRT bloom: a soft halo under every lit block, then the block
    const float bloom = std::max(2.0f, static_cast<float>(f.thick) * 0.9f);
    for (const deckboy::face::Box& b : pieces) {
      const float wide = bloom * 2.2f;
      fillRoundAlpha(renderer_, Ink {255, 140, 60}, 0.07f, {b.x - wide, b.y - wide, b.w + 2 * wide, b.h + 2 * wide}, wide);
      fillRoundAlpha(renderer_, glow, 0.16f, {b.x - bloom, b.y - bloom, b.w + 2 * bloom, b.h + 2 * bloom}, bloom);
    }
    for (const deckboy::face::Box& b : pieces) {
      // a touch of colour fringe either side, as a tube does
      fillRoundAlpha(renderer_, Ink {255, 90, 90}, 0.22f, {b.x - 1.5f, static_cast<float>(b.y), static_cast<float>(b.w), static_cast<float>(b.h)}, 0);
      fillRoundAlpha(renderer_, Ink {90, 160, 255}, 0.22f, {b.x + 1.5f, static_cast<float>(b.y), static_cast<float>(b.w), static_cast<float>(b.h)}, 0);
      fillRect(renderer_, glow, {static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.w), static_cast<float>(b.h)});
    }
    // the stars, in blocks the size of the face's own pixels (a phone's are small)
    const float k = std::max(2.0f, static_cast<float>(f.unit) / 14.0f);
    for (const deckboy::face::Star& st : f.stars) {
      const float a = static_cast<float>(st.alpha) / 255.0f;
      const float x = static_cast<float>(st.x), y = static_cast<float>(st.y);
      fillRoundAlpha(renderer_, glow, a, {x - k, y - k, 2 * k, 2 * k}, 0);
      for (int i = 1; i <= st.size; ++i) {
        const float arm = a * static_cast<float>(st.size - i + 1) / static_cast<float>(st.size + 1);
        const float o = static_cast<float>(i) * k;
        fillRoundAlpha(renderer_, glow, arm, {x + o, y - k, k, 2 * k}, 0);
        fillRoundAlpha(renderer_, glow, arm, {x - o - k, y - k, k, 2 * k}, 0);
        fillRoundAlpha(renderer_, glow, arm, {x - k, y + o, 2 * k, k}, 0);
        fillRoundAlpha(renderer_, glow, arm, {x - k, y - o - k, 2 * k, k}, 0);
      }
    }
    faceCx_ = static_cast<float>(f.cx);
    faceCy_ = static_cast<float>(f.cy);
    faceR_ = static_cast<float>(f.radius);
    // the line (wrapped above, before the face was placed)
    const bool typing = !shown.empty() && shown != full && shown.size() <= full.size() + 1 &&
                        (shown.back() == '_' || shown.back() == ' ') && full.compare(0, shown.size() - 1, shown, 0, shown.size() - 1) == 0;
    const std::size_t typedLen = typing ? shown.size() - 1 : std::min(shown.size(), full.size());
    float ty = std::min(textCap, static_cast<float>(f.cy + f.unit * 3));
    std::size_t at = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const std::size_t start = full.find(rows[i], at);
      const std::size_t from = start == std::string::npos ? at : start;
      at = from + rows[i].size();
      std::string part;
      if (typedLen > from) part = full.substr(from, std::min(rows[i].size(), typedLen - from));
      if (typing && typedLen >= from && typedLen <= at) part += shown.back();
      // padded to the row's own length, so a centred row does not slide as it types
      if (part.size() < rows[i].size()) part += std::string(rows[i].size() - part.size(), ' ');
      text_.draw(mono_, part, glow, {pic.x + u, ty, pic.w - 2 * u, lineH}, true);
      ty += lineH;
    }
    drawCrtOver(pic, now);
    SDL_SetRenderClipRect(renderer_, nullptr);
  }

  // Behind the face: not black but a tube left on -- a slow, dim plasma in
  // the face's own green, drawn tiny and stretched soft. 96 x 54 pixels a
  // frame, so it costs next to nothing; slower still while she dozes.
  void drawFaceBackdrop(const SDL_FRect& pic, Uint64 now, bool asleep) {
    constexpr int kW = 96, kH = 54;
    if (!faceBack_) {
      faceBack_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, kW, kH);
      if (faceBack_) SDL_SetTextureScaleMode(faceBack_, SDL_SCALEMODE_LINEAR);
    }
    fillRect(renderer_, Ink {8, 14, 10}, pic);
    if (!faceBack_) return;
    const float t = static_cast<float>(now) / 1000.0f * (asleep ? 0.15f : 0.35f);
    void* px = nullptr;
    int pitch = 0;
    if (!SDL_LockTexture(faceBack_, nullptr, &px, &pitch)) return;
    for (int y = 0; y < kH; ++y) {
      auto* row = static_cast<std::uint8_t*>(px) + y * pitch;
      const float fy = static_cast<float>(y) / kH;
      for (int x = 0; x < kW; ++x) {
        const float fx = static_cast<float>(x) / kW;
        float v = std::sin(fx * 6.0f + t) + std::sin(fy * 5.0f - t * 1.3f) +
                  std::sin((fx + fy) * 4.0f + t * 0.7f) + std::sin(std::sqrt((fx - 0.5f) * (fx - 0.5f) * 4 + (fy - 0.5f) * (fy - 0.5f)) * 9.0f - t * 1.6f);
        v = 0.5f + 0.125f * v;   // 0-1
        const float k = 0.10f + 0.22f * v * v;
        row[x * 4 + 0] = static_cast<std::uint8_t>(40 * k + 6);
        row[x * 4 + 1] = static_cast<std::uint8_t>(170 * k + 10);
        row[x * 4 + 2] = static_cast<std::uint8_t>(110 * k + 8);
        row[x * 4 + 3] = 255;
      }
    }
    SDL_UnlockTexture(faceBack_);
    SDL_RenderTexture(renderer_, faceBack_, nullptr, &pic);
  }

  // Over the face: a hum bar rolling up, a faint flicker and dark corners.
  // (Drawn scanlines were tried and looked fake on a phone's fine pixels.)
  void drawCrtOver(const SDL_FRect& pic, Uint64 now) {
    const float t = static_cast<float>(now) / 1000.0f;
    const float bar = std::fmod(1.0f - t * 0.12f + 2.0f, 1.0f);
    fillRoundAlpha(renderer_, Ink {255, 186, 96}, 0.03f, {pic.x, pic.y + bar * pic.h - pic.h * 0.1f, pic.w, pic.h * 0.2f}, 0);
    fillRoundAlpha(renderer_, kBlack, 0.03f + 0.03f * std::sin(t * 37.0f), pic, 0);
    // the corners: rings darkening outward
    for (int i = 0; i < 6; ++i) {
      const float in = static_cast<float>(i) * std::min(pic.w, pic.h) * 0.012f;
      const float th = std::min(pic.w, pic.h) * 0.012f;
      const SDL_FRect ring {pic.x + in, pic.y + in, pic.w - 2 * in, pic.h - 2 * in};
      const float a = 0.16f * (1.0f - static_cast<float>(i) / 6.0f);
      fillRoundAlpha(renderer_, kBlack, a, {ring.x, ring.y, ring.w, th}, 0);
      fillRoundAlpha(renderer_, kBlack, a, {ring.x, ring.y + ring.h - th, ring.w, th}, 0);
      fillRoundAlpha(renderer_, kBlack, a, {ring.x, ring.y + th, th, ring.h - 2 * th}, 0);
      fillRoundAlpha(renderer_, kBlack, a, {ring.x + ring.w - th, ring.y + th, th, ring.h - 2 * th}, 0);
    }
  }

  void drawSplashArt(const SDL_FRect& pic) {
    if (splashEnding()) {
      drawSplashEnding(pic);
      return;
    }
    if (!splashing()) {
      if (splashFrames_ > 0) {
        SDL_Log("pocket: the splash drew %d frames in its second", splashFrames_);
        splashFrames_ = 0;
      }
      return;
    }
    ++splashFrames_;
    const Uint64 now = SDL_GetTicks();
    const float p = std::clamp(static_cast<float>(now - (splashUntil_ - kSplashMs)) / static_cast<float>(kSplashMs), 0.0f, 1.0f);
    const float t = p * static_cast<float>(kSplashMs) / 1000.0f;
    const SDL_Rect clip {static_cast<int>(pic.x), static_cast<int>(pic.y), static_cast<int>(pic.w), static_cast<int>(pic.h)};
    SDL_SetRenderClipRect(renderer_, &clip);
    fillRect(renderer_, Ink {34, 34, 40}, pic);   // a dim ground, not black
    // the logo comes in from 55%, the interference gone by 85%
    const float lock = std::clamp((p - 0.55f) / 0.30f, 0.0f, 1.0f);
    const float calm = 1.0f - lock;
    // the channels: each has its own moment, overlapping, fading in and out
    const int n = static_cast<int>(splashChannels_.size());
    float strongest = 0;   // the snow thins while a channel comes through
    for (int c = 0; c < n; ++c) {
      const std::uint32_t salt = splashSeed_ * (c + 1) + 977u * static_cast<std::uint32_t>(c);
      const float centre = 0.10f + 0.44f * (static_cast<float>(c) + 0.5f) / static_cast<float>(n) + (static_cast<float>(salt % 100) / 100.0f - 0.5f) * 0.06f;
      const float width = 0.14f + static_cast<float>((salt >> 8) % 100) / 100.0f * 0.08f;
      const float d = (p - centre) / width;
      float strength = std::exp(-d * d);
      // a weak signal flickers
      strength *= 0.75f + 0.25f * std::sin(t * 70.0f + static_cast<float>(c) * 2.0f);
      const float roll = t * splashStyle_.rollSpeed * (0.7f + static_cast<float>(salt % 7) * 0.1f) + static_cast<float>(salt % 13) / 13.0f;
      // the last channel is where the dial lands: it comes in whole, and the
      // small logo sits on it
      const float stay = c == n - 1 ? lock : 0.0f;
      const float shown = std::max(strength * calm, stay);
      // the one it lands on ends clean: no colour split left on it, which
      // read as two pictures (James 11-20: "only 1 image")
      const float fringe = c == n - 1 ? calm : 0.4f + calm;
      drawSignal(splashChannels_[static_cast<std::size_t>(c)], pic, shown, splashStyle_.tear * calm, roll * calm,
                 splashStyle_.fringe * pic.w * fringe, t, salt);
      strongest = std::max(strongest, strength * calm);
    }
    // the small logo: the roll and the tearing ease off as the signal locks
    if (lock > 0) {
      const float settle = lock * lock * (3 - 2 * lock);
      drawSplashLogo(pic, std::min(1.0f, 0.25f + settle), splashStyle_.tear * (1 - settle), (1 - settle) * 0.35f,
                     splashStyle_.fringe * pic.w * (1 - settle), t);
    }
    // the snow: loud at first, fading as the logo locks
    const float snow = std::clamp(0.85f - 0.08f * std::sin(t * 23.0f) - 0.72f * strongest, 0.0f, 1.0f) * (1.0f - 0.95f * lock);
    if (snow > 0.02f) {
      constexpr int kNW = 160, kNH = 90;
      if (!splashNoise_) {
        splashNoise_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, kNW, kNH);
        if (splashNoise_) SDL_SetTextureScaleMode(splashNoise_, SDL_SCALEMODE_NEAREST);
      }
      void* px = nullptr;
      int pitch = 0;
      if (splashNoise_ && SDL_LockTexture(splashNoise_, nullptr, &px, &pitch)) {
        std::uint32_t r = splashSeed_ ^ static_cast<std::uint32_t>(now * 2654435761u);
        for (int y = 0; y < kNH; ++y) {
          auto* row = static_cast<std::uint8_t*>(px) + y * pitch;
          for (int x = 0; x < kNW; ++x) {
            r ^= r << 13; r ^= r >> 17; r ^= r << 5;
            const std::uint8_t v = static_cast<std::uint8_t>(r & 0xff);
            row[x * 4 + 0] = v; row[x * 4 + 1] = v; row[x * 4 + 2] = v; row[x * 4 + 3] = 255;
          }
        }
        SDL_UnlockTexture(splashNoise_);
        SDL_SetTextureBlendMode(splashNoise_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaModFloat(splashNoise_, snow);
        SDL_RenderTexture(renderer_, splashNoise_, nullptr, &pic);
      }
    }
    // the hum bar crawling up, and fine scanlines
    if (calm > 0.02f) {
      const float bar = std::fmod(1.0f - t * splashStyle_.humSpeed + 2.0f, 1.0f);
      fillRoundAlpha(renderer_, kBlack, 0.18f * calm, {pic.x, pic.y + bar * pic.h - pic.h * 0.08f, pic.w, pic.h * 0.16f}, 0);
    }
    // no dip at the end: the logo holds until the menu takes over
    SDL_SetRenderClipRect(renderer_, nullptr);
  }

  // Words into rows no wider than `width` in `font` (a word longer than a row
  // gets one to itself, and is cut there).
  static std::vector<std::string> wrapWords(TTF_Font* font, const std::string& text, float width) {
    std::vector<std::string> rows;
    std::string row, word;
    auto fits = [&](const std::string& t) {
      int w = 0, h = 0;
      if (font) deckboy::render::shaping::textSize(font, t.c_str(), 0, &w, &h);
      return static_cast<float>(w) <= width;
    };
    std::istringstream in(text);
    while (in >> word) {
      const std::string tried = row.empty() ? word : row + " " + word;
      if (row.empty() || fits(tried)) {
        row = tried;
      } else {
        rows.push_back(row);
        row = word;
      }
    }
    if (!row.empty()) rows.push_back(row);
    return rows;
  }

  void drawSplashList(const SDL_FRect& lcd) {
    const float u = unit_;
    const Uint64 now = SDL_GetTicks();
    const Uint64 started = splashUntil_ - kSplashMs;
    // Pocket's own lines and the desk's, alternating.
    const int step = splashQuip_ + static_cast<int>((now - started) / 1400);
    const char* line = step % 2 == 0 ? deckboy::core::kPocketLoadingQuips[(step / 2) % deckboy::core::kPocketLoadingQuipCount]
                                     : deckboy::core::kLoadingQuips[(step / 2) % deckboy::core::kLoadingQuipCount];
    // The line WRAPS (it was one row, cut short: "the ghosts want a word with
    // th..."), and in a short box -- the list on a phone on its side -- the
    // version joins the title and the bar goes under them, so the line has
    // two rows instead of sitting under the box's edge (James 11-26: "its the
    // loading text that is getting cutoff on the bottom on several").
    const float textW = lcd.w - 4 * u, lineH = 4 * u;
    const bool roomy = lcd.h >= 26 * u;
    text_.draw(pixel_, "DECKBOY POCKET", kDeep, {lcd.x + 2 * u, lcd.y + (roomy ? 2.0f : 1.2f) * u, textW, 5 * u});
    float quipTop = 0, quipBottom = 0;
    SDL_FRect bar {};
    if (roomy) {
      text_.draw(mono_, deckboy::core::version::kVersion, kDark, {lcd.x + 2 * u, lcd.y + 7.5f * u, textW, 4.5f * u});
      bar = {lcd.x + 2 * u, lcd.y + lcd.h - 4 * u, textW, 1.2f * u};
      quipTop = lcd.y + 13 * u;
      quipBottom = bar.y - u;
    } else {
      int vw = 0, vh = 0;
      if (mono_) deckboy::render::shaping::textSize(mono_, deckboy::core::version::kVersion, 0, &vw, &vh);
      text_.drawName(mono_, deckboy::core::version::kVersion, kDark,
                     {lcd.x + lcd.w - 2 * u - static_cast<float>(vw) - 1, lcd.y + 1.4f * u, static_cast<float>(vw) + 1, 4.5f * u});
      bar = {lcd.x + 2 * u, lcd.y + 6.8f * u, textW, 1.0f * u};
      quipTop = bar.y + bar.h + 0.6f * u;
      quipBottom = lcd.y + lcd.h - 0.6f * u;
    }
    // Rows close up (to 3.2 units) before a row is lost: the longest line is
    // two rows on the narrowest box, and a short box has about seven units.
    const std::vector<std::string> lines = wrapWords(mono_, deckboy::core::i18n::translate(line) + "...", textW);   // translated before the dots go on and the wrap
    const float space = quipBottom - quipTop;
    const float rowH = std::clamp(space / static_cast<float>(std::max<std::size_t>(1, lines.size())), 3.2f * u, lineH);
    const int rows = std::max(1, static_cast<int>(space / rowH + 0.01f));
    for (int k = 0; k < rows && k < static_cast<int>(lines.size()); ++k) {
      // as written: a loading line is not looked up piece by piece
      text_.drawName(mono_, lines[static_cast<std::size_t>(k)], kDeep, {lcd.x + 2 * u, quipTop + static_cast<float>(k) * rowH, textW, rowH});
    }
    fillRect(renderer_, kMid, bar);
    const float f = std::clamp(static_cast<float>(now - started) / static_cast<float>(kSplashMs), 0.0f, 1.0f);
    fillRect(renderer_, kDeep, {bar.x, bar.y, bar.w * f, bar.h});
  }

