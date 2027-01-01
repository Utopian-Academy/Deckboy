// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// app_music_clip.ipp -- THE CLIP EDITOR: an instrument's file, the whole of
// it, where the instrument's stretch of it can be seen, dragged, heard, cut
// into many, framed and brought to a level.
//
// Big Tex 2026-12-23: "make sure tracker mode has the ability and easy to use
// interface to edit trim prepare clips etc. ... I'd like the ability to do it
// all in deckboy." It stands where the order and the pattern do, with the
// instrument's own panel beside it, so a drag here is a number there. The
// sums are core/music_clip.hpp's; the instrument is changed only through
// musicSetInstrumentFields, the same door as a typed field, one undo a drag.
//
// Included inside class App, after app_music_mixer.ipp.

  // Codes far above the tracker's and the mixer's, so neither list has to
  // make room for these.
  enum MusicClipBtn : int {
    kMcFirst = 400, kMcOpen = kMcFirst, kMcClose, kMcPlay, kMcPlayStart, kMcZoomIn, kMcZoomOut, kMcZoomRegion,
    kMcZoomAll, kMcWave, kMcOverview, kMcPicture, kMcAutoHit, kMcTune, kMcLevel, kMcLevelAll, kMcFind, kMcSens,
    kMcMake, kMcClear, kMcSlice, kMcLoop, kMcKey,
  };
  // What a press in the waveform holds on to.
  enum MusicClipGrip : int { kMgNone = 0, kMgStart, kMgHit, kMgEnd, kMgLoopStart, kMgLoopEnd, kMgHead, kMgOverview, kMgFocus, kMgSens };

  // A whole file, read once for as long as the show is open.
  struct MusicClipFile {
    bool loading = true;
    std::string error;
    std::shared_ptr<const deckboy::music::ClipOverview> ov;
  };
  std::map<std::string, MusicClipFile> musicClipFiles_;   // by path
  bool musicClipOpen_ = false;
  int musicClipInst_ = 0;
  double musicClipV0_ = 0.0, musicClipV1_ = 0.0;   // the waveform's view, seconds into the file
  double musicClipHead_ = -1.0;                    // where the picture is looked at; -1: the hit
  int musicClipGrip_ = kMgNone;
  double musicClipGrab_ = 0.0;
  deckboy::music::Instrument musicClipDraft_;       // the instrument while a marker is dragged
  bool musicClipDrafting_ = false;
  std::vector<deckboy::music::SliceSpan> musicClipSlices_;
  double musicClipSens_ = 0.6;
  SDL_Rect musicClipWaveR_ {0, 0, 0, 0}, musicClipOverR_ {0, 0, 0, 0}, musicClipPicR_ {0, 0, 0, 0}, musicClipSensR_ {0, 0, 0, 0};
  SDL_Rect musicClipPicImg_ {0, 0, 0, 0};          // where the frame is drawn inside the picture box
  std::map<int, SDL_Texture*> musicClipThumbTex_;  // by thumb, for the file below
  std::string musicClipThumbFile_;
  static constexpr double kMusicClipLevelDb = -20.0;   // what LEVEL brings every instrument to

  // ---- reading a whole file --------------------------------------------------------
  // Its sound, mono at 22 kHz (ten minutes at most), and a small picture every
  // so often (about 400 over the file, at most ten a second), on a thread of
  // its own, through the ffmpeg tool as the instruments' windows are.
  void musicClipRequest(const std::string& file) {
    if (file.empty() || musicClipFiles_.count(file)) return;
    musicClipFiles_[file] = MusicClipFile {};
    App* app = this;
    std::thread([app, file]() {
      MusicClipFile out;
      out.loading = false;
      auto ov = std::make_shared<deckboy::music::ClipOverview>();
      ov->rate = 22050;
      const auto readAll = [](ChildProcess& ff, std::size_t cap) {
        std::vector<std::uint8_t> bytes;
        std::uint8_t buf[65536];
        for (;;) {
          const int n = readSome(ff.readFd, buf, sizeof(buf));
          if (n <= 0) break;
          bytes.insert(bytes.end(), buf, buf + n);
          if (bytes.size() > cap) break;
        }
        ff.finish(5000);
        return bytes;
      };
      {
        ChildProcess ff;
        if (spawnProcess(ff, {"ffmpeg", "-v", "error", "-t", "600", "-i", file, "-vn", "-ac", "1", "-ar", "22050", "-f", "f32le", "-"},
                         SpawnOptions::pipedStdout()) &&
            ff.readFd >= 0) {
          const auto bytes = readAll(ff, 22050u * 4u * 601u);
          ov->mono.resize(bytes.size() / 4);
          if (!ov->mono.empty()) std::memcpy(ov->mono.data(), bytes.data(), ov->mono.size() * 4);
        } else {
          out.error = "could not start ffmpeg";
        }
      }
      // shown at the file's own loudness, its loudest at the top
      float peak = 0.0f;
      for (float v : ov->mono) peak = std::max(peak, std::fabs(v));
      if (peak > 0.0f) {
        for (float& v : ov->mono) v /= peak;
      }
      deckboy::music::buildPeaks(*ov);
      double seconds = ov->seconds;
      if (seconds <= 0.0 && !isAudioPath(fs::path(file))) {
        // A video with no sound: as long as ffprobe says.
        ChildProcess fp;
        if (spawnProcess(fp, {"ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", file},
                         SpawnOptions::pipedStdout()) &&
            fp.readFd >= 0) {
          const auto bytes = readAll(fp, 256);
          seconds = std::min(600.0, deckboy::core::utils::finiteAtofD(std::string(bytes.begin(), bytes.end()).c_str()));
        }
        ov->seconds = std::max(0.0, seconds);
        ov->mono.assign(static_cast<std::size_t>(ov->seconds * 22050.0), 0.0f);
        deckboy::music::buildPeaks(*ov);
      }
      if (seconds > 0.0 && !isAudioPath(fs::path(file))) {
        // The framing is set on these pictures, so they are as big as 64 MB
        // lets them be: a clip of a few seconds at up to 360 lines, ten
        // minutes at 150. At a fixed 90 the picture being framed was blocks.
        const double shots = std::max(1.0, std::min(400.0, seconds * 10.0));
        const int lines = static_cast<int>(std::clamp(std::sqrt(64.0e6 / (shots * 4.0 * 16.0 / 9.0)), 90.0, 360.0)) / 2 * 2;
        char fps[64];
        std::snprintf(fps, sizeof(fps), "fps=%.4f,scale=-2:'min(%d,ih)'", std::min(10.0, 400.0 / seconds), lines);
        ChildProcess ff;
        if (spawnProcess(ff, {"ffmpeg", "-v", "error", "-t", "600", "-i", file, "-an", "-vf", fps, "-f", "image2pipe", "-vcodec", "ppm", "-"},
                         SpawnOptions::pipedStdout()) &&
            ff.readFd >= 0) {
          const auto bytes = readAll(ff, 1u << 28);
          const double step = 1.0 / std::min(10.0, 400.0 / seconds);
          std::size_t p = 0;
          int index = 0;
          while (p + 2 < bytes.size() && bytes[p] == 'P' && bytes[p + 1] == '6') {
            p += 2;
            int field[3] = {0, 0, 0};
            bool ok = true;
            for (int f = 0; f < 3 && ok; ++f) {
              while (p < bytes.size() && std::isspace(bytes[p])) ++p;
              if (p >= bytes.size() || !std::isdigit(bytes[p])) ok = false;
              while (ok && p < bytes.size() && std::isdigit(bytes[p])) field[f] = field[f] * 10 + (bytes[p++] - '0');
            }
            ++p;
            const std::size_t size = static_cast<std::size_t>(field[0]) * static_cast<std::size_t>(field[1]) * 3u;
            if (!ok || field[0] <= 0 || field[1] <= 0 || field[2] != 255 || p + size > bytes.size()) break;
            deckboy::music::ClipOverview::Thumb th;
            th.t = index * step;
            th.w = field[0];
            th.h = field[1];
            th.rgba.resize(static_cast<std::size_t>(th.w) * static_cast<std::size_t>(th.h) * 4u);
            for (std::size_t i = 0, j = p; i < static_cast<std::size_t>(th.w) * static_cast<std::size_t>(th.h); ++i, j += 3) {
              th.rgba[i * 4] = bytes[j];
              th.rgba[i * 4 + 1] = bytes[j + 1];
              th.rgba[i * 4 + 2] = bytes[j + 2];
              th.rgba[i * 4 + 3] = 255;
            }
            ov->thumbs.push_back(std::move(th));
            p += size;
            ++index;
          }
        }
      }
      if (ov->seconds <= 0.0 && out.error.empty()) out.error = "nothing could be read from it";
      out.ov = ov;
      std::lock_guard<std::mutex> lock(app->sdlDialogMutex_);
      app->sdlDialogActions_.emplace_back([app, file, out]() {
        app->musicClipFiles_[file] = out;
        if (!out.error.empty()) app->triggerToast("clip editor: " + out.error, ToastKind::Warning, kToastReadableMs);
        if (app->musicClipOpen_ && app->musicClipV1_ <= app->musicClipV0_) app->musicClipFitRegion();
      });
    }).detach();
  }

  const deckboy::music::ClipOverview* musicClipOverview() {
    const deckboy::music::Instrument* I = musicClipInstrument();
    if (!I) return nullptr;
    const std::string file = musicFilePath(I->video);
    auto it = musicClipFiles_.find(file);
    if (it == musicClipFiles_.end()) {
      musicClipRequest(file);
      return nullptr;
    }
    return it->second.loading ? nullptr : it->second.ov.get();
  }

  // The instrument as shown: the one being dragged, or the song's.
  const deckboy::music::Instrument* musicClipInstrument() {
    if (musicClipDrafting_) return &musicClipDraft_;
    return musicSong().instrument(musicClipInst_);
  }

  // ---- opening, closing, the view ------------------------------------------------
  void musicClipOpenFor(int n) {
    const deckboy::music::Instrument* I = musicSong().instrument(n);
    if (!I) return;
    if (I->video.empty()) {
      triggerToast("this instrument has no file yet");
      return;
    }
    if (musicView_ == MusicView::Mix) musicView_ = MusicView::Pattern;
    if (musicClipInst_ != n || !musicClipOpen_) {
      musicClipSlices_.clear();
      musicClipHead_ = -1.0;
      musicClipV0_ = musicClipV1_ = 0.0;
    }
    musicClipOpen_ = true;
    musicClipInst_ = n;
    musicInst_ = n;
    musicClipRequest(musicFilePath(I->video));
    musicClipFitRegion();
  }

  void musicClipClose() {
    musicClipCommit();
    musicClipOpen_ = false;
    musicClipGrip_ = kMgNone;
    musicClipSlices_.clear();
  }

  double musicClipSeconds() {
    const auto* ov = musicClipOverview();
    return ov ? ov->seconds : 0.0;
  }

  // The view shows the instrument's stretch with room either side.
  void musicClipFitRegion() {
    const deckboy::music::Instrument* I = musicClipInstrument();
    if (!I) return;
    const double len = std::max(0.05, I->end - I->start);
    musicClipSetView(I->start - len * 0.4, I->end + len * 0.4);
  }

  void musicClipSetView(double a, double b) {
    const double total = musicClipSeconds();
    double span = std::max(0.02, b - a);
    if (total > 0.0) span = std::min(span, total);
    a = std::max(0.0, a);
    if (total > 0.0) a = std::min(a, std::max(0.0, total - span));
    musicClipV0_ = a;
    musicClipV1_ = a + span;
  }

  // Zoom by `k` (below 1 closer) round time t.
  void musicClipZoom(double k, double t) {
    if (musicClipV1_ <= musicClipV0_) return;
    const double a = t - (t - musicClipV0_) * k, b = t + (musicClipV1_ - t) * k;
    musicClipSetView(a, b);
  }

  double musicClipTimeAt(const SDL_Rect& r, int x) const {
    const double f = std::clamp(static_cast<double>(x - r.x) / std::max(1, r.w), 0.0, 1.0);
    return musicClipV0_ + f * (musicClipV1_ - musicClipV0_);
  }
  int musicClipXAt(const SDL_Rect& r, double t) const {
    if (musicClipV1_ <= musicClipV0_) return r.x;
    return r.x + static_cast<int>(std::lround((t - musicClipV0_) / (musicClipV1_ - musicClipV0_) * r.w));
  }

  // ---- changing the instrument ---------------------------------------------------
  bool musicClipSet(const std::string& fields) {
    std::string why;
    if (!musicSetInstrumentFields(musicClipInst_, fields, why)) {
      triggerToast("not changed: " + why, ToastKind::Warning, kToastReadableMs);
      return false;
    }
    return true;
  }

  // A drag ends: the markers as dragged, in one change.
  void musicClipCommit() {
    if (!musicClipDrafting_) return;
    musicClipDrafting_ = false;
    const deckboy::music::Instrument& D = musicClipDraft_;
    char b[200];
    if (musicClipGrip_ == kMgFocus) {
      std::snprintf(b, sizeof(b), "focus=%.3f:%.3f,%.3f", D.focus.empty() ? D.hit : D.focus.front().t,
                    D.focus.empty() ? 0.5 : D.focus.front().x, D.focus.empty() ? 0.5 : D.focus.front().y);
      if (D.focus.size() > 1) {
        std::string f = "focus=";
        for (std::size_t i = 0; i < D.focus.size(); ++i) {
          char k[64];
          std::snprintf(k, sizeof(k), "%s%.3f:%.3f,%.3f", i ? "|" : "", D.focus[i].t, D.focus[i].x, D.focus[i].y);
          f += k;
        }
        musicClipSet(f);
        return;
      }
    } else {
      std::snprintf(b, sizeof(b), "start=%.3f;end=%.3f;hit=%.3f;ls=%.3f;le=%.3f", D.start, D.end, D.hit, D.loopStart, D.loopEnd);
    }
    musicClipSet(b);
  }

  // Where a press in the waveform lands: the marker within a few pixels of
  // it, or else the picture's playhead.
  int musicClipGripAt(int x) {
    const deckboy::music::Instrument* I = musicClipInstrument();
    if (!I) return kMgHead;
    const SDL_Rect& r = musicClipWaveR_;
    struct { int grip; double t; } m[5] = {{kMgHit, I->hit}, {kMgStart, I->start}, {kMgEnd, I->end},
                                           {kMgLoopStart, I->loopStart}, {kMgLoopEnd, I->loopEnd}};
    const int n = I->loop == deckboy::music::LoopMode::None ? 3 : 5;
    int best = kMgHead, bestD = uiScaled(7);
    for (int i = 0; i < n; ++i) {
      const int d = std::abs(musicClipXAt(r, m[i].t) - x);
      if (d <= bestD) {
        bestD = d;
        best = m[i].grip;
      }
    }
    return best;
  }

  // Once a frame while a press is held: the marker follows the pointer.
  void musicClipFollow() {
    using namespace deckboy::music;
    if (musicClipGrip_ == kMgNone) return;
    if ((SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) == 0) {
      musicClipCommit();
      musicClipGrip_ = kMgNone;
      return;
    }
    const double total = musicClipSeconds();
    if (musicClipGrip_ == kMgOverview) {
      const SDL_Rect& r = musicClipOverR_;
      const double t = std::clamp(static_cast<double>(mouseX_ - r.x) / std::max(1, r.w), 0.0, 1.0) * total;
      const double span = musicClipV1_ - musicClipV0_;
      musicClipSetView(t - span / 2, t + span / 2);
      return;
    }
    if (musicClipGrip_ == kMgSens) {
      const SDL_Rect& r = musicClipSensR_;
      musicClipSens_ = std::round(std::clamp(static_cast<double>(mouseX_ - r.x) / std::max(1, r.w), 0.0, 1.0) * 100.0) / 100.0;
      return;
    }
    if (musicClipGrip_ == kMgFocus) {
      const SDL_Rect& r = musicClipPicImg_;
      if (r.w <= 0 || r.h <= 0) return;
      const double x = std::round(std::clamp(static_cast<double>(mouseX_ - r.x) / r.w, 0.0, 1.0) * 1000.0) / 1000.0;
      const double y = std::round(std::clamp(static_cast<double>(mouseY_ - r.y) / r.h, 0.0, 1.0) * 1000.0) / 1000.0;
      if (!musicClipDrafting_) {
        musicClipDraft_ = *musicSong().instrument(musicClipInst_);
        musicClipDrafting_ = true;
      }
      auto& K = musicClipDraft_.focus;
      if (K.size() <= 1) {
        K.assign(1, FocusKey {musicClipDraft_.hit, x, y});
      } else {
        // a path: the key nearest the playhead moves
        const double t = musicClipHead_ >= 0.0 ? musicClipHead_ : musicClipDraft_.hit;
        std::size_t best = 0;
        for (std::size_t i = 1; i < K.size(); ++i) {
          if (std::fabs(K[i].t - t) < std::fabs(K[best].t - t)) best = i;
        }
        K[best].x = x;
        K[best].y = y;
      }
      return;
    }
    // The waveform: past its edges the view slides along.
    const SDL_Rect& r = musicClipWaveR_;
    if (mouseX_ < r.x || mouseX_ > r.x + r.w) {
      const double span = musicClipV1_ - musicClipV0_;
      const double by = span * 0.02 * (mouseX_ < r.x ? -1.0 : 1.0);
      musicClipSetView(musicClipV0_ + by, musicClipV1_ + by);
    }
    musicClipFollowTo(musicClipTimeAt(r, mouseX_));
  }

  // The held marker to time t.
  void musicClipFollowTo(double at) {
    using namespace deckboy::music;
    const double total = musicClipSeconds();
    double t = std::round(at * 1000.0) / 1000.0;
    if (total > 0.0) t = std::min(t, total);
    if (musicClipGrip_ == kMgHead) {
      musicClipHead_ = t;
      return;
    }
    const Instrument* cur = musicSong().instrument(musicClipInst_);
    if (!cur) return;
    if (!musicClipDrafting_) {
      musicClipDraft_ = *cur;
      musicClipDrafting_ = true;
    }
    Instrument& D = musicClipDraft_;
    const double minLen = 0.01;
    switch (musicClipGrip_) {
      case kMgStart: {
        // The stretch moves its start; the hit and the loop stay inside it,
        // and it is never longer than an instrument may be.
        D.start = std::clamp(t, std::max(0.0, D.end - kMaxInstrumentSeconds), D.end - minLen);
        D.hit = std::max(D.hit, D.start);
        D.loopStart = std::clamp(D.loopStart, D.start, D.end);
        break;
      }
      case kMgEnd:
        D.end = std::clamp(t, D.start + minLen, D.start + kMaxInstrumentSeconds);
        if (total > 0.0) D.end = std::min(D.end, total);
        D.hit = std::min(D.hit, D.end);
        D.loopEnd = std::clamp(D.loopEnd, D.start, D.end);
        D.loopStart = std::min(D.loopStart, D.loopEnd);
        break;
      case kMgHit: D.hit = std::clamp(t, D.start, D.end); break;
      case kMgLoopStart: D.loopStart = std::clamp(t, D.start, D.loopEnd); break;
      case kMgLoopEnd: D.loopEnd = std::clamp(t, D.loopStart, D.end); break;
      default: break;
    }
  }

  // ---- presses -----------------------------------------------------------------
  void handleMusicClipButton(int code, int value) {
    using namespace deckboy::music;
    Song& s = musicSong();
    const Instrument* I = s.instrument(musicClipInst_);
    if (code == kMcOpen) {
      musicClipOpenFor(value > 0 ? value : musicInst_);
      return;
    }
    if (!I) {
      musicClipClose();
      return;
    }
    switch (code) {
      case kMcClose: musicClipClose(); return;
      case kMcPlay: case kMcPlayStart:
        musicInst_ = musicClipInst_;
        handleMusicButton(musicParam(code == kMcPlay ? kMbInstPlayHit : kMbInstPlayStart));
        return;
      case kMcZoomIn: musicClipZoom(0.5, musicClipHead_ >= 0.0 ? musicClipHead_ : I->hit); return;
      case kMcZoomOut: musicClipZoom(2.0, musicClipHead_ >= 0.0 ? musicClipHead_ : I->hit); return;
      case kMcZoomRegion: musicClipFitRegion(); return;
      case kMcZoomAll: musicClipSetView(0.0, std::max(0.05, musicClipSeconds())); return;
      case kMcWave:
        musicClipGrip_ = musicClipGripAt(mouseX_);
        musicClipFollow();
        return;
      case kMcOverview: musicClipGrip_ = kMgOverview; musicClipFollow(); return;
      case kMcSens: musicClipGrip_ = kMgSens; musicClipFollow(); return;
      case kMcPicture: musicClipGrip_ = kMgFocus; musicClipFollow(); return;
      case kMcKey: {
        // a key of the framing path at the playhead, where the picture looks now
        const double t = std::round((musicClipHead_ >= 0.0 ? musicClipHead_ : I->hit) * 1000.0) / 1000.0;
        std::vector<FocusKey> K = I->focus;
        const FocusKey now = focusAt(*I, t);
        bool same = false;
        for (const FocusKey& k : K) same = same || std::fabs(k.t - t) < 0.0005;
        if (!same) K.push_back(FocusKey {t, now.x, now.y});
        std::sort(K.begin(), K.end(), [](const FocusKey& a, const FocusKey& b) { return a.t < b.t; });
        std::string f = "focus=";
        for (std::size_t i = 0; i < K.size(); ++i) {
          char k[64];
          std::snprintf(k, sizeof(k), "%s%.3f:%.3f,%.3f", i ? "|" : "", K[i].t, K[i].x, K[i].y);
          f += k;
        }
        if (musicClipSet(f)) triggerToast(std::to_string(K.size()) + " framing keys: drag the picture to move the nearest");
        return;
      }
      case kMcLoop: {
        const char* next = I->loop == LoopMode::None ? "forward" : I->loop == LoopMode::Forward ? "pingpong" : "none";
        musicClipSet(std::string("loop=") + next);
        return;
      }
      case kMcAutoHit: case kMcTune:
        musicInst_ = musicClipInst_;
        handleMusicButton(musicParam(code == kMcAutoHit ? kMbInstAutoHit : kMbInstAutoTune));
        return;
      case kMcLevel: musicClipLevel(musicClipInst_, true); return;
      case kMcLevelAll: {
        int done = 0, waiting = 0;
        pushUndoSnapshot();
        for (int n = 1; n <= static_cast<int>(s.instruments.size()); ++n) {
          const int r = musicClipLevel(n, false);
          done += r > 0;
          waiting += r < 0;
        }
        musicChanged();
        triggerToast(std::to_string(done) + " instruments brought to one level" +
                     (waiting ? ", " + std::to_string(waiting) + " still being read" : std::string()));
        return;
      }
      case kMcFind: musicClipFind(); return;
      case kMcClear: musicClipSlices_.clear(); return;
      case kMcMake: musicClipMake(); return;
      case kMcSlice: musicClipAudition(value); return;
      default: return;
    }
  }

  // The notes in the view (or in the whole file when the view is the whole
  // file), each with its stretch, shown but not yet made.
  void musicClipFind() {
    const auto* ov = musicClipOverview();
    if (!ov) {
      triggerToast("the instrument's file is still being read");
      return;
    }
    const std::vector<double> on = deckboy::music::findOnsets(ov->mono, ov->rate, musicClipV0_, musicClipV1_, musicClipSens_);
    musicClipSlices_ = deckboy::music::sliceSpans(ov->mono, ov->rate, on, musicClipV1_, deckboy::music::kMaxInstrumentSeconds);
    for (auto& sp : musicClipSlices_) {
      sp.start = std::round(sp.start * 1000.0) / 1000.0;
      sp.hit = std::round(sp.hit * 1000.0) / 1000.0;
      sp.end = std::round(sp.end * 1000.0) / 1000.0;
    }
    if (musicClipSlices_.empty()) triggerToast("no notes found here: try a higher sensitivity");
    else triggerToast(std::to_string(musicClipSlices_.size()) + " notes found: press one to hear it, MAKE for an instrument each");
  }

  // A found note, heard as it would be made, at its own speed.
  void musicClipAudition(int k) {
    using namespace deckboy::music;
    const auto* ov = musicClipOverview();
    if (!ov || k < 0 || k >= static_cast<int>(musicClipSlices_.size())) return;
    const SliceSpan& sp = musicClipSlices_[static_cast<std::size_t>(k)];
    auto sound = std::make_shared<Sound>();
    sound->rate = ov->rate;
    const std::size_t a = static_cast<std::size_t>(sp.start * ov->rate), b = std::min(ov->mono.size(), static_cast<std::size_t>(sp.end * ov->rate));
    for (std::size_t i = a; i < b; ++i) {
      sound->pcm.push_back(ov->mono[i] * 0.8f);
      sound->pcm.push_back(ov->mono[i] * 0.8f);
    }
    const Instrument* src = musicSong().instrument(musicClipInst_);
    if (!src || sound->pcm.empty()) return;
    auto& live = Live::get();
    std::lock_guard<std::mutex> lock(live.mutex());
    if (live.engine().playing()) {
      triggerToast("stop the song to hear a note on its own");
      return;
    }
    // A copy of the song with this note as one more instrument, heard once.
    Song trial = musicSong();
    Instrument I = *src;
    I.start = sp.start;
    I.end = sp.end;
    I.hit = sp.hit;
    I.loop = LoopMode::None;
    I.amp.clear();
    trial.instruments.push_back(I);
    const int n = static_cast<int>(trial.instruments.size());
    InstrumentMedia media = musicMediaFor(*src);
    media.sound = sound;
    live.engine().adoptSong(trial);
    live.engine().setMedia(n, media);
    live.engine().previewNote(n, musicCh_, I.baseNote, true);
    musicClipHead_ = sp.hit;
  }

  // An instrument for each found note: the same file, each its own stretch,
  // tuned where it has a pitch, named after the one they came from.
  void musicClipMake() {
    using namespace deckboy::music;
    Song& s = musicSong();
    const Instrument* src = s.instrument(musicClipInst_);
    const auto* ov = musicClipOverview();
    if (!src || !ov || musicClipSlices_.empty()) return;
    const int room = kMaxInstruments - static_cast<int>(s.instruments.size());
    if (room <= 0) {
      triggerToast("a song has at most 255 instruments", ToastKind::Warning);
      return;
    }
    const int count = std::min(room, static_cast<int>(musicClipSlices_.size()));
    pushUndoSnapshot();
    const Instrument base = *src;
    const int first = static_cast<int>(s.instruments.size()) + 1;
    std::string stem = base.name.empty() ? fs::path(base.video).stem().string() : base.name;
    for (int k = 0; k < count; ++k) {
      const SliceSpan& sp = musicClipSlices_[static_cast<std::size_t>(k)];
      Instrument I = base;
      const std::string num = " " + std::to_string(k + 1);
      I.name = stem.substr(0, std::max<std::size_t>(1, 16 - num.size())) + num;
      I.start = sp.start;
      I.end = sp.end;
      I.hit = sp.hit;
      I.loop = LoopMode::None;
      I.loopStart = sp.hit;
      I.loopEnd = sp.end;
      I.amp.clear();
      if (!I.focus.empty()) I.focus.assign(1, FocusKey {sp.hit, focusAt(base, sp.hit).x, focusAt(base, sp.hit).y});
      // its pitch, from the note itself
      std::vector<float> st;
      const std::size_t a = static_cast<std::size_t>(sp.start * ov->rate), b = std::min(ov->mono.size(), static_cast<std::size_t>(sp.end * ov->rate));
      st.reserve((b - a) * 2);
      for (std::size_t i = a; i < b; ++i) {
        st.push_back(ov->mono[i]);
        st.push_back(ov->mono[i]);
      }
      int note = 0, fine = 0;
      if (tuneFor(detectPitch(st, ov->rate, sp.hit - sp.start), note, fine)) {
        I.baseNote = note;
        I.fine = fine;
      }
      s.instruments.push_back(I);
    }
    musicChanged();
    const bool full = count < static_cast<int>(musicClipSlices_.size());
    musicClipSlices_.clear();
    triggerToast(std::to_string(count) + " instruments made, " + hex2(first) + " to " + hex2(first + count - 1) +
                 (full ? ": the song is full" : std::string()));
    musicInst_ = first;
    musicClipInst_ = first;
  }

  // One instrument to the level every LEVEL brings them to, by how loud the
  // first 400 ms after its hit is to the ear. 1 done, 0 nothing to do, -1
  // still being read.
  int musicClipLevel(int n, bool alone) {
    using namespace deckboy::music;
    const Instrument* I = musicSong().instrument(n);
    if (!I || I->video.empty()) return 0;
    const auto raw = musicRaw_.find(musicRawKey(musicFilePath(I->video), I->start));
    if (raw == musicRaw_.end() || raw->second.loading || !raw->second.pcm) {
      musicRequestRaw(musicFilePath(I->video), I->start);
      if (alone) triggerToast("the instrument's file is still being read");
      return -1;
    }
    const double len = std::clamp(I->end - I->hit, 0.02, 0.4);
    const double loud = loudnessDb(*raw->second.pcm, 48000, hitPos(*I), len);
    if (loud <= -100.0) return 0;
    const LevelFix fx = levelFor(loud, kMusicClipLevelDb);
    std::string fields = "vol=" + hex2(fx.vol);
    // A gain of its own is kept when it shapes the sound (a ramp); a flat one
    // is the level, and is replaced.
    const bool flat = I->amp.empty() || (I->amp.size() == 1 && I->amp[0].a == I->amp[0].b);
    if (flat && (fx.amp != 100 || !I->amp.empty())) fields += ";amp=" + std::to_string(fx.amp) + "-" + std::to_string(fx.amp);
    if (alone) {
      if (musicClipSet(fields)) {
        char b[96];
        std::snprintf(b, sizeof(b), "%s: %.1f dB to the ear, now at %d dB", hex2(n).c_str(), loud, static_cast<int>(kMusicClipLevelDb));
        triggerToast(b);
      }
      return 1;
    }
    // In LEVEL ALL: one undo for all of them, taken by the caller.
    Instrument next = *I;
    next.vol = fx.vol;
    if (flat) {
      if (fx.amp != 100) next.amp.assign(1, AmpStep {fx.amp, fx.amp});
      else next.amp.clear();
    }
    musicSong().instruments[static_cast<std::size_t>(n - 1)] = next;
    return 1;
  }

  // ---- keys and the wheel --------------------------------------------------------
  // While it is open the pattern is not on the screen, so no key writes into
  // it: the editor's own keys, and Ctrl's (the desk's undo) go on.
  bool handleMusicClipKey(SDL_Keycode key, Uint16 mod) {
    if (!musicClipOpen_) return false;
    if (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) return false;
    const deckboy::music::Instrument* I = musicClipInstrument();
    switch (key) {
      case SDLK_ESCAPE: musicClipClose(); return true;
      case SDLK_SPACE: handleMusicClipButton(kMcPlay, 0); return true;
      case SDLK_EQUALS: case SDLK_PLUS: case SDLK_KP_PLUS: handleMusicClipButton(kMcZoomIn, 0); return true;
      case SDLK_MINUS: case SDLK_KP_MINUS: handleMusicClipButton(kMcZoomOut, 0); return true;
      case SDLK_LEFT: case SDLK_RIGHT: {
        // the playhead a frame at a time (1/30 s), to find the frame a stroke lands on
        if (!I) return true;
        const double t = (musicClipHead_ >= 0.0 ? musicClipHead_ : I->hit) + (key == SDLK_LEFT ? -1.0 : 1.0) / 30.0;
        musicClipHead_ = std::clamp(t, 0.0, std::max(0.0, musicClipSeconds()));
        if (musicClipHead_ < musicClipV0_ || musicClipHead_ > musicClipV1_) {
          const double span = musicClipV1_ - musicClipV0_;
          musicClipSetView(musicClipHead_ - span / 2, musicClipHead_ + span / 2);
        }
        return true;
      }
      default: return true;
    }
  }

  bool musicClipWheel(int wheelY) {
    if (!musicClipOpen_) return false;
    const SDL_Rect& r = musicClipWaveR_;
    const bool over = mouseX_ >= r.x && mouseX_ < r.x + r.w && mouseY_ >= r.y && mouseY_ < r.y + r.h;
    const double t = over ? musicClipTimeAt(r, mouseX_) : (musicClipV0_ + musicClipV1_) / 2;
    musicClipZoom(wheelY > 0 ? 0.8 : 1.25, t);
    return true;
  }

  // ---- drawing ---------------------------------------------------------------------
  SDL_Texture* musicClipThumbTexture(const deckboy::music::ClipOverview& ov, const std::string& file, int index) {
    if (musicClipThumbFile_ != file) {
      for (auto& [k, tex] : musicClipThumbTex_) SDL_DestroyTexture(tex);
      musicClipThumbTex_.clear();
      musicClipThumbFile_ = file;
    }
    if (index < 0 || index >= static_cast<int>(ov.thumbs.size())) return nullptr;
    auto it = musicClipThumbTex_.find(index);
    if (it != musicClipThumbTex_.end()) return it->second;
    const auto& th = ov.thumbs[static_cast<std::size_t>(index)];
    SDL_Texture* tex = deckboyCreateTexture(controlRenderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, th.w, th.h);
    if (tex) {
      SDL_UpdateTexture(tex, nullptr, th.rgba.data(), th.w * 4);
      SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);   // a film frame, not pixel art
    }
    musicClipThumbTex_[index] = tex;
    return tex;
  }

  void musicClipDrawThumb(const deckboy::music::ClipOverview& ov, const std::string& file, double t, const SDL_Rect& dst) {
    const auto* th = ov.thumbAt(t);
    if (!th) return;
    SDL_Texture* tex = musicClipThumbTexture(ov, file, static_cast<int>(th - ov.thumbs.data()));
    if (!tex) return;
    const SDL_FRect d = deckboyToFRect(dst);
    SDL_RenderTexture(controlRenderer_, tex, nullptr, &d);
  }

  void renderMusicClip(const SDL_Rect& area) {
    using namespace deckboy::music;
    musicClipFollow();
    const Instrument* I = musicClipInstrument();
    if (!I) {
      musicClipClose();
      return;
    }
    TTF_Font* mono = fontMono_ ? fontMono_ : fontSmall_;
    const SDL_Color ink = pal.light;
    const SDL_Color bg = pal.deep;
    const SDL_Color dim = paletteMix(pal.mid, pal.deep, 0.55);
    const SDL_Color wave = paletteMix(pal.mid, pal.light, 0.35);
    const SDL_Color cStart {90, 210, 120, 255}, cEnd {235, 90, 80, 255}, cHit {255, 190, 40, 255}, cLoop {90, 160, 255, 255};
    const SDL_Color cHead {255, 255, 255, 255}, cSlice {255, 120, 200, 255};
    const int monoH = textLineHeight(mono);
    const std::string file = musicFilePath(I->video);
    Primitives::fillRect(controlRenderer_, area, bg);

    // -- the bar: back, the instrument, play, zoom ----------------------------------
    const int barH = uiScaled(24);
    int bx = area.x;
    // Each button as wide as its word, so none is cut short on a small desk.
    auto fitted = [&](const char* label, int code, const char* tip) {
      const int w = std::max(uiScaled(24), measuredWidthIn(fontSmall_, deckboy::core::i18n::translate(label)) + uiScaled(14));
      musicButton(SDL_Rect {bx, area.y, w, barH}, label, code, 0, tip);
      bx += w + uiScaled(3);
    };
    fitted("< BACK", kMcClose, "Back to the pattern (Esc)");
    fitted("> HIT", kMcPlay, "Hear the instrument from its hit (Space)");
    fitted("> START", kMcPlayStart, "Hear the instrument from its start");
    fitted("-", kMcZoomOut, "See more of the file (-, or the wheel)");
    fitted("+", kMcZoomIn, "See closer (+, or the wheel)");
    fitted("REGION", kMcZoomRegion, "See the instrument's stretch");
    fitted("ALL", kMcZoomAll, "See the whole file");
    {
      const auto fit = musicClipFiles_.find(file);
      std::string title = hex2(musicClipInst_) + " " + (I->name.empty() ? fs::path(I->video).stem().string() : I->name) + "  " +
                          fs::path(I->video).filename().string();
      if (fit != musicClipFiles_.end() && !fit->second.loading && fit->second.ov) {
        char b[32];
        std::snprintf(b, sizeof(b), "  %.2f s", fit->second.ov->seconds);
        title += b;
      }
      const int w = std::max(0, area.x + area.w - bx - uiScaled(4));
      drawTextSafe(controlRenderer_, mono, SDL_Rect {bx + uiScaled(4), area.y, w, barH}, ellipsizeToPixelWidth(mono, title, w), pal.fgSoft, false);
    }

    const ClipOverview* ov = musicClipOverview();
    int y = area.y + barH + uiScaled(4);
    const int footH = uiScaled(24) * 2 + uiScaled(6) + monoH + uiScaled(4);
    const int bodyH = std::max(uiScaled(80), area.y + area.h - y - footH);
    if (!ov) {
      const auto fit = musicClipFiles_.find(file);
      const bool failed = fit != musicClipFiles_.end() && !fit->second.loading && !fit->second.error.empty();
      drawCenteredTextSafe(controlRenderer_, fontSmall_, SDL_Rect {area.x, y, area.w, bodyH},
                           failed ? "nothing could be read from it" : "reading the whole file...", dim);
      return;
    }
    if (musicClipV1_ <= musicClipV0_) musicClipFitRegion();
    // Opened before the file was read, the view was set without its length and
    // ran past the end: empty room, and a frame drawn outside the strip.
    if (musicClipV1_ > ov->seconds) musicClipSetView(musicClipV0_, musicClipV1_);

    // -- the picture, at the right: where the tile looks ------------------------------
    const bool hasPicture = !ov->thumbs.empty();
    const int picW = hasPicture ? std::min(area.w / 3, bodyH * 4 / 5) : 0;
    const SDL_Rect pic {area.x + area.w - picW, y, picW, bodyH};
    const int left = area.w - picW - (picW > 0 ? uiScaled(6) : 0);
    // -- the whole file, thin, at the top ----------------------------------------------
    const SDL_Rect over {area.x, y, left, uiScaled(28)};
    musicClipOverR_ = over;
    Primitives::fillRect(controlRenderer_, over, paletteMix(pal.deep, pal.dark, 0.6));
    {
      const double total = std::max(0.001, ov->seconds);
      const auto xAt = [&](double t) { return over.x + static_cast<int>(std::lround(t / total * over.w)); };
      Primitives::fillRect(controlRenderer_, SDL_Rect {xAt(I->start), over.y, std::max(1, xAt(I->end) - xAt(I->start)), over.h},
                           paletteMix(pal.deep, cStart, 0.35));
      for (const auto& other : musicSong().instruments) {
        if (&other == musicSong().instrument(musicClipInst_) || musicFilePath(other.video) != file) continue;
        Primitives::fillRect(controlRenderer_, SDL_Rect {xAt(other.start), over.y + over.h - uiScaled(4), std::max(1, xAt(other.end) - xAt(other.start)), uiScaled(4)}, dim);
      }
      const int mid = over.y + over.h / 2;
      for (int px = 0; px < over.w; ++px) {
        float lo = 0, hi = 0;
        ov->range(px * total / over.w, (px + 1) * total / over.w, lo, hi);
        const int y0 = mid - static_cast<int>(hi * over.h / 2), y1 = mid - static_cast<int>(lo * over.h / 2);
        Primitives::fillRect(controlRenderer_, SDL_Rect {over.x + px, y0, 1, std::max(1, y1 - y0)}, wave);
      }
      Primitives::strokeRect(controlRenderer_, SDL_Rect {xAt(musicClipV0_), over.y, std::max(2, xAt(musicClipV1_) - xAt(musicClipV0_)), over.h}, ink);
      dashButtons_.push_back({over, QuickAction::TrackerMusic, "The whole file: press or drag to look elsewhere", musicParam(kMcOverview)});
    }
    y += over.h + uiScaled(4);

    // -- a strip of pictures along the view --------------------------------------------
    const int stripH = hasPicture ? std::min(uiScaled(64), bodyH / 4) : 0;
    if (stripH > 0) {
      const auto* th0 = &ov->thumbs.front();
      const int tw = std::max(8, stripH * th0->w / std::max(1, th0->h));
      for (int x = 0; x < left; x += tw) {
        const double t = musicClipTimeAt(SDL_Rect {area.x, y, left, stripH}, area.x + x + tw / 2);
        musicClipDrawThumb(*ov, file, t, SDL_Rect {area.x + x, y, std::min(tw, left - x), stripH});
      }
      y += stripH + uiScaled(2);
    }

    // -- the waveform, with the markers -------------------------------------------------
    const SDL_Rect wr {area.x, y, left, std::max(uiScaled(40), pic.y + pic.h - y)};
    musicClipWaveR_ = wr;
    Primitives::fillRect(controlRenderer_, wr, paletteMix(pal.deep, pal.dark, 0.35));
    {
      const int x0 = std::max(wr.x, musicClipXAt(wr, I->start)), x1 = std::min(wr.x + wr.w, musicClipXAt(wr, I->end));
      if (x1 > x0) Primitives::fillRect(controlRenderer_, SDL_Rect {x0, wr.y, x1 - x0, wr.h}, paletteMix(pal.deep, pal.dark, 0.9));
      if (I->loop != LoopMode::None) {
        const int l0 = std::max(wr.x, musicClipXAt(wr, I->loopStart)), l1 = std::min(wr.x + wr.w, musicClipXAt(wr, I->loopEnd));
        if (l1 > l0) Primitives::fillRect(controlRenderer_, SDL_Rect {l0, wr.y + wr.h - uiScaled(6), l1 - l0, uiScaled(6)}, cLoop);
      }
    }
    // the found notes, under the waveform
    for (std::size_t k = 0; k < musicClipSlices_.size(); ++k) {
      const SliceSpan& sp = musicClipSlices_[k];
      const int x0 = musicClipXAt(wr, sp.start), x1 = musicClipXAt(wr, sp.end);
      if (x1 < wr.x || x0 > wr.x + wr.w) continue;
      const SDL_Rect r {std::max(wr.x, x0), wr.y + uiScaled(16), std::max(2, std::min(wr.x + wr.w, x1) - std::max(wr.x, x0)), wr.h - uiScaled(16)};
      Primitives::fillRect(controlRenderer_, r, k % 2 ? paletteMix(pal.deep, cSlice, 0.18) : paletteMix(pal.deep, cSlice, 0.28));
    }
    {
      const int mid = wr.y + wr.h / 2;
      const double span = musicClipV1_ - musicClipV0_;
      for (int px = 0; px < wr.w; ++px) {
        float lo = 0, hi = 0;
        ov->range(musicClipV0_ + px * span / wr.w, musicClipV0_ + (px + 1) * span / wr.w, lo, hi);
        const int y0 = mid - static_cast<int>(hi * (wr.h / 2 - 2)), y1 = mid - static_cast<int>(lo * (wr.h / 2 - 2));
        Primitives::fillRect(controlRenderer_, SDL_Rect {wr.x + px, y0, 1, std::max(1, y1 - y0)}, wave);
      }
    }
    for (std::size_t k = 0; k < musicClipSlices_.size(); ++k) {
      const SliceSpan& sp = musicClipSlices_[k];
      const int xh = musicClipXAt(wr, sp.hit);
      if (xh < wr.x || xh > wr.x + wr.w) continue;
      Primitives::fillRect(controlRenderer_, SDL_Rect {xh, wr.y + uiScaled(16), 1, wr.h - uiScaled(16)}, cSlice);
      const SDL_Rect tag {xh + 1, wr.y + uiScaled(16), uiScaled(22), monoH};
      Primitives::fillRect(controlRenderer_, tag, SDL_Color {0, 0, 0, 170});
      drawTextSafe(controlRenderer_, mono, tag, std::to_string(k + 1), cSlice, false);
      // a press on the note's tag hears it
      dashButtons_.push_back({tag, QuickAction::TrackerMusic, "Hear this note as it would be made", musicParam(kMcSlice, static_cast<int>(k))});
    }
    // the markers: a line, and a flag at the top to hold
    const auto marker = [&](double t, SDL_Color c, const char* label) {
      const int x = musicClipXAt(wr, t);
      if (x < wr.x - 1 || x > wr.x + wr.w + 1) return;
      Primitives::fillRect(controlRenderer_, SDL_Rect {x - (label[0] == 'H' ? 1 : 0), wr.y, label[0] == 'H' ? 3 : 2, wr.h}, c);
      const SDL_Rect flag {x - uiScaled(7), wr.y, uiScaled(14), uiScaled(14)};
      Primitives::fillRect(controlRenderer_, flag, c);
      drawCenteredTextSafe(controlRenderer_, mono, flag, label, SDL_Color {0, 0, 0, 255}, false);
    };
    if (I->loop != LoopMode::None) {
      marker(I->loopStart, cLoop, "[");
      marker(I->loopEnd, cLoop, "]");
    }
    marker(I->start, cStart, "S");
    marker(I->end, cEnd, "E");
    marker(I->hit, cHit, "H");
    if (musicClipHead_ >= 0.0) {
      const int x = musicClipXAt(wr, musicClipHead_);
      if (x >= wr.x && x <= wr.x + wr.w) Primitives::fillRect(controlRenderer_, SDL_Rect {x, wr.y, 1, wr.h}, cHead);
    }
    // the time at either edge
    {
      char a[24], b[24];
      std::snprintf(a, sizeof(a), "%.3f", musicClipV0_);
      std::snprintf(b, sizeof(b), "%.3f", musicClipV1_);
      drawTextSafe(controlRenderer_, mono, SDL_Rect {wr.x + uiScaled(18), wr.y + wr.h - monoH - uiScaled(8), uiScaled(80), monoH}, a, dim, false);
      const int bw = measuredWidthIn(mono, b);
      drawTextSafe(controlRenderer_, mono, SDL_Rect {wr.x + wr.w - bw - uiScaled(4), wr.y + wr.h - monoH - uiScaled(8), bw + uiScaled(4), monoH}, b, dim, false);
    }
    dashButtons_.push_back({wr, QuickAction::TrackerMusic,
                            "Drag S, H and E (and the loop's [ ]) to move them; press anywhere else to look at that moment",
                            musicParam(kMcWave)});

    // -- the picture and its framing ----------------------------------------------------
    musicClipPicR_ = pic;
    musicClipPicImg_ = SDL_Rect {0, 0, 0, 0};
    if (picW > 0) {
      Primitives::fillRect(controlRenderer_, pic, SDL_Color {0, 0, 0, 255});
      const double t = musicClipHead_ >= 0.0 ? musicClipHead_ : I->hit;
      if (const auto* th = ov->thumbAt(t)) {
        const int lineH = monoH + uiScaled(4);
        const SDL_Rect room {pic.x, pic.y, pic.w, pic.h - lineH * 2};
        const double k = std::min(static_cast<double>(room.w) / th->w, static_cast<double>(room.h) / th->h);
        const int iw = static_cast<int>(th->w * k), ih = static_cast<int>(th->h * k);
        const SDL_Rect img {room.x + (room.w - iw) / 2, room.y + (room.h - ih) / 2, iw, ih};
        musicClipPicImg_ = img;
        musicClipDrawThumb(*ov, file, t, img);
        // the tile's shape on its output, and the part of the frame it shows
        int outW = 1080, outH = 1920;
        if (project_.musicShape != 0) {
          outW = 1920;
          outH = 1080;
        }
        int cols = 1, rows = 1;
        Engine::gridFor(std::max(1, musicSong().channelCount()), outW, outH, cols, rows);
        const double aspect = (static_cast<double>(outW) / cols) / (static_cast<double>(outH) / rows);
        const FocusKey f = focusAt(*I, t);
        const double sw = std::min<double>(iw, ih * aspect), sh = sw / aspect;
        const double sx = std::clamp(f.x * iw - sw / 2, 0.0, iw - sw), sy = std::clamp(f.y * ih - sh / 2, 0.0, ih - sh);
        const SDL_Rect crop {img.x + static_cast<int>(sx), img.y + static_cast<int>(sy), static_cast<int>(sw), static_cast<int>(sh)};
        // darken what the tile leaves out
        Primitives::fillRect(controlRenderer_, SDL_Rect {img.x, img.y, img.w, crop.y - img.y}, SDL_Color {0, 0, 0, 150});
        Primitives::fillRect(controlRenderer_, SDL_Rect {img.x, crop.y + crop.h, img.w, img.y + img.h - crop.y - crop.h}, SDL_Color {0, 0, 0, 150});
        Primitives::fillRect(controlRenderer_, SDL_Rect {img.x, crop.y, crop.x - img.x, crop.h}, SDL_Color {0, 0, 0, 150});
        Primitives::fillRect(controlRenderer_, SDL_Rect {crop.x + crop.w, crop.y, img.x + img.w - crop.x - crop.w, crop.h}, SDL_Color {0, 0, 0, 150});
        Primitives::strokeRect(controlRenderer_, crop, cHit);
        const int cx = img.x + static_cast<int>(f.x * iw), cy = img.y + static_cast<int>(f.y * ih);
        Primitives::fillRect(controlRenderer_, SDL_Rect {cx - uiScaled(5), cy, uiScaled(11), 1}, cHit);
        Primitives::fillRect(controlRenderer_, SDL_Rect {cx, cy - uiScaled(5), 1, uiScaled(11)}, cHit);
        dashButtons_.push_back({img, QuickAction::TrackerMusic, "Drag to frame the tile: the box is what it shows", musicParam(kMcPicture)});
        char b[64];
        std::snprintf(b, sizeof(b), "%.3f s  %zu key%s", t, I->focus.size(), I->focus.size() == 1 ? "" : "s");
        drawTextSafe(controlRenderer_, mono, SDL_Rect {pic.x + uiScaled(4), room.y + room.h, pic.w - uiScaled(8), lineH}, b, dim, false);
        musicButton(SDL_Rect {pic.x, room.y + room.h + lineH, pic.w, lineH}, "+ KEY", kMcKey, 0,
                    "A framing key here: the tile's framing moves between keys as the clip plays");
      }
    }

    // -- the foot: what the markers say, then the tools ----------------------------------
    int fy = std::max(wr.y + wr.h, pic.y + pic.h) + uiScaled(4);
    {
      // S, H and E pressed are typed, to the millisecond
      int rx = area.x + uiScaled(4);
      const auto part = [&](const std::string& text, int field, SDL_Color c) {
        const int w = measuredWidthIn(mono, text) + uiScaled(12);
        const SDL_Rect r {rx, fy, w, monoH};
        drawTextSafe(controlRenderer_, mono, r, text, c, false);
        if (field >= 0) dashButtons_.push_back({r, QuickAction::TrackerMusic, "Type it", musicParam(kMbInstField, field)});
        rx += w;
      };
      char b[96];
      std::snprintf(b, sizeof(b), "S %.3f", I->start);
      part(b, kMfStart, cStart);
      std::snprintf(b, sizeof(b), "H %.3f", I->hit);
      part(b, kMfHit, cHit);
      std::snprintf(b, sizeof(b), "E %.3f", I->end);
      part(b, kMfEnd, cEnd);
      const std::string amp = I->amp.size() == 1 && I->amp[0].a == I->amp[0].b && I->amp[0].a != 100 ? " x" + std::to_string(I->amp[0].a) + "%" : "";
      std::snprintf(b, sizeof(b), "LEN %.3f   %s %+d   VOL %s%s", I->end - I->start, noteName(I->baseNote).c_str(), I->fine, hex2(I->vol).c_str(), amp.c_str());
      part(b, -1, ink);
      fy += monoH + uiScaled(4);
    }
    const int bh = uiScaled(24);
    int fx = area.x;
    auto foot = [&](int w) {
      SDL_Rect r {fx, fy, uiScaled(w), bh};
      fx += r.w + uiScaled(3);
      return r;
    };
    musicButton(foot(56), "AUTO", kMcAutoHit, 0, "Find the hit in its sound");
    musicButton(foot(52), "TUNE", kMcTune, 0, "Find its pitch, so the notes sound as written");
    const char* loopLabel = I->loop == LoopMode::None ? "LOOP OFF" : I->loop == LoopMode::Forward ? "LOOP FWD" : "LOOP PP";
    musicButton(foot(80), loopLabel, kMcLoop, 0, "No loop, a loop, or there and back", I->loop != LoopMode::None);
    musicButton(foot(56), "LEVEL", kMcLevel, 0, "Bring it to the same loudness as every other levelled instrument, to the ear");
    musicButton(foot(84), "LEVEL ALL", kMcLevelAll, 0, "Every instrument to the same loudness, to the ear");
    fy += bh + uiScaled(3);
    fx = area.x;
    musicButton(foot(56), "FIND", kMcFind, 0, "Find the notes and hits in what the waveform shows, each with its own stretch");
    {
      const SDL_Rect r = foot(140);
      musicClipSensR_ = r;
      musicBar(r, "SENSITIVITY", musicClipSens_, std::to_string(static_cast<int>(std::lround(musicClipSens_ * 100))),
               kMcSens, 0, "Higher finds softer notes");
    }
    const std::string make = musicClipSlices_.empty() ? std::string("MAKE") : "MAKE " + std::to_string(musicClipSlices_.size());
    musicButton(foot(76), make, kMcMake, 0, "An instrument for each note found, from the same file, tuned where it has a pitch",
                !musicClipSlices_.empty());
    musicButton(foot(52), "CLEAR", kMcClear, 0, "Forget the notes found");
  }

  // ---- the wire ------------------------------------------------------------------------
  // MUSIC CLIP [OPEN <n> | CLOSE | VIEW <from> <to> | HEAD <t> | FIND [sensitivity 0-100]
  //            | MAKE | LEVEL [<n>|ALL] | FOCUS <x> <y> | KEY | HEAR <k>]
  // MUSIC CLIP alone answers what the editor shows.
  void handleMusicClipCommand(const std::vector<std::string>& parts) {
    using namespace deckboy::music;
    const auto up = [](std::string v) {
      for (char& c : v) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      return v;
    };
    const std::string a = parts.size() > 2 ? up(parts[2]) : std::string();
    const auto num = [&](std::size_t i, double& out) {
      if (i >= parts.size()) return false;
      char* end = nullptr;
      out = deckboy::core::utils::finiteStrtod(parts[i].c_str(), &end);
      return end != parts[i].c_str() && !(end && *end);
    };
    if (a.empty()) {
      const auto* ov = musicClipOpen_ ? musicClipOverview() : nullptr;
      char b[256];
      std::snprintf(b, sizeof(b), "open=%d inst=%s loaded=%d seconds=%.3f view=%.3f-%.3f head=%.3f found=%zu sensitivity=%d thumbs=%zu",
                    musicClipOpen_ ? 1 : 0, hex2(musicClipInst_).c_str(), ov ? 1 : 0, ov ? ov->seconds : 0.0, musicClipV0_, musicClipV1_,
                    musicClipHead_, musicClipSlices_.size(), static_cast<int>(std::lround(musicClipSens_ * 100)),
                    ov ? ov->thumbs.size() : std::size_t(0));
      std::string detail = b;
      for (std::size_t k = 0; k < musicClipSlices_.size() && k < 64; ++k) {
        std::snprintf(b, sizeof(b), " %.3f/%.3f/%.3f", musicClipSlices_[k].start, musicClipSlices_[k].hit, musicClipSlices_[k].end);
        detail += b;
      }
      remoteCommandDetail_ = detail;
      return;
    }
    if (a == "OPEN") {
      // the instrument's number in hex, as the pattern writes it
      const long n = parts.size() > 3 ? std::strtol(parts[3].c_str(), nullptr, 16) : musicInst_;
      if (!musicSong().instrument(static_cast<int>(n))) {
        failRemoteCommand("MUSIC CLIP OPEN: no such instrument");
        return;
      }
      musicClipOpenFor(static_cast<int>(n));
      if (!musicClipOpen_) {
        failRemoteCommand("MUSIC CLIP OPEN: the instrument has no file");
        return;
      }
      remoteCommandDetail_ = "clip editor on instrument " + hex2(musicClipInst_);
      return;
    }
    if (!musicClipOpen_) {
      failRemoteCommand("MUSIC CLIP: open the clip editor first (MUSIC CLIP OPEN <n>)");
      return;
    }
    if (a == "CLOSE") {
      musicClipClose();
      remoteCommandDetail_ = "clip editor closed";
      return;
    }
    double x = 0, y = 0;
    if (a == "VIEW" && num(3, x) && num(4, y) && y > x) {
      musicClipSetView(x, y);
      remoteCommandDetail_ = "view";
      return;
    }
    if (a == "HEAD" && num(3, x)) {
      musicClipHead_ = std::max(0.0, x);
      remoteCommandDetail_ = "head";
      return;
    }
    if (a == "FIND") {
      if (num(3, x)) musicClipSens_ = std::clamp(x / 100.0, 0.0, 1.0);
      if (!musicClipOverview()) {
        failRemoteCommand("MUSIC CLIP FIND: still being read");
        return;
      }
      musicClipFind();
      remoteCommandDetail_ = "found " + std::to_string(musicClipSlices_.size());
      return;
    }
    if (a == "MAKE") {
      if (musicClipSlices_.empty()) {
        failRemoteCommand("MUSIC CLIP MAKE: nothing found (MUSIC CLIP FIND)");
        return;
      }
      const std::size_t before = musicSong().instruments.size();
      musicClipMake();
      remoteCommandDetail_ = "made " + std::to_string(musicSong().instruments.size() - before);
      return;
    }
    if (a == "LEVEL") {
      const std::string which = parts.size() > 3 ? up(parts[3]) : std::string();
      if (which == "ALL") {
        handleMusicClipButton(kMcLevelAll, 0);
        remoteCommandDetail_ = "levelled";
        return;
      }
      const int n = which.empty() ? musicClipInst_ : static_cast<int>(std::strtol(which.c_str(), nullptr, 16));
      const int r = musicClipLevel(n, true);
      if (r < 0) failRemoteCommand("MUSIC CLIP LEVEL: still being read");
      else remoteCommandDetail_ = "level " + hex2(n);
      return;
    }
    if (a == "FOCUS" && num(3, x) && num(4, y)) {
      char b[64];
      const Instrument* I = musicSong().instrument(musicClipInst_);
      std::snprintf(b, sizeof(b), "focus=%.3f:%.3f,%.3f", I ? I->hit : 0.0, std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0));
      if (!musicClipSet(b)) failRemoteCommand("MUSIC CLIP FOCUS: not changed");
      else remoteCommandDetail_ = "focus";
      return;
    }
    // DRAG S|H|E|[|] <t>: a marker dragged to t and let go, as the mouse does it.
    if (a == "DRAG" && parts.size() > 4 && num(4, x)) {
      const std::string m = up(parts[3]);
      const int grip = m == "S" ? kMgStart : m == "H" ? kMgHit : m == "E" ? kMgEnd : m == "[" ? kMgLoopStart : m == "]" ? kMgLoopEnd : kMgNone;
      const Instrument* I = musicSong().instrument(musicClipInst_);
      if (grip == kMgNone || !I) {
        failRemoteCommand("MUSIC CLIP DRAG: S, H, E, [ or ], then a time");
        return;
      }
      // the view round the place, so the pointer's x lands on t
      if (x < musicClipV0_ || x > musicClipV1_) {
        const double span = musicClipV1_ - musicClipV0_;
        musicClipSetView(x - span / 2, x + span / 2);
      }
      const SDL_Rect r = musicClipWaveR_.w > 0 ? musicClipWaveR_ : SDL_Rect {0, 0, 1000, 100};
      musicClipWaveR_ = r;
      const int saveX = static_cast<int>(mouseX_);
      mouseX_ = musicClipXAt(r, x);
      musicClipGrip_ = grip;
      musicClipDraft_ = *I;
      musicClipDrafting_ = true;
      // as the pointer would: from a time to its pixel and back
      musicClipFollowTo(x);
      musicClipCommit();
      musicClipGrip_ = kMgNone;
      mouseX_ = saveX;
      remoteCommandDetail_ = "dragged " + m;
      return;
    }
    if (a == "KEY") {
      handleMusicClipButton(kMcKey, 0);
      remoteCommandDetail_ = "key";
      return;
    }
    if (a == "HEAR" && num(3, x)) {
      musicClipAudition(static_cast<int>(x) - 1);
      remoteCommandDetail_ = "hear";
      return;
    }
    failRemoteCommand("MUSIC CLIP: OPEN <n>, CLOSE, VIEW <from> <to>, HEAD <t>, FIND [0-100], MAKE, LEVEL [<n>|ALL], FOCUS <x> <y>, KEY, HEAR <k>");
  }
