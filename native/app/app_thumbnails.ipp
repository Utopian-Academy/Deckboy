  // ═══════════════════════════════════════════════════════════════════════
  // ROW PICTURES (competitor gap #6, James 2026-11-28: "thumbnails love it")
  // ═══════════════════════════════════════════════════════════════════════
  //
  // The picture at the left of each playlist row. AUTOMATIC by kind:
  //   a video or picture file   its first frame / itself (the ffmpeg still,
  //                             app_project_state.ipp, as before);
  //   a pattern                 itself, drawn small on a worker thread
  //                             (MediaEngine::buildPatternFrame);
  //   a live source             a SNAPSHOT of what it showed while on air,
  //                             taken every few seconds (serviceRowSnapshots);
  //   a sound                   its waveform; anything else its kind's icon.
  // Or the cue's OWN PICTURE (Cue::thumbnailPath): a file, or "this frame",
  // kept in Thumbnails/ beside the show. A desk switch (Settings > APPEARANCE
  // > Row pictures) turns them all off. Nothing here blocks a frame: every
  // picture is made off the main thread or from pixels already in hand, and
  // drawn from the shared cache (selectedThumbnailCache_).

  std::thread patternPictureThread_;
  std::atomic<bool> patternPictureBusy_ {false};
  std::set<std::string> rowPictureFailed_;   // keys a pattern could not draw (under thumbnailMutex_)
  Uint64 snapshotServiceMs_ = 0;
  std::map<std::string, Uint64> snapshotTakenMs_;   // cue id -> when its snapshot was last taken
  // A cue's own picture file, looked at once every two seconds rather than
  // once a row a frame: path -> (its time stamp, 0 = not there; when looked).
  mutable std::map<std::string, std::pair<long long, Uint64>> ownPictureStamp_;

  static constexpr Uint64 kSnapshotEveryMs = 3000;
  // DECKBOY_TEST_SNAPSHOT_MS: a shorter interval for check_row_pictures, which
  // needs 64+ refreshes to reach the old eviction fault (192 s at 3 s each).
  static Uint64 snapshotEveryMs() {
    static const Uint64 every = [] {
      const char* v = std::getenv("DECKBOY_TEST_SNAPSHOT_MS");
      const long ms = v && *v ? std::strtol(v, nullptr, 10) : 0;
      return ms >= 20 ? static_cast<Uint64>(ms) : kSnapshotEveryMs;
    }();
    return every;
  }

  // Where a cue's own picture is kept: Thumbnails/ beside the show, or under
  // the state folder before the show is saved (as Stills/ are).
  fs::path picturesFolder() const {
    const fs::path base = (!currentProjectFile_.empty() && currentProjectFile_.has_parent_path())
      ? currentProjectFile_.parent_path()
      : Paths::stateDir();
    return base / "Thumbnails";
  }

  // The file: stored whole, like a cue's media; relative only in a bundle,
  // where it is beside the show.
  fs::path cueOwnPicturePath(const Cue& cue) const {
    if (cue.thumbnailPath.empty()) return {};
    fs::path p = fs::u8path(cue.thumbnailPath);
    if (p.is_relative()) {
      const fs::path base = (!currentProjectFile_.empty() && currentProjectFile_.has_parent_path())
        ? currentProjectFile_.parent_path()
        : Paths::stateDir();
      p = base / p;
    }
    return p;
  }

  // Its time stamp when the file is there (so a changed file is a new
  // picture), 0 when it is not.
  long long cueOwnPictureStamp(const Cue& cue) const {
    if (cue.thumbnailPath.empty()) return 0;
    const Uint64 now = SDL_GetTicks();
    auto& seen = ownPictureStamp_[cue.thumbnailPath];
    if (seen.second != 0 && now - seen.second < 2000) return seen.first;
    std::error_code ec;
    const fs::path p = cueOwnPicturePath(cue);
    long long stamp = 0;
    if (fs::is_regular_file(p, ec)) {
      const auto t = fs::last_write_time(p, ec);
      stamp = ec ? 1 : static_cast<long long>(t.time_since_epoch().count() & 0x7fffffffffffLL) | 1;
    }
    seen = {stamp, now};
    return stamp;
  }

  // The cue's own picture, as a picture cue the ffmpeg still can decode; its
  // id carries the time stamp, so a replaced file is decoded again.
  Cue ownPictureCue(const Cue& cue) const {
    Cue picture;
    picture.kind = CueKind::Image;
    picture.path = utf8OfPath(cueOwnPicturePath(cue));
    picture.id = "own:" + cue.id + ":" + std::to_string(cueOwnPictureStamp(cue));
    return picture;
  }

  static bool cueTakesSnapshot(const Cue& c) {
    return isSourceCueKind(c.kind) || c.kind == CueKind::NdiSource || c.kind == CueKind::SrtStream ||
           c.kind == CueKind::DeckLinkSource || c.kind == CueKind::Browser || c.kind == CueKind::VideoSynth;
  }

  // What a row's picture is: "own", "file", "pattern", "snapshot",
  // "waveform" or "icon" (STATUS and the check read it).
  std::string rowPictureSource(const Cue& cue) const {
    if (cueOwnPictureStamp(cue) != 0) return "own";
    if (cueUsesFilesystemMedia(cue) && (cue.kind == CueKind::Video || cue.kind == CueKind::Image)) return "file";
    if (cue.kind == CueKind::Pattern) return "pattern";
    if (cueTakesSnapshot(cue)) return "snapshot";
    if (cue.kind == CueKind::Audio && cueUsesFilesystemMedia(cue)) return "waveform";
    return "icon";
  }

  // The cache key of the picture a row shows, or "" for the waveform or
  // icon (a snapshot not taken yet, or a pattern that could not draw, too).
  std::string rowPictureKey(const Cue& cue) {
    const std::string source = rowPictureSource(cue);
    std::string key;
    if (source == "own") key = cueVisualCacheKey(ownPictureCue(cue));
    else if (source == "file") key = cueVisualCacheKey(cue);
    else if (source == "pattern") key = "pattern|" + cueVisualCacheKey(cue);
    else if (source == "snapshot") key = "snapshot|" + cue.id;
    else return {};
    // A snapshot is there once taken: in the cache, or already a row
    // texture (the cache keeps 24 pictures; the rows keep 64 textures).
    if (source == "snapshot" && rowThumbTex_.count(key)) return key;
    std::lock_guard<std::mutex> lk(thumbnailMutex_);
    if (rowPictureFailed_.count(key)) return {};
    if (source == "snapshot" && selectedThumbnailCache_.find(key) == selectedThumbnailCache_.end()) return {};
    return key;
  }

  bool rowPictureReady(const std::string& key) {
    if (rowThumbTex_.count(key)) return true;
    std::lock_guard<std::mutex> lk(thumbnailMutex_);
    auto it = selectedThumbnailCache_.find(key);
    return it != selectedThumbnailCache_.end() && !it->second.pixels.empty();
  }

  // Into the shared cache, as the ffmpeg still goes (any thread).
  void storeRowPicture(const std::string& key, DecodedFrame frame) {
    std::lock_guard<std::mutex> lk(thumbnailMutex_);
    selectedThumbnailCache_[key] = std::move(frame);
    selectedThumbnailCacheOrder_.erase(
      std::remove(selectedThumbnailCacheOrder_.begin(), selectedThumbnailCacheOrder_.end(), key),
      selectedThumbnailCacheOrder_.end());
    selectedThumbnailCacheOrder_.push_back(key);
    while (selectedThumbnailCacheOrder_.size() > kThumbnailCacheLimit) {
      const std::string stale = selectedThumbnailCacheOrder_.front();
      selectedThumbnailCacheOrder_.pop_front();
      selectedThumbnailCache_.erase(stale);
    }
  }

  // A row texture made from an older picture under the same key goes, so the
  // next draw uploads the new one (main thread only, like rowThumbTex_).
  void dropRowPictureTexture(const std::string& key) {
    auto it = rowThumbTex_.find(key);
    if (it == rowThumbTex_.end()) return;
    if (it->second) SDL_DestroyTexture(it->second);
    rowThumbTex_.erase(it);
    // Out of the eviction order too. Left there, a live source's snapshot
    // (a new one every 3 s under the same key) piled a copy of its key into
    // the order each time; at 64 copies, 192 s on air, every upload evicted
    // an older copy of ITSELF and destroyed the texture it had just made, so
    // the row drew nothing and blinked whenever the next one survived.
    rowThumbOrder_.erase(std::remove(rowThumbOrder_.begin(), rowThumbOrder_.end(), key), rowThumbOrder_.end());
  }

  // A PATTERN draws itself, small, one at a time on a worker thread (the
  // builders are static, and their shared caches lock or are per thread).
  void requestPatternPicture(const Cue& cue, const std::string& key) {
    if (patternPictureBusy_.load()) return;
    if (patternPictureThread_.joinable()) patternPictureThread_.join();
    patternPictureBusy_.store(true);
    Cue copy = cue;
    patternPictureThread_ = std::thread([this, copy, key]() {
      std::optional<DecodedFrame> frame;
      try {
        frame = MediaEngine::buildPatternFrame(copy, 1.0, 320, 180);
      } catch (...) {
        frame.reset();
      }
      if (frame && frame->format == FramePixelFormat::RGBA32 && frame->width > 0 && frame->height > 0 &&
          frame->pixels.size() >= static_cast<std::size_t>(frame->width) * frame->height * 4) {
        storeRowPicture(key, std::move(*frame));
      } else {
        std::lock_guard<std::mutex> lk(thumbnailMutex_);
        rowPictureFailed_.insert(key);   // its icon, not a request every frame
      }
      patternPictureBusy_.store(false);
    });
  }

  void stopRowPictureWork() {
    if (patternPictureThread_.joinable()) patternPictureThread_.join();
  }

  // A frame in memory, RGBA or NV12, fitted into w x h (black around it):
  // nearest-neighbour, which a picture this small cannot tell from better.
  static bool shrinkFrameTo(const DecodedFrame& src, int w, int h, DecodedFrame& out) {
    if (src.width <= 0 || src.height <= 0 || src.pixels.empty()) return false;
    const bool rgba = src.format == FramePixelFormat::RGBA32 &&
                      src.pixels.size() >= static_cast<std::size_t>(src.width) * src.height * 4;
    const bool nv12 = src.format == FramePixelFormat::NV12 &&
                      src.pixels.size() >= static_cast<std::size_t>(src.width) * src.height * 3 / 2;
    if (!rgba && !nv12) return false;
    out = DecodedFrame {};
    out.width = w;
    out.height = h;
    out.pixels.assign(static_cast<std::size_t>(w) * h * 4, 0);
    for (std::size_t i = 3; i < out.pixels.size(); i += 4) out.pixels[i] = 255;
    const double scale = std::min(static_cast<double>(w) / src.width, static_cast<double>(h) / src.height);
    const int fw = std::max(1, static_cast<int>(src.width * scale));
    const int fh = std::max(1, static_cast<int>(src.height * scale));
    const int ox = (w - fw) / 2, oy = (h - fh) / 2;
    const std::uint8_t* uv = src.pixels.data() + static_cast<std::size_t>(src.width) * src.height;
    for (int y = 0; y < fh; ++y) {
      const int sy = std::min(src.height - 1, static_cast<int>(y / scale));
      for (int x = 0; x < fw; ++x) {
        const int sx = std::min(src.width - 1, static_cast<int>(x / scale));
        std::uint8_t* d = out.pixels.data() + (static_cast<std::size_t>(oy + y) * w + (ox + x)) * 4;
        if (rgba) {
          const std::uint8_t* s = src.pixels.data() + (static_cast<std::size_t>(sy) * src.width + sx) * 4;
          d[0] = s[0];
          d[1] = s[1];
          d[2] = s[2];
        } else {
          // BT.709, limited range: what the decoders hand an NV12 frame as.
          const double Y = (src.pixels[static_cast<std::size_t>(sy) * src.width + sx] - 16.0) * (255.0 / 219.0);
          const std::size_t c = static_cast<std::size_t>(sy / 2) * src.width + (sx / 2) * 2;
          const double U = uv[c] - 128.0, V = uv[c + 1] - 128.0;
          auto clip = [](double v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0, 255.0)); };
          d[0] = clip(Y + 1.7927 * V * (255.0 / 224.0));
          d[1] = clip(Y - (0.2132 * U + 0.5329 * V) * (255.0 / 224.0));
          d[2] = clip(Y + 2.1124 * U * (255.0 / 224.0));
        }
      }
    }
    return true;
  }

  // A LIVE SOURCE's snapshot: what it shows on air, every few seconds, from
  // the frame the deck already holds (a frame only on the GPU has no pixels
  // here, and keeps its icon).
  void serviceRowSnapshots() {
    if (!project_.rowPicturesEnabled) return;
    const Uint64 now = SDL_GetTicks();
    if (now < snapshotServiceMs_) return;
    snapshotServiceMs_ = now + std::min<Uint64>(500, snapshotEveryMs());
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
      if (deck.activeIndex < 0 || deck.activeIndex >= static_cast<int>(deck.cues.size())) continue;
      const Cue& cue = deck.cues[static_cast<std::size_t>(deck.activeIndex)];
      if (!cueTakesSnapshot(cue) || cueOwnPictureStamp(cue) != 0) continue;
      auto taken = snapshotTakenMs_.find(cue.id);
      if (taken != snapshotTakenMs_.end() && now - taken->second < snapshotEveryMs()) continue;
      const MediaEngine* engine = mediaEngineForDeck(d);
      const DecodedFrame* frame = engine ? engine->currentFrame() : nullptr;
      DecodedFrame shrunk;
      // Not Deckboy's own waiting card: that is not what the source shows, and
      // as a row picture it read as broken video (Discussion #15).
      // Nor the OUTGOING cue's picture, which currentFrame() hands back while a
      // source taken on air waits for its first frame: that would put the last
      // cue's picture on the source's row.
      if (!frame || frame->placeholder || frame == engine->outgoingFrame() ||
          !shrinkFrameTo(*frame, 320, 180, shrunk)) continue;
      const std::string key = "snapshot|" + cue.id;
      storeRowPicture(key, std::move(shrunk));
      dropRowPictureTexture(key);
      snapshotTakenMs_[cue.id] = now;
    }
  }

  // ── A cue's OWN picture ───────────────────────────────────────────────
  //
  // The file it is kept in: the cue's id, made safe for a file name.
  fs::path ownPictureFileFor(const Cue& cue, const std::string& extension) const {
    std::string stem = cue.id.empty() ? std::string("cue") : cue.id;
    for (char& c : stem) {
      if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
          c == '|') {
        c = '_';
      }
    }
    return picturesFolder() / (stem + extension);
  }

  // Set it (main thread): the cue found again by id, as a picture may arrive
  // from a thread after the list changed.
  void applyOwnPicture(int deckIndex, const std::string& cueId, const fs::path& file) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    for (Cue& cue : deck.cues) {
      if (cue.id != cueId) continue;
      pushUndoSnapshot();
      cue.thumbnailPath = utf8OfPath(file);
      ownPictureStamp_.erase(cue.thumbnailPath);
      cueRowDisplayCache_.clear();
      markProjectDirty();
      triggerToast("row picture set");
      return;
    }
  }

  bool setOwnPictureFromFile(int deckIndex, int cueIndex, const std::string& source, std::string& why) {
    const Cue& cue = project_.decks[static_cast<std::size_t>(deckIndex)].cues[static_cast<std::size_t>(cueIndex)];
    const fs::path from = fs::u8path(source);
    std::error_code ec;
    if (!fs::is_regular_file(from, ec)) {
      why = deckboy::core::i18n::format("no picture at {1}", {source});
      return false;
    }
    std::string extension = from.extension().string();
    for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!isImagePath(source)) {
      why = deckboy::core::i18n::format("not a picture: {1}", {source});
      return false;
    }
    const fs::path to = ownPictureFileFor(cue, extension);
    fs::create_directories(to.parent_path(), ec);
    if (!fs::equivalent(from, to, ec)) {
      ec.clear();
      fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
      if (ec) {
        why = deckboy::core::i18n::format("can't copy it into {1} ({2})", {utf8OfPath(to.parent_path()), ec.message()});
        return false;
      }
    }
    applyOwnPicture(deckIndex, cue.id, to);
    return true;
  }

  // THIS FRAME: what the cue shows now. A frame in memory (a live source, a
  // picture on air) is written as it is; a pattern draws itself; a video
  // file gives the frame at its playhead through ffmpeg, as KEEP THIS FRAME
  // does (stillSourceFor), on a thread.
  bool setOwnPictureFromFrame(int deckIndex, int cueIndex, std::string& why) {
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    const Cue& cue = deck.cues[static_cast<std::size_t>(cueIndex)];
    const fs::path out = ownPictureFileFor(cue, ".png");
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    if (ec) {
      why = deckboy::core::i18n::format("can't make {1} ({2})", {utf8OfPath(out.parent_path()), ec.message()});
      return false;
    }
    const std::string cueId = cue.id;
    const MediaEngine* engine = deck.activeIndex == cueIndex ? mediaEngineForDeck(deckIndex) : nullptr;
    if (engine && cue.kind != CueKind::Video) {
      if (const DecodedFrame* frame = engine->currentFrame()) {
        DecodedFrame picture;
        if (shrinkFrameTo(*frame, 640, 360, picture)) {
          std::string error;
          if (!writeRgbaPng(utf8OfPath(out), picture.pixels, picture.width, picture.height, error)) {
            why = error;
            return false;
          }
          applyOwnPicture(deckIndex, cueId, out);
          return true;
        }
      }
    }
    if (cue.kind == CueKind::Pattern) {
      const double at = engine ? engine->position() : 1.0;
      std::optional<DecodedFrame> frame = MediaEngine::buildPatternFrame(cue, at, 640, 360);
      if (!frame || frame->format != FramePixelFormat::RGBA32 || frame->pixels.empty()) {
        why = "this pattern did not draw a picture";
        return false;
      }
      std::string error;
      if (!writeRgbaPng(utf8OfPath(out), frame->pixels, frame->width, frame->height, error)) {
        why = error;
        return false;
      }
      applyOwnPicture(deckIndex, cueId, out);
      return true;
    }
    if (cue.kind == CueKind::Video) {
      const auto src = stillSourceFor(deckIndex, cueIndex, why);
      if (!src) return false;
      const std::string outStr = utf8OfPath(out);
      const StillSource from = *src;
      std::thread([this, from, outStr, deckIndex, cueId]() {
        bool ok = false;
        try {
          char seconds[32];
          std::snprintf(seconds, sizeof(seconds), "%.6f", from.seconds);
          auto cancel = std::make_shared<std::atomic<bool>>(false);
          ok = runFfmpegStep({"ffmpeg", "-y", "-ss", seconds, "-i", from.file, "-an", "-sn", "-dn",
                              "-frames:v", "1", "-vf", "scale=640:-2", "-update", "1", outStr},
                             cancel);
          std::error_code fsEc;
          ok = ok && fs::exists(fs::u8path(outStr), fsEc) && fs::file_size(fs::u8path(outStr), fsEc) > 0;
        } catch (...) {
          ok = false;
        }
        std::lock_guard<std::mutex> lock(sdlDialogMutex_);
        sdlDialogActions_.emplace_back([this, ok, outStr, deckIndex, cueId]() {
          if (!ok) {
            triggerToast("couldn't take that frame (ffmpeg wrote no picture)", ToastKind::Warning, kToastReadableMs);
            return;
          }
          applyOwnPicture(deckIndex, cueId, fs::u8path(outStr));
        });
      }).detach();
      return true;
    }
    why = cue.kind == CueKind::Image ? "a picture cue already shows itself"
                                     : "this cue has no frame here: take it first";
    return false;
  }

  void clearOwnPicture(int deckIndex, int cueIndex) {
    Cue& cue = project_.decks[static_cast<std::size_t>(deckIndex)].cues[static_cast<std::size_t>(cueIndex)];
    if (cue.thumbnailPath.empty()) return;
    pushUndoSnapshot();
    cue.thumbnailPath.clear();
    cueRowDisplayCache_.clear();
    markProjectDirty();
    triggerToast("row picture: automatic");
  }

  void chooseOwnPictureFile(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) return;
    const std::string cueId = deck.cues[static_cast<std::size_t>(cueIndex)].id;
    // Static: SDL keeps the filters until the dialog answers.
    static const std::vector<SDL_DialogFileFilter> kPictures = {
      {"Pictures", "png;jpg;jpeg;gif;bmp;webp;tif;tiff;heic;heif"},
    };
    showOpenFileDialog(kPictures, /*allowMany=*/false, [this, deckIndex, cueId](std::vector<std::string> files) {
      if (files.empty() || deckIndex >= static_cast<int>(project_.decks.size())) return;
      const Deck& d = project_.decks[static_cast<std::size_t>(deckIndex)];
      for (int i = 0; i < static_cast<int>(d.cues.size()); ++i) {
        if (d.cues[static_cast<std::size_t>(i)].id != cueId) continue;
        std::string why;
        if (!setOwnPictureFromFile(deckIndex, i, files.front(), why)) {
          triggerToast(why, ToastKind::Warning, kToastReadableMs);
        }
        return;
      }
    });
  }

  // CUEPICTURE [STATUS] | AUTO | FILE <path> | FRAME | ROWS [ON|OFF]: the
  // selected cue's row picture, and the desk switch.
  void handleCuePictureCommand(const std::vector<std::string>& parts) {
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string("STATUS");
    if (sub == "ROWS") {
      if (parts.size() > 2) {
        const std::string v = toUpper(parts[2]);
        if (v != "ON" && v != "OFF") {
          failRemoteCommand("CUEPICTURE ROWS: ON or OFF");
          return;
        }
        project_.rowPicturesEnabled = v == "ON";
        cueRowDisplayCache_.clear();
        markProjectDirty();
      }
      remoteCommandDetail_ = std::string("rows=") + (project_.rowPicturesEnabled ? "on" : "off");
      return;
    }
    const int deckIndex = std::clamp(project_.focusedDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1);
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    const int cueIndex = deck.selectedIndex;
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      failRemoteCommand("CUEPICTURE: select a cue first");
      return;
    }
    std::string why;
    if (sub == "AUTO") {
      clearOwnPicture(deckIndex, cueIndex);
    } else if (sub == "FILE") {
      if (parts.size() < 3 || !setOwnPictureFromFile(deckIndex, cueIndex, joinParts(parts, 2), why)) {
        failRemoteCommand(parts.size() < 3 ? std::string("CUEPICTURE FILE: the picture's path") : "CUEPICTURE: " + why);
        return;
      }
    } else if (sub == "FRAME") {
      if (!setOwnPictureFromFrame(deckIndex, cueIndex, why)) {
        failRemoteCommand("CUEPICTURE: " + why);
        return;
      }
    } else if (sub != "STATUS") {
      failRemoteCommand("CUEPICTURE: STATUS | AUTO | FILE <path> | FRAME | ROWS [ON|OFF]");
      return;
    }
    const Cue& cue = deck.cues[static_cast<std::size_t>(cueIndex)];
    const std::string key = rowPictureKey(cue);
    remoteCommandDetail_ = "picture=" + rowPictureSource(cue) +
                           " ready=" + (!key.empty() && rowPictureReady(key) ? "1" : "0") +
                           " rows=" + (project_.rowPicturesEnabled ? "on" : "off") +
                           // One order entry per texture: more entries than textures is
                           // the fault that blanked a live source's row after 192 s.
                           " row_textures=" + std::to_string(rowThumbTex_.size()) +
                           " row_order=" + std::to_string(rowThumbOrder_.size()) +
                           (cue.thumbnailPath.empty() ? std::string() : " path=" + cue.thumbnailPath);
  }
