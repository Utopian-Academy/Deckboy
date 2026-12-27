  // ── TURNTABLES ────────────────────────────────────────────────────────────
  //
  // A playlist can be a turntable (Deck::turntable): the clip on air is a
  // record, and a hand on it moves its picture and its sound together, both
  // ways. The hand is the mouse or a finger on the platter in the Clip Grid
  // layout, a DJ controller's jog wheel through the MIDI map, or TURNTABLE
  // over the wire.
  //
  // The engine does the playing (engine/media_engine_vinyl.ipp). This half
  // makes the clip ready for it -- a scratch copy where the clip's frames lean
  // on each other (engine/scratch_copy.hpp), beside the show with the other
  // converted media -- and draws the turntable with the vinyl the operator
  // picked (core/turntable_art.hpp).
  //
  // Keyed by the playlist's own key, not its place, so moving, removing or
  // undoing a playlist never puts a hand on the wrong record.

  struct TurntableArt {
    deckboy::vinyl::Picture record, platter, sheen, arm, shadow;
  };
  struct Turntable {
    // what it plays
    std::string file;                 // the clip it was made ready for
    std::future<std::pair<deckboy::engine::ScratchNeed, std::string>> looking;
    std::future<std::pair<deckboy::engine::ScratchCopyResult, std::string>> copying;
    std::shared_ptr<std::atomic<double>> progress = std::make_shared<std::atomic<double>>(0.0);
    std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>>(false);
    std::string picture;              // the file its pictures come from; empty with `ready`: sound only
    std::string copyTo;
    std::string problem;
    bool ready = false;
    // its picture
    std::string artKey, bakingKey, labelKey;
    std::future<std::shared_ptr<TurntableArt>> baking;
    SDL_Texture* record = nullptr;
    SDL_Texture* platter = nullptr;
    SDL_Texture* sheen = nullptr;
    SDL_Texture* arm = nullptr;
    SDL_Texture* shadow = nullptr;
    SDL_Texture* label = nullptr;
    double turned = 0.0;              // turns added at each time round a loop
    double seenAt = 0.0;
    // the hand
    SDL_FPoint centre {};
    float radius = 0.0f;              // the platter's
    bool shown = false;               // drawn this frame, so it can be pressed
    bool held = false;
    bool rim = false;                 // the edge brushed, not the record held
    bool wire = false;                // held by a controller or TURNTABLE HOLD
    SDL_FingerID finger = 0;          // 0: the mouse
    SDL_FPoint last {};
    double turnedByHand = 0.0;        // since the last tick
    Uint64 tickNs = 0;
    bool lookOpen = false;
    bool needleOpen = false;          // the control record's panel (app_control_record.ipp)
  };
  std::map<std::uint64_t, std::unique_ptr<Turntable>> turntables_;
  std::array<SDL_Texture*, deckboy::vinyl::kPressings.size()> pressingTextures_ {};
  int pressingTextureSize_ = 0;

  Turntable* turntableOf(int deckIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return nullptr;
    const auto it = turntables_.find(project_.decks[static_cast<std::size_t>(deckIndex)].runtimeKey);
    return it == turntables_.end() ? nullptr : it->second.get();
  }

  static void dropTurntableTextures(Turntable& t) {
    for (SDL_Texture** tex : {&t.record, &t.platter, &t.sheen, &t.arm, &t.shadow, &t.label}) {
      if (*tex) SDL_DestroyTexture(*tex);
      *tex = nullptr;
    }
    t.artKey.clear();
    t.labelKey.clear();
  }

  static void stopTurntableWork(Turntable& t) {
    t.cancel->store(true);
    if (t.looking.valid()) t.looking.wait();
    if (t.copying.valid()) t.copying.wait();
    t.looking = {};
    t.copying = {};
    t.cancel = std::make_shared<std::atomic<bool>>(false);
  }

  void destroyTurntables() {
    for (auto& [key, t] : turntables_) {
      stopTurntableWork(*t);
      if (t->baking.valid()) t->baking.wait();
      dropTurntableTextures(*t);
    }
    turntables_.clear();
    for (auto& tex : pressingTextures_) {
      if (tex) SDL_DestroyTexture(tex);
      tex = nullptr;
    }
    pressingTextureSize_ = 0;
  }

  // ── making the clip ready ─────────────────────────────────────────────────

  // Beside the show, named for the file as it is now: a clip replaced by a
  // new version of itself gets a new copy.
  std::string scratchCopyPath(const std::string& source) const {
    std::error_code ec;
    const fs::path src = fs::u8path(source);
    const auto bytes = fs::file_size(src, ec);
    const auto when = static_cast<long long>(fs::last_write_time(src, ec).time_since_epoch().count());
    const std::string sum = deckboy::core::Sha256::hex(
      deckboy::core::Sha256::of(source + "|" + std::to_string(bytes) + "|" + std::to_string(when)));
    return (convertedMediaDir() / (src.stem().string() + "_scratch_" + sum.substr(0, 10) + ".mov")).string();
  }

  void startTurntableClip(Turntable& t, const Cue& cue, const std::string& file) {
    stopTurntableWork(t);
    t.file = file;
    t.picture.clear();
    t.copyTo.clear();
    t.problem.clear();
    t.ready = false;
    t.progress->store(0.0);
    if (cue.kind == CueKind::Audio) {
      t.ready = true;
      return;
    }
    t.looking = std::async(std::launch::async, [file]() {
      std::string why;
      const auto need = deckboy::engine::scratchNeed(file, &why);
      return std::make_pair(need, why);
    });
  }

  template <typename T>
  static bool futureReady(const std::future<T>& f) {
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
  }

  void serviceTurntableClip(Turntable& t, const Cue& cue) {
    if (futureReady(t.looking)) {
      auto [need, why] = t.looking.get();
      switch (need) {
        case deckboy::engine::ScratchNeed::None:
          t.picture = t.file;
          t.ready = true;
          break;
        case deckboy::engine::ScratchNeed::NoPicture:
          t.ready = true;
          break;
        case deckboy::engine::ScratchNeed::Refused:
          t.problem = "this clip cannot be scratched";
          showLog("TURNTABLE", t.file + ": " + why);
          break;
        case deckboy::engine::ScratchNeed::Copy: {
          if (cue.duration > deckboy::engine::ScratchDeck::kMaxSeconds) {
            t.problem = "longer than 20 minutes";
            break;
          }
          t.copyTo = scratchCopyPath(t.file);
          std::error_code ec;
          if (fs::exists(fs::u8path(t.copyTo), ec)) {
            t.picture = t.copyTo;
            t.ready = true;
            break;
          }
          fs::create_directories(convertedMediaDir(), ec);
          t.copying = std::async(std::launch::async, [from = t.file, to = t.copyTo, progress = t.progress, cancel = t.cancel]() {
            SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
            std::string problem;
            const auto result = deckboy::engine::makeScratchCopy(from, to, 1920, progress.get(), cancel.get(), &problem);
            deckboyReleaseSdlStateAtThreadExit();
            return std::make_pair(result, problem);
          });
          break;
        }
      }
    }
    if (futureReady(t.copying)) {
      auto [result, why] = t.copying.get();
      if (result == deckboy::engine::ScratchCopyResult::Done) {
        t.picture = t.copyTo;
        t.ready = true;
        showLog("TURNTABLE", "scratch copy made: " + t.copyTo);
      } else if (result == deckboy::engine::ScratchCopyResult::Failed) {
        t.problem = why == "the disk is full" ? why : std::string("this clip cannot be scratched");
        showLog("TURNTABLE", "no scratch copy of " + t.file + ": " + why);
      }
    }
  }

  // Every tick, before the engines: what is on each turntable, and the hand.
  void serviceTurntables() {
    for (auto it = turntables_.begin(); it != turntables_.end();) {
      const bool gone = std::none_of(project_.decks.begin(), project_.decks.end(), [&](const Deck& d) {
        return d.turntable && d.runtimeKey == it->first;
      });
      if (!gone) { ++it; continue; }
      for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
        if (project_.decks[static_cast<std::size_t>(d)].runtimeKey != it->first) continue;
        if (MediaEngine* engine = mediaEngineForDeck(d)) engine->clearVinylClip();
      }
      stopTurntableWork(*it->second);
      if (it->second->baking.valid()) it->second->baking.wait();
      dropTurntableTextures(*it->second);
      it = turntables_.erase(it);
    }
    const Uint64 now = SDL_GetTicksNS();
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
      if (!deck.turntable) continue;
      auto& slot = turntables_[deck.runtimeKey];
      if (!slot) slot = std::make_unique<Turntable>();
      Turntable& t = *slot;
      MediaEngine* engine = mediaEngineForDeck(d);
      const Cue* cue = activeCuePtr(d);
      if (!engine || !cue || (cue->kind != CueKind::Video && cue->kind != CueKind::Audio) || !cue->id.size()) {
        if (!t.file.empty()) {
          stopTurntableWork(t);
          t.file.clear();
          t.ready = false;
          t.problem.clear();
          if (engine) engine->clearVinylClip();
        }
        t.held = false;
        continue;
      }
      const std::string file = engine->vinylFileFor(*cue, resolvedCueFilesystemPathString(*cue, currentProjectFile_));
      if (file != t.file) startTurntableClip(t, *cue, file);
      serviceTurntableClip(t, *cue);
      if (t.ready) {
        deckboy::engine::ScratchDeck::Clip clip;
        clip.cueId = cue->id;
        clip.pictureFile = t.picture;
        clip.soundFile = cue->hasAudio && cue->audioEnabled ? t.file : std::string();
        clip.audioTrack = cue->audioTrack;
        clip.rate = engine->audioRate();
        clip.fps = cue->fps > 0.5 ? cue->fps : 30.0;
        engine->vinylRange(clip.in, clip.out);
        engine->setVinylClip(clip);
      }
      // The hand, once a tick: all it moved since the last one, over the time
      // that took. A still hand says nothing, and the record stays under it.
      const double since = t.tickNs ? static_cast<double>(now - t.tickNs) / 1e9 : 0.016;
      t.tickNs = now;
      if (t.turnedByHand != 0.0) {
        if (t.rim) engine->vinylNudge(t.turnedByHand);
        else engine->vinylMove(t.turnedByHand * deckboy::vinyl::kSecondsPerTurn, since);
        t.turnedByHand = 0.0;
      }
    }
  }

  // ── the hand ──────────────────────────────────────────────────────────────

  // Why a record cannot be held yet, for the platter and for a refused HOLD.
  std::string turntableSays(int deckIndex) {
    Turntable* t = turntableOf(deckIndex);
    const MediaEngine* engine = mediaEngineForDeck(deckIndex);
    if (!t || !engine) return {};
    if (t->file.empty()) return activeCuePtr(deckIndex) ? "only clips and sounds can be scratched" : "nothing on the platter";
    if (!t->problem.empty()) return t->problem;
    if (t->copying.valid()) {
      return deckboy::core::i18n::format("getting ready {1}%", {std::to_string(static_cast<int>(t->progress->load() * 100.0))});
    }
    switch (engine->vinylReady()) {
      case MediaEngine::VinylReady::Yes: return {};
      case MediaEngine::VinylReady::Failed: return "this clip cannot be scratched";
      default: return "getting ready";
    }
  }

  bool holdTurntable(int deckIndex) {
    MediaEngine* engine = mediaEngineForDeck(deckIndex);
    Turntable* t = turntableOf(deckIndex);
    if (!engine || !t || !engine->vinylGrab()) return false;
    t->held = true;
    t->rim = false;
    t->turnedByHand = 0.0;
    return true;
  }

  void letGoOfTurntable(int deckIndex) {
    MediaEngine* engine = mediaEngineForDeck(deckIndex);
    Turntable* t = turntableOf(deckIndex);
    if (!t) return;
    if (engine && t->held && !t->rim) {
      if (t->turnedByHand != 0.0) engine->vinylMove(t->turnedByHand * deckboy::vinyl::kSecondsPerTurn, 0.016);
      engine->vinylRelease();
    }
    t->held = t->rim = t->wire = false;
    t->finger = 0;
    t->turnedByHand = 0.0;
  }

  // A press on a platter: on the record takes hold of it, on its edge pushes it.
  bool pressTurntable(float x, float y, SDL_FingerID finger) {
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      Turntable* t = turntableOf(d);
      if (!t || !t->shown || t->held || t->radius <= 0.0f) continue;
      const float r = std::hypot(x - t->centre.x, y - t->centre.y) / t->radius;
      if (r > 1.0f) continue;
      if (project_.focusedDeckIndex != d) setFocusedDeckIndex(d);
      t = turntableOf(d);
      if (r > kTurntableRecord) {
        t->held = t->rim = true;
      } else if (!holdTurntable(d)) {
        const std::string why = turntableSays(d);
        if (!why.empty()) triggerToast(why, ToastKind::Help);
        return true;
      }
      t->finger = finger;
      t->last = {x, y};
      return true;
    }
    return false;
  }

  // The turn is the angle the pointer went round the spindle. Right by the
  // spindle the smallest shake is a whole turn, so there it counts as further out.
  bool dragTurntable(float x, float y, SDL_FingerID finger) {
    for (auto& [key, t] : turntables_) {
      if (!t->held || t->wire || t->finger != finger) continue;
      const float ax = t->last.x - t->centre.x, ay = t->last.y - t->centre.y;
      const float bx = x - t->centre.x, by = y - t->centre.y;
      const float inner = t->radius * 0.3f;
      const float cross = ax * by - ay * bx;
      const float dot = ax * bx + ay * by;
      const float least = inner * inner;
      double angle = 0.0;
      if (std::min(ax * ax + ay * ay, bx * bx + by * by) >= least) angle = std::atan2(cross, dot);
      else angle = std::clamp(cross / least, -0.6f, 0.6f);
      t->turnedByHand += angle / (2.0 * deckboy::vinyl::kPi);
      t->last = {x, y};
      return true;
    }
    return false;
  }

  bool liftFromTurntable(SDL_FingerID finger) {
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      Turntable* t = turntableOf(d);
      if (!t || !t->held || t->wire || t->finger != finger) continue;
      letGoOfTurntable(d);
      return true;
    }
    return false;
  }

  // A SECOND FINGER, on the other platter. SDL makes a mouse of the first
  // finger down, so that one comes the way the mouse does, past whatever is
  // open over the desk; a second is only listened to while the first holds a
  // record. True: this event is dealt with.
  bool turntableFinger(const SDL_Event& e) {
    if (e.type != SDL_EVENT_FINGER_DOWN && e.type != SDL_EVENT_FINGER_MOTION && e.type != SDL_EVENT_FINGER_UP &&
        e.type != SDL_EVENT_FINGER_CANCELED) return false;
    if (!controlWindow_ || e.tfinger.windowID != SDL_GetWindowID(controlWindow_)) return false;
    int w = 0, h = 0;
    SDL_GetWindowSize(controlWindow_, &w, &h);
    const float x = e.tfinger.x * static_cast<float>(w), y = e.tfinger.y * static_cast<float>(h);
    if (e.type == SDL_EVENT_FINGER_DOWN) {
      const bool first = std::any_of(turntables_.begin(), turntables_.end(), [](const auto& t) {
        return t.second->held && !t.second->wire && t.second->finger == 0;
      });
      return first && pressTurntable(x, y, e.tfinger.fingerID);
    }
    if (e.type == SDL_EVENT_FINGER_MOTION) return dragTurntable(x, y, e.tfinger.fingerID);
    return liftFromTurntable(e.tfinger.fingerID);
  }

  // ── the look ──────────────────────────────────────────────────────────────

  static constexpr float kTurntableRecord = 0.925f;   // the record's radius, of the platter's

  static std::string vinylLookKey(const VinylLook& v) {
    char colours[64];
    std::snprintf(colours, sizeof colours, "%06x,%06x,%06x,%06x", v.colour & 0xffffff, v.colour2 & 0xffffff,
                  v.paper & 0xffffff, v.ink & 0xffffff);
    return v.record + "|" + v.label + "|" + colours + "|" + v.picture + "|" + v.labelPicture;
  }

  // A picture's file: as it is saved, or beside the show when it was bundled.
  fs::path vinylPicturePath(const std::string& saved) const {
    if (saved.empty()) return {};
    const fs::path path = fs::u8path(saved);
    return path.is_absolute() || currentProjectFile_.empty() ? path : currentProjectFile_.parent_path() / path;
  }

  static deckboy::vinyl::Picture readVinylPicture(const std::string& path, int side) {
    deckboy::vinyl::Picture p;
#if DECKBOY_INPROC_DECODE
    if (!path.empty() && !deckboy::libav::decodeImageRgba(path, p.width, p.height, p.rgba, 256 * 1024 * 1024, side * 2, side * 2)) {
      p = {};
    }
#else
    (void)path;
    (void)side;
#endif
    return p;
  }

  static deckboy::vinyl::RecordArt recordArtOf(const VinylLook& v) {
    deckboy::vinyl::RecordArt a;
    a.record = deckboy::vinyl::recordStyleFromId(v.record);
    a.label = deckboy::vinyl::labelStyleFromId(v.label);
    a.colour = deckboy::vinyl::rgbOf(v.colour);
    a.colour2 = deckboy::vinyl::rgbOf(v.colour2);
    a.labelColour = deckboy::vinyl::rgbOf(v.paper);
    a.labelInk = deckboy::vinyl::rgbOf(v.ink);
    return a;
  }

  SDL_Texture* textureOf(const deckboy::vinyl::Picture& p) {
    if (p.empty()) return nullptr;
    SDL_Texture* tex = SDL_CreateTexture(controlRenderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, p.width, p.height);
    if (!tex) return nullptr;
    SDL_UpdateTexture(tex, nullptr, p.rgba.data(), p.width * 4);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
    return tex;
  }

  // Baked on another thread for the size it is shown at; the old picture
  // stays up until the new one is there.
  void serviceTurntableArt(Turntable& t, const VinylLook& look, int diameter) {
    if (futureReady(t.baking)) {
      const std::shared_ptr<TurntableArt> art = t.baking.get();
      SDL_Texture* label = t.label;
      t.label = nullptr;
      const std::string labelKey = t.labelKey;
      dropTurntableTextures(t);
      t.label = label;
      t.labelKey = labelKey;
      t.record = textureOf(art->record);
      t.platter = textureOf(art->platter);
      t.sheen = textureOf(art->sheen);
      if (t.sheen) SDL_SetTextureBlendMode(t.sheen, SDL_BLENDMODE_ADD);
      t.arm = textureOf(art->arm);
      t.shadow = textureOf(art->shadow);
      t.artKey = t.bakingKey;
    }
    // In steps, so dragging a divider does not bake at every pixel.
    const int step = std::max(16, uiScaled(24));
    const int size = std::clamp((diameter + step - 1) / step * step, 64, 1400);
    const std::uint32_t mat = (static_cast<std::uint32_t>(pal.deep.r) << 16) | (static_cast<std::uint32_t>(pal.deep.g) << 8) | pal.deep.b;
    const std::uint32_t accent = (static_cast<std::uint32_t>(pal.light.r) << 16) | (static_cast<std::uint32_t>(pal.light.g) << 8) | pal.light.b;
    const std::string want = vinylLookKey(look) + "|" + std::to_string(size) + "|" + std::to_string(mat) + "|" + std::to_string(accent);
    if (want == t.artKey || t.baking.valid()) return;
    t.bakingKey = want;
    VinylLook found = look;
    found.picture = utf8OfPath(vinylPicturePath(look.picture));
    found.labelPicture = utf8OfPath(vinylPicturePath(look.labelPicture));
    t.baking = std::async(std::launch::async, [look = std::move(found), size, mat, accent]() {
      auto art = std::make_shared<TurntableArt>();
      const int recordSize = std::max(32, static_cast<int>(std::lround(size * kTurntableRecord)));
      deckboy::vinyl::RecordArt a = recordArtOf(look);
      if (a.record == deckboy::vinyl::RecordStyle::Picture) a.picture = readVinylPicture(look.picture, recordSize);
      if (a.label == deckboy::vinyl::LabelStyle::Picture) a.labelPicture = readVinylPicture(look.labelPicture, recordSize / 3);
      art->record = deckboy::vinyl::bakeRecord(recordSize, a);
      art->platter = deckboy::vinyl::bakePlatter(size, deckboy::vinyl::rgbOf(mat));
      art->sheen = deckboy::vinyl::bakeSheen(recordSize);
      const int armHeight = std::max(32, static_cast<int>(size * 0.5f * kTurntableArm));
      art->arm = deckboy::vinyl::bakeArm(armHeight, deckboy::vinyl::rgbOf(accent), false);
      art->shadow = deckboy::vinyl::bakeArm(armHeight, {}, true);
      return art;
    });
  }

  // The words on a NAME label, in their own texture, so a new clip does not
  // bake a new record: the clip, and which deck this is.
  void serviceTurntableLabel(Turntable& t, const VinylLook& look, const std::string& name, const std::string& deckName, int side) {
    const bool wanted = look.label == "name" && side >= 32 && !name.empty();
    const std::string key = wanted ? name + "|" + deckName + "|" + std::to_string(side) + "|" + std::to_string(look.ink) : std::string();
    if (key == t.labelKey) return;
    t.labelKey = key;
    if (t.label) SDL_DestroyTexture(t.label);
    t.label = nullptr;
    if (!wanted) return;
    t.label = SDL_CreateTexture(controlRenderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, side, side);
    if (!t.label) return;
    SDL_Texture* before = SDL_GetRenderTarget(controlRenderer_);
    SDL_SetRenderTarget(controlRenderer_, t.label);
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(controlRenderer_, 0, 0, 0, 0);
    SDL_RenderClear(controlRenderer_);
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    const SDL_Color ink {static_cast<Uint8>(look.ink >> 16), static_cast<Uint8>(look.ink >> 8), static_cast<Uint8>(look.ink), 255};
    TTF_Font* font = fontBase_;
    const int line = textLineHeight(font), smallLine = textLineHeight(fontSmall_);
    const int w = side * 74 / 100, x = (side - w) / 2;
    const int above = side * 40 / 100;   // the spindle's hole stays clear
    if (line + 2 <= above - side / 9) {
      drawCenteredTextSafe(controlRenderer_, font, SDL_Rect {x, above - line, w, line}, ellipsizeToPixelWidth(font, name, w), ink);
    } else {
      drawCenteredTextSafe(controlRenderer_, fontSmall_, SDL_Rect {x, above - smallLine, w, smallLine}, ellipsizeToPixelWidth(fontSmall_, name, w), ink);
    }
    if (smallLine * 3 <= side) {
      const int narrow = side * 72 / 100;
      if (measuredTextWidth(fontSmall_, deckName) <= narrow) {   // whole, or not at all
        drawCenteredTextSafe(controlRenderer_, fontSmall_, SDL_Rect {(side - narrow) / 2, side * 60 / 100, narrow, smallLine}, deckName, ink);
      }
    }
    SDL_SetRenderTarget(controlRenderer_, before);
    SDL_SetTextureBlendMode(t.label, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    SDL_SetTextureScaleMode(t.label, SDL_SCALEMODE_LINEAR);
  }

  // The clip's own picture, live, pressed into the record and turning with it.
  void drawClipOnRecord(int deckIndex, SDL_FPoint c, float radius, double turns) {
    if (deckIndex >= static_cast<int>(deckPreviewTex_.size())) return;
    const DeckPreviewTex& p = deckPreviewTex_[static_cast<std::size_t>(deckIndex)];
    if (!p.tex || p.w <= 0 || p.h <= 0) return;
    constexpr int kSides = 96;
    const float inner = radius * deckboy::vinyl::kLabelRadius, outer = radius * deckboy::vinyl::kGroovesOuter;
    const float aspect = static_cast<float>(p.w) / static_cast<float>(p.h);
    const float ku = aspect > 1.0f ? 0.5f / aspect : 0.5f, kv = aspect > 1.0f ? 0.5f : 0.5f * aspect;
    std::array<SDL_Vertex, (kSides + 1) * 2> v {};
    std::array<int, kSides * 6> index {};
    for (int i = 0; i <= kSides; ++i) {
      const double a = 2.0 * deckboy::vinyl::kPi * i / kSides;
      const double at = a + turns * 2.0 * deckboy::vinyl::kPi;
      for (int ring = 0; ring < 2; ++ring) {
        const float r = ring == 0 ? inner : outer;
        SDL_Vertex& vert = v[static_cast<std::size_t>(i * 2 + ring)];
        vert.position = {c.x + static_cast<float>(std::cos(at)) * r, c.y + static_cast<float>(std::sin(at)) * r};
        vert.color = {1.0f, 1.0f, 1.0f, 0.94f};
        vert.tex_coord = {0.5f + static_cast<float>(std::cos(a)) * r / radius * ku, 0.5f + static_cast<float>(std::sin(a)) * r / radius * kv};
      }
      if (i < kSides) {
        const int b = i * 2;
        const int quad[6] = {b, b + 1, b + 2, b + 2, b + 1, b + 3};
        std::copy(quad, quad + 6, index.begin() + i * 6);
      }
    }
    SDL_BlendMode was = SDL_BLENDMODE_NONE;
    SDL_GetTextureBlendMode(p.tex, &was);
    SDL_SetTextureBlendMode(p.tex, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(controlRenderer_, p.tex, v.data(), static_cast<int>(v.size()), index.data(), static_cast<int>(index.size()));
    SDL_SetTextureBlendMode(p.tex, was);
  }

  static constexpr float kTurntableArm = 1.62f;                       // the arm's length, of the platter's radius
  static constexpr float kTurntablePivotX = 0.945f, kTurntablePivotY = -0.80f;   // its pivot, the same way

  // The turntable in `area`, as big as fits with its arm.
  void drawTurntable(int deckIndex, const SDL_Rect& area) {
    Turntable* t = turntableOf(deckIndex);
    if (!t) return;
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    const MediaEngine* engine = mediaEngineForDeck(deckIndex);
    drawUIPanel(area, pal.shellInner, pal.deep, pal.mid);
    const float pad = static_cast<float>(uiScaled(8));
    // The arm's pivot stands outside the platter on the right, its weight above.
    const float radius = std::max(0.0f, std::min(area.w - pad * 2, area.h - pad * 2) / 2.10f);
    if (radius < 24.0f) return;
    const SDL_FPoint c {area.x + (area.w - radius * 0.10f) * 0.5f, area.y + (area.h + radius * 0.10f) * 0.5f};
    t->centre = c;
    t->radius = radius;
    t->shown = true;
    serviceTurntableArt(*t, deck.vinyl, static_cast<int>(radius * 2.0f));
    const Cue* cue = activeCuePtr(deckIndex);
    const float recordR = radius * kTurntableRecord;
    serviceTurntableLabel(*t, deck.vinyl, cue ? cue->name : std::string(), deck.name,
                          static_cast<int>(recordR * 2.0f * deckboy::vinyl::kLabelRadius));

    // The same place in the clip is always the same way up, as on a record;
    // a loop carries on turning where it goes round.
    double in = 0.0, out = 0.0, place = 0.0;
    if (engine && cue) {
      engine->vinylRange(in, out);
      place = engine->position();
      const double length = out - in;
      if (length > 0.0 && std::abs(place - t->seenAt) > length * 0.5 && engine->vinylLoops()) {
        t->turned += (place < t->seenAt ? length : -length) / deckboy::vinyl::kSecondsPerTurn;
      }
      t->seenAt = place;
    }
    const double turns = std::fmod(place / deckboy::vinyl::kSecondsPerTurn + t->turned, 1.0);
    auto turned = [&](SDL_Texture* tex, float r, double by) {
      if (!tex) return;
      const SDL_FRect at {c.x - r, c.y - r, r * 2.0f, r * 2.0f};
      SDL_RenderTextureRotated(controlRenderer_, tex, nullptr, &at, by * 360.0, nullptr, SDL_FLIP_NONE);
    };
    turned(t->platter, radius, turns);
    if (cue) {
      turned(t->record, recordR, turns);
      if (deck.vinyl.record == "video") drawClipOnRecord(deckIndex, c, recordR, turns);
      turned(t->label, recordR * deckboy::vinyl::kLabelRadius, turns);
      turned(t->sheen, recordR, 0.0);
    }

    // The arm: on the record at the place the clip has got to, off it with none.
    if (t->arm && t->shadow) {
      float aw = 0.0f, ah = 0.0f;
      SDL_GetTextureSize(t->arm, &aw, &ah);
      const float height = radius * kTurntableArm, width = height * aw / std::max(1.0f, ah);
      const SDL_FPoint pivot {c.x + radius * kTurntablePivotX, c.y + radius * kTurntablePivotY};
      const double nx = (deckboy::vinyl::kArmNeedleX - deckboy::vinyl::kArmPivotX) * width;
      const double ny = (deckboy::vinyl::kArmNeedleY - deckboy::vinyl::kArmPivotY) * height;
      const double reach = std::hypot(c.x - pivot.x, c.y - pivot.y);
      const double share = cue && out > in ? std::clamp(place / (out - in), 0.0, 1.0) : 0.0;
      const double needle = cue ? recordR * (deckboy::vinyl::kGroovesOuter - 0.01 -
                                             (deckboy::vinyl::kGroovesOuter - deckboy::vinyl::kGroovesInner - 0.03) * share)
                                : radius * 1.10;
      // From straight down, clockwise: to the spindle, back out to the needle,
      // and what the needle's own place in the picture already leans.
      const double toSpindle = std::atan2(-(c.x - pivot.x), c.y - pivot.y);
      const double lean = std::atan2(-nx, ny);
      const double angle = toSpindle - deckboy::vinyl::armAngle(needle, reach, std::hypot(nx, ny)) * 2.0 * deckboy::vinyl::kPi - lean;
      const SDL_FPoint about {width * deckboy::vinyl::kArmPivotX, height * deckboy::vinyl::kArmPivotY};
      const SDL_FRect at {pivot.x - about.x, pivot.y - about.y, width, height};
      const float drop = radius * 0.022f;
      const SDL_FRect under {at.x + drop, at.y + drop * 1.5f, width, height};
      SDL_RenderTextureRotated(controlRenderer_, t->shadow, nullptr, &under, angle * 180.0 / deckboy::vinyl::kPi, &about, SDL_FLIP_NONE);
      SDL_RenderTextureRotated(controlRenderer_, t->arm, nullptr, &at, angle * 180.0 / deckboy::vinyl::kPi, &about, SDL_FLIP_NONE);
    }

    // What it is waiting for, over the foot of the platter.
    const std::string says = cue ? turntableSays(deckIndex) : std::string();
    if (!says.empty()) {
      // On two lines where one is too short: this is why the record won't turn.
      const std::string all = shownText(says);
      const int most = area.w - uiScaled(24);
      const std::vector<std::string> lines = onTwoLines(fontSmall_, all, most);
      int w = 0;
      for (const auto& l : lines) w = std::max(w, std::min(most, measuredWidthIn(fontSmall_, l)) + uiScaled(16));
      const int lineH = textLineHeight(fontSmall_), h = lineH * static_cast<int>(lines.size()) + uiScaled(6);
      const SDL_Rect plate {static_cast<int>(c.x) - w / 2, area.y + area.h - h - uiScaled(6), w, h};
      drawUIPanel(plate, pal.tile, pal.deep, pal.mid);
      for (std::size_t i = 0; i < lines.size(); ++i) {
        drawCenteredTextSafe(controlRenderer_, fontSmall_,
                             SDL_Rect {plate.x, plate.y + uiScaled(3) + lineH * static_cast<int>(i), plate.w, lineH},
                             lines[i], paletteInkOnFill(pal.tile), false);
      }
    }
  }

  // ── the panel beside it ───────────────────────────────────────────────────

  enum TurntableButton {
    kTurntableToggle, kTurntableLook, kTurntableRecordPrev, kTurntableRecordNext, kTurntableLabelPrev, kTurntableLabelNext,
    kTurntablePickRecord, kTurntablePickLabel, kTurntableColour, kTurntableColour2, kTurntablePaper, kTurntableInk,
    kTurntableNeedle, kTurntableInput, kTurntableChannels, kTurntableSetUp, kTurntableInternal, kTurntableFollow,
    kTurntablePressing = 100
  };

  Uint32* turntableColour(int deckIndex, int which) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return nullptr;
    VinylLook& v = project_.decks[static_cast<std::size_t>(deckIndex)].vinyl;
    return which == 0 ? &v.colour : which == 1 ? &v.colour2 : which == 2 ? &v.paper : which == 3 ? &v.ink : nullptr;
  }

  // Does this record or label show that colour at all?
  static bool vinylShowsColour(const VinylLook& v, int which) {
    using deckboy::vinyl::LabelStyle;
    using deckboy::vinyl::RecordStyle;
    const auto record = deckboy::vinyl::recordStyleFromId(v.record);
    const auto label = deckboy::vinyl::labelStyleFromId(v.label);
    const bool two = record == RecordStyle::Marble || record == RecordStyle::Splatter || record == RecordStyle::Split || record == RecordStyle::Smoke;
    if (which == 0) return two || record == RecordStyle::Colour;
    if (which == 1) return two || label == LabelStyle::Target;
    return label != LabelStyle::Picture;
  }

  void setTurntable(int deckIndex, bool on) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    if (deck.turntable == on) return;
    pushUndoSnapshot();
    deck.turntable = on;
    markProjectDirty();
  }

  template <typename Change>
  void changeVinyl(int deckIndex, Change change) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    pushUndoSnapshot();
    change(project_.decks[static_cast<std::size_t>(deckIndex)].vinyl);
    markProjectDirty();
  }

  static void applyPressing(VinylLook& v, const deckboy::vinyl::Pressing& p) {
    v.record = std::string(p.record);
    v.label = std::string(p.label);
    v.colour = p.colour;
    v.colour2 = p.colour2;
    v.paper = p.paper;
    v.ink = p.ink;
  }

  template <typename Styles>
  static std::string stepStyle(const Styles& styles, const std::string& now, int step) {
    int at = 0;
    for (std::size_t i = 0; i < styles.size(); ++i) if (styles[i].id == now) at = static_cast<int>(i);
    const int n = static_cast<int>(styles.size());
    return std::string(styles[static_cast<std::size_t>((at + step + n) % n)].id);
  }

  void pickVinylPicture(int deckIndex, bool forLabel) {
    static const std::vector<SDL_DialogFileFilter> kFilters {
      {"Pictures", "png;jpg;jpeg;bmp;gif;webp;tif;tiff"},
      {"All files", "*"},
    };
    const std::uint64_t key = project_.decks[static_cast<std::size_t>(deckIndex)].runtimeKey;
    showOpenFileDialog(kFilters, /*allowMany=*/false, [this, key, forLabel](std::vector<std::string> chosen) {
      if (chosen.empty() || chosen.front().empty()) return;
      for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
        if (project_.decks[static_cast<std::size_t>(d)].runtimeKey == key) setVinylPicture(d, forLabel, chosen.front());
      }
    });
  }

  void setVinylPicture(int deckIndex, bool forLabel, const std::string& path) {
    changeVinyl(deckIndex, [&](VinylLook& v) {
      (forLabel ? v.labelPicture : v.picture) = path;
      (forLabel ? v.label : v.record) = "picture";
    });
  }

  void turntableButton(int deckIndex, int button) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    if (button >= kTurntablePressing) {
      const auto i = static_cast<std::size_t>(button - kTurntablePressing);
      if (i < deckboy::vinyl::kPressings.size()) {
        changeVinyl(deckIndex, [&](VinylLook& v) { applyPressing(v, deckboy::vinyl::kPressings[i]); });
      }
      return;
    }
    switch (button) {
      case kTurntableToggle: setTurntable(deckIndex, !project_.decks[static_cast<std::size_t>(deckIndex)].turntable); break;
      case kTurntableLook: case kTurntableNeedle:
        if (Turntable* t = turntableOf(deckIndex)) {
          const bool look = button == kTurntableLook;
          t->lookOpen = look && !t->lookOpen;
          t->needleOpen = !look && !t->needleOpen;
        }
        closeColourPicker();
        break;
      case kTurntableInput: case kTurntableChannels: case kTurntableSetUp: case kTurntableInternal: case kTurntableFollow:
        needleButton(deckIndex, button);
        break;
      case kTurntableRecordPrev: case kTurntableRecordNext:
        changeVinyl(deckIndex, [&](VinylLook& v) { v.record = stepStyle(deckboy::vinyl::kRecordStyles, v.record, button == kTurntableRecordNext ? 1 : -1); });
        break;
      case kTurntableLabelPrev: case kTurntableLabelNext:
        changeVinyl(deckIndex, [&](VinylLook& v) { v.label = stepStyle(deckboy::vinyl::kLabelStyles, v.label, button == kTurntableLabelNext ? 1 : -1); });
        break;
      case kTurntablePickRecord: pickVinylPicture(deckIndex, false); break;
      case kTurntablePickLabel: pickVinylPicture(deckIndex, true); break;
      case kTurntableColour: case kTurntableColour2: case kTurntablePaper: case kTurntableInk:
        openVinylColourPicker(deckIndex, button - kTurntableColour);
        break;
      default: break;
    }
  }

  // The colour picker's target when it edits a record.
  Uint32* vinylColourTarget() {
    if (!colourPicker_.open || colourPicker_.vinylColour < 0) return nullptr;
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      if (project_.decks[static_cast<std::size_t>(d)].runtimeKey == colourPicker_.vinylDeck) return turntableColour(d, colourPicker_.vinylColour);
    }
    return nullptr;
  }

  void openVinylColourPicker(int deckIndex, int which) {
    const std::uint64_t key = project_.decks[static_cast<std::size_t>(deckIndex)].runtimeKey;
    const bool same = colourPicker_.open && colourPicker_.vinylColour == which && colourPicker_.vinylDeck == key;
    const SDL_Rect anchor = turntableChip_;
    closeColourPicker();
    if (same) return;
    colourPicker_.open = true;
    colourPicker_.vinylColour = which;
    colourPicker_.vinylDeck = key;
    colourPicker_.whole = true;
    colourPicker_.anchor = anchor;
    std::error_code madeEc;
    dbfs::create_directories(colourLibraryFolder(), madeEc);
    colourLibraries_ = deckboy::colours::loadColourLibraries(colourLibraryFolder());
  }
  SDL_Rect turntableChip_ {};   // the chip last pressed

  // The ready-made records, small: ten little discs, made once.
  void drawPressings(int deckIndex, const SDL_Rect& area) {
    const int n = static_cast<int>(deckboy::vinyl::kPressings.size());
    const int gap = uiScaled(6);
    int cols = n, size = 0;
    for (int c = 1; c <= n; ++c) {   // as big as they fit
      const int rows = (n + c - 1) / c;
      const int s = std::min((area.w - gap * (c - 1)) / c, (area.h - gap * (rows - 1)) / rows);
      if (s > size) { size = s; cols = c; }
    }
    size = std::min(size, uiScaled(56));
    if (size < uiScaled(14)) return;
    if (pressingTextureSize_ != size) {
      pressingTextureSize_ = size;
      for (std::size_t i = 0; i < pressingTextures_.size(); ++i) {
        if (pressingTextures_[i]) SDL_DestroyTexture(pressingTextures_[i]);
        VinylLook v;
        applyPressing(v, deckboy::vinyl::kPressings[i]);
        pressingTextures_[i] = textureOf(deckboy::vinyl::bakeRecord(size, recordArtOf(v)));
      }
    }
    for (int i = 0; i < n; ++i) {
      const SDL_Rect r {area.x + (i % cols) * (size + gap), area.y + (i / cols) * (size + gap), size, size};
      if (SDL_Texture* tex = pressingTextures_[static_cast<std::size_t>(i)]) {
        const SDL_FRect at {static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(size), static_cast<float>(size)};
        SDL_RenderTexture(controlRenderer_, tex, nullptr, &at);
      }
      layoutHit(r, LayoutHitKind::Turntable, deckIndex, kTurntablePressing + i);
    }
  }

  // Beside the platter: the clip's picture the right way up, or its look.
  void drawTurntableSide(int deckIndex, const SDL_Rect& side) {
    Turntable* t = turntableOf(deckIndex);
    if (!t || side.w < uiScaled(60)) return;
    const VinylLook& look = project_.decks[static_cast<std::size_t>(deckIndex)].vinyl;
    const int gap = uiScaled(6);
    const int rowH = std::max(uiScaled(26), textLineHeight(fontSmall_) + uiScaled(10));
    const int labelH = textLineHeight(fontSmall_) + uiScaled(2);
    // the foot: the look, and back to the plain picture
    // On two rows where one is too short for the three words.
    const int footGap = uiScaled(3);
    const bool twoRows = musicLabelW("LOOK") + musicLabelW("NEEDLE") + musicLabelW("PICTURE") + footGap * 2 > side.w;
    const SDL_Rect foot {side.x, side.y + side.h - rowH * (twoRows ? 2 : 1) - (twoRows ? footGap : 0), side.w, rowH};
    const auto footAt = twoRows ? musicRow(foot, {"LOOK", "NEEDLE"}, footGap) : musicRow(foot, {"LOOK", "NEEDLE", "PICTURE"}, footGap);
    const SDL_Rect lookBtn = footAt[0], needleBtn = footAt[1];
    const SDL_Rect offBtn = twoRows ? SDL_Rect {foot.x, foot.y + rowH + footGap, foot.w, rowH} : footAt[2];
    drawLayoutButton(lookBtn, "LOOK", "", paletteToggleFill(t->lookOpen), pal.deep, fontSmall_);
    drawLayoutButton(needleBtn, "NEEDLE", "", paletteToggleFill(t->needleOpen), pal.deep, fontSmall_);
    layoutHit(needleBtn, LayoutHitKind::Turntable, deckIndex, kTurntableNeedle);
    drawLayoutButton(offBtn, "PICTURE", "", pal.tile, pal.deep, fontSmall_);
    layoutHit(lookBtn, LayoutHitKind::Turntable, deckIndex, kTurntableLook);
    layoutHit(offBtn, LayoutHitKind::Turntable, deckIndex, kTurntableToggle);
    SDL_Rect room {side.x, side.y, side.w, std::max(0, foot.y - side.y - gap)};
    if (t->needleOpen) {
      drawNeedlePanel(deckIndex, room);
      return;
    }
    if (!t->lookOpen) {
      const int h = std::min(room.h, room.w * 9 / 16 + uiScaled(6));
      MultiviewTile feed;
      feed.source = "deck:" + std::to_string(deckIndex);
      if (h > uiScaled(24)) drawMonitorTile(SDL_Rect {room.x, room.y, room.w, h}, feed, deckIndex, false, 0, 0);
      return;
    }
    int y = room.y;
    auto styleRow = [&](const char* title, const std::string& now, int prev, int next) {
      if (y + labelH + rowH > room.y + room.h) return;
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {room.x, y, room.w, labelH}, title, pal.fgSoft);
      y += labelH;
      const SDL_Rect back {room.x, y, rowH, rowH}, on {room.x + room.w - rowH, y, rowH, rowH};
      const SDL_Rect mid {back.x + rowH + gap, y, std::max(0, room.w - rowH * 2 - gap * 2), rowH};
      drawLayoutButton(back, "<", "", pal.tile, pal.deep, fontSmall_);
      drawLayoutButton(on, ">", "", pal.tile, pal.deep, fontSmall_);
      drawUIPanel(mid, pal.shellInner, pal.deep, pal.mid);
      drawCenteredTextSafe(controlRenderer_, layoutFitFont(fontSmall_, now, mid.w - uiScaled(8)), mid, now, pal.fg);
      layoutHit(back, LayoutHitKind::Turntable, deckIndex, prev);
      layoutHit(on, LayoutHitKind::Turntable, deckIndex, next);
      y += rowH + gap;
    };
    // The colours this style shows, or the button that picks its picture.
    auto colourRow = [&](int first, bool picture, int pick) {
      if (y + rowH > room.y + room.h) return;
      if (picture) {
        const SDL_Rect r {room.x, y, room.w, rowH};
        drawLayoutButton(r, "CHOOSE", "", pal.tile, pal.deep, fontSmall_);
        layoutHit(r, LayoutHitKind::Turntable, deckIndex, pick);
        y += rowH + gap;
        return;
      }
      int shown = 0;
      for (int k = 0; k < 2; ++k) shown += vinylShowsColour(look, first + k) ? 1 : 0;
      if (shown == 0) return;
      const int w = (room.w - gap * (shown - 1)) / shown;
      int x = room.x;
      for (int k = 0; k < 2; ++k) {
        if (!vinylShowsColour(look, first + k)) continue;
        const Uint32 rgb = *turntableColour(deckIndex, first + k);
        const SDL_Rect chip {x, y, w, rowH};
        drawUIPanel(chip, SDL_Color {static_cast<Uint8>(rgb >> 16), static_cast<Uint8>(rgb >> 8), static_cast<Uint8>(rgb), 255}, pal.deep, pal.mid);
        layoutHit(chip, LayoutHitKind::Turntable, deckIndex, kTurntableColour + first + k);
        x += w + gap;
      }
      y += rowH + gap;
    };
    std::string recordName, labelName;
    for (const auto& s : deckboy::vinyl::kRecordStyles) if (s.id == look.record) recordName = std::string(s.label);
    for (const auto& s : deckboy::vinyl::kLabelStyles) if (s.id == look.label) labelName = std::string(s.label);
    styleRow("VINYL", recordName, kTurntableRecordPrev, kTurntableRecordNext);
    colourRow(0, look.record == "picture", kTurntablePickRecord);
    styleRow("LABEL", labelName, kTurntableLabelPrev, kTurntableLabelNext);
    colourRow(2, look.label == "picture", kTurntablePickLabel);
    // Below the fullest the rows above can be, so they stay put as looks change.
    const int full = room.y + 2 * (labelH + (rowH + gap) * 2);
    if (room.y + room.h - full >= uiScaled(20)) y = full;
    if (room.y + room.h - y > uiScaled(14)) drawPressings(deckIndex, SDL_Rect {room.x, y, room.w, room.y + room.h - y});
  }

  // A deck's panel in the Clip Grid, where its picture was.
  void drawTurntablePanel(int deckIndex, const SDL_Rect& area) {
    const int gap = uiScaled(10);
    const int sideW = std::clamp(area.w - area.h - gap, uiScaled(120), std::max(uiScaled(120), area.w / 2));
    const bool beside = area.w - sideW - gap >= area.h * 2 / 3;
    if (beside) {
      const SDL_Rect table {area.x, area.y, area.w - sideW - gap, area.h};
      drawTurntable(deckIndex, table);
      drawTurntableSide(deckIndex, SDL_Rect {table.x + table.w + gap, area.y, sideW, area.h});
      return;
    }
    // Taller than wide: the same things under the platter, their buttons
    // alone until one is open.
    const Turntable* t = turntableOf(deckIndex);
    const int rowH = std::max(uiScaled(26), textLineHeight(fontSmall_) + uiScaled(10));
    const bool open = t && (t->lookOpen || t->needleOpen);
    const int underH = open ? std::min(std::clamp(area.h * 42 / 100, uiScaled(220), uiScaled(320)), area.h * 6 / 10) : rowH;
    drawTurntable(deckIndex, SDL_Rect {area.x, area.y, area.w, std::max(0, area.h - underH - gap)});
    drawTurntableSide(deckIndex, SDL_Rect {area.x, area.y + area.h - underH, area.w, underH});
  }

  // ── the wire ──────────────────────────────────────────────────────────────
  //
  // TURNTABLE [A|B|<n>] ON|OFF|STATUS | HOLD | RELEASE | JOG <steps> [steps a
  // turn] | MOVE <seconds> | NUDGE <turns> | PRESSING <name> | RECORD <style> |
  // LABEL <style> | COLOUR <1-4> <rrggbb> | PICTURE <file> | LABELPICTURE <file>
  // on the focused playlist unless one is named. A jog wheel's row in the MIDI
  // map runs JOG with the wheel's own steps; its touch runs HOLD and RELEASE.
  void handleTurntableCommand(const std::vector<std::string>& parts) {
    std::size_t at = 1;
    int d = project_.focusedDeckIndex;
    const int count = static_cast<int>(project_.decks.size());
    if (parts.size() > 1) {
      const std::string who = toUpper(parts[1]);
      if (who == "A" || who == "B") {
        d = project_.vjModeEnabled ? (who == "A" ? project_.vjDeckA : project_.vjDeckB) : (who == "A" ? 0 : 1);
        ++at;
      } else if (!who.empty() && who.find_first_not_of("0123456789") == std::string::npos) {
        d = std::atoi(who.c_str()) - 1;
        ++at;
      }
    }
    if (d < 0 || d >= count) {
      failRemoteCommand("TURNTABLE: no such playlist");
      return;
    }
    const std::string verb = parts.size() > at ? toUpper(parts[at]) : std::string("STATUS");
    const std::string arg = parts.size() > at + 1 ? joinParts(parts, at + 1) : std::string();
    Deck& deck = project_.decks[static_cast<std::size_t>(d)];
    MediaEngine* engine = mediaEngineForDeck(d);
    auto number = [&](std::size_t i, double fallback) {
      if (parts.size() <= i) return fallback;
      char* end = nullptr;
      const double v = deckboy::core::utils::finiteStrtod(parts[i].c_str(), &end);
      return end != parts[i].c_str() ? v : std::numeric_limits<double>::quiet_NaN();
    };
    auto needOn = [&]() {
      if (deck.turntable && turntableOf(d) && engine) return true;
      failRemoteCommand("TURNTABLE: playlist " + std::to_string(d + 1) + " is not a turntable; TURNTABLE ON first");
      return false;
    };
    if (verb == "NEEDLE") {
      handleNeedleCommand(d, parts, at + 1);
      return;
    }
    if (verb == "ON" || verb == "OFF" || verb == "TOGGLE") {
      setTurntable(d, verb == "TOGGLE" ? !deck.turntable : verb == "ON");
    } else if (verb == "HOLD") {
      if (!needOn()) return;
      if (!holdTurntable(d)) {
        const std::string why = turntableSays(d);
        failRemoteCommand("TURNTABLE: " + (why.empty() ? std::string("the deck is dark; play it first") : why));
        return;
      }
      turntableOf(d)->wire = true;
    } else if (verb == "RELEASE") {
      if (!needOn()) return;
      letGoOfTurntable(d);
    } else if (verb == "JOG" || verb == "MOVE" || verb == "NUDGE") {
      if (!needOn()) return;
      const double by = number(at + 1, std::numeric_limits<double>::quiet_NaN());
      const double perTurn = verb == "JOG" ? number(at + 2, 720.0) : verb == "MOVE" ? deckboy::vinyl::kSecondsPerTurn : 1.0;
      if (!std::isfinite(by) || !std::isfinite(perTurn) || perTurn <= 0.0 || std::abs(by / perTurn) > 100.0) {
        failRemoteCommand("TURNTABLE " + verb + ": a number");
        return;
      }
      Turntable& t = *turntableOf(d);
      if (verb == "NUDGE" || !t.held) engine->vinylNudge(by / perTurn);   // an untouched wheel bends the speed
      else t.turnedByHand += by / perTurn;
    } else if (verb == "PRESSING") {
      const auto p = std::find_if(deckboy::vinyl::kPressings.begin(), deckboy::vinyl::kPressings.end(),
                                  [&](const deckboy::vinyl::Pressing& x) { return x.id == toLower(arg); });
      if (p == deckboy::vinyl::kPressings.end()) {
        std::string names;
        for (const auto& x : deckboy::vinyl::kPressings) names += (names.empty() ? "" : ", ") + std::string(x.id);
        failRemoteCommand("TURNTABLE PRESSING: " + names);
        return;
      }
      changeVinyl(d, [&](VinylLook& v) { applyPressing(v, *p); });
    } else if (verb == "RECORD" || verb == "LABEL") {
      auto known = [&](const auto& styles) {
        return std::any_of(styles.begin(), styles.end(), [&](const auto& s) { return s.id == toLower(arg); });
      };
      if (verb == "RECORD" ? !known(deckboy::vinyl::kRecordStyles) : !known(deckboy::vinyl::kLabelStyles)) {
        failRemoteCommand(verb == "RECORD" ? "TURNTABLE RECORD: black, colour, marble, splatter, split, smoke, picture or video"
                                           : "TURNTABLE LABEL: name, rings, target or picture");
        return;
      }
      changeVinyl(d, [&](VinylLook& v) { (verb == "RECORD" ? v.record : v.label) = toLower(arg); });
    } else if (verb == "COLOUR" || verb == "COLOR") {
      const int which = parts.size() > at + 1 ? std::atoi(parts[at + 1].c_str()) - 1 : -1;
      const auto rgb = parts.size() > at + 2 ? deckboy::colours::parseHexColour(parts[at + 2]) : std::nullopt;
      Uint32* field = turntableColour(d, which);
      if (!field || !rgb) {
        failRemoteCommand("TURNTABLE COLOUR: 1 vinyl, 2 the second colour, 3 label, 4 ink, then rrggbb");
        return;
      }
      pushUndoSnapshot();
      *field = *rgb & 0xffffff;
      markProjectDirty();
    } else if (verb == "PICTURE" || verb == "LABELPICTURE") {
      // Said now, not found out from a blank record later.
      if (!arg.empty() && !deckboy::pathExists(vinylPicturePath(arg))) {
        failRemoteCommand("TURNTABLE " + verb + ": no such file");
        return;
      }
      setVinylPicture(d, verb == "LABELPICTURE", arg);
    } else if (verb != "STATUS") {
      failRemoteCommand("TURNTABLE: ON, OFF, HOLD, RELEASE, JOG, MOVE, NUDGE, PRESSING, RECORD, LABEL, COLOUR, PICTURE, LABELPICTURE, NEEDLE or STATUS");
      return;
    }
    char text[256];
    const Turntable* t = turntableOf(d);
    const std::string says = deck.turntable ? turntableSays(d) : std::string();
    std::snprintf(text, sizeof text, "playlist=%d turntable=%s ready=%s on_vinyl=%d held=%d speed=%.3f position=%.3f record=%s label=%s",
                  d + 1, deck.turntable ? "on" : "off", t && engine && says.empty() ? "yes" : "no",
                  engine && engine->vinylEngaged() ? 1 : 0, engine && engine->vinylHeld() ? 1 : 0,
                  engine ? engine->vinylSpeed() : 0.0, engine ? engine->position() : 0.0,
                  deck.vinyl.record.c_str(), deck.vinyl.label.c_str());
    remoteCommandDetail_ = text;
    if (!says.empty()) remoteCommandDetail_ += " says=\"" + says + "\"";
    if (engine && deck.turntable) {   // how long a picture took to reach the hand, since last asked
      std::snprintf(text, sizeof text, " slowest_picture_ms=%.1f", engine->vinylSlowestPictureMs());
      remoteCommandDetail_ += text;
    }
  }
