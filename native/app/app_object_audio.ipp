// app_object_audio.ipp — OBJECT AUDIO: a cue placed in the room the named
// outputs make, and moved across it.
//
// The speakers are the named outputs (Settings > Audio), each placed in a
// square room seen from above: a pair is two speakers, a one-channel output
// one. A cue with its object on stands somewhere in that room, and every
// placed speaker its playlist is patched to plays it by how near it is
// (core/object_audio.hpp works the gains out, the engine applies them in
// publishPatchGains). Nothing here is a new route: the patch decides which
// speakers a playlist can reach and at what level, and the object decides how
// the sound is shared between them.
//
// It moves in three ways: dragged in the inspector's room, set from the wire
// (OBJECT AT), or glided there over seconds (OBJECT AT x y SECONDS), which
// moves it a little every frame without saving the show until it lands.

  // ── the room's speakers ───────────────────────────────────────────────────

  int namedSpeakerCount() const {
    int n = 0;
    for (const NamedAudioOutput& named : project_.namedAudioOutputs) n += named.width;
    return n;
  }

  int placedSpeakerCount() const {
    int n = 0;
    for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
      if (named.placed) n += named.width;
    }
    return n;
  }

  // Every output into the layout (core/object_audio.hpp): the first pair in
  // front of the stage, the other pairs round the room behind it, each left on
  // the left, and the single outputs down the middle. `all` re-places the
  // ones already placed; otherwise only the others move.
  void layOutSpeakers(bool all) {
    int pairs = 0, singles = 0;
    for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
      (named.width >= 2 ? pairs : singles) += 1;
    }
    const auto points = deckboy::objectaudio::layout(pairs, singles);
    int pair = 0, single = 0;
    for (NamedAudioOutput& named : project_.namedAudioOutputs) {
      const bool move = all || !named.placed;
      if (named.width >= 2) {
        const std::size_t k = static_cast<std::size_t>(pair++) * 2;
        if (move) {
          named.speakerX = {points[k].x, points[k + 1].x};
          named.speakerY = {points[k].y, points[k + 1].y};
        }
      } else {
        const std::size_t k = static_cast<std::size_t>(pairs) * 2 + static_cast<std::size_t>(single++);
        if (move) {
          named.speakerX = {points[k].x, points[k].x};
          named.speakerY = {points[k].y, points[k].y};
        }
      }
      named.placed = true;
    }
    markProjectDirty();
  }

  // A point as the wire writes it: -100..100 both ways.
  static std::string roomPointLabel(float x, float y) {
    return std::to_string(static_cast<int>(std::lround(x * 100.0f))) + "," +
           std::to_string(static_cast<int>(std::lround(y * 100.0f)));
  }

  static std::string metresLabel(float m) {
    char t[24];
    std::snprintf(t, sizeof(t), "%g", std::round(static_cast<double>(m) * 10.0) / 10.0);
    return t;
  }

  std::string roomSizeLabel() const {
    return "room " + metresLabel(project_.audioRoomWidthM) + " x " + metresLabel(project_.audioRoomDepthM) + " m, " +
           (project_.audioRoomDelays ? "delays on" : "delays off");
  }

  std::string speakersReport() const {
    if (project_.namedAudioOutputs.empty()) return "no named outputs, " + roomSizeLabel();
    std::string out;
    for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
      if (!out.empty()) out += " | ";
      out += named.name + ": ";
      if (!named.placed) {
        out += "not placed";
        continue;
      }
      if (named.width >= 2) {
        out += "L " + roomPointLabel(named.speakerX[0], named.speakerY[0]) + " R " +
               roomPointLabel(named.speakerX[1], named.speakerY[1]);
      } else {
        out += roomPointLabel(named.speakerX[0], named.speakerY[0]);
      }
    }
    return out + " | " + roomSizeLabel();
  }

  // ── a cue's place in the room ─────────────────────────────────────────────

  // The cue's object reaches whatever engine is playing it now, without a
  // snapshot of the whole cue: a glide calls this every frame.
  void pushCueObject(int deckIndex, int cueIndex) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    const Deck& deck = project_.decks[static_cast<std::size_t>(deckIndex)];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) return;
    const Cue::AudioObject object = deck.cues[static_cast<std::size_t>(cueIndex)].audioObject;
    forEachEngineOnCue(deckIndex, cueIndex, [&object](MediaEngine& engine) { engine.moveAudioObject(object); });
  }

  struct ObjectGlide {
    std::uint64_t deckKey = 0;
    std::string cueId;
    float fromX = 0, fromY = 0, toX = 0, toY = 0;
    Uint64 startMs = 0;
    double seconds = 0.0;
  };
  std::vector<ObjectGlide> objectGlides_;

  // Cues a tracker, a remote or a glide has moved: a move like a fader's, so
  // Undo leaves them where they stand (keepLiveStateAcrossRestore). One dragged
  // in the inspector is an edit again.
  std::set<std::string> objectsMovedLive_;

  void stopObjectGlide(std::uint64_t deckKey, const std::string& cueId) {
    objectGlides_.erase(std::remove_if(objectGlides_.begin(), objectGlides_.end(),
                                       [&](const ObjectGlide& g) { return g.deckKey == deckKey && g.cueId == cueId; }),
                        objectGlides_.end());
  }

  // Where a glide is, by its own clock: eased in and out, so a sound crossing
  // the room sets off and arrives the way something carried across it would.
  static void objectGlideAt(const ObjectGlide& g, Uint64 nowMs, float& x, float& y, bool& done) {
    const double t = g.seconds <= 0.0 ? 1.0
                   : std::clamp(static_cast<double>(nowMs - g.startMs) / (g.seconds * 1000.0), 0.0, 1.0);
    const double e = t * t * (3.0 - 2.0 * t);
    x = static_cast<float>(g.fromX + (g.toX - g.fromX) * e);
    y = static_cast<float>(g.fromY + (g.toY - g.fromY) * e);
    done = t >= 1.0;
  }

  // Each tick: every glide moves its cue a step and tells the engine. The show
  // is saved when it lands, not sixty times a second on the way.
  void serviceObjectGlides() {
    serviceObjectSave();
    if (objectGlides_.empty()) return;
    const Uint64 now = SDL_GetTicks();
    bool landed = false;
    for (auto it = objectGlides_.begin(); it != objectGlides_.end();) {
      int d = -1, c = -1;
      for (int i = 0; i < static_cast<int>(project_.decks.size()) && d < 0; ++i) {
        if (project_.decks[static_cast<std::size_t>(i)].runtimeKey != it->deckKey) continue;
        d = i;
        const auto& cues = project_.decks[static_cast<std::size_t>(i)].cues;
        for (int j = 0; j < static_cast<int>(cues.size()); ++j) {
          if (cues[static_cast<std::size_t>(j)].id == it->cueId) { c = j; break; }
        }
      }
      if (d < 0 || c < 0) {            // the cue or its playlist went
        it = objectGlides_.erase(it);
        continue;
      }
      Cue& cue = project_.decks[static_cast<std::size_t>(d)].cues[static_cast<std::size_t>(c)];
      float x = 0, y = 0;
      bool done = false;
      objectGlideAt(*it, now, x, y, done);
      cue.audioObject.x = x;
      cue.audioObject.y = y;
      pushCueObject(d, c);
      if (done) {
        landed = true;
        it = objectGlides_.erase(it);
      } else {
        ++it;
      }
    }
    if (landed) markProjectDirty();
  }

  // On, with somewhere to stand: an output that has never been placed is put
  // in the layout, so turning the first object on makes a room rather
  // than a silence.
  void setCueObjectOn(Cue& cue, bool on) {
    cue.audioObject.on = on;
    if (on && placedSpeakerCount() == 0 && !project_.namedAudioOutputs.empty()) {
      layOutSpeakers(false);
    }
  }

  std::string cueObjectReport(const Deck& deck, const Cue& cue) const {
    if (!cue.audioObject.on) return "off";
    std::string out = "on at " + roomPointLabel(cue.audioObject.x, cue.audioObject.y) + " spread " +
                      std::to_string(static_cast<int>(std::lround(cue.audioObject.spread * 100.0f)));
    int speakers = 0;
    for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
      if (named.placed && audioPatchPoint(deck, named.name)) speakers += named.width;
    }
    out += ", " + std::to_string(speakers) + (speakers == 1 ? " speaker" : " speakers");
    if (!deckInPatch(deck)) {
      out += " - this playlist is not in the patch, so it has no room (PATCH <deck> <output> 0)";
    } else if (speakers == 0) {
      out += " - none of the outputs it is patched to is placed (SPEAKER <name> AT <x> <y>)";
    }
    for (const ObjectGlide& g : objectGlides_) {
      if (g.deckKey == deck.runtimeKey && g.cueId == cue.id) {
        out += ", gliding to " + roomPointLabel(g.toX, g.toY);
      }
    }
    return out;
  }

  // ── the inspector ─────────────────────────────────────────────────────────

  void toggleSelectedCueObject() {
    Cue* cue = selectedCueMutable();
    if (!cue || !cueCarriesAudio(*cue)) return;
    setCueObjectOn(*cue, !cue->audioObject.on);
    markProjectDirty();
    triggerToast(cue->audioObject.on ? "cue audio: placed in the room" : "cue audio: the patch's own pairs");
    playUiSound(UiSoundEffect::Toggle);
  }

  void adjustSelectedObjectSpread(float delta) {
    Cue* cue = selectedCueMutable();
    if (!cue) return;
    cue->audioObject.spread = std::clamp(cue->audioObject.spread + delta, 0.0f, 1.0f);
    markProjectDirty();
  }

  // Where in the pad a point of the room is drawn, and back.
  static SDL_Point roomToPad(const SDL_Rect& pad, float x, float y) {
    return SDL_Point {pad.x + static_cast<int>(std::lround((x + 1.0f) * 0.5f * (pad.w - 1))),
                      pad.y + static_cast<int>(std::lround((1.0f - y) * 0.5f * (pad.h - 1)))};
  }

  static deckboy::objectaudio::Point padToRoom(const SDL_Rect& pad, int px, int py) {
    return deckboy::objectaudio::Point {
      deckboy::objectaudio::clampRoom(static_cast<float>(px - pad.x) / std::max(1, pad.w - 1) * 2.0f - 1.0f),
      deckboy::objectaudio::clampRoom(1.0f - static_cast<float>(py - pad.y) / std::max(1, pad.h - 1) * 2.0f)};
  }

  // THE ROOM, seen from above, the stage along the top: each placed speaker a
  // small square with its output's name, brighter the more of the cue it is
  // playing; the cue a ring, wider with its spread. Pressing or dragging in it
  // moves the cue there. Returns the row under it.
  int inspDrawObjectRoom(const InspectorCtx& ix, int rowY, const Cue& cue) {
    // As wide and as deep as the room, in proportion, the longer side the
    // pad's full size: never taller than what shows, so all of it is in sight.
    const int side = std::min({ix.ctrlW - ix.inset * 2, uiScaled(300),
                               std::max(uiScaled(180), cueSettingsViewportRect_.h - uiScaled(20))});
    const float aspect = std::clamp(project_.audioRoomWidthM / std::max(1.0f, project_.audioRoomDepthM), 0.25f, 4.0f);
    const int padW = aspect >= 1.0f ? side : std::max(uiScaled(60), static_cast<int>(side * aspect));
    const int padH = aspect >= 1.0f ? std::max(uiScaled(60), static_cast<int>(side / aspect)) : side;
    SDL_Rect pad {ix.ctrl.x + (ix.ctrlW - padW) / 2, rowY, padW, padH};
    drawUIPanel(pad, pal.deep, pal.dark, pal.mid);
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    // The stage, a band along the top, and the room's middle lines.
    SDL_SetRenderDrawColor(controlRenderer_, pal.mid.r, pal.mid.g, pal.mid.b, 120);
    const SDL_Rect stage {pad.x + 1, pad.y + 1, pad.w - 2, std::max(2, uiScaled(4))};
    SDL_RenderFillRect(controlRenderer_, &stage);
    SDL_SetRenderDrawColor(controlRenderer_, pal.mid.r, pal.mid.g, pal.mid.b, 60);
    const SDL_Rect midV {pad.x + pad.w / 2, pad.y + 1, 1, pad.h - 2};
    const SDL_Rect midH {pad.x + 1, pad.y + pad.h / 2, pad.w - 2, 1};
    SDL_RenderFillRect(controlRenderer_, &midV);
    SDL_RenderFillRect(controlRenderer_, &midH);

    // The speakers, and how much of the cue each is playing, from the same
    // sums the engine does (the spread's two sides added up).
    const Deck& deck = focusedDeck();
    std::vector<deckboy::objectaudio::Point> points;
    std::vector<const NamedAudioOutput*> owners;
    std::vector<int> channels;
    std::vector<bool> patched;
    std::vector<float> trims;   // each one's crosspoint level, which the engine applies too
    for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
      if (!named.placed) continue;
      for (int c = 0; c < named.width; ++c) {
        points.push_back({named.speakerX[static_cast<std::size_t>(c)], named.speakerY[static_cast<std::size_t>(c)]});
        owners.push_back(&named);
        channels.push_back(c);
        const AudioPatchPoint* point = audioPatchPoint(deck, named.name);
        patched.push_back(point != nullptr);
        trims.push_back(point ? static_cast<float>(std::pow(10.0, point->gainDb / 20.0)) : 0.0f);
      }
    }
    std::vector<deckboy::objectaudio::Point> live;
    for (std::size_t i = 0; i < points.size(); ++i) {
      if (patched[i]) live.push_back(points[i]);
    }
    const deckboy::objectaudio::Point at {cue.audioObject.x, cue.audioObject.y};
    std::vector<float> share(live.size(), 0.0f);
    for (int s = 0; s < 2; ++s) {
      const auto g = deckboy::objectaudio::gains(
        live, deckboy::objectaudio::sidePoint(at, s, cue.audioObject.spread), cue.audioObject.spread,
        project_.audioRoomWidthM, project_.audioRoomDepthM);
      for (std::size_t i = 0; i < g.size(); ++i) share[i] += g[i] * g[i] * 0.5f;
    }
    // A speaker grows and brightens with its share: from the mid ink, small,
    // when it plays none of it, to the lightest, twice the size, when it
    // plays all of it. One the playlist is not patched to stays small and dim.
    const int box = std::max(5, uiScaled(7));
    const int labelW = std::max(uiScaled(56), pad.w / 2);
    auto mix = [](SDL_Color a, SDL_Color b, float t) {
      auto ch = [t](Uint8 x, Uint8 y) { return static_cast<Uint8>(std::lround(x + (y - x) * t)); };
      return SDL_Color {ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), 255};
    };
    std::size_t li = 0;
    std::vector<std::string> delayLabels(points.size());
    struct Row { std::string name, level, delay; SDL_Color ink; };
    std::vector<Row> table;
    std::vector<SDL_Rect> labelsDrawn;
    for (std::size_t i = 0; i < points.size(); ++i) {
      const SDL_Point p = roomToPad(pad, points[i].x, points[i].y);
      const float level = patched[i] ? std::clamp(std::sqrt(share[li++]), 0.0f, 1.0f) : 0.0f;
      const int size = box + static_cast<int>(std::lround(box * level));
      const SDL_Rect sq {p.x - size / 2, p.y - size / 2, size, size};
      const SDL_Color fill = mix(pal.mid, pal.light, patched[i] ? 0.35f + 0.65f * level : 0.0f);
      SDL_SetRenderDrawColor(controlRenderer_, fill.r, fill.g, fill.b, patched[i] ? 255 : 140);
      SDL_RenderFillRect(controlRenderer_, &sq);
      std::string label = owners[i]->name;
      if (owners[i]->width >= 2) label += channels[i] == 0 ? " L" : " R";
      // Its share in dB, as a spatial desk shows each speaker's level (what a
      // sound at the pair's level arrives at on this speaker), and its delay.
      if (patched[i] && project_.audioRoomDelays) {
        // And how far behind the nearest speaker it plays, as the engine
        // works it out: the extra distance at the speed of sound.
        const double hx = project_.audioRoomWidthM * 0.5, hy = project_.audioRoomDepthM * 0.5;
        double nearest = 1e9;
        for (std::size_t k = 0; k < points.size(); ++k) {
          if (patched[k]) nearest = std::min(nearest, std::hypot((points[k].x - at.x) * hx, (points[k].y - at.y) * hy));
        }
        const double ms = (std::hypot((points[i].x - at.x) * hx, (points[i].y - at.y) * hy) - nearest) / 343.0 * 1000.0;
        delayLabels[i] = ms >= 0.5 ? std::to_string(static_cast<int>(std::lround(std::min(ms, 100.0)))) + " ms" : std::string();
      }
      // The level in dB (what a sound at the pair's level arrives at on
      // this speaker) and the delay go in the table under the room; in the
      // room, only the name, where it does not cover another one.
      if (patched[i]) {
        const double db = 20.0 * std::log10(std::max(1e-4, static_cast<double>(level) * 1.41421356 * trims[i]));
        char t[16];
        std::snprintf(t, sizeof(t), "%+.0f dB", db);
        const std::string dbText = std::string(t).rfind("-0 ", 0) == 0 || std::string(t).rfind("+0 ", 0) == 0
                                     ? std::string("0 dB") : std::string(t);
        table.push_back({label, dbText, project_.audioRoomDelays ? (delayLabels[i].empty() ? std::string("0 ms")
                                                                                          : delayLabels[i])
                                                                 : std::string(), fill});
      }
      const int lineH = std::max(uiScaled(13), textLineHeight(ix.labelFont));
      const int textW = std::min(labelW, measuredTextWidth(ix.labelFont, label) + uiScaled(4));
      const SDL_Rect tries[4] = {
        {p.x - textW / 2, p.y + box + 1, textW, lineH},           // below
        {p.x - textW / 2, p.y - box - lineH - 1, textW, lineH},   // above
        {p.x + box + 2, p.y - lineH / 2, textW, lineH},           // right
        {p.x - box - 2 - textW, p.y - lineH / 2, textW, lineH},   // left
      };
      for (const SDL_Rect& r : tries) {
        if (r.x < pad.x + 1 || r.y < pad.y + 1 || r.x + r.w > pad.x + pad.w - 1 || r.y + r.h > pad.y + pad.h - 1) continue;
        bool clear = true;
        for (const SDL_Rect& taken : labelsDrawn) {
          SDL_Rect both;
          if (SDL_GetRectIntersection(&r, &taken, &both)) { clear = false; break; }
        }
        if (!clear) continue;
        drawCenteredTextSafe(controlRenderer_, ix.labelFont, r, label, fill);
        labelsDrawn.push_back(r);
        break;
      }
    }

    // What the other playlists have in the room now: a small ring each, with
    // the playlist's number, so two sounds are not put in one place unseen.
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const Deck& other = project_.decks[static_cast<std::size_t>(d)];
      if (d == project_.focusedDeckIndex || other.activeIndex < 0 || other.activeIndex >= static_cast<int>(other.cues.size())) continue;
      const Cue::AudioObject& o = other.cues[static_cast<std::size_t>(other.activeIndex)].audioObject;
      if (!o.on) continue;
      const SDL_Point p = roomToPad(pad, o.x, o.y);
      const int size = std::max(uiScaled(16), textLineHeight(fontSmall_));
      const SDL_Rect chip {std::clamp(p.x - size / 2, pad.x + 1, pad.x + pad.w - size - 1),
                           std::clamp(p.y - size / 2, pad.y + 1, pad.y + pad.h - size - 1), size, size};
      Primitives::fillRect(controlRenderer_, chip, pal.deep);
      SDL_SetRenderDrawColor(controlRenderer_, pal.mid.r, pal.mid.g, pal.mid.b, 255);
      SDL_RenderRect(controlRenderer_, &chip);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, chip, std::to_string(d + 1), pal.mid, false);
    }

    // The cue: a ring in the lightest ink, as wide as its spread reaches.
    const SDL_Point c = roomToPad(pad, at.x, at.y);
    const int r = std::max(5, uiScaled(8)) + static_cast<int>(cue.audioObject.spread * pad.w * 0.25f);
    SDL_SetRenderDrawColor(controlRenderer_, pal.light.r, pal.light.g, pal.light.b, 255);
    constexpr int kSegments = 48;
    for (int ring = 0; ring < 2; ++ring) {
      const double rr = r + ring;
      for (int k = 0; k < kSegments; ++k) {
        const double a0 = 6.283185307179586 * k / kSegments, a1 = 6.283185307179586 * (k + 1) / kSegments;
        SDL_RenderLine(controlRenderer_, static_cast<float>(c.x + rr * std::cos(a0)),
                       static_cast<float>(c.y + rr * std::sin(a0)), static_cast<float>(c.x + rr * std::cos(a1)),
                       static_cast<float>(c.y + rr * std::sin(a1)));
      }
    }
    const SDL_Rect dot {c.x - 2, c.y - 2, 5, 5};
    SDL_RenderFillRect(controlRenderer_, &dot);
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);

    if (points.empty()) {
      SDL_Rect msg {pad.x + 4, pad.y + pad.h / 2 - uiScaled(10), pad.w - 8, uiScaled(20)};
      drawCenteredTextSafe(controlRenderer_, ix.labelFont, msg, "no speakers placed", pal.light);
    }
    objectPadDrawnRect_ = pad;
    quickButtons_.push_back({pad, QuickAction::AudioObjectPad,
                             "Where this cue stands in the room, the stage at the top: drag to move it"});
    // THE TABLE: each speaker the cue plays on, its level and its delay, as
    // a spatial desk lists its outputs. Three columns across the room's width.
    int ty = rowY + padH + uiScaled(4);
    const int rowH = std::max(uiScaled(16), (ix.labelFont ? TTF_GetFontHeight(ix.labelFont) : 0) + uiScaled(2));
    const int colW = pad.w / 3;
    for (const Row& row : table) {
      const SDL_Rect name {pad.x + 2, ty, colW * 3 / 2, rowH};
      const SDL_Rect level {pad.x + colW * 3 / 2, ty, colW * 3 / 4, rowH};
      const SDL_Rect delay {pad.x + colW * 9 / 4, ty, colW * 3 / 4, rowH};
      drawTextSafe(controlRenderer_, ix.labelFont, name, row.name, row.ink);
      drawCenteredTextSafe(controlRenderer_, ix.labelFont, level, row.level, row.ink);
      if (!row.delay.empty()) drawCenteredTextSafe(controlRenderer_, ix.labelFont, delay, row.delay, row.ink);
      ty += rowH;
    }
    return ty + uiScaled(6);
  }

  // A press in the room, and the drag after it: the cue goes where the
  // pointer is, and the engine hears it at once. Saved when it is let go.
  SDL_Rect objectPadRect_ {};
  SDL_Rect objectPadDrawnRect_ {};   // where it was last drawn, for OBJECT PAD
  bool objectPadDragging_ = false;

  void objectPadDragTo(int x, int y) {
    const int d = project_.focusedDeckIndex;
    if (d < 0 || d >= static_cast<int>(project_.decks.size())) return;
    Deck& deck = project_.decks[static_cast<std::size_t>(d)];
    if (deck.selectedIndex < 0 || deck.selectedIndex >= static_cast<int>(deck.cues.size())) return;
    Cue& cue = deck.cues[static_cast<std::size_t>(deck.selectedIndex)];
    stopObjectGlide(deck.runtimeKey, cue.id);
    objectsMovedLive_.erase(cue.id);
    const deckboy::objectaudio::Point at = padToRoom(objectPadRect_, x, y);
    cue.audioObject.x = at.x;
    cue.audioObject.y = at.y;
    pushCueObject(d, deck.selectedIndex);
  }

  void endObjectPadDrag() {
    if (!objectPadDragging_) return;
    objectPadDragging_ = false;
    markProjectDirty();
  }

  // ── the wire ──────────────────────────────────────────────────────────────

  // A whole number or a decimal and nothing after it: "front" was 0, the
  // middle of the room, and answered OK.
  static bool roomNumber(const std::string& text, double& out) {
    char* end = nullptr;
    out = deckboy::core::utils::finiteStrtod(text.c_str(), &end);
    return end != text.c_str() && *end == '\0';
  }

  // SPEAKER                            -> where each output stands
  // SPEAKER <name> AT <x> <y> [<x> <y>] -> place it (a pair takes two points)
  // SPEAKER <name> OFF                 -> out of the room
  // SPEAKER LAYOUT                     -> every output into the layout
  // SPEAKER ROOM [<width> <depth>]     -> the room's size, in metres
  // SPEAKER DELAY [ON|OFF]             -> each speaker delayed by its distance
  // x and y run -100..100: left to right, and the back of the room to the stage.
  void handleSpeakerCommand(const std::vector<std::string>& parts) {
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
    if (sub.empty() || sub == "LIST") {
      remoteCommandDetail_ = speakersReport();
      return;
    }
    if (sub == "DELAY" || sub == "DELAYS") {
      const std::string to = parts.size() > 2 ? toUpper(parts[2]) : std::string();
      if (to == "ON" || to == "OFF") {
        project_.audioRoomDelays = to == "ON";
        markProjectDirty();
      } else if (!to.empty()) {
        failRemoteCommand("expected DELAY ON or OFF");
        return;
      }
      remoteCommandDetail_ = roomSizeLabel();
      return;
    }
    if (sub == "ROOM") {
      if (parts.size() >= 4) {
        double w = 0.0, d = 0.0;
        if (!roomNumber(parts[2], w) || !roomNumber(parts[3], d) || w < 1.0 || d < 1.0 || w > 1000.0 || d > 1000.0) {
          failRemoteCommand("the room is 1 to 1000 metres each way");
          return;
        }
        project_.audioRoomWidthM = static_cast<float>(w);
        project_.audioRoomDepthM = static_cast<float>(d);
        markProjectDirty();
      }
      remoteCommandDetail_ = roomSizeLabel();
      return;
    }
    if (sub == "LAYOUT") {
      if (project_.namedAudioOutputs.empty()) {
        failRemoteCommand("no named outputs (OUTPUTS ADD makes one)");
        return;
      }
      layOutSpeakers(true);
      remoteCommandDetail_ = speakersReport();
      return;
    }
    // The name runs up to AT or OFF, so it can hold spaces.
    std::size_t verb = 1;
    while (verb < parts.size() && toUpper(parts[verb]) != "AT" && toUpper(parts[verb]) != "OFF") ++verb;
    const std::string name = trim(joinParts(std::vector<std::string>(parts.begin() + 1,
                                                                     parts.begin() + static_cast<std::ptrdiff_t>(verb)), 0));
    if (verb >= parts.size() || name.empty()) {
      failRemoteCommand("expected <name> AT <x> <y>, <name> OFF or LAYOUT");
      return;
    }
    NamedAudioOutput* named = nullptr;
    for (NamedAudioOutput& o : project_.namedAudioOutputs) {
      if (o.name == name) named = &o;
    }
    if (!named) {
      failRemoteCommand("no output called " + name + " (OUTPUTS lists them)");
      return;
    }
    if (toUpper(parts[verb]) == "OFF") {
      named->placed = false;
      markProjectDirty();
      remoteCommandDetail_ = name + ": not placed";
      return;
    }
    const std::size_t numbers = parts.size() - verb - 1;
    if (numbers != 2 && !(numbers == 4 && named->width >= 2)) {
      failRemoteCommand(named->width >= 2 ? "a pair takes <x> <y> for both, or <xL> <yL> <xR> <yR>"
                                          : "one channel takes <x> <y>");
      return;
    }
    std::array<float, 4> v {};
    for (std::size_t i = 0; i < numbers; ++i) {
      double number = 0.0;
      if (!roomNumber(parts[verb + 1 + i], number)) {
        failRemoteCommand("\"" + parts[verb + 1 + i] + "\" is not a number (-100 to 100)");
        return;
      }
      v[i] = deckboy::objectaudio::clampRoom(static_cast<float>(number / 100.0));
    }
    if (numbers == 2 && named->width >= 2) {
      // One point for a pair: its two speakers either side of it, a fifth of
      // the room apart, as a pair on one stand or one truss is.
      named->speakerX = {deckboy::objectaudio::clampRoom(v[0] - 0.2f), deckboy::objectaudio::clampRoom(v[0] + 0.2f)};
      named->speakerY = {v[1], v[1]};
    } else {
      named->speakerX = {v[0], numbers == 4 ? v[2] : v[0]};
      named->speakerY = {v[1], numbers == 4 ? v[3] : v[1]};
    }
    named->placed = true;
    markProjectDirty();
    remoteCommandDetail_ = speakersReport();
  }

  // A move that comes many times a second (a tracker over ADM-OSC, a drag)
  // reaches the engine at once and is saved once it stops: the show file and
  // the undo list get the place it came to rest, not every step on the way.
  Uint64 objectSaveDueMs_ = 0;

  void saveObjectSoon() { objectSaveDueMs_ = SDL_GetTicks() + 400; }

  void serviceObjectSave() {
    if (objectSaveDueMs_ != 0 && SDL_GetTicks() >= objectSaveDueMs_) {
      objectSaveDueMs_ = 0;
      markProjectDirty();
    }
  }

  // OBJECT                        -> the selected cue's place in the room
  // OBJECT ON | OFF
  // OBJECT AT <x> <y> [<seconds>] -> put it there, or glide there
  // OBJECT X <x> | Y <y>          -> one coordinate
  // OBJECT AED <azimuth> <elevation> <distance 0-100>, AZIM <degrees>, DIST <0-100>
  //                               -> by direction from the middle of the room, as
  //                                  ADM counts it (0 the stage, positive to the left)
  // OBJECT SPREAD <0-100>         -> a point .. a side of the room
  // OBJECT STOP                   -> stop a glide where it is
  // OBJECT PLAYLIST <n> ...       -> any of these on the cue playing on playlist n
  //                                  (its selected cue when nothing plays): what
  //                                  ADM-OSC's /adm/obj/<n>/... arrives as
  void handleObjectCommand(std::vector<std::string> parts) {
    int d = project_.focusedDeckIndex;
    bool byPlaylist = false;
    if (parts.size() >= 3 && toUpper(parts[1]) == "PLAYLIST") {
      d = std::atoi(parts[2].c_str()) - 1;
      byPlaylist = true;
      parts.erase(parts.begin() + 1, parts.begin() + 3);
      if (d < 0 || d >= static_cast<int>(project_.decks.size())) {
        failRemoteCommand("no playlist " + std::to_string(d + 1));
        return;
      }
    }
    if (d < 0 || d >= static_cast<int>(project_.decks.size())) {
      failRemoteCommand("no deck");
      return;
    }
    Deck& deck = project_.decks[static_cast<std::size_t>(d)];
    int ci = deck.selectedIndex;
    if (byPlaylist && deck.activeIndex >= 0 && deck.activeIndex < static_cast<int>(deck.cues.size())) {
      ci = deck.activeIndex;
    }
    if (ci < 0 || ci >= static_cast<int>(deck.cues.size())) {
      failRemoteCommand("select a cue first");
      return;
    }
    Cue& cue = deck.cues[static_cast<std::size_t>(ci)];
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
    static const std::set<std::string> kWithNumbers {"AT", "X", "Y", "AED", "AZIM", "DIST", "SPREAD"};
    for (std::size_t i = 2; kWithNumbers.count(sub) != 0 && i < parts.size(); ++i) {
      double ignored = 0.0;
      if (!roomNumber(parts[i], ignored)) {
        failRemoteCommand("\"" + parts[i] + "\" is not a number");
        return;
      }
    }
    auto number = [&](std::size_t i) {
      double v = 0.0;
      return i < parts.size() && roomNumber(parts[i], v) ? v : 0.0;
    };
    // Placing it is turning it on; with no named outputs there is no room.
    auto ensureOn = [&]() {
      if (cue.audioObject.on) return true;
      if (project_.namedAudioOutputs.empty()) {
        failRemoteCommand("no named outputs to make a room of (OUTPUTS ADD makes one)");
        return false;
      }
      setCueObjectOn(cue, true);
      markProjectDirty();
      return true;
    };
    auto moveTo = [&](float x, float y) {
      stopObjectGlide(deck.runtimeKey, cue.id);
      objectsMovedLive_.insert(cue.id);
      cue.audioObject.x = deckboy::objectaudio::clampRoom(x);
      cue.audioObject.y = deckboy::objectaudio::clampRoom(y);
      pushCueObject(d, ci);
      saveObjectSoon();
      remoteCommandDetail_ = cueObjectReport(deck, cue);
    };
    if (sub.empty()) {
      remoteCommandDetail_ = cueObjectReport(deck, cue);
      return;
    }
    if (sub == "PAD") {
      // Tests: where the inspector last drew the room, to CLICK in it.
      remoteCommandDetail_ = std::to_string(objectPadDrawnRect_.x) + "," + std::to_string(objectPadDrawnRect_.y) +
                             " " + std::to_string(objectPadDrawnRect_.w) + "x" + std::to_string(objectPadDrawnRect_.h);
      return;
    }
    if (sub == "ON" || sub == "OFF") {
      if (sub == "ON" && project_.namedAudioOutputs.empty()) {
        failRemoteCommand("no named outputs to make a room of (OUTPUTS ADD makes one)");
        return;
      }
      setCueObjectOn(cue, sub == "ON");
      if (sub == "OFF") stopObjectGlide(deck.runtimeKey, cue.id);
      markProjectDirty();
      remoteCommandDetail_ = cueObjectReport(deck, cue);
      return;
    }
    if (sub == "STOP") {
      stopObjectGlide(deck.runtimeKey, cue.id);
      markProjectDirty();
      remoteCommandDetail_ = cueObjectReport(deck, cue);
      return;
    }
    if (sub == "SPREAD" && parts.size() >= 3) {
      cue.audioObject.spread = std::clamp(static_cast<float>(number(2)) / 100.0f, 0.0f, 1.0f);
      pushCueObject(d, ci);
      saveObjectSoon();
      remoteCommandDetail_ = cueObjectReport(deck, cue);
      return;
    }
    if ((sub == "X" || sub == "Y") && parts.size() >= 3) {
      if (!ensureOn()) return;
      const float v = static_cast<float>(number(2)) / 100.0f;
      moveTo(sub == "X" ? v : cue.audioObject.x, sub == "Y" ? v : cue.audioObject.y);
      return;
    }
    if ((sub == "AED" && parts.size() >= 5) || ((sub == "AZIM" || sub == "DIST") && parts.size() >= 3)) {
      if (!ensureOn()) return;
      constexpr double kDegrees = 3.14159265358979323846 / 180.0;
      // Where it is now, as a direction and a distance from the middle.
      double azimuth = std::atan2(-cue.audioObject.x, cue.audioObject.y) / kDegrees;
      double distance = std::min(1.0, std::hypot(static_cast<double>(cue.audioObject.x), cue.audioObject.y));
      if (sub == "AED") { azimuth = number(2); distance = number(4) / 100.0; }
      else if (sub == "AZIM") azimuth = number(2);
      else distance = number(2) / 100.0;
      distance = std::clamp(distance, 0.0, 1.0);
      moveTo(static_cast<float>(-std::sin(azimuth * kDegrees) * distance),
             static_cast<float>(std::cos(azimuth * kDegrees) * distance));
      return;
    }
    if (sub == "AT" && (parts.size() == 4 || parts.size() == 5)) {
      const float x = deckboy::objectaudio::clampRoom(static_cast<float>(number(2)) / 100.0f);
      const float y = deckboy::objectaudio::clampRoom(static_cast<float>(number(3)) / 100.0f);
      const double seconds = parts.size() == 5 ? number(4) : 0.0;
      if (!ensureOn()) return;
      if (seconds > 0.0) {
        stopObjectGlide(deck.runtimeKey, cue.id);
        objectsMovedLive_.insert(cue.id);
        ObjectGlide g;
        g.deckKey = deck.runtimeKey;
        g.cueId = cue.id;
        g.fromX = cue.audioObject.x;
        g.fromY = cue.audioObject.y;
        g.toX = x;
        g.toY = y;
        g.startMs = SDL_GetTicks();
        g.seconds = std::min(seconds, 3600.0);
        objectGlides_.push_back(g);
        remoteCommandDetail_ = cueObjectReport(deck, cue);
      } else {
        moveTo(x, y);
      }
      return;
    }
    failRemoteCommand("expected ON, OFF, AT <x> <y> [<seconds>], X, Y, AED, AZIM, DIST, SPREAD <0-100> or STOP");
  }
