// ============================================================================
// app_render_main.ipp — Main control window rendering.
//
// Renders the primary Deckboy control window UI, the largest rendering file
// (~2600 lines). Organized into nested panel areas:
//
//   renderMainPanel()           — top-level split: program area + inspector
//   renderDeckPanel()           — cue list with scrollable rows
//   renderDeckPanelCueRow()     — individual cue row (color chip, name, status)
//   renderDeckTransportPanel()  — timeline scrubber, play/stop/seek controls
//   renderDeckInfoBar()         — deck name, BPM, time display
//   renderMonitorsPanel()       — output preview tiles in monitors window
//   renderControlWindow()       — entry point: composes all panels
//
// Layout uses VerticalLayout/HorizontalLayout from render/layout.hpp.
// Drawing uses Primitives and TextRenderer from render/*.hpp.
// All button hit-rects are stored in member vectors for input dispatch.
//
// Part of class App — included inside the class body in main.cpp.
// Do NOT compile this file separately.
// ============================================================================

  // A hovering "terminal face friend" (BMO-style) drawn straight onto the dark
  // program monitor — the monitor itself is the screen. Animates continuously
  // and smoothly (no state snaps), Balatro-style: a gentle overall hover + a
  // small whole-face tilt/rock, and on top of that EACH element (each eye, the
  // mouth) drifts and breathes on its own phase, so they float semi-
  // independently. Plus eased squish-blinks and orbiting twinkle-stars.
  // Glowing + theme-tinted; up until the first clip loads this session.
  // overrideTip replaces the rotating hint line, so the same face can front
  // other waits (the media encoder) without inventing a second mascot.
  // ── THE VJ BOX ────────────────────────────────────────────────────────────
  //
  // In VJ mode with nothing taken there are three empty panes -- A, the
  // programme, and B -- and the startup mascot was drawn ONCE across the whole
  // area, so a single face straddled both dividers and read as a rendering
  // fault rather than a character.
  //
  // Three faces instead, one to a pane, and they talk to each other: a booth
  // full of hecklers who have seen every set you are about to play. Statler and
  // Waldorf, if the balcony were a video desk.
  //
  // They are drawn ONLY where there is nothing to show. The instant a deck has
  // a picture the pane is a picture -- nobody wants a cartoon over their
  // programme.
  //
  // Deliberately not the startup mascot with a different hat: that one is a
  // friendly assistant and these three are not friendly. Different eyes,
  // different mouths, different rhythm.
  static const char* vjHecklerLine(int who, int index) {
    // Six each, so a pane does not repeat inside a set. The jokes are about
    // VJing because the person reading them is a VJ waiting for a cue to load.
    static const char* kA[] = {
      "deck A. empty, like the promoter's promises.",
      "you know you have to LOAD something?",
      "in my day we had one projector. and it was broken.",
      "still nothing. bold choice.",
      "the beat drops in four. no pressure.",
      "i have seen better. i have seen worse. mostly worse.",
    };
    static const char* kMid[] = {
      "programme out: absolutely nothing. crisp though.",
      "that is the cleanest mix you have ever done.",
      "no clips, no clipping. i call that a win.",
      "the crowd is going mild.",
      "hold this shot. it is your best work.",
      "black is a look. it is not much of a set.",
    };
    static const char* kB[] = {
      "deck B, reporting for duty. no duty found.",
      "i could crossfade this into nothing and improve it.",
      "two empty decks. a matched pair.",
      "press I. i will wait. i have nothing else on.",
      "somewhere a VU meter is asleep.",
      "if you drop this now it lands silently.",
    };
    const int n = 6;
    const int i = ((index % n) + n) % n;
    return who == 0 ? kA[i] : (who == 1 ? kMid[i] : kB[i]);
  }

  // Returns false when the pane is too small to hold a face, so the caller can
  // fall back to plain text instead of drawing nothing at all.
  bool drawVjHeckler(const SDL_Rect& area, Uint64 nowMs, int who) {
    if (area.w < 80 || area.h < 70) {
      return false;   // no room to be funny in
    }
    TTF_Font* font = fontSmall_;
    const double t = static_cast<double>(nowMs) / 1000.0;
    // Each one on its own clock, so they bob out of step like three people
    // rather than one animation drawn three times.
    const double phase = who * 2.1;

    // DRAWN ON A DEEP PANEL, SO THE INK IS pal.light.
    //
    // First pass used pal.fg, which is the on-BODY ink -- right for the shell,
    // and all but invisible against the dark preview pane. The startup mascot
    // has always used pal.light here, for exactly this reason.
    const SDL_Color ink = pal.light;
    const SDL_Color soft {ink.r, ink.g, ink.b, 200};

    // -- The line, laid out first --------------------------------------------
    //
    // These panes are NARROW -- a third of the monitor each -- so a joke on one
    // line ellipsized down to "the beat drop...", which is not a joke. It wraps
    // instead, and whatever it needs comes off the face's share rather than the
    // other way round.
    constexpr Uint64 kLineMs = 7000;
    constexpr Uint64 kStagger = 2300;
    const Uint64 clock = nowMs + static_cast<Uint64>(who) * kStagger;
    const std::string full = vjHecklerLine(who, static_cast<int>(clock / kLineMs));
    const std::size_t shown =
      std::min<std::size_t>(full.size(), static_cast<std::size_t>((clock % kLineMs) / 34));

    // MEASURE AGAINST WHAT THE DRAW WILL ACTUALLY ALLOW.
    //
    // drawCenteredTextSafe insets the rect it is handed and then ellipsizes to
    // what remains, so wrapping to the full width got every line ellipsized a
    // second time -- "the beat drops..." over "four. no pressu...", which is
    // both halves of the joke ruined. Wrap to the inner width, draw into the
    // outer one.
    const int textW = area.w - 10;
    const int wrapW = area.w - 24;
    std::vector<std::string> wrapped;
    if (font) {
      // Greedy word wrap over the WHOLE line, not just the typed part, so the
      // block does not reflow under the reader as it types.
      std::string line;
      std::size_t pos = 0;
      while (pos <= full.size()) {
        const std::size_t space = full.find(' ', pos);
        const std::string word = full.substr(
          pos, space == std::string::npos ? std::string::npos : space - pos);
        const std::string trial = line.empty() ? word : line + " " + word;
        int tw = 0;
        textSizeShown(font, trial.c_str(), 0, &tw, nullptr);
        if (tw > wrapW && !line.empty()) {
          wrapped.push_back(line);
          line = word;
        } else {
          line = trial;
        }
        if (space == std::string::npos) {
          break;
        }
        pos = space + 1;
      }
      if (!line.empty()) {
        wrapped.push_back(line);
      }
    }
    const int lineH = font ? std::max(13, textLineHeight(font)) : 0;
    // Never let the words take more than half the pane; the character has to
    // fit above them.
    const int maxLines = wrapped.empty() ? 0
      : std::max(1, std::min<int>(static_cast<int>(wrapped.size()),
                                  (area.h / 2) / std::max(1, lineH)));
    const int textH = maxLines * lineH + (maxLines > 0 ? 6 : 0);

    // -- The face, in what is left -------------------------------------------
    const SDL_Rect stage {area.x, area.y, area.w, std::max(40, area.h - textH)};
    const int unit = std::clamp(std::min(stage.w, stage.h) / 6, 5, 26);
    const int cx = stage.x + stage.w / 2
                 + static_cast<int>(std::lround(std::sin(t * 0.7 + phase) * 2.0));
    const int cy = stage.y + stage.h / 2
                 + static_cast<int>(std::lround(std::sin(t * 1.1 + phase) * 1.5));

    // Blink on each character's own timer, so they never all shut at once.
    const double bp = std::fmod(t + who * 1.7, 3.4 + who * 0.4);
    double open = 1.0;
    if (bp < 0.16) {
      open = 1.0 - 0.9 * std::sin(bp / 0.16 * 3.14159265358979);
    }

    const int eyeGap = unit * 3;
    auto dot = [&](int ox, int oy, int w, int h, SDL_Color c) {
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
      Primitives::fillRect(controlRenderer_,
                           SDL_Rect{cx + ox, cy + oy, std::max(1, w), std::max(1, h)}, c);
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
    };

    if (who == 0) {
      // THE SCEPTIC. Tall narrow eyes, one brow up, mouth a flat line.
      const int eh = std::max(2, static_cast<int>(unit * 1.5 * open));
      const int ew = std::max(3, unit * 2 / 3);
      dot(-eyeGap / 2 - ew / 2, -unit - eh / 2, ew, eh, ink);
      dot(eyeGap / 2 - ew / 2, -unit - eh / 2, ew, eh, ink);
      // The raised brow does the whole job; it lifts a little as it judges you.
      const int brow = static_cast<int>(std::lround(std::sin(t * 0.9) * 2.0));
      dot(eyeGap / 2 - unit / 2, -unit * 2 - unit / 2 + brow, unit, std::max(2, unit / 4), soft);
      dot(-unit, unit, unit * 2, std::max(2, unit / 4), ink);
    } else if (who == 1) {
      // THE ENTHUSIAST. Small round eyes and a wide grin that keeps going even
      // when there is nothing at all to be pleased about.
      const int eh = std::max(2, static_cast<int>(unit * 0.9 * open));
      const int ew = std::max(3, unit / 2);
      dot(-eyeGap / 2 - ew / 2, -unit - eh / 2, ew, eh, ink);
      dot(eyeGap / 2 - ew / 2, -unit - eh / 2, ew, eh, ink);
      const int span = unit * 3;
      const int nib = std::max(2, unit / 3);
      for (int i = 0; i <= 10; ++i) {
        const double f = static_cast<double>(i) / 10.0 * 2.0 - 1.0;
        dot(static_cast<int>(f * span / 2) - nib / 2,
            static_cast<int>(unit * 0.6 + (1.0 - f * f) * unit * 0.9), nib, nib, ink);
      }
    } else {
      // THE GRUMP. Heavy lids, moustache, mouth turned down at the corners.
      const int eh = std::max(2, static_cast<int>(unit * 1.1 * open));
      const int ew = std::max(3, unit * 2 / 3);
      dot(-eyeGap / 2 - ew / 2, -unit - eh / 2, ew, eh, ink);
      dot(eyeGap / 2 - ew / 2, -unit - eh / 2, ew, eh, ink);
      // Lids sit ON the eyes, which is what makes it read as unimpressed
      // rather than asleep.
      const int lid = std::max(2, unit / 3);
      dot(-eyeGap / 2 - ew / 2, -unit - eh / 2, ew, lid, soft);
      dot(eyeGap / 2 - ew / 2, -unit - eh / 2, ew, lid, soft);
      dot(-unit * 3 / 2, unit / 3, unit * 3, std::max(2, unit / 3), soft);   // moustache
      const int span = unit * 5 / 2;
      const int nib = std::max(2, unit / 3);
      for (int i = 0; i <= 8; ++i) {
        const double f = static_cast<double>(i) / 8.0 * 2.0 - 1.0;
        dot(static_cast<int>(f * span / 2) - nib / 2,
            static_cast<int>(unit * 1.5 - (1.0 - f * f) * unit * 0.5), nib, nib, ink);
      }
    }

    // -- The words -----------------------------------------------------------
    if (maxLines > 0) {
      // Draw only as much of the wrapped block as has been typed, counted
      // character-for-character against the lines already laid out.
      std::size_t budget = shown;
      int y = area.y + area.h - textH + 3;
      for (int i = 0; i < maxLines; ++i) {
        const std::string& lineText = wrapped[static_cast<std::size_t>(i)];
        const std::size_t take = std::min(budget, lineText.size());
        if (take > 0) {
          std::string piece = lineText.substr(0, take);
          if (take < lineText.size() && (nowMs / 320) % 2) {
            piece += "_";
          }
          SDL_Rect where {area.x + 5, y, textW, lineH};
          drawCenteredTextSafe(controlRenderer_, font, where, piece, soft);
        }
        budget -= take;
        if (budget > 0) {
          budget -= 1;   // the space the wrap consumed between lines
        }
        y += lineH;
      }
    }
    return true;
  }


  // ---- WHAT THE FACE SAYS WHEN YOU ARE READING A TIP ---------------------
  //
  // A tip says what a button IS. This says what it is FOR -- the next thing
  // worth knowing once you have read the label, which is the part a one-line
  // tooltip has no room for.
  //
  // Matched on a distinctive word from the tip rather than on a control id, so
  // it works for every tip source in the app -- bottom bar, toolbar, cue-row
  // toggles, inspector quick actions -- without a registry to keep in step.
  // No match means no advice, and the face goes back to its own thoughts.
  static const char* mascotAdviceForTip(const std::string& tip) {
    struct Advice { const char* needle; const char* line; };
    static const Advice kAdvice[] = {
      {"import media",     "drop a folder in too - it reads the whole tree"},
      {"source cue",       "cameras, windows, NDI, screens - all live sources"},
      {"pattern cue",      "test cards and generators - no file needed"},
      {"take selected",    "space bar does this too, without moving your hand"},
      {"stop active",      "stops the cue. ESC stops EVERYTHING"},
      {"rewind",           "back to the in point, not to zero"},
      {"picture off",      "the safe one: audio and playback keep running"},
      {"fade out, drop",   "the thorough one. blackout is the reversible one"},
      {"write back over",  "save as makes a new file instead"},
      {"NEW file",         "for a copy before you change something risky"},
      {"portable folder",  "this is what you carry to the venue"},
      {"empty show",       "the show on disk is untouched until you save"},
      {"fade in",          "per cue. the deck has its own default too"},
      {"fade out",         "stills hold instead - a fade would dip the frame"},
      {"loop",             "loops between the in and out points, not the file"},
      {"hold on last",     "the frame stays up. good for slides"},
      {"cue audio",        "gain, pan and normalise live in the inspector"},
      {"no audio",         "this clip has no audio track to enable"},
      {"seek",             "drag to scrub. the audio follows"},
      {"normalize",        "AUDIONORM ALL matches the whole playlist at once"},
    };
    for (const Advice& advice : kAdvice) {
      if (tip.find(advice.needle) != std::string::npos) {
        return advice.line;
      }
    }
    return nullptr;
  }

  // ── THE MONITOR IS A MONITOR, NOT A RECTANGLE ────────────────────────────
  //
  // The biggest element in the interface was the plainest: a flat fill with a
  // picture pasted on it and no suggestion that the picture sits INSIDE
  // anything. Everything else in this app has depth -- the panels are framed,
  // the buttons are raised -- so the monitor read as the one unfinished
  // surface.
  //
  // Three things, in the order the eye notices them:
  //
  //   1. A RECESSED BEZEL. Dark along the top and left, light along the bottom
  //      and right: the oldest trick there is for "this is set into the
  //      surface", and the same lighting the raised controls use, inverted.
  //   2. CORNER TICKS at the picture's own corners, which is what a broadcast
  //      monitor draws and what makes a letterboxed picture read as framed
  //      rather than as floating in a void.
  //
  //   3. A FINE DOT FIELD in the surround. The first attempt was a lattice of
  //      lines on an 18-pixel pitch and it looked like graph paper -- James's
  //      verdict was "ug as fug" and he was right. The pitch is the whole
  //      thing: at four pixels it stops reading as LINES and starts reading as
  //      a surface, which is the difference between texture and pattern.
  //
  //      Dots rather than lines, because this application calls itself a
  //      dot-matrix cue deck and the one texture it should own is that one.
  //      Drawn BEFORE the picture, so it only ever shows in the letterbox
  //      surround -- never over somebody's content, which would be competing
  //      with the thing you are actually looking at.
  //
  //      One SDL_RenderPoints call, off a point list rebuilt only when the
  //      rect changes. A fillRect per dot would be seventeen thousand draw
  //      calls a frame.
  //
  // All of it is drawn from the theme's own roles, so a terminal theme stays a
  // terminal theme and nothing here has an opinion the colourway did not.
  void drawMonitorBezel(const SDL_Rect& inner, bool lit) {
    if (inner.w < 8 || inner.h < 8) {
      return;
    }
    const int depth = std::max(2, uiScaled(3));

    // 3. The dot field first, so the recess and the picture sit on top of it.
    {
      const int pitch = std::max(3, uiScaled(4));
      if (monitorDotsRect_.x != inner.x || monitorDotsRect_.y != inner.y ||
          monitorDotsRect_.w != inner.w || monitorDotsRect_.h != inner.h ||
          monitorDotsPitch_ != pitch) {
        monitorDotsRect_ = inner;
        monitorDotsPitch_ = pitch;
        monitorDots_.clear();
        monitorDots_.reserve(static_cast<std::size_t>((inner.w / pitch + 1)) *
                             static_cast<std::size_t>((inner.h / pitch + 1)));
        // Offset every other row by half a pitch: a square lattice still reads
        // as rows and columns, and the whole point is that it should not read
        // as anything but a surface.
        int row = 0;
        for (int y = inner.y; y < inner.y + inner.h; y += pitch, ++row) {
          const int shift = (row % 2) ? pitch / 2 : 0;
          for (int x = inner.x + shift; x < inner.x + inner.w; x += pitch) {
            monitorDots_.push_back(SDL_FPoint {static_cast<float>(x),
                                               static_cast<float>(y)});
          }
        }
      }
      if (!monitorDots_.empty()) {
        SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
        // A four-pixel pitch can carry far more alpha than an eighteen-pixel
        // one before it reads as pattern: at 14 it was invisible at 1:1, which
        // is not restraint, it is nothing. These read as a surface.
        SDL_SetRenderDrawColor(controlRenderer_, pal.mid.r, pal.mid.g, pal.mid.b,
                               lit ? 34 : 46);
        SDL_RenderPoints(controlRenderer_, monitorDots_.data(),
                         static_cast<int>(monitorDots_.size()));
        SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
      }
    }

    // 1. The recess. Drawn OUTSIDE the picture area so it never eats a pixel
    //    of the preview -- the whole point is that the picture is untouched.
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    for (int i = 1; i <= depth; ++i) {
      const std::uint8_t fade =
        static_cast<std::uint8_t>(std::max(0, 150 - (i - 1) * (150 / depth)));
      const SDL_Color shade {pal.deep.r, pal.deep.g, pal.deep.b, fade};
      const SDL_Color light {pal.light.r, pal.light.g, pal.light.b,
                             static_cast<std::uint8_t>(fade / 3)};
      // Top and left in shadow; bottom and right catching the light.
      Primitives::fillRect(controlRenderer_,
                           SDL_Rect {inner.x - i, inner.y - i, inner.w + i * 2, 1}, shade);
      Primitives::fillRect(controlRenderer_,
                           SDL_Rect {inner.x - i, inner.y - i, 1, inner.h + i * 2}, shade);
      Primitives::fillRect(controlRenderer_,
                           SDL_Rect {inner.x - i, inner.y + inner.h + i - 1,
                                     inner.w + i * 2, 1}, light);
      Primitives::fillRect(controlRenderer_,
                           SDL_Rect {inner.x + inner.w + i - 1, inner.y - i, 1,
                                     inner.h + i * 2}, light);
    }
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
  }

  // The corner ticks, drawn AFTER the picture so they frame it rather than
  // hiding under it. Given the picture's own rect, not the monitor's, so a
  // letterboxed 4:3 clip is framed where it actually is.
  void drawMonitorCornerTicks(const SDL_Rect& picture, bool lit) {
    if (picture.w < 24 || picture.h < 24) {
      return;
    }
    const int len = std::clamp(std::min(picture.w, picture.h) / 12,
                               uiScaled(8), uiScaled(22));
    const int thick = std::max(1, uiScaled(2));
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    const SDL_Color tick {pal.light.r, pal.light.g, pal.light.b,
                          static_cast<std::uint8_t>(lit ? 120 : 70)};
    const int x0 = picture.x, y0 = picture.y;
    const int x1 = picture.x + picture.w, y1 = picture.y + picture.h;
    // Four corners, two strokes each, drawn just inside the picture.
    const SDL_Rect strokes[] = {
      {x0, y0, len, thick},                 {x0, y0, thick, len},
      {x1 - len, y0, len, thick},           {x1 - thick, y0, thick, len},
      {x0, y1 - thick, len, thick},         {x0, y1 - len, thick, len},
      {x1 - len, y1 - thick, len, thick},   {x1 - thick, y1 - len, thick, len},
    };
    for (const SDL_Rect& r : strokes) {
      Primitives::fillRect(controlRenderer_, r, tick);
    }
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
  }

  // ── THE MULTIVIEW ─────────────────────────────────────────────────────
  //
  // The programme, then every playlist, in one grid where the single monitor
  // used to be. With playlists LAYERED onto an output the composite cannot
  // tell you what any one of them is doing -- which is the whole reason this
  // exists: "each deck needs its own preview too, no?"
  //
  // AND THE LAYER FADER LIVES HERE. Each deck's playlistOpacity is what
  // decides how much of that layer you see, and it had been a thin strip at
  // the bottom of the playlist column, which was fine when it was a deck dim
  // and is not fine now that it is the layer mixer. On the tile it sits under
  // the picture it controls, which is where a mixer puts a fader.
  //
  // Returns false when there is nothing to multi-view, so the caller draws
  // the ordinary monitor.
  // ONE MONITOR WINDOW: a picture (programme, a playlist, the next cue, an
  // output, the clock or scopes) with its label, fader, tally and, in the
  // multiview, its menu chip and hit regions. Split out of renderMultiview
  // (2026-11-24) so a desk layout can put a monitor anywhere; inMultiview
  // false draws the same window without the multiview's clickable parts.
  void drawMonitorTile(const SDL_Rect& tile, const MultiviewTile& tile0, int deckIndex,
                       bool inMultiview, int labelH, int faderH) {
    const bool isProgramme = deckIndex == -1;
    const MultiviewFeed feed = multiviewTileFeed(tile0);
    const bool isEmptyTile = feed == MultiviewFeed::None || feed == MultiviewFeed::Missing;
    const bool focused = deckIndex >= 0 && deckIndex == project_.focusedDeckIndex;

    drawUIPanel(tile, pal.deep, pal.deep, focused ? pal.light : pal.mid);

    // The picture, letterboxed into what is left above the label.
    const bool hasFader = deckIndex >= 0;
    SDL_Rect pic {tile.x + uiScaled(2), tile.y + uiScaled(2),
                  tile.w - uiScaled(4),
                  tile.h - (tile0.label ? labelH : 0) -
                    (hasFader ? faderH : 0) - uiScaled(5)};
    SDL_Texture* tex = nullptr;
    int texW = 0;
    int texH = 0;
    if (isProgramme) {
      tex = controlPreviewTex_;
      texW = controlPreviewTexW_;
      texH = controlPreviewTexH_;
    } else if (deckIndex >= 0 &&
               deckIndex < static_cast<int>(deckPreviewTex_.size())) {
      tex = deckPreviewTex_[deckIndex].tex;
      texW = deckPreviewTex_[deckIndex].w;
      texH = deckPreviewTex_[deckIndex].h;
    }
    if (feed == MultiviewFeed::Next && pic.w > 0 && pic.h > 0) {
      // The still from the playlist row when there is one, then what it is.
      int nextDeck = -1, nextCueIndex = -1;
      const Cue* next = multiviewNextCue(&nextDeck, &nextCueIndex);
      if (next) {
        tex = cueRowStillTexture(*next);
        if (!tex && (next->kind == CueKind::Video || next->kind == CueKind::Image)) {
          wantCueStill(cueVisualCacheKey(*next), nextDeck, nextCueIndex);
        }
        if (tex) {
          float tw = 0.0f, th = 0.0f;
          SDL_GetTextureSize(tex, &tw, &th);
          texW = static_cast<int>(tw);
          texH = static_cast<int>(th);
        }
      }
      if (!tex) {
        drawCenteredTextSafe(controlRenderer_, fontBase_, pic,
                             next ? next->name : std::string("nothing follows"), pal.fgSoft);
      }
    }
    if (multiviewTileIsScopes(tile0) && pic.w > 0 && pic.h > 0) {
      // The scopes themselves, small: every panel, no buttons.
      drawScopesDisplay(pic);
    } else if (feed == MultiviewFeed::Output && pic.w > 0 && pic.h > 0) {
      drawMultiviewOutputStack(multiviewTileOutput(tile0), pic);
    } else if (feed == MultiviewFeed::Clock && pic.w > 0 && pic.h > 0) {
      Primitives::fillRect(controlRenderer_, pic, SDL_Color {0, 0, 0, 255});
      drawCenteredTextSafe(controlRenderer_, fontLarge_ ? fontLarge_ : fontBase_, pic,
                           multiviewClockText(), pal.light);
    } else if (feed == MultiviewFeed::Next && !tex) {
      // Drawn above: its name.
    } else if (tex && texW > 0 && texH > 0 && pic.w > 0 && pic.h > 0) {
      const bool tileDeck = deckIndex >= 0 && feed != MultiviewFeed::Next;
      SDL_FRect dst = tilePictureRect(tileDeck ? deckIndex : -1, pic, texW, texH);
      const TileTransition tt = tileDeck ? beginTileTransition(deckIndex, pic) : TileTransition {};
      dst.x += static_cast<float>(tt.shift.x);
      dst.y += static_cast<float>(tt.shift.y);
      SDL_RenderTexture(controlRenderer_, tex, nullptr, &dst);
      if (tileDeck) endTileTransition(deckIndex, tt);
    } else if (deckIndex >= 0 && pic.w > 0 && pic.h > 0 &&
               activeCuePtr(deckIndex) &&
               activeCuePtr(deckIndex)->kind == CueKind::Text) {
      // THE SAME GAP AS THE MONITOR, in the second place that draws a
      // deck's picture. A text cue has no decoded frame, so a tile
      // showing a lower third said "no picture" -- which is where an
      // operator looks FIRST when several playlists are up.
      const MediaEngine* tileEngine = mediaEngineForDeck(deckIndex);
      renderTextCueIntoOutput(controlRenderer_, *activeCuePtr(deckIndex),
                              pic,
                              tileEngine ? tileEngine->position() : 0.0);
    } else if (isEmptyTile && pic.w > 0 && pic.h > 0) {
      // SAY WHAT TO DO WITH IT. An empty window used to read "empty", and
      // nothing on it said it could be clicked (James, 2026-11-04: "you can
      // add windows but not assign them to anything?").
      const int lineH = textLineHeight(fontSmall_);
      SDL_Rect top {pic.x, pic.y + pic.h / 2 - lineH, pic.w, lineH};
      SDL_Rect under {pic.x, pic.y + pic.h / 2, pic.w, lineH};
      // The short form where the long one would be cut off.
      std::string ask = "+ CHOOSE WHAT IT SHOWS";
      if (measuredTextWidth(fontSmall_, ask) > pic.w - uiScaled(8)) ask = "+ CHOOSE";
      drawCenteredTextSafe(controlRenderer_, fontSmall_, top,
                           feed == MultiviewFeed::Missing ? multiviewTileSourceLabel(tile0) : ask,
                           pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, under, "click this window", pal.fgSoft);
    } else if (pic.w > 0 && pic.h > 0) {
      drawCenteredTextSafe(controlRenderer_, fontSmall_, pic,
                           isProgramme ? "NO PROGRAMME" : "no picture", pal.dark);
    }

    // -- SAFE AREAS, PER WINDOW ------------------------------------
    //
    // Drawn on the PICTURE rect, which is the letterboxed frame rather
    // than the tile, or the marks would describe the furniture instead of
    // the image. 90% action safe and 80% title safe, the sizes every
    // other multiview draws, so what a director sees here matches what
    // they are used to seeing.
    if (tile0.safeAreas && pic.w > uiScaled(24) && pic.h > uiScaled(18)) {
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
      const int actionX = pic.w / 20;
      const int actionY = pic.h / 20;
      const int titleX = pic.w / 10;
      const int titleY = pic.h / 10;
      SDL_SetRenderDrawColor(controlRenderer_, 255, 255, 255, 90);
      SDL_Rect action {pic.x + actionX, pic.y + actionY,
                       pic.w - actionX * 2, pic.h - actionY * 2};
      SDL_RenderRect(controlRenderer_, &action);
      SDL_SetRenderDrawColor(controlRenderer_, 255, 220, 120, 110);
      SDL_Rect title {pic.x + titleX, pic.y + titleY,
                      pic.w - titleX * 2, pic.h - titleY * 2};
      SDL_RenderRect(controlRenderer_, &title);
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
    }

    // -- AND A METER, PER WINDOW -----------------------------------
    //
    // Down the right edge INSIDE the picture, so it costs no layout and
    // cannot push the image around when it is switched on mid-show.
    if (tile0.vuMeter && pic.w > uiScaled(20) && pic.h > uiScaled(20)) {
      const int meterW = std::max(2, uiScaled(4));
      SDL_Rect meter {pic.x + pic.w - meterW - 1, pic.y + 1,
                      meterW, pic.h - 2};
      Primitives::fillRect(controlRenderer_, meter, pal.deep);
      const double level = std::clamp(multiviewTileLevel01(tile0), 0.0, 1.0);
      const int litH = static_cast<int>(std::lround(meter.h * level));
      if (litH > 0) {
        SDL_Rect lit {meter.x, meter.y + meter.h - litH, meter.w, litH};
        // Green until it is loud, amber, then red -- the reading a
        // glance has to make is 'is that one too hot', and a single
        // colour cannot answer it.
        Primitives::fillRect(controlRenderer_, lit,
          level > 0.92 ? SDL_Color {220, 60, 50, 255}
          : level > 0.75 ? SDL_Color {230, 180, 60, 255}
                         : SDL_Color {70, 200, 110, 255});
      }
    }

    // The name, and for a playlist whether it is reaching anything.
    if (tile0.label) {
      SDL_Rect label {tile.x + uiScaled(3),
                      tile.y + tile.h - labelH - uiScaled(2),
                      tile.w - uiScaled(6), labelH};
      if (hasFader) {
        label.y -= faderH + uiScaled(1);
      }
      std::string name = multiviewTileSourceLabel(tile0);
      if (deckIndex >= 0) {
        name += "  " + playlistRoutingChipLabel(deckIndex);
      }
      drawTextSafe(controlRenderer_, fontSmall_, label,
                   ellipsizeToPixelWidth(fontSmall_, name, label.w),
                   focused ? pal.light : pal.fgSoft);
    }

    // ── THE LAYER FADER ─────────────────────────────────────────────
    if (hasFader) {
      SDL_Rect rail {tile.x + uiScaled(3), tile.y + tile.h - faderH - uiScaled(2),
                     tile.w - uiScaled(6), faderH};
      const float value = std::clamp(project_.decks[deckIndex].playlistOpacity,
                                     0.0f, 1.0f);
      drawUIPanel(rail, pal.tile, pal.deep, pal.mid);
      SDL_Rect filled {rail.x + 1, rail.y + 1,
                       std::max(0, static_cast<int>((rail.w - 2) * value)),
                       rail.h - 2};
      Primitives::fillRect(controlRenderer_, filled,
                           value > 0.98f ? pal.light : pal.mid);
      if (inMultiview) multiviewFaderRects_.push_back(rail);
    } else if (inMultiview) {
      multiviewFaderRects_.push_back(SDL_Rect {});
    }

    // TALLY: red round a window that is on air, green round the next cue,
    // the colours every switcher's multiview uses.
    const bool onAir = multiviewTileOnAir(tile0);
    if (onAir || feed == MultiviewFeed::Next) {
      const SDL_Color ink = onAir ? SDL_Color {220, 50, 45, 255} : SDL_Color {60, 200, 90, 255};
      const int t = std::max(2, uiScaled(2));
      Primitives::fillRect(controlRenderer_, SDL_Rect {tile.x, tile.y, tile.w, t}, ink);
      Primitives::fillRect(controlRenderer_, SDL_Rect {tile.x, tile.y + tile.h - t, tile.w, t}, ink);
      Primitives::fillRect(controlRenderer_, SDL_Rect {tile.x, tile.y, t, tile.h}, ink);
      Primitives::fillRect(controlRenderer_, SDL_Rect {tile.x + tile.w - t, tile.y, t, tile.h}, ink);
    }

    // THE WINDOW'S MENU, in its corner, so choosing what a window shows is
    // never only a right-click. A playlist window's click focuses that
    // playlist, so it needs a way in that is not the click.
    if (!inMultiview) return;   // a layout's monitor: no menu, no hit regions
    const int chipH = std::max(uiScaled(16), textLineHeight(fontSmall_) + uiScaled(2));
    const int chipW = std::max(uiScaled(26), measuredTextWidth(fontSmall_, "...") + uiScaled(10));
    SDL_Rect chip {tile.x + tile.w - chipW - uiScaled(4), tile.y + uiScaled(4), chipW, chipH};
    drawUIPanel(chip, pal.tile, pal.deep, pal.mid);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, chip, "...", pal.fg);
    multiviewChipRects_.push_back(chip);

    multiviewTileRects_.push_back(tile);
    multiviewTileDecks_.push_back(deckIndex);
  }

  bool renderMultiview(const SDL_Rect& area) {
    multiviewTileRects_.clear();
    multiviewTileDecks_.clear();
    multiviewFaderRects_.clear();
    const int deckCount = static_cast<int>(project_.decks.size());
    if (project_.multiviewMode == 0 || deckCount < 1 ||
        area.w < uiScaled(160) || area.h < uiScaled(120)) {
      return false;
    }
    // The programme, the playlists, and a trailing tile that makes another --
    // the same "never a dead end" rule the dashboard's grid follows, and the
    // answer to "a way for those decks to be added in the ui" being asked in
    // the one place where you are looking at all of them at once.
    // THE WINDOWS ARE A LIST NOW, not a count derived from the decks.
    // While nothing has been arranged the list IS the old automatic set, so
    // a show that never touches this looks exactly as it did.
    multiviewPlan_ = multiviewTilePlan();
    const bool canAdd = static_cast<int>(multiviewPlan_.size()) < kMaxMultiviewTiles;
    const int tileCount = static_cast<int>(multiviewPlan_.size()) + (canAdd ? 1 : 0);
    // WHERE EACH WINDOW GOES: the show's layout, from the one function the
    // output's multiview uses too (core/multiview_layout.hpp).
    const int gap = uiScaled(4);
    const auto placed = deckboy::multiview::layoutWindows(
      project_.multiviewLayout, tileCount, {area.x, area.y, area.w, area.h}, gap);
    // Too small to be a picture: the single monitor is better. The even grid
    // keeps the size it always fell back at; a layout with big windows lets
    // its small ones be smaller, since the big ones carry the picture.
    const bool grid = project_.multiviewLayout == deckboy::multiview::Layout::Grid;
    for (const auto& r : placed) {
      if (r.w < uiScaled(grid ? 70 : 48) || r.h < uiScaled(grid ? 52 : 30)) {
        return false;
      }
    }
    const int labelH = std::max(uiScaled(14), textLineHeight(fontSmall_));
    const int faderH = uiScaled(7);
    multiviewChipRects_.clear();

    for (int i = 0; i < tileCount; ++i) {
      const auto& at = placed[static_cast<std::size_t>(i)];
      SDL_Rect tile {at.x, at.y, at.w, at.h};
      const bool isAddTile = canAdd && i >= static_cast<int>(multiviewPlan_.size());
      const MultiviewTile tile0 = isAddTile ? MultiviewTile{}
                                           : multiviewPlan_[static_cast<std::size_t>(i)];
      // -1 programme, -2 empty or missing, else the playlist.
      const int deckIndex = isAddTile ? -2 : multiviewTileDeck(tile0);
      if (isAddTile) {
        drawUIPanel(tile, pal.tile, pal.deep, pal.mid);
        drawCenteredTextSafe(controlRenderer_, fontLarge_ ? fontLarge_ : fontBase_,
                             SDL_Rect {tile.x, tile.y + tile.h / 2 - uiScaled(18),
                                       tile.w, uiScaled(28)},
                             "+", pal.fg);
        drawCenteredTextSafe(controlRenderer_, fontSmall_,
                             SDL_Rect {tile.x, tile.y + tile.h - labelH - uiScaled(4),
                                       tile.w, labelH},
                             "add a window", pal.fgSoft);
        multiviewTileRects_.push_back(tile);
        multiviewTileDecks_.push_back(-3);   // -3 is the add tile
        multiviewFaderRects_.push_back(SDL_Rect {});
        continue;
      }
      drawMonitorTile(tile, tile0, deckIndex, true, labelH, faderH);
    }
    return true;
  }

  // A PLAYLIST'S PICTURE IN A WINDOW SHOWS ITS TRANSITION. The windows draw
  // each playlist's decoded frame, which is the INCOMING cue from the moment
  // of the take, so every take looked like a cut there while PROGRAMME and
  // the outputs dissolved (James, 2026-12-10: Output 2's window "cutting
  // instead of doing the transitions I set"). The same drawing as the desk's
  // monitor with no output on (renderPreviewTransition), clipped to the
  // window, in the output's own shape. begin..end go round the picture: a
  // push moves the incoming picture by `shift`.
  struct TileTransition {
    bool on = false;
    bool hadClip = false;
    SDL_Rect previousClip {};
    SDL_Rect frame {};
    SDL_Point shift {};
    int rasterW = 0;
  };
  // The part of a window a playlist's output fills: the output's shape,
  // centred in `box`. A playlist's picture is placed in it whether or not a
  // transition runs, so the incoming picture and the outgoing one (drawn in
  // it by renderPreviewTransition) are the same size, and nothing jumps when
  // the transition ends (Codex's review: a 4:3 clip in a 4:3 window of a
  // 16:9 output was cut to the band in a dissolve, then sprang back).
  SDL_Rect tileOutputFrame(int deckIndex, const SDL_Rect& box) const {
    const auto size = outputRenderSizeForDeck(deckIndex);
    const double aspect = size.first > 0 && size.second > 0
                            ? static_cast<double>(size.first) / size.second : 16.0 / 9.0;
    int fw = box.w;
    int fh = static_cast<int>(std::lround(fw / aspect));
    if (fh > box.h) {
      fh = box.h;
      fw = static_cast<int>(std::lround(fh * aspect));
    }
    return SDL_Rect {box.x + (box.w - fw) / 2, box.y + (box.h - fh) / 2, std::max(1, fw), std::max(1, fh)};
  }
  // A picture of texW x texH fitted, letterboxed, in the playlist's output frame of `box`.
  SDL_FRect tilePictureRect(int deckIndex, const SDL_Rect& box, int texW, int texH) const {
    const SDL_Rect frame = deckIndex >= 0 ? tileOutputFrame(deckIndex, box) : box;
    const double scale = std::min(static_cast<double>(frame.w) / texW, static_cast<double>(frame.h) / texH);
    const float dw = static_cast<float>(texW * scale), dh = static_cast<float>(texH * scale);
    return SDL_FRect {frame.x + (frame.w - dw) / 2.0f, frame.y + (frame.h - dh) / 2.0f, dw, dh};
  }
  TileTransition beginTileTransition(int deckIndex, const SDL_Rect& box) {
    TileTransition tt;
    if (deckIndex < 0 || box.w <= 0 || box.h <= 0 || !previewTransitionPending(deckIndex)) return tt;
    tt.on = true;
    tt.rasterW = outputRenderSizeForDeck(deckIndex).first;
    tt.frame = tileOutputFrame(deckIndex, box);
    tt.hadClip = SDL_RenderClipEnabled(controlRenderer_);
    if (tt.hadClip) SDL_GetRenderClipRect(controlRenderer_, &tt.previousClip);
    SDL_Rect clip = tt.frame;
    if (tt.hadClip && !SDL_GetRectIntersection(&tt.previousClip, &tt.frame, &clip)) {
      clip = SDL_Rect {tt.frame.x, tt.frame.y, 0, 0};
    }
    SDL_SetRenderClipRect(controlRenderer_, &clip);
    const SDL_Rect incoming = previewIncomingRect(deckIndex, tt.frame);
    tt.shift = SDL_Point {incoming.x - tt.frame.x, incoming.y - tt.frame.y};
    return tt;
  }
  void endTileTransition(int deckIndex, const TileTransition& tt) {
    if (!tt.on) return;
    renderPreviewTransition(deckIndex, tt.frame, tt.rasterW);
    SDL_SetRenderClipRect(controlRenderer_, tt.hadClip ? &tt.previousClip : nullptr);
  }

  // ONE OUTPUT'S PICTURE IN A WINDOW: what that output is putting out. A
  // copy of its finished picture, taken on its own pass as PROGRAMME's is
  // (captureOutputPreviewTap), so the window shows its transitions, layers,
  // masks, effects and test card -- not the playlists' pictures, which cut
  // on every take while the output dissolved (James, 2026-12-10: Output 2's
  // window "cutting instead of doing the transitions I set"). Before its
  // warp and edge blend, as PROGRAMME is, unless the warp editor is open on
  // it. An output with no picture yet (off, or just turned on) is drawn from
  // the playlists' previews: its base playlist, then each layer in place.
  bool outputTileWanted(int outputIndex) const {
    return outputIndex >= 0 && outputIndex < static_cast<int>(outputTileWantedMs_.size()) &&
           outputTileWantedMs_[static_cast<std::size_t>(outputIndex)] != 0 &&
           SDL_GetTicks() - outputTileWantedMs_[static_cast<std::size_t>(outputIndex)] < 500;
  }
  void clearOutputTileTextures() {
    for (OutputTileTex& t : outputTileTex_) {
      if (t.tex) SDL_DestroyTexture(t.tex);
    }
    outputTileTex_.clear();
    outputTileWantedMs_.clear();
  }
  bool drawOutputTileTap(int outputIndex, const SDL_Rect& pic) {
    const std::size_t o = static_cast<std::size_t>(outputIndex);
    if (outputTileWantedMs_.size() < project_.outputs.size()) outputTileWantedMs_.resize(project_.outputs.size(), 0);
    outputTileWantedMs_[o] = std::max<Uint64>(1, SDL_GetTicks());
    const OutputRuntime* rt = runtimeForOutput(outputIndex);
    if (!project_.outputs[o].enabled || !rt || rt->previewTapSerial == 0 || rt->previewTapW <= 0 ||
        rt->previewTapH <= 0 || rt->previewTapPixels.empty()) {
      return false;
    }
    if (outputTileTex_.size() < project_.outputs.size()) outputTileTex_.resize(project_.outputs.size());
    OutputTileTex& t = outputTileTex_[o];
    if (t.serial != rt->previewTapSerial || t.runtime != rt || !t.tex) {
      if (!syncTexture(controlRenderer_, t.tex, t.w, t.h, rt->previewTapW, rt->previewTapH,
                       rt->previewTapPixels.data(), rt->previewTapW * 4)) {
        return false;
      }
      SDL_SetTextureScaleMode(t.tex, SDL_SCALEMODE_LINEAR);
      t.serial = rt->previewTapSerial;
      t.runtime = rt;
    }
    const double scale = std::min(static_cast<double>(pic.w) / t.w, static_cast<double>(pic.h) / t.h);
    const float dw = static_cast<float>(t.w * scale);
    const float dh = static_cast<float>(t.h * scale);
    Primitives::fillRect(controlRenderer_, pic, SDL_Color {0, 0, 0, 255});
    const SDL_FRect dst {pic.x + (pic.w - dw) / 2.0f, pic.y + (pic.h - dh) / 2.0f, dw, dh};
    SDL_RenderTexture(controlRenderer_, t.tex, nullptr, &dst);
    return true;
  }
  void drawMultiviewOutputStack(int outputIndex, const SDL_Rect& pic) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) return;
    if (drawOutputTileTap(outputIndex, pic)) return;
    const OutputTarget& out = project_.outputs[static_cast<std::size_t>(outputIndex)];
    const auto size = outputRenderSizeForOutput(outputIndex);
    const double aspect = size.first > 0 && size.second > 0
                            ? static_cast<double>(size.first) / size.second : 16.0 / 9.0;
    int fw = pic.w;
    int fh = static_cast<int>(std::lround(fw / aspect));
    if (fh > pic.h) {
      fh = pic.h;
      fw = static_cast<int>(std::lround(fh * aspect));
    }
    const SDL_Rect frame {pic.x + (pic.w - fw) / 2, pic.y + (pic.h - fh) / 2, std::max(1, fw), std::max(1, fh)};
    Primitives::fillRect(controlRenderer_, frame, SDL_Color {0, 0, 0, 255});
    auto drawDeck = [&](int deck, const SDL_Rect& box) {
      if (deck < 0 || deck >= static_cast<int>(deckPreviewTex_.size()) || deckIsHeldOffOutput(deck)) return;
      const DeckPreviewTex& p = deckPreviewTex_[static_cast<std::size_t>(deck)];
      if (!p.tex || p.w <= 0 || p.h <= 0) return;
      const TileTransition tt = beginTileTransition(deck, box);
      SDL_FRect dst = tilePictureRect(deck, box, p.w, p.h);
      dst.x += static_cast<float>(tt.shift.x);
      dst.y += static_cast<float>(tt.shift.y);
      SDL_RenderTexture(controlRenderer_, p.tex, nullptr, &dst);
      endTileTransition(deck, tt);
    };
    drawDeck(out.hostDeckIndex, frame);
    for (const OutputLayer& layer : out.layerDecks) {
      drawDeck(layer.deckIndex,
               SDL_Rect {frame.x + static_cast<int>(std::lround(layer.x * frame.w)),
                         frame.y + static_cast<int>(std::lround(layer.y * frame.h)),
                         std::max(1, static_cast<int>(std::lround(layer.w * frame.w))),
                         std::max(1, static_cast<int>(std::lround(layer.h * frame.h)))});
    }
  }

  // The playlist row's still of a cue, when one has been made. Never asks for
  // one: the playlist does that as it draws.
  SDL_Texture* cueRowStillTexture(const Cue& cue) {
    if (!cueUsesFilesystemMedia(cue) || (cue.kind != CueKind::Video && cue.kind != CueKind::Image)) {
      return nullptr;
    }
    const std::string key = cueVisualCacheKey(cue);
    auto found = rowThumbTex_.find(key);
    if (found != rowThumbTex_.end()) return found->second;
    std::lock_guard<std::mutex> lk(thumbnailMutex_);
    auto cached = selectedThumbnailCache_.find(key);
    if (cached != selectedThumbnailCache_.end() && !cached->second.pixels.empty()) {
      return uploadRowThumbTexture(key, cached->second);
    }
    return nullptr;
  }

  // Hours since launch, for the face's mood. DECKBOY_MASCOT_UPTIME_HOURS
  // overrides it so each stage can be looked at without waiting a day.
  double mascotUptimeHours() const {
    if (const char* forced = std::getenv("DECKBOY_MASCOT_UPTIME_HOURS")) {
      return std::max(0.0, std::atof(forced));
    }
    return static_cast<double>(SDL_GetTicks()) / 3600000.0;
  }

  // 4:20, am or pm, on this machine's clock. DECKBOY_FORCE_420=1 makes it
  // 4:20 so the desk can be checked at any hour. Desk only: nothing that
  // reads this ever reaches an output, a recording or a stream.
  bool isFourTwenty() const {
    if (const char* forced = std::getenv("DECKBOY_FORCE_420")) {
      return forced[0] == '1';
    }
    const std::time_t now = std::time(nullptr);
    std::tm local {};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    return local.tm_hour % 12 == 4 && local.tm_min == 20;
  }

  // A faint green haze drifting up over a toolbar control, for one minute.
  void drawFourTwentyHaze(const SDL_Rect& rect, Uint64 nowMs) {
    if (rect.w <= 0 || rect.h <= 0) return;
    SDL_Rect previousClip {};
    const bool hadClip = SDL_RenderClipEnabled(controlRenderer_);
    if (hadClip) SDL_GetRenderClipRect(controlRenderer_, &previousClip);
    SDL_SetRenderClipRect(controlRenderer_, &rect);
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    const double t = static_cast<double>(nowMs) / 1000.0;
    for (int w = 0; w < 5; ++w) {
      // Each wisp rises through the box on its own clock and sways as it goes.
      const double rise = std::fmod(t * 0.18 + w * 0.21, 1.0);
      const int y = rect.y + rect.h - static_cast<int>(rise * (rect.h + rect.h / 2));
      const int cx = rect.x + static_cast<int>(rect.w * (0.15 + 0.17 * w)) +
                     static_cast<int>(std::sin(t * 0.7 + w * 1.9) * rect.w * 0.06);
      const int width = std::max(4, rect.w / 5 + static_cast<int>(rise * rect.w / 6));
      const Uint8 alpha = static_cast<Uint8>(70.0 * std::sin(rise * 3.14159265358979));
      for (int band = 0; band < 3; ++band) {
        const int bw = width - band * width / 4;
        Primitives::fillRect(controlRenderer_,
                             SDL_Rect {cx - bw / 2, y + band * 2, bw, std::max(2, rect.h / 6)},
                             SDL_Color {150, 215, 140, static_cast<Uint8>(alpha / (band + 1))});
      }
    }
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
    SDL_SetRenderClipRect(controlRenderer_, hadClip ? &previousClip : nullptr);
  }

  void drawStartupMascot(const SDL_Rect& area, Uint64 nowMs,
                         const char* overrideTip = nullptr) {
    static const char* kTips[] = {
      "Ahoy hoy, it's Deckboy!",
      "Press I to import a clip.",
      "Enter takes a cue live.",
      "S stops the live cue.",
      "The timeline can be resized.",
      // Was "try a terminal theme in Settings (P)" — P adds a PATTERN cue, it
      // has never opened settings. Same false key the shortcuts overlay carried
      // (audited v0.81.5); if you add a tip that names a key, check
      // handleKeyDown first.
      "Try a terminal theme in Settings.",
      "RELINK finds media that has moved.",
      "Cues have their own gain and fades.",
      "Trim with Ctrl+I and Ctrl+O.",
      "Ctrl+/ shows every shortcut.",
      "J jumps to the live cue.",
      "Normalize matches loudness across cues.",
      "Esc clears the desk, then the output, then quits.",
      "Stream SRT and RTMP at the same time.",
      // The cue list as a program, and the cues that act rather than play.
      // NONE OF THESE NAMES A KEY. Every one is reached from a control or the
      // network protocol, which is what the note above is about: a tip that
      // names the wrong key is worse than no tip.
      "CHECK lists what is broken, before doors.",
      "A cue can wait before it starts.",
      "A cue can start the next one by itself.",
      "Disarm a cue and GO steps over it.",
      "Audition plays a cue to you, not the room.",
      "Preload racks the next cue warm, off air.",
      "A target cue starts or stops another cue.",
      "A fade cue takes a deck down, then stops it.",
      "A master cue fires one cue on every deck.",
      "A MIDI cue can tell the lighting desk to go.",
      "A network cue speaks OSC, UDP or TCP.",
      "A DMX cue fades the house lights on a cue.",
      "A script cue runs Deckboy's own commands.",
      "A timecode cue jams LTC to a value.",
      "Each output can show a different deck.",
      "The matrix sends audio to any channel.",
      "The panel map numbers every LED tile.",
    };
    const int tipCount = static_cast<int>(sizeof(kTips) / sizeof(kTips[0]));

    if (area.w < 150 || area.h < 120) {
      drawCenteredTextSafe(controlRenderer_, fontSmall_, area,
                           overrideTip ? overrideTip : "Hi! Press I to import a clip.",
                           pal.light);
      return;
    }

    // ── IT GETS TIRED OF YOU ────────────────────────────────────────────
    //
    // James: progressively cheekier the longer Deckboy stays open, "maxing out
    // at a stressed annoyed tired deckboy" past 24 hours -- and nothing at all
    // for the first few (deckboy::face::moodFor). 4:20: heavy lids, slow and
    // easy, and smiling about it -- the tired face without any of the fed-up.
    const bool mellow = isFourTwenty();
    const deckboy::face::Mood faceMood = deckboy::face::moodFor(mascotUptimeHours(), mellow);
    const double mood = faceMood.level;
    if (mellow && !fourTwentyGreeted_ && SDL_GetTicks() < 120000) {
      fourTwentyGreeted_ = true;
      mascotGreeting_ = "Oh hey. It's 4:20. Take it easy.";
      mascotGreetUntilMs_ = SDL_GetTicks() + 7000;
    }

    // THE FACE ITSELF -- the hover, the rock, the blink and the wink, the
    // moods, noticing you, flinching from a poke, leaving -- is worked out in
    // core/face.hpp, so Pocket draws the same face. Here it is drawn.
    deckboy::face::Pokes pokes;
    pokes.count = mascotPokes_;
    pokes.atMs = mascotPokeAtMs_;
    pokes.dx = mascotPokeDx_;
    pokes.dy = mascotPokeDy_;
    pokes.hold = mascotHoldReaction_;
    pokes.fleeStartedMs = mascotFleeStartedMs_;
    pokes.pointerX = mascotPointerX_;
    pokes.pointerY = mascotPointerY_;
    const deckboy::face::Frame face =
        deckboy::face::layout({area.x, area.y, area.w, area.h}, nowMs, faceMood, pokes);
    if (face.gone) {
      return;
    }
    const SDL_Color glow = pal.light;
    for (const deckboy::face::Box& b : face.solid) {
      Primitives::fillRect(controlRenderer_, SDL_Rect{b.x, b.y, b.w, b.h}, glow);
    }
    const int unit = face.unit;
    const int cy = face.cy;

    // WHERE IT IS, for the click handler to test against next frame. Written
    // here rather than guessed there, because only the layout knows what the
    // hover, the rock and the recoil did to it.
    mascotFaceCx_ = face.cx;
    mascotFaceCy_ = face.cy;
    mascotFaceRadius_ = face.radius;

    // Twinkling stars slowly orbiting the face, each with its own pulse.
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    for (const deckboy::face::Star& st : face.stars) {
      SDL_Color star = glow;
      star.a = st.alpha;
      drawStar(controlRenderer_, st.x, st.y, st.size, star);
    }
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);

    // IT TALKS. The line is typed out with a cursor rather than appearing all
    // at once, which is the whole difference between a character saying
    // something and a label being swapped.
    //
    // Still bare text under the face, no chatbox -- that was asked for and
    // settled. An overrideTip is a caller's status line, not speech, so it is
    // shown whole.
    TTF_Font* tipFont = fontBase_ ? fontBase_ : fontSmall_;
    int tipH = std::max(22, textLineHeight(tipFont) + 4);
    int tipY = std::min(area.y + area.h - tipH - 6, cy + unit * 3);
    SDL_Rect tipRect {area.x + 12, tipY, area.w - 24, tipH};

    // IT HAS SOMETHING TO SAY ABOUT BEING POKED.
    //
    // Escalating, because a single stock protest repeated ten times is a bug
    // and an escalating one is a character. Delivered whole rather than typed
    // out a letter at a time -- somebody yelping does not type.
    // Sentences, capitalised and punctuated. A mascot is the friendliest thing
    // on the desk and the one place an operator is most likely to look twice;
    // lowercase mumbling reads as unfinished rather than as casual.
    // (deckboy::face::pokeLine)

    std::string spoken;
    if (mascotFleeStartedMs_ != 0) {
      spoken = deckboy::face::kFleeLine;
    } else if (mascotPokes_ > 0 && mascotPokeAtMs_ != 0 && nowMs >= mascotPokeAtMs_ &&
               (mascotHoldReaction_ || nowMs - mascotPokeAtMs_ < 1800)) {
      spoken = deckboy::face::pokeLine(mascotPokes_);
    } else if (!mascotGreeting_.empty() && SDL_GetTicks() < mascotGreetUntilMs_) {
      spoken = mascotGreeting_;
    } else if (overrideTip) {
      spoken = overrideTip;
    } else {
      constexpr Uint64 kLineMs = 5600;   // type, then hold, then the next one
      constexpr Uint64 kMsPerChar = 38;
      const int tipIdx = static_cast<int>(nowMs / kLineMs);
      // The mood lines take a share of the turns that grows with the mood,
      // so the ordinary tips never disappear entirely.
      const bool moodTurn = mood > 0.0 && (tipIdx % 10) < static_cast<int>(2 + 6 * mood);
      // A DIFFERENT ORDER EVERY TIME (James, 2026-10-21). The greeting comes
      // first; after it the tips are dealt from a deck shuffled once per
      // session, so none repeats until every one has been said.
      static const std::vector<int> kTipOrder = [tipCount] {
        std::vector<int> order;
        for (int i = 1; i < tipCount; ++i) order.push_back(i);
        std::shuffle(order.begin(), order.end(), std::mt19937(std::random_device{}()));
        return order;
      }();
      std::string full = tipIdx == 0 || kTipOrder.empty()
        ? kTips[0]
        : kTips[kTipOrder[static_cast<std::size_t>(tipIdx - 1) % kTipOrder.size()]];
      if (moodTurn) {
        full = deckboy::face::moodLine(faceMood, tipIdx / 10);
      }
      // TRANSLATE THE LINE, THEN TYPE IT. Drawing translates what it is given,
      // but what it was given here was half a sentence -- "Press I to im" --
      // which no catalogue has, so the face spoke English in every language.
      // A cypher is the exception: it works letter by letter at draw time
      // already, and applying it twice would undo ROT13.
      if (!deckboy::core::i18n::passthrough() && !deckboy::core::i18n::activeIsCypher()) {
        full = deckboy::core::i18n::translate(full);
      }
      // Typed by CHARACTER, not by byte: cutting a UTF-8 line mid-character
      // drew a broken glyph at the cursor in Arabic, Greek or Japanese. A
      // cursor while it is still speaking; nothing once the line is out.
      spoken = deckboy::face::typed(full, nowMs % kLineMs, kMsPerChar, nowMs);
    }
    // pal.light, NOT pal.fg. The mascot only appears while the programme
    // monitor is EMPTY, and that state deliberately darkens the backdrop
    // (darkMonitorBg). pal.fg is on-body ink, meant for a panel; over the
    // dark monitor it is near-invisible, so the face drew in pal.light and
    // said nothing readable underneath -- "face visible, says nothing".
    //
    // Same fault the VJ hecklers had, in the same monitor, fixed the same
    // way: deep/light are the one pair guaranteed to be opposite ends of
    // every theme, so they are what anything floating over the monitor uses.
    drawCenteredTextSafe(controlRenderer_, tipFont, tipRect, spoken, pal.light);
  }

  // Render the main panel split into program area (left) and inspector (right).
  // The inspector width is adjustable via a splitter drag handle.
  // ONE PLACE THAT PLACES A PANEL TITLE.
  //
  // The three titled columns each did it differently -- PLAYLIST at x+8/y+6
  // through the rect-centring helper, TIMELINE and CUE INSPECTOR at x+6/y+4
  // through drawText at a HAND-COMPUTED position. That is the thing the text
  // placement contract exists to stop: the labels sat at different heights in
  // identical-looking headers and crowded the top edge, which is exactly how
  // it looked.
  //
  // Centred vertically in the header it is given, with one inset, so every
  // panel title sits in the same place as every other.
  void drawPanelHeaderTitle(const SDL_Rect& header, const std::string& title) {
    constexpr int kTitleInsetX = 8;
    drawTextSafe(controlRenderer_, fontPixelSmall_ ? fontPixelSmall_ : fontSmall_,
                 SDL_Rect {header.x + kTitleInsetX, header.y,
                           std::max(0, header.w - kTitleInsetX * 2), header.h},
                 title, pal.light);
  }

  // ── THE PER-CUE TRANSITION STYLE, AS A ROW ──────────────────────────────
  //
  // Label on the left, the chosen style on the right with a chevron, like
  // every other picker in the inspector and in settings. It was written out
  // four times (once per cue-kind branch) as a full-width pill reading
  // "style: Dissolve" -- the last control in the inspector to keep its
  // question inside itself, and four places to forget when the shape changed.
  //
  // A LIT row means this cue overrides the deck's default; a flat one means it
  // is following the deck.
  void inspDrawTransitionStyleRow(int x, int w, int y, int rowH,
                                  const std::string& curStyle, bool overridden) {
    // THE SAME COLUMNS AS EVERY OTHER ROW. This used to size its label as two
    // fifths of the panel and space it with a raw 6px, so its label and its
    // value cell sat at different x from the rows directly above and below --
    // reported as the playback rows being out of line.
    const int gap = uiScaled(6);
    const int labelW = inspLabelColumnWidthFor(fontSmall_, true, w, gap);
    SDL_Rect labelRect {x, y, labelW, rowH};
    SDL_Rect styleBtn {x + labelW + gap, y, std::max(uiScaled(60), w - labelW - gap), rowH};
    drawTextSafe(controlRenderer_, fontSmall_, labelRect, "style", pal.fg);
    // Lit means this cue overrides the deck, and it has to LOOK lit: see
    // paletteToggleFill, where screen_tile defaults to screen_light.
    const SDL_Color fill = paletteToggleFill(overridden);
    const SDL_Color ink  = paletteToggleInk(overridden);
    drawUIPanel(styleBtn, fill, pal.deep, pal.mid);
    // THE CHEVRON COLUMN, SIZED THE WAY drawUIDropdownValue SIZES IT.
    //
    // This was a bare 14 pixels, unscaled, and drawCenteredTextSafe clips to
    // the rect it is given -- so above 1x the triangle was wider than its own
    // column and vanished entirely, leaving a dropdown with nothing to say it
    // was one. (Before that it was drawing as mojibake, which is how the
    // unscaled rect stayed hidden: nobody was looking for a missing arrow
    // while there was a scramble of characters in its place.)
    const int chevW = std::min(uiScaled(18), std::max(8, styleBtn.w / 6));
    drawTextSafe(controlRenderer_, fontSmall_,
                 SDL_Rect {styleBtn.x + uiScaled(6), styleBtn.y,
                           std::max(uiScaled(4), styleBtn.w - chevW - uiScaled(8)),
                           styleBtn.h},
                 transitionStyleLabel(curStyle), ink);
    drawCenteredTextSafe(controlRenderer_, fontSmall_,
                         SDL_Rect {styleBtn.x + styleBtn.w - chevW - 2, styleBtn.y,
                                   chevW, styleBtn.h},
                         // ESCAPED, not pasted. The same triangle
                         // drawUIDropdownValue draws, written the same way for
                         // the same reason: pasted into the source it had
                         // already been through UTF-8 twice.
                         "\xe2\x96\xbc", ink);
    cueTransitionStyleDropdownRect_ = styleBtn;
  }

  // ── ARRANGING THE PRESENTER SCREEN ───────────────────────────────────────
  //
  // Typed percentages are exact and nobody wants to use them. The panels are
  // dragged and resized on a miniature of the screen, drawn in the program
  // monitor -- the same place the warp editor lives, for the same reason: it
  // is the biggest rectangle in the interface and it is already where you look
  // to find out what an output is doing.

  // The four panel boxes on the editor stage, in the order live, previous,
  // next, notes. ONE definition, used by the drawing and by the hit test: two
  // would drift and the symptom would be handles that are not where they look.
  std::array<SDL_Rect, 4> presenterEditorBoxes(const SDL_Rect& stage) const {
    std::array<SDL_Rect, 4> out {};
    const OutputTarget& output = focusedOutput();
    const OutputTarget::PresenterOptions& opt = output.presenter;
    const PresenterFracs f = (opt.layout == "custom" && !opt.customLayout.empty())
      ? parsePresenterLayout(opt.customLayout)
      : presenterPresetFracs(opt.layout);
    const PresenterFrac all[4] = {f.live, f.previous, f.next, f.notes};
    for (int i = 0; i < 4; ++i) {
      if (!all[i].valid()) {
        continue;
      }
      out[static_cast<std::size_t>(i)] = SDL_Rect {
        stage.x + static_cast<int>(std::lround(all[i].x * stage.w)),
        stage.y + static_cast<int>(std::lround(all[i].y * stage.h)),
        std::max(8, static_cast<int>(std::lround(all[i].w * stage.w))),
        std::max(8, static_cast<int>(std::lround(all[i].h * stage.h)))};
    }
    return out;
  }

  // Is this panel switched on? Index order matches presenterEditorBoxes.
  bool presenterEditorPanelShown(int index) const {
    const OutputTarget::PresenterOptions& opt = focusedOutput().presenter;
    switch (index) {
      case 0: return opt.showLive;
      case 1: return opt.showPrevious;
      case 2: return opt.showNext;
      case 3: return opt.showNotes;
      default: return false;
    }
  }

  static const char* presenterEditorPanelName(int index) {
    switch (index) {
      case 0: return "LIVE";
      case 1: return "PREVIOUS";
      case 2: return "NEXT";
      case 3: return "NOTES";
      default: return "";
    }
  }

  // ── DRAGGING A PRESENTER PANEL ───────────────────────────────────────────
  //
  // Press inside a box to move it, within a handle's width of an edge or
  // corner to size it from there. Everything is worked out in FRACTIONS of the
  // stage so the result is the same whatever size the monitor happens to be.
  bool beginPresenterLayoutDrag(int x, int y) {
    presenterDragPanel_ = 0;
    const SDL_Rect stage = presenterLayoutStageRect_;
    if (!presenterLayoutEditMode_ || stage.w <= 0 || stage.h <= 0) {
      return false;
    }
    if (presenterLayoutDoneRect_.w > 0 && pointInRect(x, y, presenterLayoutDoneRect_)) {
      presenterLayoutEditMode_ = false;
      playUiSound(UiSoundEffect::Toggle);
      return true;
    }
    if (presenterLayoutResetRect_.w > 0 && pointInRect(x, y, presenterLayoutResetRect_)) {
      // Back to the named layouts, and the arrangement is dropped -- it is the
      // only thing "presets" could honestly mean here.
      OutputTarget::PresenterOptions& opt = focusedOutputMutable().presenter;
      opt.layout = "wide";
      opt.customLayout.clear();
      markProjectDirty();
      triggerToast("presenter layout: wide");
      playUiSound(UiSoundEffect::Toggle);
      return true;
    }
    // ANY press inside the monitor belongs to the arranger while it is up.
    // The stage is letterboxed inside the monitor, and without this a click in
    // the margin reached the seek bar and the warp handles underneath -- which
    // are invisible, so it would have looked like the click did nothing while
    // something moved.
    const bool insideMonitor = presenterLayoutMonitorRect_.w > 0 &&
                               pointInRect(x, y, presenterLayoutMonitorRect_);
    if (!pointInRect(x, y, stage)) {
      return insideMonitor;
    }
    const std::array<SDL_Rect, 4> boxes = presenterEditorBoxes(stage);
    const int handle = std::max(6, uiScaled(9));
    // BACK TO FRONT, so the panel drawn last is the one grabbed when two
    // overlap -- which is what "on top" has to mean for a pointer.
    for (int i = 3; i >= 0; --i) {
      const SDL_Rect& box = boxes[static_cast<std::size_t>(i)];
      if (box.w <= 0 || box.h <= 0 || !presenterEditorPanelShown(i)) {
        continue;
      }
      const SDL_Rect grabbable {box.x - handle, box.y - handle,
                                box.w + handle * 2, box.h + handle * 2};
      if (!pointInRect(x, y, grabbable)) {
        continue;
      }
      presenterDragPanel_ = i + 1;
      presenterDragL_ = std::abs(x - box.x) <= handle;
      presenterDragR_ = std::abs(x - (box.x + box.w)) <= handle;
      presenterDragT_ = std::abs(y - box.y) <= handle;
      presenterDragB_ = std::abs(y - (box.y + box.h)) <= handle;
      presenterDragGrabX_ = static_cast<double>(x - box.x) / stage.w;
      presenterDragGrabY_ = static_cast<double>(y - box.y) / stage.h;
      // Arranging is what makes a layout custom. Starting from whatever preset
      // is on screen means the first drag adjusts something that already
      // works, instead of leaving three panels at nothing.
      OutputTarget::PresenterOptions& opt = focusedOutputMutable().presenter;
      if (opt.layout != "custom" || opt.customLayout.empty()) {
        opt.customLayout = formatPresenterLayout(presenterPresetFracs(opt.layout));
        opt.layout = "custom";
      }
      return true;
    }
    return insideMonitor;
  }

  void updatePresenterLayoutDrag(int x, int y) {
    const SDL_Rect stage = presenterLayoutStageRect_;
    if (presenterDragPanel_ <= 0 || stage.w <= 0 || stage.h <= 0) {
      return;
    }
    OutputTarget::PresenterOptions& opt = focusedOutputMutable().presenter;
    PresenterFracs f = parsePresenterLayout(opt.customLayout);
    PresenterFrac* panel = nullptr;
    switch (presenterDragPanel_) {
      case 1: panel = &f.live; break;
      case 2: panel = &f.previous; break;
      case 3: panel = &f.next; break;
      case 4: panel = &f.notes; break;
      default: return;
    }
    // Twentieths. Fine enough to place a panel where you meant it, coarse
    // enough that two edges asked to line up actually do -- the grid drawn on
    // the stage is the same 5%, so what looks aligned is aligned.
    auto snap = [](double v) { return std::round(v * 20.0) / 20.0; };
    const double fx = static_cast<double>(x - stage.x) / stage.w;
    const double fy = static_cast<double>(y - stage.y) / stage.h;
    const bool resizing = presenterDragL_ || presenterDragR_ ||
                          presenterDragT_ || presenterDragB_;
    if (!resizing) {
      panel->x = snap(std::clamp(fx - presenterDragGrabX_, 0.0, 1.0 - panel->w));
      panel->y = snap(std::clamp(fy - presenterDragGrabY_, 0.0, 1.0 - panel->h));
    } else {
      const double minSide = 0.05;
      if (presenterDragL_) {
        const double right = panel->x + panel->w;
        panel->x = snap(std::clamp(fx, 0.0, right - minSide));
        panel->w = right - panel->x;
      }
      if (presenterDragR_) {
        panel->w = snap(std::clamp(fx - panel->x, minSide, 1.0 - panel->x));
      }
      if (presenterDragT_) {
        const double bottom = panel->y + panel->h;
        panel->y = snap(std::clamp(fy, 0.0, bottom - minSide));
        panel->h = bottom - panel->y;
      }
      if (presenterDragB_) {
        panel->h = snap(std::clamp(fy - panel->y, minSide, 1.0 - panel->y));
      }
    }
    opt.customLayout = formatPresenterLayout(f);
    markProjectDirty();
  }

  void endPresenterLayoutDrag() {
    presenterDragPanel_ = 0;
    presenterDragL_ = presenterDragT_ = presenterDragR_ = presenterDragB_ = false;
  }

  // THE TRANSITION STRIP (competitor gap #10, James 2026-11-28 chose it over
  // buttons on the bottom bar, which would have moved TAKE, STOP and RERACK
  // twice a take). Along the bottom of the program monitor, only while the
  // focused playlist's transition runs or is held: how far through it is,
  // HOLD (RUN when held) and CUT. Nothing else on the desk moves.
  void drawTransitionStrip(const SDL_Rect& monitor) {
    transitionHoldBtnRect_ = SDL_Rect {};
    transitionCutBtnRect_ = SDL_Rect {};
    const int deckIndex = std::clamp(project_.focusedDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1);
    if (monitor.w <= 0 || monitor.h <= 0 || presenterLayoutEditMode_ || !transitionCanBeCut(deckIndex)) return;
    const MediaEngine* engine = transitionEngine(deckIndex);
    const bool held = engine->transitionHeld();
    const double progress = engine->outgoingProgress01();
    const int pad = uiScaled(4);
    const int btnH = std::max(uiScaled(22), textLineHeight(fontSmall_) + uiScaled(6));
    const int btnW = std::max(uiScaled(56), measuredTextWidth(fontSmall_, "HOLD") + uiScaled(20));
    SDL_Rect strip {monitor.x, monitor.y + monitor.h - btnH - 2 * pad, monitor.w, btnH + 2 * pad};
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    Primitives::fillRect(controlRenderer_, strip, SDL_Color {15, 15, 15, 190});
    transitionCutBtnRect_ = {strip.x + strip.w - pad - btnW, strip.y + pad, btnW, btnH};
    transitionHoldBtnRect_ = {transitionCutBtnRect_.x - pad - btnW, strip.y + pad, btnW, btnH};
    SDL_Rect bar {strip.x + pad, strip.y + pad + btnH / 3, std::max(0, transitionHoldBtnRect_.x - 2 * pad - strip.x),
                  std::max(uiScaled(4), btnH / 3)};
    Primitives::fillRect(controlRenderer_, bar, SDL_Color {60, 60, 60, 220});
    SDL_Rect done = bar;
    done.w = static_cast<int>(std::lround(bar.w * progress));
    Primitives::fillRect(controlRenderer_, done, held ? SDL_Color {242, 179, 61, 255} : pal.light);
    drawUIPanel(transitionHoldBtnRect_, paletteToggleFill(held), pal.deep, pal.light);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, transitionHoldBtnRect_, held ? "RUN" : "HOLD",
                         paletteToggleInk(held));
    drawUIPanel(transitionCutBtnRect_, pal.light, pal.deep, pal.light);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, transitionCutBtnRect_, "CUT", pal.deep);
    float mx = 0.0f, my = 0.0f;
    SDL_GetMouseState(&mx, &my);
    const int ix = static_cast<int>(mx), iy = static_cast<int>(my);
    if (pointInRect(ix, iy, transitionCutBtnRect_)) {
      drawHoverTip("Shift+Enter: finish the transition now",
                   transitionCutBtnRect_.x + transitionCutBtnRect_.w / 2, transitionCutBtnRect_.y);
    } else if (pointInRect(ix, iy, transitionHoldBtnRect_)) {
      drawHoverTip(held ? "Let the transition go on from here" : "Stop the transition with the two pictures mixed",
                   transitionHoldBtnRect_.x + transitionHoldBtnRect_.w / 2, transitionHoldBtnRect_.y);
    }
  }

  void drawPresenterLayoutEditor(const SDL_Rect& monitorRect) {
    if (!presenterLayoutEditMode_) {
      presenterLayoutMonitorRect_ = SDL_Rect {0, 0, 0, 0};
      presenterLayoutStageRect_ = SDL_Rect {0, 0, 0, 0};
      presenterLayoutDoneRect_ = SDL_Rect {0, 0, 0, 0};
      presenterLayoutResetRect_ = SDL_Rect {0, 0, 0, 0};
      return;
    }
    presenterLayoutMonitorRect_ = monitorRect;
    const int barH = uiScaled(26);
    // The stage keeps the OUTPUT's aspect, not the monitor's: a panel placed
    // on a squashed miniature would land somewhere else on the real screen,
    // which makes the editor a liar.
    const auto [rasterW, rasterH] =
      outputRenderSizeForOutput(project_.focusedOutputIndex);
    const int outW = std::max(1, rasterW);
    const int outH = std::max(1, rasterH);
    SDL_Rect area {monitorRect.x + uiScaled(6), monitorRect.y + barH + uiScaled(4),
                   monitorRect.w - uiScaled(12),
                   monitorRect.h - barH - uiScaled(10)};
    const double k = std::min(static_cast<double>(area.w) / outW,
                              static_cast<double>(area.h) / outH);
    SDL_Rect stage {area.x + static_cast<int>((area.w - outW * k) / 2),
                    area.y + static_cast<int>((area.h - outH * k) / 2),
                    std::max(32, static_cast<int>(outW * k)),
                    std::max(24, static_cast<int>(outH * k))};
    presenterLayoutStageRect_ = stage;

    const PresenterInk screen = presenterInkFor(focusedOutput().presenter);
    Primitives::fillRect(controlRenderer_, monitorRect, pal.deep);
    Primitives::fillRect(controlRenderer_, stage, screen.background);
    Primitives::strokeRect(controlRenderer_, stage, screen.rule);

    // A light grid at the same 5% the drag snaps to, so an edge that looks
    // aligned is aligned.
    for (int i = 1; i < 20; ++i) {
      const int gx = stage.x + (stage.w * i) / 20;
      const int gy = stage.y + (stage.h * i) / 20;
      Primitives::fillRect(controlRenderer_, SDL_Rect {gx, stage.y, 1, stage.h},
                           presenterMix(screen.rule, screen.background, 0.6));
      Primitives::fillRect(controlRenderer_, SDL_Rect {stage.x, gy, stage.w, 1},
                           presenterMix(screen.rule, screen.background, 0.6));
    }

    const std::array<SDL_Rect, 4> boxes = presenterEditorBoxes(stage);
    const int handle = std::max(5, uiScaled(7));
    for (int i = 0; i < 4; ++i) {
      const SDL_Rect& box = boxes[static_cast<std::size_t>(i)];
      if (box.w <= 0 || box.h <= 0) {
        continue;
      }
      const bool on = presenterEditorPanelShown(i);
      const bool dragging = presenterDragPanel_ == i + 1;
      // A panel that is switched OFF is still drawn, hollow: it still has a
      // place, and arranging a screen with one temporarily hidden is normal.
      const SDL_Color fill = on ? presenterMix(screen.rule, screen.background,
                                               dragging ? 0.05 : 0.35)
                                : screen.background;
      Primitives::fillRect(controlRenderer_, box, fill);
      Primitives::strokeRect(controlRenderer_, box,
                             dragging ? screen.accent
                                      : (on ? screen.soft : screen.rule));
      std::string label = presenterEditorPanelName(i);
      if (!on) {
        label += "  (off)";
      }
      drawCenteredTextSafe(controlRenderer_, fontSmall_, box, label,
                           on ? screen.ink : screen.soft);
      // Corner grips, so it is obvious the box resizes and not only moves.
      if (on) {
        const SDL_Color grip = dragging ? screen.accent : screen.soft;
        const int c[4][2] = {{box.x, box.y},
                             {box.x + box.w - handle, box.y},
                             {box.x + box.w - handle, box.y + box.h - handle},
                             {box.x, box.y + box.h - handle}};
        for (const auto& corner : c) {
          Primitives::fillRect(controlRenderer_,
                               SDL_Rect {corner[0], corner[1], handle, handle},
                               grip);
        }
      }
    }

    // Toolbar: what this is, and the way out of it.
    SDL_Rect bar {monitorRect.x, monitorRect.y, monitorRect.w, barH};
    Primitives::fillRect(controlRenderer_, bar, pal.tile);
    const int btnW = uiScaled(72);
    presenterLayoutDoneRect_ = SDL_Rect {bar.x + bar.w - btnW - uiScaled(4),
                                         bar.y + uiScaled(3), btnW,
                                         barH - uiScaled(6)};
    presenterLayoutResetRect_ = SDL_Rect {presenterLayoutDoneRect_.x - btnW - uiScaled(4),
                                          bar.y + uiScaled(3), btnW,
                                          barH - uiScaled(6)};
    drawUIPanel(presenterLayoutResetRect_, pal.tile, pal.deep, pal.light);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, presenterLayoutResetRect_,
                         "PRESETS", pal.fg);
    drawUIPanel(presenterLayoutDoneRect_, pal.light, pal.deep, pal.light);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, presenterLayoutDoneRect_,
                         "DONE", pal.deep);
    drawTextSafe(controlRenderer_, fontSmall_,
                 SDL_Rect {bar.x + uiScaled(8), bar.y,
                           std::max(1, presenterLayoutResetRect_.x - bar.x - uiScaled(12)),
                           bar.h},
                 "ARRANGE PRESENTER  -  drag a panel to move it, a corner to size it",
                 pal.fgSoft);
  }

  void renderMainPanel(const SDL_Rect& panel) {
    const Deck& deck = focusedDeck();
    const MediaEngine* engine = focusedMediaEngine();
    const Cue* selectedCue = selectedCuePtr();
    const Cue* activeCue = activeCuePtr();
    constexpr int kInspectorMinW = 360;
    constexpr int kProgramMinW = 420;
    int inspectorShellMaxW = std::max(kInspectorMinW, panel.w - kProgramMinW);
    // IN VJ MODE THE INSPECTOR TAKES THE SMALL END OF ITS RANGE.
    //
    // Left to itself the inspector claims half the panel -- 545px on a
    // 1470-wide desk -- and that is the right default when you are EDITING
    // cues. While mixing you are on the fader, and the width is worth far more
    // to the monitor row, which needs ~492 to show both previews and a
    // programme. Narrowing the playlists alone freed room the inspector simply
    // absorbed; this is what actually delivers it.
    //
    // Only when the operator has not set a width themselves: a dragged
    // splitter is a decision, and this does not overrule it.
    const bool vjWantsRoom = project_.vjModeEnabled && project_.decks.size() > 1;
    int inspectorShellW = inspectorPaneWidth_ > 0
      ? std::clamp(inspectorPaneWidth_, kInspectorMinW, inspectorShellMaxW)
      : (vjWantsRoom ? std::max(kInspectorMinW, 420)
                     : std::clamp(panel.w / 2, 420, 560));
    if (panel.w - inspectorShellW < kProgramMinW) {
      inspectorShellW = std::max(kInspectorMinW, panel.w - kProgramMinW);
    }
    SDL_Rect programShell {panel.x, panel.y, std::max(0, panel.w - inspectorShellW - kLayoutPanelGap), panel.h};
    SDL_Rect inspectorShell {programShell.x + programShell.w + kLayoutPanelGap, panel.y,
                             std::max(0, panel.w - programShell.w - kLayoutPanelGap), panel.h};
    inspectorSplitterRect_ = {programShell.x + programShell.w, panel.y, kLayoutPanelGap, panel.h};
    // Simple panel chrome (drawOperationalPanel removed)
    constexpr int kOpHeaderH = 28;
    {
      SDL_Rect hdr {programShell.x, programShell.y, programShell.w, kOpHeaderH};
      drawUIPanel(hdr, pal.dark, pal.deep, pal.mid);
      drawPanelHeaderTitle(hdr, "TIMELINE");
    }
    {
      SDL_Rect hdr {inspectorShell.x, inspectorShell.y, inspectorShell.w, kOpHeaderH};
      drawUIPanel(hdr, pal.dark, pal.deep, pal.mid);
      drawPanelHeaderTitle(hdr, "CUE INSPECTOR");
    }
    if (inspectorSplitterRect_.w > 0 && inspectorSplitterRect_.h > 0) {
      bool active = layoutDragMode_ == LayoutDragMode::Inspector;
      bool hover = !inTouchMode() && pointInRect(mouseX_, mouseY_, inspectorSplitterRect_);
      SDL_Rect rail {inspectorSplitterRect_.x + inspectorSplitterRect_.w / 2 - 1,
                     inspectorSplitterRect_.y + 12, 2, std::max(0, inspectorSplitterRect_.h - 24)};
      SDL_Color railColor = active ? pal.light
                                   : (hover ? pal.dark : pal.mid);
      Primitives::fillRect(controlRenderer_, rail, railColor);
      SDL_Rect grip {inspectorSplitterRect_.x + 1,
                     inspectorSplitterRect_.y + inspectorSplitterRect_.h / 2 - 22,
                     std::max(0, inspectorSplitterRect_.w - 2), 44};
      drawUIPanel(grip,
                  active ? pal.dark : pal.shellInner,
                  pal.deep,
                  hover || active ? pal.light : pal.mid);
      for (int dot = 0; dot < 4; ++dot) {
        SDL_Rect pip {grip.x + grip.w / 2 - 1, grip.y + 8 + dot * 8, 2, 2};
        Primitives::fillRect(controlRenderer_, pip,
                             active ? pal.light : pal.dark);
      }
    }
    SDL_Rect programBody {programShell.x, programShell.y + kOpHeaderH, programShell.w, std::max(0, programShell.h - kOpHeaderH)};
    SDL_Rect inspectorBody {inspectorShell.x, inspectorShell.y + kOpHeaderH, inspectorShell.w, std::max(0, inspectorShell.h - kOpHeaderH)};
    int innerX = programBody.x;
    int innerY = programBody.y;
    int innerW = std::max(0, programBody.w);
    int innerH = std::max(0, programBody.h);
    // ── THE VJ BAR ──────────────────────────────────────────────────────────
    //
    // A band that exists ONLY in VJ mode, across the whole width of the
    // program column, in a colour nothing else in the UI uses.
    //
    // That is deliberate and it is the point. VJ mode changes what a take
    // means and puts a second deck live, and an operator who wandered into it
    // without noticing would be running a show where the fader, not the take,
    // decides what the audience sees. A mode you can enter without noticing is
    // a mode that ruins a show, so this is impossible to miss and it carries
    // the controls rather than just announcing itself.
    // The VJ bar pushes its buttons BEFORE the clear below, which used to wipe
    // them: TAP, the blend, the tempo and the new LINK and QUANTISE would have
    // drawn and done nothing. So the list is cleared here, the bar's buttons
    // are counted, and the later clear keeps exactly those.
    quickButtons_.clear();
    size_t vjBarButtonCount = 0;
    if (project_.vjModeEnabled) {
      // A second row under the controls: the four-beat light, LINK, QUANTISE
      // and the wait for the bar. Sized from the font, so it scales with the UI.
      const int vjRow2H = fontSmall_ ? textLineHeight(fontSmall_) + uiScaled(8) : uiScaled(22);
      const int barH = std::min(76, std::max(56, innerH / 9)) + vjRow2H + uiScaled(4);
      // The bar DROPS IN rather than appearing. A third of a second of eased
      // travel is enough for the eye to register that the room changed, which
      // a hard cut does not give you -- and the layout below settles into its
      // new size with it instead of jumping.
      const double sinceReveal =
        (animationNow_ - vjBarRevealAt_) / 340.0;
      const double reveal = sinceReveal >= 1.0 ? 1.0
        : (sinceReveal <= 0.0 ? 0.0
           : 1.0 - std::pow(1.0 - sinceReveal, 3.0));   // ease-out cubic
      const int shownH = static_cast<int>(std::lround(barH * reveal));
      // THE BAR SPANS THE PROGRAMME **AND** INSPECTOR COLUMNS.
      //
      // It used to live in the programme column alone -- and VJ mode is the
      // very thing that starves that column, because turning it on puts a
      // SECOND playlist beside the first. On a 1470-wide desk that left about
      // 410px to hold a badge, two deck labels, a crossfader, a blend mode, TAP
      // and a tempo. The words are small; the container was the problem, and
      // squeezing controls into it was treating the symptom.
      //
      // Spanning to the inspector's right edge roughly doubles it, which fits
      // everything with room left for a fader worth dragging. The inspector
      // moves down by the same amount, so nothing is overlapped.
      const int vjBarLeft = programBody.x;
      const int vjBarRight = std::max(programBody.x + programBody.w,
                                      inspectorBody.x + inspectorBody.w);
      SDL_Rect vjBar {vjBarLeft, innerY + shownH - barH,
                      std::max(0, vjBarRight - vjBarLeft), barH};
      innerY += shownH + 8;
      innerH = std::max(0, innerH - shownH - 8);
      inspectorBody.y += shownH + 8;
      inspectorBody.h = std::max(0, inspectorBody.h - shownH - 8);
      // Clipped while it travels, so it slides out from under the top bar
      // instead of overlapping what is above it.
      const bool hadBarClip = SDL_RenderClipEnabled(controlRenderer_);
      SDL_Rect prevBarClip {};
      if (hadBarClip) SDL_GetRenderClipRect(controlRenderer_, &prevBarClip);
      SDL_Rect barClip {vjBar.x, vjBar.y + (barH - shownH), vjBar.w, shownH};
      if (reveal < 1.0) {
        SDL_SetRenderClipRect(controlRenderer_, &barClip);
      }

      // Accent. Warm against a UI that is otherwise its theme's own colour, so
      // peripheral vision catches it even when the operator is reading a cue
      // list.
      const SDL_Color vjInk {255, 232, 120, 255};
      const SDL_Color vjEdge {255, 176, 32, 255};
      drawUIPanel(vjBar, pal.deep, vjEdge, vjEdge);

      int cx = vjBar.x + 8;
      const int rowY = vjBar.y + 6;
      const int row2H = vjRow2H;
      const int row2Y = vjBar.y + vjBar.h - 6 - row2H;
      const int rowH = std::max(8, row2Y - uiScaled(4) - rowY);

      // EVERY CONTROL FITS, whatever the column is worth.
      //
      // The bar was authored at its natural widths and simply drawn left to
      // right, which needs 670px. VJ mode also puts both playlists on screen,
      // and on a 1080-wide window that leaves the program column around 500 --
      // so TAP and the tempo ran off the right edge and were clipped away. The
      // two controls you reach for on the beat were the two that vanished.
      //
      // So the fixed controls are squeezed together toward a floor, the fader
      // keeps whatever is left, and the labels that cannot survive the squeeze
      // say less rather than being cut in half.
      const int kBarPad = 8;
      const int kBadgeNat = 92, kLblNat = 74, kBlendNat = 96;
      const int kTapNat = 66, kBpmNat = 92;
      const int kBarGaps = 10 + 6 * 5;      // after the badge, then between the rest
      const int fixedNat = kBadgeNat + kLblNat * 2 + kBlendNat + kTapNat + kBpmNat;
      const int barAvail = std::max(0, vjBar.w - kBarPad * 2 - kBarGaps);
      double squeeze = 1.0;
      if (barAvail < fixedNat + 120) {
        // Leave the fader at least a thumb's width; below 0.45 the controls
        // stop being hittable, and at that point the window is too small for
        // VJ mode regardless.
        squeeze = std::clamp(static_cast<double>(barAvail - 72) / fixedNat, 0.45, 1.0);
      }

      // THE FADER IS NOT WHAT YIELDS.
      //
      // Squeezing alone was not enough. Each control has a floor it will not go
      // below, and once every floor is reached the fixed controls stop giving
      // anything back -- so the fader, which takes "whatever is left", took the
      // 40px minimum and became a sliver with the mix number crammed in it. In
      // a 1470-wide window (a MacBook, or a laptop at a gig) that is exactly
      // what happened: TAP and the tempo survived and the crossfader did not.
      //
      // Which is backwards. A missing BPM readout is a number you can look up;
      // a 40px crossfader is the one control your hands live on, gone. So when
      // the bar cannot hold everything, the OPTIONAL controls drop -- tempo
      // first, then TAP, then the blend mode -- until the fader has a width
      // worth dragging. All three remain reachable from the keyboard and the
      // remote; the fader is the thing that has to be there.
      constexpr int kFaderUsable = 150;
      bool showBpm = true, showTap = true, showBlend = true;
      {
        auto floored = [squeeze](int natural, int floorW) {
          return std::max(floorW, static_cast<int>(std::lround(natural * squeeze)));
        };
        const int badge = floored(kBadgeNat, 44);
        const int lbl   = floored(kLblNat, 34);
        int blendNeedEarly = 0;
        if (fontSmall_) {
          textSizeShown(fontSmall_, project_.vjBlendMode.c_str(), 0,
                            &blendNeedEarly, nullptr);
        }
        const int blendCost = std::max(floored(kBlendNat, 52), blendNeedEarly + 16);
        int tail = blendCost + floored(kTapNat, 34) + floored(kBpmNat, 52);
        int gaps = kBarGaps;
        auto faderWould = [&]() { return barAvail - badge - lbl * 2 - tail; };
        (void) gaps;
        if (faderWould() < kFaderUsable) {
          showBpm = false;
          tail -= floored(kBpmNat, 52);
        }
        if (!showBpm && faderWould() < kFaderUsable) {
          showTap = false;
          tail -= floored(kTapNat, 34);
        }
        if (!showTap && faderWould() < kFaderUsable) {
          showBlend = false;
          tail -= blendCost;
        }
      }
      auto squeezed = [squeeze](int natural, int floorW) {
        return std::max(floorW, static_cast<int>(std::lround(natural * squeeze)));
      };
      const int badgeW = squeezed(kBadgeNat, 44);
      const int lblW   = squeezed(kLblNat, 34);
      // WIDE ENOUGH FOR THE WHOLE WORD, or not shown at all. James: "don't
      // abbreviate". The mode names are words an operator reads at a glance
      // -- dissolve, multiply, add -- and half of one is worse than none,
      // because "diss..." reads as broken rather than as shorthand. So the
      // button is measured against its own label and, if the bar cannot
      // afford that, it is one of the controls that drops.
      int blendNeed = 0;
      if (fontSmall_) {
        textSizeShown(fontSmall_, project_.vjBlendMode.c_str(), 0,
                          &blendNeed, nullptr);
      }
      const int blendW = std::max(squeezed(kBlendNat, 52), blendNeed + 16);
      const int tapW   = squeezed(kTapNat, 34);
      const int bpmW   = squeezed(kBpmNat, 52);

      // The badge, first and largest.
      // The badge BREATHES ON THE BEAT -- a squash that decays across the beat
      // rather than a blink, so it reads as a pulse the eye can follow and the
      // operator can see the tempo the app is holding without looking at the
      // number. Information, not decoration.
      const double beat = vjBeatPhase();
      const double punch = std::pow(1.0 - beat, 4.0);        // sharp on, soft off
      const int squash = static_cast<int>(std::lround(punch * 4.0));
      SDL_Rect badge {cx, rowY + squash, badgeW, std::max(8, rowH - squash * 2)};
      Primitives::fillRect(controlRenderer_, badge, vjEdge);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, badge,
                           badgeW >= 76 ? "VJ MODE" : "VJ", pal.deep);
      cx += badgeW + 10;

      // Which decks are on the fader, named, because "A" and "B" mean nothing
      // if you cannot see which playlist each one is.
      const int deckCount = static_cast<int>(project_.decks.size());
      const int deckA = std::clamp(project_.vjDeckA, 0, std::max(0, deckCount - 1));
      const int deckB = std::clamp(project_.vjDeckB, 0, std::max(0, deckCount - 1));
      SDL_Rect aLbl {cx, rowY, lblW, rowH};
      drawUIPanel(aLbl, pal.tile, pal.deep, pal.mid);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, aLbl,
                           "A: " + std::to_string(deckA + 1), vjInk);
      cx += aLbl.w + 6;

      // The crossfader. Sized to take whatever is left after the fixed
      // controls, because it is the control the hands live on.
      const int bLblW = lblW;
      const int tail = bLblW + 6
                     + (showBlend ? blendW + 6 : 0)
                     + (showTap ? tapW + 6 : 0)
                     + (showBpm ? bpmW : 0) + kBarPad;
      // No lower clamp: a floor here is exactly how the tail got pushed off the
      // edge. The fader takes what is left, and the squeeze above is what keeps
      // that a usable amount.
      const int faderW = std::max(40, vjBar.x + vjBar.w - cx - tail);
      vjCrossfaderRect_ = SDL_Rect {cx, rowY, faderW, rowH};
      drawUIPanel(vjCrossfaderRect_, pal.tile, pal.deep, pal.mid);
      {
        const double mix = std::clamp(focusedOutput().crossfadeMix, 0.0, 1.0);
        // Fill from the left so the bar reads as "how much B", and a handle so
        // the exact position is visible at a glance from across a room.
        SDL_Rect fill {vjCrossfaderRect_.x + 2, vjCrossfaderRect_.y + 2,
                       std::max(0, static_cast<int>((vjCrossfaderRect_.w - 4) * mix)),
                       vjCrossfaderRect_.h - 4};
        Primitives::fillRect(controlRenderer_, fill, vjEdge);
        const int handleX = vjCrossfaderRect_.x + 2 +
          static_cast<int>((vjCrossfaderRect_.w - 4 - 6) * mix);
        // The handle LEANS the way it is travelling and settles back when it
        // stops -- the same trick as the mascot's drift, and it makes a slow
        // crossfade look like a hand moving rather than a value updating.
        const double travel = std::clamp((mix - vjMixShown_) * 26.0, -5.0, 5.0);
        vjMixShown_ += (mix - vjMixShown_) * 0.25;
        const int lean = static_cast<int>(std::lround(travel));
        SDL_Rect handle {handleX + lean, vjCrossfaderRect_.y, 6, vjCrossfaderRect_.h};
        Primitives::fillRect(controlRenderer_, handle, vjInk);
        // A wake behind it while it moves, which fades as it settles.
        if (std::abs(lean) > 0) {
          SDL_Rect wake {lean > 0 ? handleX : handleX + lean, vjCrossfaderRect_.y + 2,
                         std::abs(lean) + 6, vjCrossfaderRect_.h - 4};
          SDL_Color wakeInk = vjInk;
          wakeInk.a = static_cast<Uint8>(std::min(160, std::abs(lean) * 28));
          Primitives::fillRect(controlRenderer_, wake, wakeInk);
        }
        // The readout sits in its own well.
        //
        // Drawn straight onto the fader it was the SAME ink as the handle, so
        // whenever the handle passed under the number a digit disappeared into
        // it -- and the handle passes under the number at exactly the position
        // an operator cares about most. A dark plate behind it means the value
        // is legible over the fill, over the handle, and at every position in
        // between.
        std::ostringstream pos;
        pos << std::fixed << std::setprecision(2) << mix;
        int posW = 0;
        if (fontSmall_) {
          textSizeShown(fontSmall_, pos.str().c_str(), 0, &posW, nullptr);
        }
        posW = std::min(vjCrossfaderRect_.w - 6, posW + 10);
        if (posW > 12) {
          SDL_Rect well {vjCrossfaderRect_.x + (vjCrossfaderRect_.w - posW) / 2,
                         vjCrossfaderRect_.y + 3, posW, vjCrossfaderRect_.h - 6};
          Primitives::fillRect(controlRenderer_, well, pal.deep);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, well, pos.str(), vjInk);
        }
      }
      cx += faderW + 6;

      SDL_Rect bLbl {cx, rowY, bLblW, rowH};
      drawUIPanel(bLbl, pal.tile, pal.deep, pal.mid);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, bLbl,
                           "B: " + std::to_string(deckB + 1), vjInk);
      cx += bLblW + 6;

      if (showBlend) {
        SDL_Rect blendBtn {cx, rowY, blendW, rowH};
        drawUIPanel(blendBtn, pal.tile, pal.deep, pal.mid);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, blendBtn,
                             project_.vjBlendMode, vjInk);
        quickButtons_.push_back({blendBtn, QuickAction::VjCycleBlend,
                                 "How the two decks combine: dissolve, add, multiply"});
        cx += blendW + 6;
      }

      // TAP flashes on the beat, which is the only way to know at a glance
      // whether the tempo it is holding is the one in the room.
      if (showTap) {
        SDL_Rect tapBtn {cx, rowY, tapW, rowH};
        const bool onBeat = vjBeatPhase() < 0.18;
        drawUIPanel(tapBtn, onBeat ? vjEdge : pal.tile, pal.deep, pal.mid);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, tapBtn, "TAP",
                             onBeat ? pal.deep : vjInk);
        quickButtons_.push_back({tapBtn, QuickAction::VjTapTempo,
                                 "Tap the beat four times or more to set the tempo"});
        cx += tapW + 6;
      }

      if (showBpm) {
        SDL_Rect bpmBox {cx, rowY, bpmW, rowH};
        drawUIPanel(bpmBox, pal.tile, pal.deep, pal.mid);
        std::ostringstream bpm;
        bpm << std::fixed << std::setprecision(1) << project_.vjTempoBpm;
        // The unit is the first thing to go: a number ellipsized to "12..." is
        // worse than a number with no label on a box that is obviously the tempo.
        if (bpmW >= 80) bpm << " BPM";
        drawCenteredTextSafe(controlRenderer_, fontSmall_, bpmBox, bpm.str(),
                             project_.vjQuantiseTakes ? vjEdge : vjInk);
        quickButtons_.push_back({bpmBox, QuickAction::VjToggleQuantise,
                                 "Hold takes until the next beat, so what you do "
                                 "lands ON the music"});
      }

      // ROW TWO: the bar's phase and how takes meet it.
      {
        int x2 = vjBar.x + 8;
        const int gap2 = uiScaled(6);
        const int rowRight = vjBar.x + vjBar.w - 8;

        // The four-beat light. The current beat of the bar is lit, and the
        // first is the downbeat, so it is the one that stays the accent
        // colour when it is not lit.
        const int lit = vjBeatInBar();
        const int lampW = std::max(uiScaled(14), row2H);
        for (int i = 0; i < 4; ++i) {
          SDL_Rect lamp {x2, row2Y, lampW, row2H};
          const bool on = (i == lit);
          drawUIPanel(lamp, on ? vjEdge : pal.tile, pal.deep, pal.mid);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, lamp, std::to_string(i + 1),
                               on ? pal.deep : (i == 0 ? vjEdge : vjInk));
          x2 += lampW + uiScaled(3);
        }
        x2 += gap2 - uiScaled(3);

        // LINK. A lamp for the session, then the words: nobody else yet, or
        // how many are in it.
        const bool linkBuilt = deckboy::LinkSession::available();
        const std::size_t peers = link_.peers();
        std::string linkText = "LINK";
        if (project_.vjLinkEnabled) {
          linkText = peers == 0 ? "LINK: no peers"
            : peers == 1 ? "LINK: 1 peer"
            : deckboy::core::i18n::format("LINK: {1} peers", {std::to_string(peers)});
        }
        int linkNeed = 0;
        if (fontSmall_) {
          textSizeShown(fontSmall_, linkText.c_str(), 0, &linkNeed, nullptr);
        }
        const int linkW = std::max(uiScaled(70), linkNeed + row2H + uiScaled(16));
        if (x2 + linkW <= rowRight) {
          SDL_Rect linkBtn {x2, row2Y, linkW, row2H};
          const bool joined = project_.vjLinkEnabled && peers > 0;
          drawUIPanel(linkBtn, project_.vjLinkEnabled ? pal.tile : pal.deep, pal.deep, pal.mid);
          const int dot = std::max(uiScaled(6), row2H / 3);
          SDL_Rect lamp {linkBtn.x + uiScaled(6), linkBtn.y + (row2H - dot) / 2, dot, dot};
          Primitives::fillRect(controlRenderer_, lamp,
                               joined ? vjEdge : (project_.vjLinkEnabled ? pal.mid : pal.deep));
          SDL_Rect words {lamp.x + dot + uiScaled(4), linkBtn.y,
                          linkBtn.w - dot - uiScaled(14), row2H};
          drawCenteredTextSafe(controlRenderer_, fontSmall_, words, linkText,
                               linkBuilt ? vjInk : pal.mid);
          quickButtons_.push_back({linkBtn, QuickAction::VjToggleLink,
                                   linkBuilt
                                     ? "Join the Ableton Link session: the tempo and the bars "
                                       "of Live, Traktor, Rekordbox and any other Link app on the network"
                                     : "This build has no Ableton Link"});
          x2 += linkW + gap2;
        }

        // QUANTISE: click to step through beat, 1 bar, 2 bars, 4 bars, off.
        const deckboy::vjclock::Quantise quant {project_.vjQuantiseTakes, project_.vjQuantiseBeats};
        const char* quantText = deckboy::vjclock::quantiseLabel(quant);
        int quantNeed = 0;
        if (fontSmall_) {
          textSizeShown(fontSmall_, "QUANTISE: 4 bars", 0, &quantNeed, nullptr);
        }
        const int quantW = std::max(uiScaled(90), quantNeed + uiScaled(16));
        if (x2 + quantW <= rowRight) {
          SDL_Rect quantBtn {x2, row2Y, quantW, row2H};
          drawUIPanel(quantBtn, pal.tile, pal.deep, pal.mid);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, quantBtn, quantText,
                               quant.on ? vjEdge : vjInk);
          quickButtons_.push_back({quantBtn, QuickAction::VjCycleQuantise,
                                   "How long a take waits: for the next beat, or for 1, 2 "
                                   "or 4 bars. With Link on, the bars are the session's"});
          x2 += quantW + gap2;
        }

        // While a take is held: how long until it goes.
        const double waitLeft = vjTakeWaitSeconds();
        if (vjTakePending_ && x2 + uiScaled(60) <= rowRight) {
          std::ostringstream secs;
          secs << std::fixed << std::setprecision(1) << waitLeft;
          const std::string text = deckboy::core::i18n::format(
            project_.vjQuantiseBeats == 1 ? "TAKE waits for the beat: {1} s"
                                          : "TAKE waits for the bar: {1} s",
            {secs.str()});
          SDL_Rect waitRect {x2, row2Y, rowRight - x2, row2H};
          drawCenteredTextSafe(controlRenderer_, fontSmall_, waitRect, text, vjEdge);
        }
      }
      vjBarButtonCount = quickButtons_.size();
      if (reveal < 1.0) {
        SDL_SetRenderClipRect(controlRenderer_, hadBarClip ? &prevBarClip : nullptr);
      }
    } else {
      vjCrossfaderRect_ = SDL_Rect {0, 0, 0, 0};
    }

    int x = innerX;
    quickButtons_.erase(quickButtons_.begin() + static_cast<std::ptrdiff_t>(vjBarButtonCount),
                        quickButtons_.end());
    valueScrubZones_.clear();
    cueSettingsQuickButtonStartIndex_ = 0;
    cueSettingsScrubZoneStartIndex_ = 0;
    cueSettingsViewportRect_ = SDL_Rect {};
    cuePatternTypeDropdownRect_ = SDL_Rect {};
    cueTransitionStyleDropdownRect_ = SDL_Rect {};
    cueSourceTypeDropdownRect_ = SDL_Rect {};
    cueWindowSourceDropdownRect_ = SDL_Rect {};

    auto cueSummaryLabel = [&](const Cue* cue, int cueIndex, const std::string& fallback) {
      if (!cue || cueIndex < 0) {
        return fallback;
      }
      return cueDisplayToken(*cue, cueIndex) + "  " + cue->name;
    };
    double engDuration = engine ? engine->duration() : 0.0;
    double engPosition = engine ? engine->position() : 0.0;
    double remaining = engDuration > 0.0 ? engine->roomSecondsLeft(engDuration, engPosition) : 0.0;
    bool countdownActive = activeCue && engDuration > 0.0;
    bool liveDeleteWarnActive =
      pendingLiveDeleteConfirmDeckIndex_ == project_.focusedDeckIndex &&
      !pendingLiveDeleteConfirmMessage_.empty() &&
      animationNow_ <= pendingLiveDeleteConfirmUntilMs_;
    // NEW's guard shares the banner slot. It is not deck-scoped the way the
    // delete guard is -- NEW takes the whole show -- so it does not test the
    // focused deck, and it wins the slot if both are somehow armed at once.
    bool newShowWarnActive =
      !pendingNewShowConfirmMessage_.empty() &&
      animationNow_ <= pendingNewShowConfirmUntilMs_;
    bool confirmWarnActive = liveDeleteWarnActive || newShowWarnActive;
    const std::string& confirmWarnMessage =
      newShowWarnActive ? pendingNewShowConfirmMessage_ : pendingLiveDeleteConfirmMessage_;
    const Cue* timelineCue = activeCue ? activeCue : selectedCue;
    int timelineCueIndex = activeCue ? deck.activeIndex : deck.selectedIndex;
    double timelineDuration = 0.0;
    bool timelineZoomedToTrim = false;
    double timelineCueIn = 0.0;
    double timelineCueOut = 0.0;
    if (timelineCue) {
      if (timelineCue->kind == CueKind::Video || timelineCue->kind == CueKind::Audio) {
        double sourceDuration = std::max(0.0, timelineCue->duration);
        timelineCueIn = std::clamp(timelineCue->inPointSeconds, 0.0, sourceDuration);
        timelineCueOut = timelineCue->outPointSeconds > 0.0
          ? std::clamp(timelineCue->outPointSeconds, timelineCueIn, sourceDuration)
          : sourceDuration;
        timelineZoomedToTrim = timelineCueIn > 0.001 || timelineCueOut < sourceDuration - 0.001;
        timelineDuration = timelineZoomedToTrim
          ? std::max(0.01, timelineCueOut - timelineCueIn)
          : sourceDuration;
      } else if (timelineCue == activeCue && engDuration > 0.0) {
        timelineDuration = engDuration;
      } else {
        timelineDuration = timelineCue->stillDurationSeconds;
      }
    }
    double timelinePlaySeconds = 0.0;
    if (timelineCue == activeCue && timelineCue) {
      if (timelineCue->kind == CueKind::Video || timelineCue->kind == CueKind::Audio) {
        double absolutePlayhead = std::clamp(timelineCueIn + engPosition, timelineCueIn, timelineCueOut);
        timelinePlaySeconds = timelineZoomedToTrim
          ? std::clamp(absolutePlayhead - timelineCueIn, 0.0, timelineDuration)
          : absolutePlayhead;
      } else {
        timelinePlaySeconds = engPosition;
      }
    }
    float timelinePlayFrac = (timelineCue == activeCue && timelineDuration > 0.0)
      ? static_cast<float>(std::clamp(timelinePlaySeconds / timelineDuration, 0.0, 1.0))
      : -1.0f;
    float timelineInFrac = 0.0f;
    float timelineOutFrac = 1.0f;
    if (timelineCue && timelineDuration > 0.0 &&
        !timelineZoomedToTrim &&
        (timelineCue->kind == CueKind::Video || timelineCue->kind == CueKind::Audio)) {
      timelineInFrac = static_cast<float>(std::clamp(timelineCueIn / timelineDuration, 0.0, 1.0));
      timelineOutFrac = static_cast<float>(std::clamp(timelineCueOut / timelineDuration, 0.0, 1.0));
    }
    std::vector<double> timelinePausePoints = timelineCue ? timelineCue->pausePoints : std::vector<double> {};
    if (timelineCue &&
        !timelineZoomedToTrim &&
        (timelineCue->kind == CueKind::Video || timelineCue->kind == CueKind::Audio) &&
        timelineCueIn > 0.001) {
      for (double& pausePoint : timelinePausePoints) {
        pausePoint = std::clamp(timelineCueIn + pausePoint, timelineCueIn, timelineCueOut);
      }
    }

    // SCALED, like everything it has to hold. This was a bare 60, so at 150%
    // and 200% the two rows inside it grew with the font and the box did not --
    // the cue name, the clock and the countdown plate were squeezed into a
    // header the same height as at 1x. The rest of this block is still
    // unscaled and is tracked by tools/audit_scaled_layout.py; this one is
    // fixed because the countdown lives in it and the countdown is what got
    // reported.
    const int kTimelineHeaderH = uiScaled(60);
    // The rest of the column scaled too, now that a small window draws at a
    // small scale: these were raw pixels, so at 0.75x the lanes and the
    // transport row kept their 1x heights inside a column that had shrunk,
    // and the transport row went under the bottom bar.
    int kVideoLaneBaseH = uiScaled(92);
    int kAudioLaneBaseH = uiScaled(68);
    const int kTimelineGap = uiScaled(6);
    const int kDeleteWarnH = uiScaled(42);
    const int kTransportRowH = uiScaled(24);
    const int kMonitorGap = uiScaled(12);
    auto timelineReservedFor = [&](int videoH, int audioH) {
      return kTimelineHeaderH + 2 + videoH + kTimelineGap + audioH + kTimelineGap +
             kTransportRowH + (confirmWarnActive ? kDeleteWarnH + kTimelineGap : 0);
    };
    // SHORT OF ROOM, THE LANES GIVE WAY FIRST. Nothing in this column may be
    // pushed off the bottom -- the transport row is under everything and it is
    // the one that went. So when the column cannot hold the monitor at its
    // floor plus the lanes at their base, the audio lane shrinks, then the
    // video lane, and only then does the monitor go below its usual floor.
    int monitorFloorH = uiScaled(kProgramMonitorMinH);
    {
      int shortBy = monitorFloorH + kMonitorGap +
                    timelineReservedFor(kVideoLaneBaseH, kAudioLaneBaseH) - innerH;
      if (shortBy > 0) {
        const int audioGives = std::clamp(shortBy, 0, kAudioLaneBaseH - uiScaled(28));
        kAudioLaneBaseH -= audioGives;
        shortBy -= audioGives;
      }
      if (shortBy > 0) {
        const int videoGives = std::clamp(shortBy, 0, kVideoLaneBaseH - uiScaled(44));
        kVideoLaneBaseH -= videoGives;
        shortBy -= videoGives;
      }
      if (shortBy > 0) {
        monitorFloorH = std::max(uiScaled(90), monitorFloorH - shortBy);
      }
    }
    // Fixed timeline chrome plus the base lane heights. The operator can steal
    // extra height from the preview (timelineExtraH_, dragged via the splitter
    // below) to grow the two lanes; the video lane gets the larger share.
    int baseReservedH = timelineReservedFor(kVideoLaneBaseH, kAudioLaneBaseH);
    // Monitor height when no extra is taken; clamp the operator's request so
    // the preview never drops below its floor.
    int fullMonitorH = std::max(monitorFloorH, innerH - baseReservedH - kMonitorGap);
    programAreaRect_ = {innerX, innerY, innerW, innerH};
    programFullMonitorH_ = fullMonitorH;
    programMonitorFloorH_ = monitorFloorH;
    int maxExtra = std::max(0, fullMonitorH - monitorFloorH);
    timelineExtraH_ = std::clamp(timelineExtraH_, 0, maxExtra);
    int videoLaneH = kVideoLaneBaseH + (timelineExtraH_ * 57) / 100;
    int audioLaneH = kAudioLaneBaseH + (timelineExtraH_ - (timelineExtraH_ * 57) / 100);
    int reservedTimelineH = baseReservedH - kVideoLaneBaseH - kAudioLaneBaseH + videoLaneH + audioLaneH;
    int monitorAreaH = std::max(monitorFloorH, innerH - reservedTimelineH - kMonitorGap);

    // Program / Preview monitors.
    int monitorY = innerY;

    const int kVuMeterW = uiScaled(84);
    const int kVuMeterGap = uiScaled(8);
    int vuMeterW = std::clamp(innerW / 11, uiScaled(68), kVuMeterW);
    // A floor the column can actually hold at a small scale: a raw 360 was
    // wider than the whole column at 1024 wide, and the monitor ran over the
    // VU meter and on under the inspector.
    int monitorContentW = std::max(uiScaled(240), innerW - vuMeterW - kVuMeterGap);
    int programMonitorW = monitorContentW;

    int monitorH = std::max(monitorFloorH, monitorAreaH);
    // The program monitor's own left edge. VJ mode pushes it right to make room
    // for the A preview, and it must be a SEPARATE value from the column's x:
    // advancing x itself shifted the timeline info, both lanes and the whole
    // transport row right by the same amount while they kept the full column
    // width, so they ran off the right edge and were clipped by the inspector.
    int programMonitorX = x;

    // VJ MODE: A AND B GET THEIR OWN MONITORS, either side of the program.
    //
    // Without them the crossfader is a blind control. The playlists show cue
    // NAMES, and a name does not tell you what a clip looks like at the moment
    // you would bring it in front of an audience -- which is the whole reason
    // a mixer has two buses and not one.
    //
    // They take a quarter of the width each and leave the program the middle
    // half, because the program is still the thing being judged; these are for
    // knowing what is there, not for grading it.
    vjPreviewRectA_ = SDL_Rect {0, 0, 0, 0};
    vjPreviewRectB_ = SDL_Rect {0, 0, 0, 0};
    // THE GATE HAS TO MATCH WHAT THE ROW ACTUALLY NEEDS.
    //
    // 420 was a guess, and it was under the real cost: two previews at their
    // 140 floor, a programme at its 200 floor, and the gaps between them come
    // to ~492. Between those numbers the row was allowed through at a width
    // it could not fit into, so the pieces overlapped instead of the row
    // politely staying away.
    constexpr int kVjPreviewMinW = 140;
    constexpr int kVjProgramMinW = 200;
    constexpr int kVjMonitorRowMinW = kVjPreviewMinW * 2 + kVjProgramMinW + 12;
    if (project_.vjModeEnabled && project_.decks.size() > 1 &&
        programMonitorW >= kVjMonitorRowMinW) {
      const int sideW = std::clamp(programMonitorW / 4, kVjPreviewMinW, 420);
      vjPreviewRectA_ = SDL_Rect {x, monitorY, sideW, monitorH};
      vjPreviewRectB_ = SDL_Rect {x + programMonitorW - sideW, monitorY, sideW, monitorH};
      programMonitorX += sideW + 6;
      programMonitorW = std::max(200, programMonitorW - sideW * 2 - 12);
    }
    SDL_Rect programMonitorRect {programMonitorX, monitorY, programMonitorW, monitorH};
    // The VU sits after the whole monitor ROW, not after the program monitor.
    // Deriving it from the program rect put it on top of the B preview the
    // moment VJ mode shrank that rect to make room.
    const int monitorRowRight = vjPreviewRectB_.w > 0
      ? vjPreviewRectB_.x + vjPreviewRectB_.w
      : programMonitorRect.x + programMonitorRect.w;
    SDL_Rect vuMeterRect {
      monitorRowRight + kVuMeterGap,
      monitorY,
      vuMeterW,
      monitorH
    };
    int timelineTopY = programMonitorRect.y + programMonitorRect.h + kMonitorGap;

    // Program/timeline splitter — a draggable grip in the gap under the
    // monitor. Drag up to enlarge the timeline lanes (stealing height from the
    // preview); drag down to give it back. Only interactive when there is room
    // to move (maxExtra > 0).
    timelineSplitterRect_ = (maxExtra > 0)
      ? SDL_Rect {innerX, programMonitorRect.y + programMonitorRect.h, innerW, kMonitorGap}
      : SDL_Rect {};
    if (timelineSplitterRect_.w > 0) {
      bool active = layoutDragMode_ == LayoutDragMode::Timeline;
      bool hover = !inTouchMode() && pointInRect(mouseX_, mouseY_, timelineSplitterRect_);
      int gripW = std::clamp(innerW / 3, 80, 140);
      SDL_Rect grip {innerX + (innerW - gripW) / 2, timelineSplitterRect_.y + 1,
                     gripW, std::max(2, kMonitorGap - 2)};
      drawUIPanel(grip, active ? pal.dark : pal.shellInner, pal.deep,
                  hover || active ? pal.light : pal.mid);
      for (int d = 0; d < 3; ++d) {
        SDL_Rect pip {grip.x + grip.w / 2 - 8 + d * 8, grip.y + grip.h / 2 - 1, 3, 2};
        Primitives::fillRect(controlRenderer_, pip, active ? pal.light : pal.mid);
      }
    }

    // Scaled, and the two text rows sized from their own faces. The header
    // grew with the UI scale while the rows inside it stayed 22 and 24 pixels,
    // so at 150% the cue name and the clock under it ran together.
    const int tlLineH = std::max(uiScaled(22), textLineHeight(fontSmall_) + uiScaled(2));
    const int tlClockH = std::max(uiScaled(24), textLineHeight(fontMono_) + uiScaled(2));
    int countdownPanelW = std::clamp(innerW / 4, uiScaled(220), uiScaled(280));
    if (countdownPanelW > innerW - uiScaled(160)) {
      countdownPanelW = std::max(uiScaled(180), innerW / 3);
    }
    SDL_Rect timelineInfoRect {x, timelineTopY,
                               std::max(0, innerW - countdownPanelW - uiScaled(10)), kTimelineHeaderH};
    SDL_Rect countdownRect {timelineInfoRect.x + timelineInfoRect.w + uiScaled(10), timelineTopY,
                            std::max(0, innerW - timelineInfoRect.w - uiScaled(10)), kTimelineHeaderH};

    SDL_Rect timelineCueRect {timelineInfoRect.x, timelineInfoRect.y + uiScaled(1),
                              timelineInfoRect.w, tlLineH};
    drawTextSafe(controlRenderer_, fontSmall_, timelineCueRect,
                 timelineCue ? cueSummaryLabel(timelineCue, timelineCueIndex, "No cue loaded") : "No cue loaded",
                 pal.fg);
    // Directly under the cue name, whatever height that row turned out to be.
    SDL_Rect timelineClockRect {timelineInfoRect.x, timelineCueRect.y + timelineCueRect.h,
                                timelineInfoRect.w, tlClockH};
    std::string timelineClock = timelineCue == activeCue && timelineDuration > 0.0
      ? (formatSeconds(timelinePlaySeconds) + " / " + formatSeconds(timelineDuration))
      : (timelineDuration > 0.0 ? formatSeconds(timelineDuration) : "--:--");
    drawTextSafe(controlRenderer_, fontMono_, timelineClockRect, timelineClock, pal.dark);

    auto lerpColor = [](const SDL_Color& a, const SDL_Color& b, double t) {
      double clamped = std::clamp(t, 0.0, 1.0);
      return SDL_Color {
        static_cast<Uint8>(std::lround(a.r + (b.r - a.r) * clamped)),
        static_cast<Uint8>(std::lround(a.g + (b.g - a.g) * clamped)),
        static_cast<Uint8>(std::lround(a.b + (b.b - a.b) * clamped)),
        static_cast<Uint8>(std::lround(a.a + (b.a - a.a) * clamped))
      };
    };
    bool countdownWarn = countdownActive && remaining <= 10.0;
    bool countdownCritical = countdownActive && remaining <= 5.0;
    SDL_Color countdownFill = pal.dark;
    SDL_Color countdownDeep = pal.deep;
    SDL_Color countdownEdge = pal.light;
    SDL_Color countdownLabelInk = pal.mid;
    SDL_Color countdownInk = pal.light;
    if (countdownWarn) {
      double pulse = 0.5 + 0.5 * std::sin(static_cast<double>(animationNow_) / 140.0);
      SDL_Color amberFill {182, 118, 28, 255};
      SDL_Color hotFill {232, 170, 40, 255};
      SDL_Color amberDeep {66, 32, 4, 255};
      SDL_Color amberEdge {255, 235, 180, 255};
      countdownFill = lerpColor(amberFill, hotFill, pulse);
      countdownDeep = amberDeep;
      countdownEdge = amberEdge;
      countdownLabelInk = countdownCritical ? SDL_Color {255, 242, 214, 255} : SDL_Color {58, 28, 6, 255};
      countdownInk = countdownCritical ? SDL_Color {255, 252, 244, 255} : SDL_Color {28, 16, 6, 255};
    }
    drawUIPanel(countdownRect, countdownFill, countdownDeep, countdownEdge);
    SDL_Rect countdownLabelRect {countdownRect.x + uiScaled(10), countdownRect.y + uiScaled(4),
                                 countdownRect.w - uiScaled(20), tlLineH};
    drawTextSafe(controlRenderer_, fontSmall_, countdownLabelRect,
                 countdownActive ? "REMAINING" : "READY", countdownLabelInk);
    // NO MINUS SIGN. The plate above it already says REMAINING, so "-01:20.3"
    // under that word reads as minus one minute twenty REMAINING -- i.e. as
    // though the cue were already over and counting past. A broadcast
    // countdown wears the minus INSTEAD of a label, never as well as one.
    std::string countdownText = countdownActive ? formatSeconds(remaining) : "--:--";
    TTF_Font* countdownFont = fontLarge_ ? fontLarge_ : fontBase_;
    int countdownTextW = 0;
    int countdownTextH = 0;
    if (countdownFont &&
        textSizeShown(countdownFont, countdownText.c_str(), 0, &countdownTextW, &countdownTextH) &&
        (countdownTextW > countdownRect.w - 20 || countdownTextH > countdownRect.h - 24)) {
      countdownFont = fontBase_ ? fontBase_ : countdownFont;
      if (countdownFont &&
          textSizeShown(countdownFont, countdownText.c_str(), 0, &countdownTextW, &countdownTextH) &&
          (countdownTextW > countdownRect.w - 20 || countdownTextH > countdownRect.h - 24) &&
          fontSmall_) {
        countdownFont = fontSmall_;
      }
    }
    SDL_Rect countdownValueRect {countdownRect.x + uiScaled(8),
                                 countdownLabelRect.y + countdownLabelRect.h,
                                 countdownRect.w - uiScaled(16),
                                 std::max(uiScaled(18),
                                          countdownRect.h - uiScaled(4) - tlLineH)};
    drawCenteredTextSafe(controlRenderer_, countdownFont, countdownValueRect, countdownText, countdownInk);

    SDL_Rect videoLaneOuter {x, timelineTopY + kTimelineHeaderH + 2, innerW, videoLaneH};
    SDL_Rect audioLaneOuter {x, videoLaneOuter.y + videoLaneOuter.h + kTimelineGap, innerW, audioLaneH};
    int deleteWarnY = audioLaneOuter.y + audioLaneOuter.h + kTimelineGap;
    int transportRowY = deleteWarnY + (confirmWarnActive ? (kDeleteWarnH + kTimelineGap) : 0);
    progressBarRect_ = insetRect(videoLaneOuter, 3);
    SDL_Rect audioLaneRect = insetRect(audioLaneOuter, 2);
    audioProgressBarRect_ = audioLaneRect;  // audio lane is click-to-seek too
    drawUIPanel(videoLaneOuter, pal.tile, pal.deep, pal.mid);
    drawUIPanel(audioLaneOuter, pal.tile, pal.deep, pal.mid);
    // Ink follows the fill: these sit on the lane, which is now the tile role,
    // so they use fg (which falls back to deep). Left as deep they vanished on
    // any theme with a dark tile.
    drawText(controlRenderer_, fontSmall_, "VIDEO", pal.fg,
             videoLaneOuter.x + 8, videoLaneOuter.y + 2);
    drawText(controlRenderer_, fontSmall_, "AUDIO", pal.fg,
             audioLaneOuter.x + 8, audioLaneOuter.y + 2);

    auto drawTimelineLoadingAnimation = [&](const SDL_Rect& laneRect,
                                           const char* label = "LOADING",
                                           bool audioMode = false) {
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
      Primitives::fillRect(controlRenderer_, laneRect, SDL_Color {7, 12, 7, 148});
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);

      int widgetW = std::min(uiScaled(188), std::max(uiScaled(124), laneRect.w - uiScaled(28)));
      // The label slot is the pixel font's own line height (18px at 1x), and
      // the widget is built around it: a fixed slot clipped the word once the
      // font grew with the UI scale.
      const int labelH = std::max(uiScaled(18),
                                  textLineHeight(fontPixel_ ? fontPixel_ : fontSmall_));
      int widgetH = std::min(uiScaled(28) + labelH,
                             std::max(uiScaled(16) + labelH, laneRect.h - uiScaled(16)));
      SDL_Rect widget {
        laneRect.x + (laneRect.w - widgetW) / 2,
        laneRect.y + (laneRect.h - widgetH) / 2,
        widgetW,
        widgetH
      };
      drawUIPanel(widget, pal.light, pal.deep, pal.mid);

      // Every size goes through uiScaled: written as raw pixels, the label
      // grew with the font at 1.5x and the box around it did not, so
      // "LOADING" sat on top of the cells.
      constexpr int kCellCount = 5;
      const int kCellW = uiScaled(20);
      const int kCellH = uiScaled(16);
      const int kCellGap = uiScaled(6);
      int stripW = kCellCount * kCellW + (kCellCount - 1) * kCellGap;
      int stripX = widget.x + (widget.w - stripW) / 2;
      int stripY = widget.y + uiScaled(6);
      int activeCell = static_cast<int>((animationNow_ / 140) % kCellCount);
      int accentCell = static_cast<int>((animationNow_ / 220) % kCellCount);

      for (int i = 0; i < kCellCount; ++i) {
        int bob = (i == activeCell) ? uiScaled(2) : ((i + accentCell) % kCellCount == 0 ? uiScaled(1) : 0);
        SDL_Rect cell {stripX + i * (kCellW + kCellGap), stripY - bob, kCellW, kCellH};
        SDL_Color fill = (i == activeCell) ? pal.dark : pal.mid;
        SDL_Color ink = (i == activeCell) ? pal.light : pal.deep;
        drawUIPanel(cell, fill, pal.deep, pal.light);

        if (audioMode) {
          int barCount = 3;
          int barGap = uiScaled(2);
          int barW = uiScaled(3);
          int barsTotalW = barCount * barW + (barCount - 1) * barGap;
          int barsX = cell.x + (cell.w - barsTotalW) / 2;
          int baseY = cell.y + cell.h - uiScaled(4);
          for (int bar = 0; bar < barCount; ++bar) {
            double phase = static_cast<double>(animationNow_) * 0.012 + i * 0.9 + bar * 0.6;
            int barH = uiScaled(3) + static_cast<int>(std::lround((std::sin(phase) * 0.5 + 0.5) * uiScaled(6)));
            SDL_Rect meter {barsX + bar * (barW + barGap), baseY - barH, barW, barH};
            Primitives::fillRect(controlRenderer_, meter, ink);
          }
        } else {
          SDL_Rect frameInner {cell.x + uiScaled(4), cell.y + uiScaled(3),
                                cell.w - uiScaled(8), cell.h - uiScaled(6)};
          SDL_Color innerFill = (i == activeCell) ? pal.light : pal.dark;
          Primitives::fillRect(controlRenderer_, frameInner, innerFill);

          const int hole = uiScaled(2);
          const int inset = uiScaled(1);
          SDL_Rect sprocketTopL {cell.x + inset, cell.y + hole, hole, hole};
          SDL_Rect sprocketBottomL {cell.x + inset, cell.y + cell.h - hole * 2, hole, hole};
          SDL_Rect sprocketTopR {cell.x + cell.w - inset - hole, cell.y + hole, hole, hole};
          SDL_Rect sprocketBottomR {cell.x + cell.w - inset - hole, cell.y + cell.h - hole * 2, hole, hole};
          Primitives::fillRect(controlRenderer_, sprocketTopL, ink);
          Primitives::fillRect(controlRenderer_, sprocketBottomL, ink);
          Primitives::fillRect(controlRenderer_, sprocketTopR, ink);
          Primitives::fillRect(controlRenderer_, sprocketBottomR, ink);
        }
      }

      int dotCount = static_cast<int>((animationNow_ / 180) % 4);
      std::string loadingLabel = label;
      for (int i = 0; i < dotCount; ++i) {
        loadingLabel += '.';
      }
      SDL_Rect loadingRect {widget.x + uiScaled(4), widget.y + widget.h - labelH - uiScaled(2),
                            widget.w - uiScaled(8), labelH};
      TTF_Font* loadingFont = fontPixel_ ? fontPixel_ : fontSmall_;
      int loadingTextW = 0;
      int loadingTextH = 0;
      if (!loadingFont ||
          !textSizeShown(loadingFont, loadingLabel.c_str(), 0, &loadingTextW, &loadingTextH) ||
          loadingTextW > loadingRect.w) {
        loadingFont = fontSmall_ ? fontSmall_ : loadingFont;
      }
      if (loadingFont &&
          textSizeShown(loadingFont, loadingLabel.c_str(), 0, &loadingTextW, &loadingTextH) &&
          loadingTextW > loadingRect.w &&
          fontMono_) {
        loadingFont = fontMono_;
      }
      double pulse = 0.5 + 0.5 * std::sin(static_cast<double>(animationNow_) / 160.0);
      SDL_Color inkA = pal.deep;
      SDL_Color inkB = pal.dark;
      SDL_Color loadingInk {
        static_cast<Uint8>(std::lround(inkA.r + (inkB.r - inkA.r) * pulse)),
        static_cast<Uint8>(std::lround(inkA.g + (inkB.g - inkA.g) * pulse)),
        static_cast<Uint8>(std::lround(inkA.b + (inkB.b - inkA.b) * pulse)),
        255
      };
      drawCenteredTextSafe(controlRenderer_, loadingFont, loadingRect,
                           loadingLabel, loadingInk);
    };

    // Audio-lane companion to drawTimelineLoadingAnimation. Uses the same
    // widget frame and pulsing LOADING label so the two feel like siblings,
    // but the iconography is an animated EQ meter (rising/falling bars) to
    // clearly distinguish audio-loading from video-filmstrip-loading.
    auto drawAudioTimelineLoadingAnimation = [&](const SDL_Rect& laneRect) {
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
      Primitives::fillRect(controlRenderer_, laneRect, SDL_Color {7, 12, 7, 148});
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);

      int widgetW = std::min(uiScaled(188), std::max(uiScaled(124), laneRect.w - uiScaled(28)));
      // The label slot is the pixel font's own line height (18px at 1x), and
      // the widget is built around it: a fixed slot clipped the word once the
      // font grew with the UI scale.
      const int labelH = std::max(uiScaled(18),
                                  textLineHeight(fontPixel_ ? fontPixel_ : fontSmall_));
      int widgetH = std::min(uiScaled(28) + labelH,
                             std::max(uiScaled(16) + labelH, laneRect.h - uiScaled(16)));
      SDL_Rect widget {
        laneRect.x + (laneRect.w - widgetW) / 2,
        laneRect.y + (laneRect.h - widgetH) / 2,
        widgetW,
        widgetH
      };
      drawUIPanel(widget, pal.light, pal.deep, pal.mid);

      constexpr int kBarCount = 9;
      const int kBarW = uiScaled(8);
      const int kBarGap = uiScaled(4);
      int metersW = kBarCount * kBarW + (kBarCount - 1) * kBarGap;
      int metersX = widget.x + (widget.w - metersW) / 2;
      int metersTop = widget.y + uiScaled(5);
      int metersBot = widget.y + widget.h - labelH - uiScaled(4);
      int metersH = std::max(uiScaled(6), metersBot - metersTop);

      SDL_Rect baseline {metersX - uiScaled(2), metersBot, metersW + uiScaled(4), uiScaled(1)};
      Primitives::fillRect(controlRenderer_, baseline, pal.deep);

      for (int i = 0; i < kBarCount; ++i) {
        double phase = static_cast<double>(animationNow_) / 160.0
                     + static_cast<double>(i) * 0.62;
        double s = 0.5 + 0.5 * std::sin(phase);
        double env = 0.18 + 0.82 * (s * s);
        int barH = std::max(uiScaled(2), static_cast<int>(std::round(env * metersH)));
        SDL_Rect bar {metersX + i * (kBarW + kBarGap),
                      metersBot - barH,
                      kBarW,
                      barH};
        SDL_Color barFill = (env > 0.75) ? pal.dark : pal.mid;
        drawUIPanel(bar, barFill, pal.deep, pal.light);
        SDL_Rect cap {bar.x + uiScaled(1), bar.y, bar.w - uiScaled(2), uiScaled(2)};
        Primitives::fillRect(controlRenderer_, cap, pal.light);
      }

      int dotCount = static_cast<int>((animationNow_ / 180) % 4);
      std::string loadingLabel = "LOADING";
      for (int i = 0; i < dotCount; ++i) {
        loadingLabel += '.';
      }
      SDL_Rect loadingRect {widget.x + uiScaled(4), widget.y + widget.h - labelH - uiScaled(2),
                            widget.w - uiScaled(8), labelH};
      TTF_Font* loadingFont = fontPixel_ ? fontPixel_ : fontSmall_;
      int loadingTextW = 0;
      int loadingTextH = 0;
      if (!loadingFont ||
          !textSizeShown(loadingFont, loadingLabel.c_str(), 0, &loadingTextW, &loadingTextH) ||
          loadingTextW > loadingRect.w) {
        loadingFont = fontSmall_ ? fontSmall_ : loadingFont;
      }
      if (loadingFont &&
          textSizeShown(loadingFont, loadingLabel.c_str(), 0, &loadingTextW, &loadingTextH) &&
          loadingTextW > loadingRect.w &&
          fontMono_) {
        loadingFont = fontMono_;
      }
      double pulse = 0.5 + 0.5 * std::sin(static_cast<double>(animationNow_) / 160.0);
      SDL_Color inkA = pal.deep;
      SDL_Color inkB = pal.dark;
      SDL_Color loadingInk {
        static_cast<Uint8>(std::lround(inkA.r + (inkB.r - inkA.r) * pulse)),
        static_cast<Uint8>(std::lround(inkA.g + (inkB.g - inkA.g) * pulse)),
        static_cast<Uint8>(std::lround(inkA.b + (inkB.b - inkA.b) * pulse)),
        255
      };
      drawCenteredTextSafe(controlRenderer_, loadingFont, loadingRect,
                           loadingLabel, loadingInk);
    };

    auto drawTimelineMarkerLine = [&](float frac, SDL_Color color) {
      int px = progressBarRect_.x + static_cast<int>(std::round(std::clamp(frac, 0.0f, 1.0f) * progressBarRect_.w));
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
      SDL_SetRenderDrawColor(controlRenderer_, color.r, color.g, color.b, color.a);
      SDL_RenderLine(controlRenderer_, px, progressBarRect_.y, px, progressBarRect_.y + progressBarRect_.h);
      SDL_RenderLine(controlRenderer_, px, audioLaneRect.y, px, audioLaneRect.y + audioLaneRect.h);
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
    };

    // Time graduation lines only make sense over an actual timeline. Content
    // (filmstrip/waveform) overpaints them, so drawing them unconditionally
    // meant they only ever showed through on the EMPTY lanes — stray vertical
    // bars under the "take or select a cue..." placeholder. Theme ink instead
    // of a hardcoded dark green so light themes don't get harsh lines.
    if (timelineCue && timelineDuration > 0.0) {
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
      SDL_Color gridInk = pal.dark;
      for (int grid = 1; grid < 8; ++grid) {
        float frac = static_cast<float>(grid) / 8.0f;
        int px = progressBarRect_.x + static_cast<int>(std::round(frac * progressBarRect_.w));
        SDL_SetRenderDrawColor(controlRenderer_, gridInk.r, gridInk.g, gridInk.b, 140);
        SDL_SetRenderClipRect(controlRenderer_, &progressBarRect_);
        SDL_RenderLine(controlRenderer_, px, progressBarRect_.y, px, progressBarRect_.y + progressBarRect_.h - 1);
        SDL_SetRenderClipRect(controlRenderer_, &audioLaneRect);
        SDL_RenderLine(controlRenderer_, px, audioLaneRect.y, px, audioLaneRect.y + audioLaneRect.h - 1);
      }
      SDL_SetRenderClipRect(controlRenderer_, nullptr);
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
    }

    bool timelineStripFailed = false;
    bool timelineHasCurrentSelectedThumb =
      timelineCue && timelineCue == selectedCue &&
      selectedThumbnailCueKey_ == cueVisualCacheKey(*timelineCue) &&
      selectedThumbnailTex_ && selectedThumbnailTexW_ > 0 && selectedThumbnailTexH_ > 0;
    bool timelineStripLoadingCurrent =
      timelineCue && timelineCue->kind == CueKind::Video &&
      timelineStripCueKey_ == cueVisualCacheKey(*timelineCue) &&
      timelineStripLoading_.load();
    if (timelineCue && timelineCue->kind == CueKind::Video) {
      std::lock_guard<std::mutex> lk(timelineStripMutex_);
      timelineStripFailed = timelineStripFailedCueKey_ == cueVisualCacheKey(*timelineCue);
    }

    if (timelineCue && timelineCue->kind == CueKind::Video &&
        timelineStripTex_ && timelineStripCueId_ == timelineCue->id &&
        timelineStripTexW_ > 0 && timelineStripTexH_ > 0) {
      SDL_Rect stripDst = progressBarRect_;
      SDL_SetTextureBlendMode(timelineStripTex_, SDL_BLENDMODE_NONE);
      // Smooth (linear) upscale for the photographic thumbnails.
      SDL_SetTextureScaleMode(timelineStripTex_, SDL_SCALEMODE_LINEAR);
      // Draw each tile into its own equal column with an aspect-preserving
      // centre-crop (fill), rather than stretching the whole strip to the lane
      // rect. Stretching skewed every thumbnail's aspect as the lane grew
      // taller via the splitter; cropping keeps them all consistent at any
      // lane size. Columns use rounded edges so they tile seamlessly.
      const int stripTiles = kTimelineStripThumbCount;
      const double srcAspect =
        static_cast<double>(kTimelineStripThumbW) / static_cast<double>(kTimelineStripThumbH);
      for (int ti = 0; ti < stripTiles; ++ti) {
        int colX0 = stripDst.x + ti * stripDst.w / stripTiles;
        int colX1 = stripDst.x + (ti + 1) * stripDst.w / stripTiles;
        SDL_Rect dst {colX0, stripDst.y, std::max(1, colX1 - colX0), stripDst.h};
        int srcX = ti * (kTimelineStripThumbW + kTimelineStripPadding);
        SDL_Rect src {srcX, 0, kTimelineStripThumbW, kTimelineStripThumbH};
        double dstAspect = static_cast<double>(dst.w) / static_cast<double>(std::max(1, dst.h));
        if (srcAspect > dstAspect) {
          // Source is wider than the column — crop its sides.
          int cropW = std::max(1, static_cast<int>(std::lround(kTimelineStripThumbH * dstAspect)));
          src.x = srcX + (kTimelineStripThumbW - cropW) / 2;
          src.w = cropW;
        } else {
          // Source is taller than the column — crop top and bottom.
          int cropH = std::max(1, static_cast<int>(std::lround(kTimelineStripThumbW / dstAspect)));
          src.y = (kTimelineStripThumbH - cropH) / 2;
          src.h = cropH;
        }
        SDL_RenderTexture(controlRenderer_, timelineStripTex_, &src, &dst);
      }
      if (timelineStripLoadingCurrent) {
        drawTimelineLoadingAnimation(progressBarRect_);
      }
    } else if (timelineCue && timelineCue->kind == CueKind::Video &&
               timelineHasCurrentSelectedThumb) {
      SDL_Rect dst = progressBarRect_;
      SDL_SetTextureBlendMode(selectedThumbnailTex_, SDL_BLENDMODE_NONE);
      SDL_RenderTexture(controlRenderer_, selectedThumbnailTex_, nullptr, &dst);
      if (!timelineStripFailed) {
        drawTimelineLoadingAnimation(progressBarRect_);
      }
    // A STILL IS NOT EXEMPT FROM ITS OWN ASPECT RATIO.
    //
    // Image cues used to have a branch of their own here that drew the
    // thumbnail across the whole lane with no source rect -- a 16:9 picture
    // squashed into a strip about a thousand pixels wide and sixty tall, which
    // is why a still looked wrong in the timeline and nothing else did. Every
    // other non-video kind already fell through to the tiled, aspect-preserving
    // branch below; images now do too, so one rule covers the lot.
    } else if (timelineCue &&
               timelineHasCurrentSelectedThumb &&
               timelineCue->kind != CueKind::Video &&
               selectedThumbnailTex_ && selectedThumbnailTexW_ > 0 && selectedThumbnailTexH_ > 0) {
      SDL_SetTextureBlendMode(selectedThumbnailTex_, SDL_BLENDMODE_NONE);
      float aspect = static_cast<float>(selectedThumbnailTexW_) / static_cast<float>(std::max(1, selectedThumbnailTexH_));
      int tileW = std::max(56, static_cast<int>(std::round(progressBarRect_.h * aspect)));
      for (int tileX = progressBarRect_.x; tileX < progressBarRect_.x + progressBarRect_.w; tileX += tileW + 2) {
        SDL_Rect dst {tileX, progressBarRect_.y, std::min(tileW, progressBarRect_.x + progressBarRect_.w - tileX), progressBarRect_.h};
        SDL_RenderTexture(controlRenderer_, selectedThumbnailTex_, nullptr, &dst);
      }
    } else if (timelineCue) {
      if (timelineCue->kind == CueKind::Video && !timelineStripFailed) {
        drawTimelineLoadingAnimation(progressBarRect_);
      } else {
        drawCenteredTextSafe(controlRenderer_, fontSmall_, progressBarRect_,
                             timelineCue->kind == CueKind::Video
                               ? "filmstrip unavailable"
                               : "no video lane for this cue",
                             pal.inkSoft);
      }
    } else {
      drawCenteredTextSafe(controlRenderer_, fontSmall_, progressBarRect_, "take or select a cue to open the timeline",
                           pal.inkSoft);
      // Idle animation — subtle orbiting dots in the timeline strip (safe UI chrome area)
      if (!engine || engine->state() == TransportState::Stopped) {
        SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderClipRect(controlRenderer_, &progressBarRect_);
        SDL_Color idleDot = pal.mid;
        for (int d = 0; d < 5; ++d) {
          double phase = static_cast<double>(animationNow_) * 0.0008 + d * 1.256;
          int dx = progressBarRect_.x + progressBarRect_.w / 2 + static_cast<int>(std::cos(phase) * (progressBarRect_.w / 6));
          int dy = progressBarRect_.y + progressBarRect_.h / 2 + static_cast<int>(std::sin(phase * 0.7) * (progressBarRect_.h / 3));
          idleDot.a = static_cast<Uint8>(30 + 60 * std::abs(std::sin(phase * 0.5 + d)));
          drawStar(controlRenderer_, dx, dy, 2, idleDot);
        }
        SDL_SetRenderClipRect(controlRenderer_, nullptr);
        SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
      }
    }

    if (timelineDuration > 0.0) {
      int leftShadeW = static_cast<int>(std::round(progressBarRect_.w * std::clamp(timelineInFrac, 0.0f, 1.0f)));
      int rightShadeW = static_cast<int>(std::round(progressBarRect_.w * (1.0f - std::clamp(timelineOutFrac, 0.0f, 1.0f))));
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
      if (leftShadeW > 0) {
        SDL_Rect shade {progressBarRect_.x, progressBarRect_.y, leftShadeW, progressBarRect_.h};
        Primitives::fillRect(controlRenderer_, shade, SDL_Color{8, 14, 8, 170});
      }
      if (rightShadeW > 0) {
        SDL_Rect shade {progressBarRect_.x + progressBarRect_.w - rightShadeW, progressBarRect_.y, rightShadeW, progressBarRect_.h};
        Primitives::fillRect(controlRenderer_, shade, SDL_Color{8, 14, 8, 170});
      }
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);

      // SAY THAT THE VIEW IS TRIMMED.
      //
      // The timeline already zooms to the trim region -- it always has -- and
      // that is exactly why nothing looked like it happened: zoomed, the in
      // point sits at 0 and the out point at 1, so both shades above have zero
      // width and the bar is drawn identically to an untrimmed clip. The
      // playhead sweeps the full width either way. Reported as "it doesn't
      // zoom in, or indicate it enough"; it was the second half.
      //
      // Caps at the two ends in the in/out colours used everywhere else, and
      // the range in words, so the view states what it is showing.
      if (timelineZoomedToTrim && progressBarRect_.w > 0) {
        const int capW = std::max(3, uiScaled(4));
        Primitives::fillRect(controlRenderer_,
                             SDL_Rect{progressBarRect_.x, progressBarRect_.y,
                                      capW, progressBarRect_.h},
                             SDL_Color{80, 220, 80, 255});
        Primitives::fillRect(controlRenderer_,
                             SDL_Rect{progressBarRect_.x + progressBarRect_.w - capW,
                                      progressBarRect_.y, capW, progressBarRect_.h},
                             SDL_Color{220, 80, 80, 255});
        TTF_Font* trimFont = fontPixelSmall_ ? fontPixelSmall_ : fontSmall_;
        if (trimFont) {
          // THE RANGE, and not the source total. The total was in this string
          // and kept being ellipsized away at ordinary window widths -- and
          // widening the rect to fit only moved where it broke. It is already
          // on the playlist row and in the inspector; what is NOT anywhere
          // else is that this view is showing a trimmed region, which is the
          // whole point of the readout.
          const std::string range =
            "TRIM " + formatSeconds(timelineCueIn) + " - " +
            formatSeconds(timelineCueOut);
          int tw = 0, th = 0;
          textSizeShown(trimFont, range.c_str(), 0, &tw, &th);
          // Centred in the bar when it fits, and simply left out when it does
          // not -- a truncated readout of a time range is worse than none.
          // drawText, NOT drawTextSafe. drawTextSafe insets by 12px before it
          // ellipsizes, so a rect sized to the measured width loses the last
          // characters however the string is shortened -- "of 25...", then
          // "01:..." once the total was dropped. The ruler labels a few lines
          // below already use drawText for exactly this reason, and say so.
          if (tw + capW * 4 < progressBarRect_.w && th < progressBarRect_.h) {
            const int tx = progressBarRect_.x + (progressBarRect_.w - tw) / 2;
            const int ty = progressBarRect_.y + (progressBarRect_.h - th) / 2;
            SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
            Primitives::fillRect(controlRenderer_,
                                 SDL_Rect{tx - 5, ty - 1, tw + 10, th + 2},
                                 SDL_Color{8, 14, 8, 190});
            SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
            drawText(controlRenderer_, trimFont, range,
                     SDL_Color{200, 230, 200, 255}, tx, ty);
          }
        }
      }
    }

    if (timelineCue && !timelinePausePoints.empty() && timelineDuration > 0.0) {
      for (double pp : timelinePausePoints) {
        float ppFrac = static_cast<float>(std::clamp(pp / timelineDuration, 0.0, 1.0));
        drawTimelineMarkerLine(ppFrac, SDL_Color{220, 120, 30, 190});
      }
    }

    trimInHandleRect_ = {};
    trimOutHandleRect_ = {};
    if (timelineDuration > 0.0) {
      if (timelineCue && timelineCue->inPointSeconds > 0.001) {
        drawTimelineMarkerLine(timelineInFrac, SDL_Color{30, 200, 60, 220});
      }
      if (timelineCue && timelineCue->outPointSeconds > 0.001 &&
          (!timelineZoomedToTrim ? timelineCue->outPointSeconds < timelineDuration - 0.01
                                 : timelineCue->outPointSeconds < std::max(0.0, timelineCue->duration) - 0.01)) {
        drawTimelineMarkerLine(timelineOutFrac, SDL_Color{220, 50, 40, 220});
      }
      if (timelineCue == activeCue && activeCue) {
        constexpr int kHandleW = 8;
        int kHandleH = videoLaneH - 4;
        if (activeCue->inPointSeconds > 0.001) {
          int inX = progressBarRect_.x + static_cast<int>(std::round(progressBarRect_.w * timelineInFrac)) - kHandleW / 2;
          inX = std::clamp(inX, progressBarRect_.x, progressBarRect_.x + progressBarRect_.w - kHandleW);
          trimInHandleRect_ = {inX, progressBarRect_.y, kHandleW, kHandleH};
        }
        if (activeCue->outPointSeconds > 0.001 &&
            (!timelineZoomedToTrim ? activeCue->outPointSeconds < timelineDuration - 0.01
                                   : activeCue->outPointSeconds < std::max(0.0, activeCue->duration) - 0.01)) {
          int outX = progressBarRect_.x + static_cast<int>(std::round(progressBarRect_.w * timelineOutFrac)) - kHandleW / 2;
          outX = std::clamp(outX, progressBarRect_.x, progressBarRect_.x + progressBarRect_.w - kHandleW);
          trimOutHandleRect_ = {outX, progressBarRect_.y, kHandleW, kHandleH};
        }
      }
    }

    bool timelineCueFileAudio = timelineCue && timelineCue->hasAudio &&
      (timelineCue->kind == CueKind::Video || timelineCue->kind == CueKind::Audio);
    bool timelineCueLiveAudio = timelineCue && timelineCue->hasAudio && !timelineCueFileAudio;
    if (timelineCueFileAudio) {
      bool _wfPending = false;
      WaveformPeaks peaks = getWaveformPeaks(resolvedCueFilesystemPathString(*timelineCue, currentProjectFile_), _wfPending);
      drawWaveform(controlRenderer_, audioLaneRect, peaks, timelineCue->audioChannels >= 2, timelinePlayFrac, timelineInFrac, timelineOutFrac,
                   timelinePausePoints, timelineDuration, waveformGainScale(*timelineCue));
      drawAudioFadeEnvelope(audioLaneRect, *timelineCue);
      if (peaks.empty() && _wfPending) {
        drawAudioTimelineLoadingAnimation(audioLaneRect);
      }
    } else if (timelineCueLiveAudio) {
      // Live sources (camera/NDI/SRT) carry audio but have no finite
      // waveform to analyze — say so instead of a loading animation that
      // can never finish.
      drawCenteredTextSafe(controlRenderer_, fontSmall_, audioLaneRect, "live audio",
                           pal.inkSoft);
    } else {
      drawCenteredTextSafe(controlRenderer_, fontSmall_, audioLaneRect, "no audio track",
                           pal.inkSoft);
    }

    if (timelinePlayFrac >= 0.0f && timelinePlayFrac <= 1.0f) {
      drawTimelineMarkerLine(timelinePlayFrac, SDL_Color{200, 220, 80, 255});
      // Playhead sparkle — pulsing star at the playhead top when playing
      if (engine && engine->state() == TransportState::Playing) {
        SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
        int phX = progressBarRect_.x + static_cast<int>(timelinePlayFrac * progressBarRect_.w);
        double phPhase = static_cast<double>(animationNow_) * 0.004;
        SDL_Color phStar {200, 220, 80, static_cast<Uint8>(120 + 135 * std::abs(std::sin(phPhase)))};
        drawStar(controlRenderer_, phX, progressBarRect_.y - 4, 3, phStar);
        SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
      }
    }

    if (timelineDuration > 0.0) {
      // Timeline ruler labels — drawn inside the video lane content area (progressBarRect_)
      // so they don't overlap with the "VIDEO" label in the outer panel border region.
      // Use drawText directly: safeTextRect's 12px inset on 96px rects truncates time strings.
      //
      // WHEN ZOOMED, THE RULER READS THE SOURCE'S CLOCK, not the trim's. The
      // bar is a window onto the middle of a clip, so labelling its left edge
      // "0:00" says the trimmed section is the whole file -- which is exactly
      // the impression this whole change exists to correct.
      int rulerY = progressBarRect_.y + 2;
      const double rulerBase = timelineZoomedToTrim ? timelineCueIn : 0.0;
      std::string leftStr = timelineZoomedToTrim ? formatSeconds(rulerBase) : std::string("0:00");
      std::string midStr = formatSeconds(rulerBase + timelineDuration / 2.0);
      std::string rightStr = formatSeconds(rulerBase + timelineDuration);
      // PAST THE LANE'S OWN NAME. The comment above claimed the ruler sits
      // inside the content area and so cannot collide with the "VIDEO" label
      // in the border -- but progressBarRect_ is inset by THREE pixels, and the
      // lane label starts eight in. "VIDEO" was at x+8 and "0:00" at x+7, three
      // pixels apart vertically, so they were printed on top of each other and
      // had been for as long as both existed.
      //
      // The left label moves right of the name rather than the name moving,
      // because a left-aligned ruler label always sits just right of the tick
      // it marks anyway; nothing about the reading changes.
      int laneNameW = 0, laneNameH = 0;
      if (fontSmall_) {
        textSizeShown(fontSmall_, "VIDEO", 0, &laneNameW, &laneNameH);
      }
      drawText(controlRenderer_, fontSmall_, leftStr, pal.dark,
               progressBarRect_.x + 4 + laneNameW + uiScaled(8), rulerY);
      int midW = 0, midH = 0;
      if (fontSmall_ && textSizeShown(fontSmall_, midStr.c_str(), 0, &midW, &midH)) {
        drawText(controlRenderer_, fontSmall_, midStr, pal.dark,
                 progressBarRect_.x + progressBarRect_.w / 2 - midW / 2, rulerY);
      }
      int rightW = 0, rightH = 0;
      if (fontSmall_ && textSizeShown(fontSmall_, rightStr.c_str(), 0, &rightW, &rightH)) {
        drawText(controlRenderer_, fontSmall_, rightStr, pal.dark,
                 progressBarRect_.x + progressBarRect_.w - rightW - 4, rulerY);
      }
    }

    // --- Program monitor / live output view ---
    // THE FACE COMES BACK WHENEVER NOTHING IS LIVE.
    //
    // It used to retire for good the first time a clip loaded, so after one
    // take of the evening the empty monitor was a black rectangle for the rest
    // of it -- and James asked for it back more than once. "Nothing live" is
    // the playlists' answer, not the monitor texture's: with an output armed
    // the composite tap keeps delivering a frame even when it is all black,
    // and that black frame is not something to look at.
    // A racked cue is not a live one: STOP darkens the deck and leaves its cue
    // racked, so "has an active cue" stayed true after every stop. Live means
    // the engine has a picture up -- or, for a text cue, which never has a
    // decoded frame, that it is not stopped.
    bool anythingLive = false;
    for (int d = 0; d < static_cast<int>(project_.decks.size()) && !anythingLive; ++d) {
      // A LAYERS, MOSAIC or MULTI-OUT group, or a cue on one output, plays
      // in the playlist's lanes, each with an engine of its own; during a
      // MOSAIC the playlist itself has no cue on air at all. Without this the
      // monitor went black over a MOSAIC that both outputs were showing
      // (2026-12-10).
      if (d < static_cast<int>(deckRuntimes_.size())) {
        for (const auto& entry : deckRuntimes_[static_cast<std::size_t>(d)].lanes) {
          const auto& laneRt = entry.second.rt;
          if (!laneRt || !laneRt->mediaEngine) continue;
          const MediaEngine& laneEngine = *laneRt->mediaEngine;
          // As for the playlist's own engine below: a text cue has no decoded
          // picture, so it is live while it is not stopped (Codex's review).
          const Cue* laneCue = laneEngine.activeCue();
          if (laneCue && laneCue->kind == CueKind::Text ? laneEngine.state() != TransportState::Stopped
                                                        : laneEngine.hasPictureToShow()) {
            anythingLive = true;
            break;
          }
        }
        if (anythingLive) break;
      }
      const Cue* cue = activeCuePtr(d);
      const MediaEngine* deckEngine = mediaEngineForDeck(d);
      if (!cue || !deckEngine) continue;
      anythingLive = cue->kind == CueKind::Text
        ? deckEngine->state() != TransportState::Stopped
        : deckEngine->hasPictureToShow();
    }
    bool hasLiveVideo = anythingLive &&
                        controlPreviewTex_ && controlPreviewTexW_ > 0 && controlPreviewTexH_ > 0;
    // NOT STRAIGHT BACK AFTER A QUICK CUE. A lower third or a sting is up for
    // seconds, and the face popping in the moment it ends read as the desk
    // interrupting the show (James, 2026-10-09). It returns once the monitor
    // has been empty for kMascotReturnMs; until then the monitor stays dark
    // rather than flashing to the bright idle fill. Before anything has been
    // live this session it is there from the start, as it always was.
    //
    // NOT AT ALL WHILE THE SHOW IS LIVE (James, 2026-10-21: one-off lower
    // thirds fired minutes apart still had the face back between them). An
    // armed output counts as live, so it stays away for the whole show and
    // only returns kMascotReturnMs after the outputs are off and nothing runs.
    constexpr Uint64 kMascotReturnMs = 10000;
    if (anythingLive || showIsLive()) programmeLastLiveMs_ = animationNow_;
    const bool mascotWaiting = !anythingLive && programmeLastLiveMs_ != 0 &&
                               animationNow_ - programmeLastLiveMs_ < kMascotReturnMs;
    bool showMascot = !anythingLive && !mascotWaiting;
    if (!showMascot) {
      mascotShownSinceMs_ = 0;
    } else if (mascotShownSinceMs_ == 0) {
      mascotShownSinceMs_ = animationNow_;
    }
    mascotHidden_ = !showMascot;
    // The mascot needs a dark backdrop for its bright LCD face to read, so the
    // empty monitor goes deep while it's up (instead of the bright idle fill).
    bool darkMonitorBg = hasLiveVideo || showMascot || mascotWaiting;
    SDL_Color programBg = darkMonitorBg ? pal.deep : pal.light;
    SDL_Color programBorder = darkMonitorBg ? pal.dark : pal.mid;

    drawUIPanel(programMonitorRect, programBg, pal.deep, programBorder);
    
    // Dominant LIVE badge
    SDL_Rect liveBadge {programMonitorRect.x + uiScaled(4), programMonitorRect.y + uiScaled(3),
                        std::max(uiScaled(54), measuredTextWidth(fontSmall_, "LIVE") + uiScaled(16)),
                        std::max(uiScaled(26), textLineHeight(fontSmall_) + uiScaled(6))};
    drawUIPanel(liveBadge, pal.dark, pal.deep, pal.mid);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, liveBadge, "LIVE", pal.light);
    // WHERE THE HEADER CHROME ACTUALLY ENDS, measured rather than assumed. The
    // picture's rect used to start at a raw `y + 28` while this badge, the
    // OUT/DEC/STR pills beside it and the caption at the foot were all sized
    // with uiScaled() -- so at 1.5x the row was taller than the 28 reserved and
    // the picture was drawn straight over it. It clipped the corner off this
    // badge and sliced the "Output 1 3840x2160" caption in half lengthwise,
    // which is what shipped in the README screenshot.
    monitorChromeTop_ = liveBadge.y + liveBadge.h;
    // EVERY BUTTON IN THIS ROW IS THE LIVE BADGE'S HEIGHT, and scales with it.
    // WARP, MULTI, ARRANGE and the telemetry pills were raw 76x26 pixels on a
    // row that grows with the interface -- so at 150% they shrank relative to
    // everything round them, and WARP, the only way into the whole warp
    // editor, read as a dim status label. James: "where is all of this warp
    // ui?"
    const int hdrBtnY = liveBadge.y;
    const int hdrBtnH = liveBadge.h;
    const int hdrPad = uiScaled(8);
    const int hdrWarpW = std::max(uiScaled(76), measuredTextWidth(fontSmall_, "WARP") + uiScaled(28));
    const int hdrWarpX = programMonitorRect.x + programMonitorRect.w - hdrWarpW - hdrPad;
    // MASK sits flush against WARP: the two edit on the same monitor.
    const int hdrMaskW = std::max(uiScaled(70), measuredTextWidth(fontSmall_, "MASK") + uiScaled(28));
    const int hdrMaskX = hdrWarpX - hdrMaskW - uiScaled(6);
    const int hdrArrangeW = normalizeOutputType(focusedOutput().outputType) == "presenter"
      ? std::max(uiScaled(84), measuredTextWidth(fontSmall_, "ARRANGE") + uiScaled(20)) : 0;
    const int hdrMultiW = project_.decks.size() > 1 ? uiScaled(66) : 0;
    const int hdrActionsLeft = hdrMaskX - (hdrArrangeW ? hdrArrangeW + uiScaled(6) : 0)
      - (hdrMultiW ? hdrMultiW + uiScaled(4) : 0);
    // Live sparkle — gentle pulsing star when output is active
    if (hasLiveVideo) {
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
      double phase = static_cast<double>(animationNow_) * 0.003;
      SDL_Color liveStarC = pal.light;
      liveStarC.a = static_cast<Uint8>(100 + 155 * std::abs(std::sin(phase)));
      drawStar(controlRenderer_, liveBadge.x + liveBadge.w + 8,
               liveBadge.y + liveBadge.h / 2, 3, liveStarC);
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
    }
    int monitorTelemetryEndX = liveBadge.x + liveBadge.w;
    {
      int focOutIdx = std::clamp(project_.focusedOutputIndex, 0, std::max(0, static_cast<int>(project_.outputs.size()) - 1));
      int telemetryDeckIndex = std::clamp(project_.focusedDeckIndex, 0, std::max(0, static_cast<int>(project_.decks.size()) - 1));
      if (focOutIdx >= 0 && focOutIdx < static_cast<int>(project_.outputs.size())) {
        telemetryDeckIndex = std::clamp(project_.outputs[focOutIdx].hostDeckIndex,
                                        0, std::max(0, static_cast<int>(project_.decks.size()) - 1));
      }
      // SPOKEN sits beside OUTPUT (James 2026-11-28): the spoken countdown's
      // quick ON/OFF, set up in Settings > Audio (app_spoken_countdown.ipp).
      std::array<std::string, 4> telemetryLabels {
        programMonitorOutputTelemetryLabel(focOutIdx),
        std::string(spokenSettings().on ? "SPOKEN ON" : "SPOKEN OFF"),
        programMonitorDecodeTelemetryLabel(telemetryDeckIndex),
        programMonitorStreamTelemetryLabel(focOutIdx),
      };
      auto splitTelemetryLabel = [](const std::string& label) {
        size_t split = label.find(' ');
        if (split == std::string::npos) {
          return std::pair<std::string, std::string> {label, ""};
        }
        return std::pair<std::string, std::string> {
          label.substr(0, split),
          trim(label.substr(split + 1))
        };
      };
      auto telemetryColors = [&](const std::string& label) {
        SDL_Color fill = hasLiveVideo ? pal.deep : pal.light;
        SDL_Color ink = hasLiveVideo ? pal.light : pal.deep;
        // An output missing frames reads as a fault, whatever its average says.
        if (label.find("ERR") != std::string::npos ||
            (label.rfind("OUTPUT ", 0) == 0 && outputMissingFrames(focOutIdx))) {
          fill = SDL_Color {94, 56, 8, 255};
          ink = SDL_Color {255, 238, 182, 255};
        } else if (label.find("OFF") != std::string::npos) {
          fill = pal.mid;
          ink = pal.deep;
        } else if (label.find("WARM") != std::string::npos) {
          fill = pal.light;
          ink = pal.deep;
        }
        return std::pair<SDL_Color, SDL_Color> {fill, ink};
      };
      const int kTelemetryBadgePreferredW = uiScaled(180);
      // 100, not 116: at 1920x1080 the row had room for one 116 chip and
      // SPOKEN, the second (a switch), was never drawn (CI, 12-06). OUTPUT
      // drops to OUT in a narrow chip, so two fit side by side.
      const int kTelemetryBadgeMinW = uiScaled(100);
      const int kTelemetryBadgeH = hdrBtnH;
      const int kTelemetryGap = uiScaled(3);
      const int kProgramLabelMinW = uiScaled(110);
      int badgeX = liveBadge.x + liveBadge.w + uiScaled(4);
      int warpBtnLeft = hdrActionsLeft;
      // THE CAMERA IN USE LIGHT: while Motion reads a camera, an amber chip
      // left of MASK says so, and opens the card that switches it off.
      drawEditBtnRect_ = SDL_Rect {};
      if (drawCue()) {
        const int drawW = std::max(uiScaled(64), measuredTextWidth(fontSmall_, "DRAW") + uiScaled(24));
        warpBtnLeft -= drawW + uiScaled(4);
        drawEditBtnRect_ = SDL_Rect {warpBtnLeft, hdrBtnY, drawW, hdrBtnH};
        const bool drawing = drawEditor_.open;
        drawUIPanel(drawEditBtnRect_, paletteToggleFill(drawing), pal.deep, pal.light);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, drawEditBtnRect_, "DRAW", paletteToggleInk(drawing));
      }
      motionLampRect_ = SDL_Rect {};
      if (project_.motionEnabled) {
        const int lampW = std::max(uiScaled(70), measuredTextWidth(fontSmall_, "MOTION") + uiScaled(20));
        warpBtnLeft -= lampW + uiScaled(4);
        motionLampRect_ = SDL_Rect {warpBtnLeft, hdrBtnY, lampW, hdrBtnH};
        drawUIPanel(motionLampRect_, SDL_Color {120, 84, 14, 255}, pal.deep, SDL_Color {242, 179, 61, 255});
        drawCenteredTextSafe(controlRenderer_, fontSmall_, motionLampRect_, "MOTION",
                             SDL_Color {255, 228, 160, 255});
      }
      // INFO (app_info_panel.ipp): lit while open; RED while a line is red
      // and the panel is closed (James 2026-12-02).
      {
        const int infoW = std::max(uiScaled(56), measuredTextWidth(fontSmall_, "INFO") + uiScaled(20));
        warpBtnLeft -= infoW + uiScaled(4);
        infoButtonRect_ = SDL_Rect {warpBtnLeft, hdrBtnY, infoW, hdrBtnH};
        const bool red = !infoPanelOpen_ && infoWorstLevel(infoLines()) == InfoBad;
        if (red) {
          drawUIPanel(infoButtonRect_, SDL_Color {160, 40, 34, 255}, pal.deep, SDL_Color {240, 120, 110, 255});
          drawCenteredTextSafe(controlRenderer_, fontSmall_, infoButtonRect_, "INFO", SDL_Color {255, 236, 230, 255});
        } else {
          drawUIPanel(infoButtonRect_, paletteToggleFill(infoPanelOpen_), pal.deep, pal.light);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, infoButtonRect_, "INFO", paletteToggleInk(infoPanelOpen_));
        }
        quickButtons_.push_back({infoButtonRect_, QuickAction::InfoToggle,
                                 red ? "Something will fail the show: open INFO" : "Picture, outputs and control at a glance (Shift+I)"});
      }
      // Keep exactly the PROGRAM / SCOPES switch's room after the chips (its
      // longest name, its padding and the gaps either side), measured: the
      // flat 110 kept more than it needs and cost SPOKEN its place at 1080p.
      int programSwitchRoom = kProgramLabelMinW + hdrPad;
      if (TTF_Font* lf = fontPixelSmall_ ? fontPixelSmall_ : fontSmall_) {
        int longest = 0;
        for (const char* name : {"PROGRAM", "SCOPES", "BOTH"}) {
          int w = 0;
          textSizeShown(lf, name, 0, &w, nullptr);
          longest = std::max(longest, w);
        }
        programSwitchRoom = longest + uiScaled(18) + uiScaled(8) + uiScaled(4);
      }
      int telemetryRightLimit = std::max(badgeX, warpBtnLeft - programSwitchRoom);
      int availableTelemetryW = std::max(0, telemetryRightLimit - badgeX);
      int telemetryCount = 0;
      outputBadgeRect_ = SDL_Rect {};
      spokenBadgeRect_ = SDL_Rect {};
      if (availableTelemetryW >= kTelemetryBadgeMinW) {
        telemetryCount = std::min<int>(
          static_cast<int>(telemetryLabels.size()),
          (availableTelemetryW + kTelemetryGap) / (kTelemetryBadgeMinW + kTelemetryGap));
      }
      // EACH CHIP AS WIDE AS ITS OWN WORDS when the row is short: "OUT OFF"
      // needs far less than "SPOKEN OFF", and an even split cut SPOKEN to
      // "SPOK..." at 1920x1080 while OUT had room to spare.
      auto chipNeeds = [&](const std::string& telemetryLabel, bool shortForm) {
        auto [l, v] = splitTelemetryLabel(telemetryLabel);
        if (shortForm && deckboy::core::i18n::passthrough()) {
          if (l == "OUTPUT") l = "OUT";
          else if (l == "DECODE") l = "DEC";
          else if (l == "STREAM") l = "STR";
        }
        int lw = 0, lh = 0;
        textSizeShown(fontSmall_, l.c_str(), l.size(), &lw, &lh);
        const std::string vs = shownText(v.empty() ? std::string("--.-") : v);
        TTF_Font* vf = vs.size() > 4 ? fontSmall_ : fontMono_;
        int vw = 0, vh = 0;
        deckboy::render::shaping::textSize(vf, vs.c_str(), 0, &vw, &vh);
        return lw * 6 / 5 + 4 + std::max(vw + uiScaled(4), uiScaled(20)) + uiScaled(12) + 2;
      };
      auto naturalWidths = [&](int count, bool shortForm) {
        std::vector<int> w;
        int sum = kTelemetryGap * std::max(0, count - 1);
        for (int i = 0; i < count; ++i) {
          w.push_back(chipNeeds(telemetryLabels[static_cast<size_t>(i)], shortForm));
          sum += w.back();
        }
        return std::make_pair(w, sum);
      };
      // One more chip when the words of all of them fit.
      while (telemetryCount < static_cast<int>(telemetryLabels.size()) &&
             naturalWidths(telemetryCount + 1, true).second <= availableTelemetryW) {
        ++telemetryCount;
      }
      std::vector<int> badgeWidths;
      if (telemetryCount > 0) {
        int totalGap = kTelemetryGap * (telemetryCount - 1);
        const int evenW = std::clamp((availableTelemetryW - totalGap) / telemetryCount,
                                     kTelemetryBadgeMinW, kTelemetryBadgePreferredW);
        badgeWidths.assign(static_cast<std::size_t>(telemetryCount), evenW);
        auto [fullW, fullSum] = naturalWidths(telemetryCount, false);
        auto [shortW, shortSum] = naturalWidths(telemetryCount, true);
        const bool evenFits = [&] {
          for (int i = 0; i < telemetryCount; ++i)
            if (fullW[static_cast<std::size_t>(i)] > evenW) return false;
          return true;
        }();
        if (!evenFits && shortSum <= availableTelemetryW) {
          const int extra = (availableTelemetryW - shortSum) / telemetryCount;
          for (int i = 0; i < telemetryCount; ++i)
            badgeWidths[static_cast<std::size_t>(i)] = shortW[static_cast<std::size_t>(i)] + extra;
        }
      }
      if (telemetryCount > 0) {
        for (int ti = 0; ti < telemetryCount; ++ti) {
          const std::string& telemetryLabel = telemetryLabels[static_cast<size_t>(ti)];
          const int badgeW = badgeWidths[static_cast<std::size_t>(ti)];
          SDL_Rect badge {badgeX, hdrBtnY, badgeW, kTelemetryBadgeH};
          auto [fill, ink] = telemetryColors(telemetryLabel);
          drawUIPanel(badge, fill, pal.deep, pal.mid);
          auto [labelText, valueText] = splitTelemetryLabel(telemetryLabel);
          // Size the label from the text it actually contains, not from half
          // the badge. The fixed half-width was tuned to Segoe UI: on Linux
          // (Liberation/DejaVu, both wider) the same badges rendered
          // "OUTP...", "DEC...", "STRE..." at an identical window size, and
          // macOS would differ again. Measuring makes the split font- and
          // platform-independent, and it cannot crowd Windows — a narrower
          // font simply measures smaller and hands the surplus to the value.
          //
          // The value is right-aligned and short ("OFF", "25.9", "--.-"), so it
          // gets a reserved minimum and the label takes what is left.
          // The value's room is its own measured width (it was a raw 44 px,
          // which at 1.4x left "SPOKEN" two letters short of fitting).
          int kBadgeValueMinW = 0;
          {
            const std::string v = shownText(valueText.empty() ? std::string("--.-") : valueText);
            TTF_Font* vf = v.size() > 4 ? fontSmall_ : fontMono_;
            int vh = 0;
            deckboy::render::shaping::textSize(vf, v.c_str(), 0, &kBadgeValueMinW, &vh);
            kBadgeValueMinW = std::max(kBadgeValueMinW + uiScaled(4), uiScaled(20));
          }
          int measuredLabelW = 0, measuredLabelH = 0;
          textSizeShown(fontSmall_, labelText.c_str(), labelText.size(),
                            &measuredLabelW, &measuredLabelH);
          const int labelWCap = std::max(uiScaled(40), badge.w - kBadgeValueMinW - uiScaled(12));
          // +12, not +4: drawTextSafe insets the rect before laying out, so a
          // rect measured to the exact string width still ellipsizes. The
          // on-air badges in app_render_control.ipp hit this and pad by 10;
          // measuring exactly and padding by 4 reproduced the bug ("OUT...").
          // safeTextRect takes up to a twelfth of the box from EACH side, so a
          // box only 12 px wider than its word lost the word's end once the
          // word passed about 70 px ("SPOK...", 12-09).
          const int labelNeedW = measuredLabelW * 6 / 5 + 4;
          int labelW = std::clamp(labelNeedW, 40, labelWCap);
          SDL_Rect badgeLabelRect {badge.x + 6, badge.y, labelW, badge.h};
          SDL_Rect badgeValueRect {badgeLabelRect.x + badgeLabelRect.w + 4, badge.y,
                                   std::max(20, badge.w - (badgeLabelRect.w + 16)), badge.h};
          // When the full word will not fit, drop to a DESIGNED abbreviation
          // rather than letting the ellipsizer chew it. In a 116px status chip
          // "OUTP..." spends three characters on dots and reads as damage;
          // "OUT" reads as a deliberate label. Falls through to the ellipsizer
          // for anything not in this table, so nothing can overflow.
          std::string shownLabel = labelText;
          // The abbreviations are ENGLISH ones, so only an English desk uses
          // them; a translated label is fitted by drawTextSafe instead.
          if (labelNeedW > labelWCap && deckboy::core::i18n::passthrough()) {
            static const std::pair<const char*, const char*> kShortLabels[] = {
              {"OUTPUT", "OUT"}, {"DECODE", "DEC"}, {"STREAM", "STR"},
              {"PROGRAM", "PGM"}, {"PREVIEW", "PVW"},
            };
            for (const auto& [full, shortForm] : kShortLabels) {
              if (labelText == full) {
                shownLabel = shortForm;
                break;
              }
            }
          }
          drawTextSafe(controlRenderer_, fontSmall_, badgeLabelRect,
                       ellipsizeToPixelWidth(fontSmall_, shownLabel, badgeLabelRect.w), ink);
          // TRANSLATED BEFORE IT IS FITTED, then drawn as is: fitting "OFF"
          // and drawing its translation is how the Arabic one lost its first
          // letter off the edge of the badge.
          std::string shownValue = valueText.empty() ? "--.-" : valueText;
          shownValue = shownText(shownValue);
          TTF_Font* valueFont = shownValue.size() > 4 ? fontSmall_ : fontMono_;
          shownValue = ellipsizeToPixelWidth(valueFont, shownValue, badgeValueRect.w);
          int valueTextW = 0, valueTextH = 0;
          deckboy::render::shaping::textSize(valueFont, shownValue.c_str(), 0, &valueTextW,
                                             &valueTextH);
          SDL_Rect badgeClip = snapRectToGrid(badge);
          SDL_SetRenderClipRect(controlRenderer_, &badgeClip);
          drawTextRaw(controlRenderer_, valueFont, shownValue, ink,
                      badgeValueRect.x + std::max(0, badgeValueRect.w - valueTextW),
                      badgeValueRect.y + (badgeValueRect.h - valueTextH) / 2);
          SDL_SetRenderClipRect(controlRenderer_, nullptr);
          // The OUTPUT chip is a switch (handleOutputBadgeClick), so it says
          // what a click will do.
          if (ti == 0) {
            outputBadgeRect_ = badge;
            if (pointInRect(mouseX_, mouseY_, badge)) {
              drawHoverTip(project_.outputs.size() > 1
                             ? "Click to open Video Outputs"
                             : focusedOutput().enabled
                               ? "Click to turn off, or open Video Outputs"
                               : "Click to turn the output on",
                           badge.x + badge.w / 2, badge.y + badge.h, true);
            }
          }
          if (ti == 1) {
            spokenBadgeRect_ = badge;
            if (pointInRect(mouseX_, mouseY_, badge)) {
              drawHoverTip(spokenSettings().on ? "Click to stop saying the time left"
                                               : "Click to say the time left aloud (set it up in Settings > Audio)",
                           badge.x + badge.w / 2, badge.y + badge.h, true);
            }
          }
          badgeX += badgeW + kTelemetryGap;
          monitorTelemetryEndX = badge.x + badge.w;
        }
      }
    }

    // ARRANGE toggle, shown only when the focused output IS a presenter view.
    // A control that would do nothing is worse than no control: it invites
    // somebody to press it and then work out why the projector did not move.
    {
      const bool isPresenter =
        normalizeOutputType(focusedOutput().outputType) == "presenter";
      if (isPresenter) {
        // Flush against WARP, from WARP's own geometry, so the gap between
        // the two stays the same at every scale.
        const int btnW = hdrArrangeW;
        presenterLayoutBtnRect_ = {hdrMaskX - btnW - uiScaled(6), hdrBtnY, btnW, hdrBtnH};
        const bool on = presenterLayoutEditMode_;
        drawUIPanel(presenterLayoutBtnRect_, paletteToggleFill(on), pal.deep,
                    pal.light);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, presenterLayoutBtnRect_,
                             "ARRANGE", paletteToggleInk(on));
      } else {
        presenterLayoutBtnRect_ = {};
        presenterLayoutEditMode_ = false;
      }
    }

    // ── MULTI toggle, left of WARP ──────────────────────────────────────
    //
    // Only with more than one playlist: on a single-deck show the grid would
    // be the programme and one tile of the same thing, so the button would
    // offer a worse version of what is already on screen.
    multiviewBtnRect_ = SDL_Rect {};
    if (project_.decks.size() > 1) {
      const int mvW = hdrMultiW;
      multiviewBtnRect_ = {hdrActionsLeft, hdrBtnY, mvW, hdrBtnH};
      const bool on = project_.multiviewMode != 0;
      drawUIPanel(multiviewBtnRect_, paletteToggleFill(on), pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, multiviewBtnRect_,
                           "MULTI", paletteToggleInk(on));
    }

    // WARP edit toggle button in program monitor header
    {
      // Lit from the OUTPUT, which is what the button actually arms --
      // asking the deck meant it never lit however armed the warp was.
      const OutputTarget& warpDeck = focusedOutput();
      bool warpActive = warpEditorVisible();
      (void)warpDeck;
      warpEditBtnRect_ = {hdrWarpX, hdrBtnY, hdrWarpW, hdrBtnH};
      SDL_Color warpFill = paletteToggleFill(warpActive);
      // The ink the theme says contrasts with the fill. pal.fg here was the
      // dim chrome ink, which is what made the button read as a label.
      SDL_Color warpInk2 = paletteToggleInk(warpActive);
      drawUIPanel(warpEditBtnRect_, warpFill, pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, warpEditBtnRect_,
                           "WARP", warpInk2);
      // MASK: the mask editor's points on this monitor (app_mask_editor.ipp).
      maskEditBtnRect_ = {hdrMaskX, hdrBtnY, hdrMaskW, hdrBtnH};
      const bool maskActive = maskEditor_.open;
      drawUIPanel(maskEditBtnRect_, paletteToggleFill(maskActive), pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, maskEditBtnRect_, "MASK",
                           paletteToggleInk(maskActive));
      // MODE and RESET buttons are in the warp overlay toolbar now, not in the header
      if (!warpActive) {
        warpModeBtnRect_ = {};
        warpResetBtnRect_ = {};
      }
    }
    int monitorLabelX = monitorTelemetryEndX + uiScaled(8);
    {
      int monitorLabelAvailW = std::max(0, hdrActionsLeft - monitorLabelX - uiScaled(4));
      TTF_Font* monitorLabelFont = fontPixelSmall_ ? fontPixelSmall_ : fontSmall_;
      // THE MONITOR'S VIEW SWITCH, where its label was: PROGRAM, SCOPES
      // (the output measured, drawn over the picture) or BOTH.
      scopesViewBtnRect_ = {};
      if (monitorLabelFont) {
        int labelW = 0;
        textSizeShown(monitorLabelFont, "PROGRAM", 0, &labelW, nullptr);
        const int btnW = labelW + uiScaled(18);
        if (btnW <= monitorLabelAvailW) {
          scopesViewBtnRect_ = SDL_Rect {monitorLabelX, hdrBtnY, btnW, hdrBtnH};
          const bool lit = monitorView_ != MonitorView::Program;
          drawUIPanel(scopesViewBtnRect_, paletteToggleFill(lit), pal.deep, pal.light);
          drawCenteredTextSafe(controlRenderer_, monitorLabelFont, scopesViewBtnRect_,
                               monitorViewName(monitorView_), paletteToggleInk(lit));
        }
      }
    }
    
    // After the picture, so they FRAME it rather than hide under it.
    drawMonitorCornerTicks(warpMonitorInner_, hasLiveVideo);

    {
      // THE CAPTION IS THE MONITOR'S OUTPUT PICKER: the output whose picture
      // the monitor shows, its size, and a click to pick another.
      monitorOutputPickRect_ = {};
      if (!project_.outputs.empty()) {
        const int last = static_cast<int>(project_.outputs.size()) - 1;
        const std::optional<int> tapped = previewTapOutputIndex(/*allowOff=*/true);
        const int shown = std::clamp(tapped ? *tapped : project_.focusedOutputIndex, 0, last);
        auto [outW, outH] = outputRenderSizeForOutput(shown);
        std::string outInfo = outputLabel(shown) + "  " + std::to_string(outW) + "x" + std::to_string(outH) + "  \xe2\x96\xbe";
        const int lineH = std::max(uiScaled(20), textLineHeight(fontSmall_));
        int infoW = 0;
        textSizeShown(fontSmall_, outInfo.c_str(), 0, &infoW, nullptr);
        const SDL_Rect outInfoRect {programMonitorRect.x + uiScaled(4), monitorChromeBottom_,
                                    std::min(programMonitorRect.w - uiScaled(8), infoW + uiScaled(8)), lineH};
        drawTextSafe(controlRenderer_, fontSmall_, outInfoRect, outInfo,
                     hasLiveVideo ? pal.mid : (showMascot ? pal.inkSoft : pal.dark));
        monitorOutputPickRect_ = outInfoRect;
      }
    }

    // Draw A and B either side of the program. After the program monitor is
    // laid out, so they never fight it for space.
    if (vjPreviewRectA_.w > 0) {
      const int deckCount = static_cast<int>(project_.decks.size());
      const int decks[2] = {std::clamp(project_.vjDeckA, 0, deckCount - 1),
                            std::clamp(project_.vjDeckB, 0, deckCount - 1)};
      const SDL_Rect rects[2] = {vjPreviewRectA_, vjPreviewRectB_};
      const double mix = std::clamp(focusedOutput().crossfadeMix, 0.0, 1.0);
      for (int side = 0; side < 2; ++side) {
        const SDL_Rect& box = rects[side];
        // The one the audience is mostly seeing is edged, so a glance says
        // which way the fader is sitting without reading its number.
        const bool winning = side == 0 ? mix < 0.5 : mix > 0.5;
        drawUIPanel(box, pal.deep, pal.deep,
                    winning ? SDL_Color {255, 176, 32, 255} : pal.mid);
        SDL_Rect label {box.x + 4, box.y + 3, box.w - 8, 20};
        drawTextSafe(controlRenderer_, fontPixelSmall_ ? fontPixelSmall_ : fontSmall_,
                     label,
                     (side == 0 ? "A - DECK " : "B - DECK ") +
                       std::to_string(decks[side] + 1),
                     winning ? SDL_Color {255, 232, 120, 255} : pal.inkSoft);
        SDL_Rect inner {box.x + 4, box.y + 26, box.w - 8, box.h - 34};
        SDL_Texture* tex = vjPreviewTex_[side];
        if (tex && vjPreviewTexW_[side] > 0 && vjPreviewTexH_[side] > 0) {
          const Cue* deckCue = activeCuePtr(decks[side]);
          renderTextureWithCueGeometry(controlRenderer_, tex, vjPreviewTexW_[side],
                                       vjPreviewTexH_[side], deckCue, inner,
                                       SDL_BLENDMODE_BLEND, nullptr,
                                       outputRenderSizeForDeck(decks[side]).first);
        } else {
          // Say WHY there is no picture rather than showing an empty box: a
          // deck with nothing taken looks identical to one that is broken.
          //
          // "Nothing taken" is the idle state, so it gets a heckler -- side 0
          // is the sceptic, side 1 the grump. "No preview" is a FAULT and keeps
          // its plain words; a cartoon over a broken deck would be hiding it.
          const Cue* deckCue = activeCuePtr(decks[side]);
          if (!deckCue && drawVjHeckler(inner, animationNow_, side == 0 ? 0 : 2)) {
            // the character said it
          } else {
            drawCenteredTextSafe(controlRenderer_, fontSmall_, inner,
                                 deckCue ? "no preview" : "nothing taken", pal.inkSoft);
          }
        }
      }
    }
    // The picture sits BETWEEN the two, with a hair of gap on each side, so it
    // never touches the chrome at any UI scale.
    monitorChromeBottom_ = programMonitorRect.y + programMonitorRect.h -
                           std::max(uiScaled(20), textLineHeight(fontSmall_)) -
                           uiScaled(4);
    {
      const int top = monitorChromeTop_ + uiScaled(2);
      const int bottom = monitorChromeBottom_ - uiScaled(2);
      warpMonitorInner_ = {programMonitorRect.x + uiScaled(4), top,
                           programMonitorRect.w - uiScaled(8),
                           std::max(uiScaled(24), bottom - top)};
    }
    // Before the picture: the recess sits outside it, so it costs the
    // preview nothing.
    drawMonitorBezel(warpMonitorInner_, hasLiveVideo);

    previewMonitorInner_ = {};
    // IN VJ MODE, WITH NOTHING ARMED, THE PROGRAM MONITOR SHOWS THE MIX.
    //
    // The composite tap is the real thing, but it only exists once a window
    // output is up. Without one the monitor fell back to a single deck's frame
    // -- which in a mixer is a lie: it shows a source, labelled PROGRAM, while
    // the fader says something else entirely.
    //
    // The two preview textures are already here and already current, so the
    // mix is drawn from them with the same gains the compositor uses. No
    // second decode, no CPU blend.
    const bool vjMixPreview = project_.vjModeEnabled && project_.decks.size() > 1 &&
                              !controlPreviewIsComposite_ &&
                              vjPreviewTex_[0] && vjPreviewTex_[1];
    // Cleared before the branches, not after one of them: this is the rect
    // the creatures live in, and only the branch that draws an EMPTY monitor
    // may fill it. The first attempt cleared it below the branch that sets
    // it, so it was assigned and wiped on the same frame and the animals had
    // nowhere to be -- the exact fault it was added to fix.
    idleMonitorRect_ = SDL_Rect {};
    // ── THE MULTIVIEW TAKES THE MONITOR, OR NOTHING CHANGES ─────────────
    //
    // One branch at the head of the picture chain rather than a second copy
    // of it: when the grid draws, every arm below is skipped; when it does
    // not -- multiview off, one playlist, or a panel too small for readable
    // tiles -- the ordinary monitor draws exactly as before.
    const bool multiviewDrawn = renderMultiview(warpMonitorInner_);
    if (multiviewDrawn) {
      // The grid is the picture. Nothing else to draw here.
    } else if (deckIsPhone(project_.focusedDeckIndex)) {
      // A phone's own list: the phone's picture, not this desk's programme.
      drawPhoneMonitor(project_.focusedDeckIndex, warpMonitorInner_);
    } else if (vjMixPreview) {
      SDL_Rect inner = warpMonitorInner_;
      const int deckCount = static_cast<int>(project_.decks.size());
      const int decks[2] = {std::clamp(project_.vjDeckA, 0, deckCount - 1),
                            std::clamp(project_.vjDeckB, 0, deckCount - 1)};
      for (int side = 0; side < 2; ++side) {
        SDL_BlendMode blend = SDL_BLENDMODE_BLEND;
        const double gain = vjLayerGain(decks[side], blend);
        SDL_SetTextureAlphaMod(vjPreviewTex_[side],
                               static_cast<Uint8>(std::lround(gain * 255.0)));
        renderTextureWithCueGeometry(controlRenderer_, vjPreviewTex_[side],
                                     vjPreviewTexW_[side], vjPreviewTexH_[side],
                                     activeCuePtr(decks[side]), inner, blend, nullptr,
                                     outputRenderSizeForDeck(decks[side]).first);
        SDL_SetTextureBlendMode(vjPreviewTex_[side], SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaMod(vjPreviewTex_[side], 255);
      }
    } else if (hasLiveVideo) {
      SDL_Rect inner = warpMonitorInner_;
      // NO OUTPUT ARMED AND A TRANSITION RUNNING: the decoder frame is the
      // incoming cue, so the transition is drawn over it here, clipped to the
      // monitor (renderPreviewTransition). A push moves the incoming picture.
      const int previewDeck = project_.focusedDeckIndex;
      const bool previewTransition =
        !controlPreviewIsComposite_ && previewTransitionPending(previewDeck);
      const int previewRasterW = outputRenderSizeForDeck(previewDeck).first;
      SDL_Rect previousClip {};
      const bool hadClip = previewTransition && SDL_RenderClipEnabled(controlRenderer_);
      if (previewTransition) {
        if (hadClip) SDL_GetRenderClipRect(controlRenderer_, &previousClip);
        SDL_Rect clip = inner;
        if (hadClip && !SDL_GetRectIntersection(&previousClip, &inner, &clip)) {
          clip = SDL_Rect {inner.x, inner.y, 0, 0};   // nothing of the monitor is visible
        }
        SDL_SetRenderClipRect(controlRenderer_, &clip);
      }
      const SDL_Rect incoming = previewTransition ? previewIncomingRect(previewDeck, inner) : inner;
      // A composite tap is the finished output frame: scale/offset/crop/
      // rotation and every layer are already baked in, so pass no cue and let
      // it letterbox. Only a raw decoder frame needs the geometry applied here.
      renderTextureWithCueGeometry(
        controlRenderer_,
        controlPreviewTex_,
        controlPreviewTexW_,
        controlPreviewTexH_,
        controlPreviewIsComposite_ ? nullptr : activeCue,
        incoming,
        SDL_BLENDMODE_BLEND,
        nullptr,
        controlPreviewIsComposite_ ? 0 : previewRasterW);
      // The raw decoder frame has no mask in it; the composite tap does.
      if (!controlPreviewIsComposite_ && activeCue) {
        drawMonitorCueMaskCover(previewDeck, *activeCue, incoming);
        // Nor its subtitles: the composite tap has them, the raw frame does
        // not, so with no output on the monitor drew none.
        if (activeCue->subtitleEnabled && (!activeCue->subtitlePath.empty() || !activeCue->subtitleStreamId.empty())) {
          const MediaEngine* subEngine = mediaEngineForDeck(previewDeck);
          const SDL_Rect pic = cuePlacementFor(activeCue, controlPreviewTexW_, controlPreviewTexH_, incoming,
                                               previewRasterW).destination;
          drawCueSubtitles(controlRenderer_, *activeCue, pic, incoming, subEngine ? subEngine->position() : 0.0,
                           subEngine ? static_cast<float>(subEngine->currentVisualFadeGain()) : 1.0f);
        }
      }
      if (previewTransition) {
        renderPreviewTransition(previewDeck, inner, previewRasterW);
        SDL_SetRenderClipRect(controlRenderer_, hadClip ? &previousClip : nullptr);
      }
    } else if (!showMascot && !mascotWaiting && activeCue && activeCue->kind == CueKind::Text) {
      // A TEXT CUE HAS NO DECODED FRAME, so there is nothing for the
      // preview's fallback to show and the monitor sat empty. The output
      // path has renderTextCueIntoOutput for exactly this reason; the
      // preview never got the same treatment.
      //
      // It matters most for a LOWER THIRD, which is a text cue on a
      // transparent frame living on its own playlist: building one at a
      // desk with no output armed showed the operator nothing at all,
      // which is not a subtle failure -- "i saw no lower third in
      // preview".
      SDL_Rect inner = warpMonitorInner_;
      const MediaEngine* textEngine = focusedMediaEngine();
      renderTextCueIntoOutput(controlRenderer_, *activeCue, inner,
                              textEngine ? textEngine->position() : 0.0);
    } else if (!showMascot && !mascotWaiting && activeCue && activeCue->kind == CueKind::Composite) {
      SDL_Rect inner = warpMonitorInner_;
      renderCompositeCuePlaceholder(controlRenderer_, inner, *activeCue, true);
    } else if (!activeCue || showMascot || mascotWaiting) {
      // IN VJ MODE THE MIDDLE PANE GETS ITS OWN CHARACTER.
      //
      // The startup mascot is drawn to fill the monitor, and in the three-up VJ
      // split that meant one face spread across both dividers -- it read as a
      // rendering fault, not a friend. The enthusiast lives here instead, and
      // he is bounded by this pane like the other two are by theirs.
      const bool vjEmpty = project_.vjModeEnabled && vjPreviewRectA_.w > 0;
      // THE MIDDLE ONE GETS THE MIDDLE STRIP.
      //
      // warpMonitorInner_ is the whole monitor, and A and B are drawn over its
      // ends BEFORE this runs -- so a face centred in it had its words running
      // out from underneath both neighbours. He gets the gap between them, and
      // stops short of the bottom where the "Output 1 3840x2160" caption lives.
      SDL_Rect midPane = warpMonitorInner_;
      if (vjEmpty) {
        const int leftEdge = vjPreviewRectA_.x + vjPreviewRectA_.w + 4;
        const int rightEdge = vjPreviewRectB_.x - 4;
        midPane.x = std::max(midPane.x, leftEdge);
        midPane.w = std::max(0, std::min(midPane.x + midPane.w, rightEdge) - midPane.x);
        midPane.h = std::max(0, midPane.h - 24);
      }
      if (vjEmpty && !mascotWaiting && drawVjHeckler(midPane, animationNow_, 1)) {
        // he covered it
      } else if (showMascot && !vjEmpty) {
        // READS OVER YOUR SHOULDER. While the pointer is resting on something
        // with a tip, the face stops offering random advice and answers the
        // thing you are actually looking at.
        const char* advice = hoverTipLast_.empty()
          ? nullptr : mascotAdviceForTip(hoverTipLast_);
        drawStartupMascot(warpMonitorInner_, animationNow_, advice);
        // IT DRIFTS BACK IN, never a cut (James, 2026-10-09): over a second
        // the dark monitor lifts off it like a ghost surfacing, with a faint
        // flicker that dies away as it settles.
        if (mascotShownSinceMs_ != 0 && animationNow_ - mascotShownSinceMs_ < 1200) {
          const double t = (animationNow_ - mascotShownSinceMs_) / 1200.0;
          const double eased = t * t * (3.0 - 2.0 * t);
          const double flicker = 0.18 * (1.0 - t) * std::sin(t * 38.0);
          const double veil = std::clamp(1.0 - eased + flicker, 0.0, 1.0);
          SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
          SDL_SetRenderDrawColor(controlRenderer_, pal.deep.r, pal.deep.g, pal.deep.b,
                                 static_cast<Uint8>(std::lround(veil * 255.0)));
          SDL_FRect veilRect {static_cast<float>(warpMonitorInner_.x), static_cast<float>(warpMonitorInner_.y),
                              static_cast<float>(warpMonitorInner_.w), static_cast<float>(warpMonitorInner_.h)};
          SDL_RenderFillRect(controlRenderer_, &veilRect);
        }
        // SOMEWHERE FOR THE ANIMALS TO BE. The two original habitats are the
        // empty part of the playlist and the empty part of the inspector --
        // and in a real show neither exists: James's playlist has 964 cues
        // and a video cue fills the inspector past the bottom, so
        // creaturesShouldBeAwake() had been answering "nowhere to be" since
        // the feature shipped. He had never seen a single one.
        //
        // The idle monitor is the one large empty space a working show
        // actually has, it is already where the mascot waits, and it is
        // occupied by a picture exactly when the creatures are asleep anyway.
        idleMonitorRect_ = SDL_Rect {
          warpMonitorInner_.x + uiScaled(8),
          warpMonitorInner_.y + warpMonitorInner_.h * 2 / 3,
          warpMonitorInner_.w - uiScaled(16),
          warpMonitorInner_.h / 3 - uiScaled(8)};
      } else if (!mascotWaiting) {
        SDL_Rect emptyRect {programMonitorRect.x + 12, programMonitorRect.y + programMonitorRect.h / 2 - 10, programMonitorRect.w - 24, 20};
        drawCenteredTextSafe(controlRenderer_, fontSmall_, emptyRect,
                     "NO LIVE CUE",
                     pal.deep);
      }
    } else if (activeCue->kind == CueKind::Audio) {
      SDL_Rect inner {programMonitorRect.x + 4, programMonitorRect.y + 28, programMonitorRect.w - 8, programMonitorRect.h - 54};
      drawAudioCueVisual(controlRenderer_, inner, *activeCue, engine);
      // The fade envelope is an EDITING aid -- it shows where the ramps sit in
      // the file -- so it belongs on the operator's monitor and only over the
      // waveform, which is the only mode drawn against the file's timeline.
      if (activeCue->audioVisual == AudioVisual::Waveform) {
        drawAudioFadeEnvelope(inner, *activeCue);
      }
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect {programMonitorRect.x + 10, programMonitorRect.y + programMonitorRect.h - 48, programMonitorRect.w - 20, 22},
                   activeCue->name, pal.light);
    } else {
      drawTextSafe(controlRenderer_, fontBase_,
                   SDL_Rect {programMonitorRect.x + 16, programMonitorRect.y + programMonitorRect.h / 2 - 10, programMonitorRect.w - 32, 20},
                   activeCue->name, pal.deep);
    }

    // INFO over the monitor (app_info_panel.ipp), the picture dimmed under it.
    drawInfoPanel(warpMonitorInner_);

    // THE SCOPES GO OVER THE PICTURE, after it, in this frame's monitor rect.
    // Drawn up beside the header they used last frame's rect and the picture
    // was painted over them.
    if (monitorView_ == MonitorView::Scopes) {
      drawScopesArea(warpMonitorInner_);
    } else if (monitorView_ == MonitorView::Both) {
      SDL_Rect side = warpMonitorInner_;
      side.w = warpMonitorInner_.w * 45 / 100;
      side.x = warpMonitorInner_.x + warpMonitorInner_.w - side.w;
      drawScopesArea(side);
    } else {
      for (auto& rect : scopesPanelRects_) rect = {};
      scopesFreezeBtnRect_ = {};
      setSoundScopeWanted(false);   // nobody is looking, so the tap stops queueing
    }

    // (corner sparkles and idle dots removed from preview area — moved to timeline strip)

    {
      VuReading vu = computeVuReading();
      const deckboy::audiofx::ProgramLoudnessMeter* programMeter = nullptr;
      const int meterOutput = primaryOutputIndexForDeck(project_.focusedDeckIndex)
        .value_or(project_.focusedOutputIndex);
      if (OutputRuntime* runtime = runtimeForOutput(meterOutput)) {
        auto state = runtime->programAudioStates.find(runtime->meteredAudioSink);
        if (state != runtime->programAudioStates.end()) programMeter = &state->second.meter;
      }
      // A recording is a separate output mirroring the programme window.
      // Prefer its final mix when the window itself has no audio egress.
      for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
        const auto& output = project_.outputs[i];
        if (!output.enabled || output.hostDeckIndex != project_.focusedDeckIndex) continue;
        const bool recording = output.streamEnabled && outputStreamProtocolIsFile(
          normalizeOutputStreamProtocol(output.streamProtocol));
        if (programMeter && !recording) continue;
        if (OutputRuntime* runtime = runtimeForOutput(i)) {
          auto state = runtime->programAudioStates.find(runtime->meteredAudioSink);
          if (state != runtime->programAudioStates.end()) programMeter = &state->second.meter;
        }
        if (programMeter && recording) break;
      }
      drawUIPanel(vuMeterRect, pal.light, pal.deep, pal.mid);

      // ── THE METER, SIZED BY ITS OWN TYPE ────────────────────────────────
      //
      // Every measurement here was a 1x pixel -- a 22px header, 18px label
      // rows, a 28px minimum for the dB scale -- while the numbers in them
      // scaled with the desktop. At 150% "-12" and "-48" ran out of the column
      // and were CLIPPED rather than fitted, because they were drawn at a
      // point with a clip rect around them instead of into a rect that knows
      // how to fit. And the L and R sat at a fixed inset rather than centred
      // on the bars they name, so they read as belonging to neither.
      const int vuLineH = std::max(uiScaled(14), textLineHeight(fontSmall_));
      const int kVuHeaderH = vuLineH + uiScaled(4);
      const int kVuFooterLabelH = vuLineH;
      const int kVuFooterUnitH = vuLineH;
      const int kVuBottomPad = uiScaled(4);
      const int kVuFooterTotal = kVuFooterLabelH + kVuFooterUnitH + uiScaled(2) + kVuBottomPad +
        (programMeter ? vuLineH * 2 : 0);

      drawCenteredTextSafe(controlRenderer_, fontSmall_,
                           SDL_Rect {vuMeterRect.x, vuMeterRect.y + uiScaled(2),
                                     vuMeterRect.w, kVuHeaderH},
                           "VU", pal.deep);

      // The dB column is as wide as the widest reading it will ever show,
      // measured in the font in use -- not two fifths of whatever is there.
      int barsTop = vuMeterRect.y + kVuHeaderH + uiScaled(2);
      int barsH = std::max(uiScaled(40),
                           vuMeterRect.h - kVuHeaderH - uiScaled(4) - kVuFooterTotal);
      SDL_Rect meterInner {vuMeterRect.x + uiScaled(4), barsTop,
                           vuMeterRect.w - uiScaled(8), barsH};
      const int labelsNeed = measuredTextWidth(fontSmall_, "-48") + uiScaled(4);
      int labelsW = std::clamp(labelsNeed, uiScaled(20), meterInner.w / 2);
      int barsW = std::max(uiScaled(18), meterInner.w - labelsW - uiScaled(4));
      SDL_Rect barsRect {meterInner.x, meterInner.y, barsW, meterInner.h};
      SDL_Rect labelsRect {barsRect.x + barsRect.w + uiScaled(4), meterInner.y,
                           labelsW, meterInner.h};
      int channelGap = uiScaled(4);
      int barW = std::max(uiScaled(6), (barsRect.w - channelGap) / 2);
      SDL_Rect leftBar {barsRect.x, barsRect.y, barW, barsRect.h};
      SDL_Rect rightBar {barsRect.x + barsRect.w - barW, barsRect.y, barW, barsRect.h};
      Primitives::drawFramedPanel(controlRenderer_, leftBar, pal.deep, pal.deep, pal.mid);
      Primitives::drawFramedPanel(controlRenderer_, rightBar, pal.deep, pal.deep, pal.mid);

      auto dbToFillFrac = [](float db) {
        return std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
      };
      auto drawMeterBar = [&](const SDL_Rect& rect, float rmsLevel, float peakLevel) {
        float rmsDb = linearLevelToDb(rmsLevel);
        float peakDb = linearLevelToDb(peakLevel);
        float fillFrac = dbToFillFrac(rmsDb);
        float peakFrac = dbToFillFrac(peakDb);
        int segmentCount = 20;
        int innerPad = 2;
        int usableH = std::max(1, rect.h - innerPad * 2);
        int segGap = 1;
        int segH = std::max(2, (usableH - (segmentCount - 1) * segGap) / segmentCount);
        for (int seg = 0; seg < segmentCount; ++seg) {
          float segTopFrac = static_cast<float>(seg + 1) / static_cast<float>(segmentCount);
          int segY = rect.y + rect.h - innerPad - (seg + 1) * segH - seg * segGap;
          SDL_Rect segRect {rect.x + innerPad, segY, rect.w - innerPad * 2, segH};
          bool lit = fillFrac >= segTopFrac;
          SDL_Color segFill = lit ? pal.light : pal.dark;
          SDL_Color segEdge = lit ? pal.mid : pal.deep;
          Primitives::fillRect(controlRenderer_, segRect, segFill);
          Primitives::strokeRect(controlRenderer_, segRect, segEdge);
        }
        int peakY = rect.y + rect.h - innerPad - static_cast<int>(std::round(peakFrac * usableH));
        peakY = std::clamp(peakY, rect.y + innerPad, rect.y + rect.h - innerPad - 1);
        SDL_SetRenderDrawColor(controlRenderer_, 245, 248, 220, 255);
        SDL_RenderLine(controlRenderer_, rect.x + 1, peakY, rect.x + rect.w - 2, peakY);
      };

      // Scale ticks across the bars, then the reading beside them. 0 dB has no
      // label -- the "VU" header sits exactly where it would go -- but it keeps
      // its tick.
      for (float markDb : {0.0f, -6.0f, -12.0f, -24.0f, -36.0f, -48.0f}) {
        float frac = dbToFillFrac(markDb);
        int y = barsRect.y + barsRect.h - 1 - static_cast<int>(std::round(frac * std::max(1, barsRect.h - 1)));
        SDL_SetRenderDrawColor(controlRenderer_, 34, 52, 34, 255);
        SDL_RenderLine(controlRenderer_, barsRect.x, y, barsRect.x + barsRect.w, y);
        if (markDb > -0.1f) continue;
        // INTO A RECT, so a reading too wide for the column is fitted rather
        // than sliced in half by a clip.
        drawTextSafe(controlRenderer_, fontSmall_,
                     SDL_Rect {labelsRect.x, y - vuLineH / 2, labelsRect.w, vuLineH},
                     std::to_string(static_cast<int>(markDb)), pal.dark);
      }

      drawMeterBar(leftBar, vu.rmsLeft, vu.peakLeft);
      drawMeterBar(rightBar, vu.rmsRight, vu.peakRight);

      // L and R, each centred on the BAR IT NAMES.
      //
      // The rect is centred on the bar but sized to the GLYPH, not to the bar:
      // a meter bar is about twelve pixels wide, and a rect that narrow is
      // narrower than the letter once drawCenteredTextSafe has taken its inset
      // -- so the label fitted nothing and was dropped entirely. The bars stay
      // where they are; only the label's box is allowed to be wider than them.
      int lrY = barsRect.y + barsRect.h + uiScaled(2);
      auto channelLabel = [&](const SDL_Rect& bar, const char* text) {
        const int w = std::max(bar.w, measuredTextWidth(fontSmall_, text) + uiScaled(8));
        SDL_Rect at {bar.x + bar.w / 2 - w / 2, lrY, w, kVuFooterLabelH};
        drawCenteredTextSafe(controlRenderer_, fontSmall_, at, text, pal.deep);
      };
      channelLabel(leftBar, "L");
      channelLabel(rightBar, "R");

      // The unit, under the column it belongs to rather than under the bars.
      int dbY = lrY + kVuFooterLabelH + uiScaled(2);
      drawCenteredTextSafe(controlRenderer_, fontSmall_,
                           SDL_Rect {labelsRect.x, dbY, labelsRect.w, kVuFooterUnitH},
                           "dB", pal.deep);
      if (programMeter) {
        const int y = dbY + kVuFooterUnitH;
        drawCenteredTextSafe(controlRenderer_, fontSmall_,
          SDL_Rect {vuMeterRect.x, y, vuMeterRect.w, vuLineH},
          "I " + fmtFloat(programMeter->integrated, 1), pal.deep);
        drawCenteredTextSafe(controlRenderer_, fontSmall_,
          SDL_Rect {vuMeterRect.x, y + vuLineH, vuMeterRect.w, vuLineH},
          "TP " + fmtFloat(programMeter->peakDb(), 1), pal.deep);
      }
    }

    warpSaveBtnRect_ = {};
    warpRecallBtnRect_ = {};
    warpCopyBtnRect_ = {};
    warpPasteBtnRect_ = {};
    drawTransitionStrip(warpMonitorInner_);
    // The presenter arranger covers the monitor entirely, so it goes on last
    // and the warp overlay under it never both draws.
    drawPresenterLayoutEditor(programMonitorRect);

    // The mask editor's points, where the warp editor's handles go.
    drawMaskEditorOverlay();
    drawDrawEditorOverlay();
    // Warp editor overlay on program monitor
    // THE OUTPUT'S WARP. The handles have to be drawn from the same struct
    // the drag writes and the compositor reads, or they sit where the warp
    // is not.
    warpTargetBtnRect_ = {};
    if (!presenterLayoutEditMode_ && warpEditorVisible() &&
        warpMonitorInner_.w > 0 && warpMonitorInner_.h > 0) {
      SDL_Rect mi = warpMonitorInner_;
      // THE TARGET'S corners -- the output's warp, or the focused layer's pin
      // -- from the same function the drag writes through.
      const WarpEditTarget wt = warpEditTarget(mi);
      SDL_FPoint corners[4];
      for (int i = 0; i < 4; ++i) {
        corners[i] = SDL_FPoint {wt.baseX[i] + *wt.x[i] * wt.unitX,
                                 wt.baseY[i] + *wt.y[i] * wt.unitY};
      }
      // WHAT IS BEING WARPED, said in words at the top of the picture. The
      // same handles edit two different things -- the whole programme on this
      // output, or one layer's pin -- and nothing on screen said which. James:
      // "where can I assign things at the deck level and globally on the
      // programme output?"
      {
        SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
        const std::string what = wt.pin
          ? "WARPING: " + deckLabel(project_.focusedDeckIndex) + " -- its layer on " +
              outputLabel(project_.focusedOutputIndex) + " only"
          : "WARPING: " + outputLabel(project_.focusedOutputIndex) +
              " -- the whole programme on this output";
        const int bannerH = textLineHeight(fontSmall_) + uiScaled(8);
        SDL_Rect banner {mi.x, mi.y, mi.w, bannerH};
        Primitives::fillRect(controlRenderer_, banner, SDL_Color{15, 15, 15, 190});
        drawCenteredTextSafe(controlRenderer_, fontSmall_, banner, what,
                             SDL_Color{255, 220, 0, 255});
      }
      // Drawn BEFORE the wireframe and handles, so a corner pinned up here
      // stays visible and grabbable over it.
      // Draw wireframe quad
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
      SDL_SetRenderDrawColor(controlRenderer_, 255, 220, 0, 200);
      for (int i = 0; i < 4; ++i) {
        int j = (i + 1) % 4;
        SDL_RenderLine(controlRenderer_,
          static_cast<int>(corners[i].x), static_cast<int>(corners[i].y),
          static_cast<int>(corners[j].x), static_cast<int>(corners[j].y));
      }
      // The grid: its lines drawn THROUGH the interpolated bend (several
      // samples per span, so a smooth grid reads as the curve it is), then a
      // small handle per point. Corners are the pin handles below.
      const OutputTarget& gridOut = focusedOutput();
      if (!wt.pin && warpGridActive(gridOut)) {
        SDL_FPoint c4[4];
        for (int i = 0; i < 4; ++i) c4[i] = corners[i];
        auto at = [&](float s, float t) {
          SDL_FPoint p = bilerpPoint(c4[0], c4[1], c4[2], c4[3], s, t);
          const SDL_FPoint n = warpGridOffsetAt(gridOut, s, t);
          return SDL_FPoint {p.x + n.x * wt.unitX, p.y + n.y * wt.unitY};
        };
        SDL_SetRenderDrawColor(controlRenderer_, 255, 220, 0, 110);
        const int steps = 48;
        for (int r = 0; r < gridOut.warpGridRows; ++r) {
          const float t = static_cast<float>(r) / static_cast<float>(gridOut.warpGridRows - 1);
          SDL_FPoint prev = at(0.0f, t);
          for (int k = 1; k <= steps; ++k) {
            const SDL_FPoint p = at(static_cast<float>(k) / steps, t);
            SDL_RenderLine(controlRenderer_, prev.x, prev.y, p.x, p.y);
            prev = p;
          }
        }
        for (int c = 0; c < gridOut.warpGridCols; ++c) {
          const float s = static_cast<float>(c) / static_cast<float>(gridOut.warpGridCols - 1);
          SDL_FPoint prev = at(s, 0.0f);
          for (int k = 1; k <= steps; ++k) {
            const SDL_FPoint p = at(s, static_cast<float>(k) / steps);
            SDL_RenderLine(controlRenderer_, prev.x, prev.y, p.x, p.y);
            prev = p;
          }
        }
        const int gh = uiScaled(5);
        for (int r = 0; r < gridOut.warpGridRows; ++r) {
          for (int c = 0; c < gridOut.warpGridCols; ++c) {
            const bool corner = (c == 0 || c == gridOut.warpGridCols - 1) &&
                                (r == 0 || r == gridOut.warpGridRows - 1);
            if (corner) continue;
            const SDL_FPoint p = warpGridPointOnMonitor(wt, gridOut, c, r);
            const bool dragging = warpDragGridPoint_ == r * gridOut.warpGridCols + c;
            const bool chosen = warpSelPoint_ == 100 + r * gridOut.warpGridCols + c;
            SDL_Rect h {static_cast<int>(p.x) - gh, static_cast<int>(p.y) - gh, gh * 2, gh * 2};
            Primitives::fillRect(controlRenderer_, h,
                                 dragging ? SDL_Color{255, 255, 255, 255} : SDL_Color{255, 220, 0, 230});
            Primitives::strokeRect(controlRenderer_, h,
                                   chosen ? SDL_Color{255, 255, 255, 255} : SDL_Color{0, 0, 0, 200});
            if (chosen) {
              SDL_Rect ring {h.x - 2, h.y - 2, h.w + 4, h.h + 4};
              Primitives::strokeRect(controlRenderer_, ring, SDL_Color{255, 255, 255, 255});
            }
          }
        }
      }
      // Draw corner handles
      const int kWarpHandleR = uiScaled(9);   // the grab radius (app_input) is uiScaled(14)
      const char* cornerLabels[] = {"TL", "TR", "BR", "BL"};
      for (int i = 0; i < 4; ++i) {
        int cx = static_cast<int>(corners[i].x);
        int cy = static_cast<int>(corners[i].y);
        SDL_Rect handle {cx - kWarpHandleR, cy - kWarpHandleR, kWarpHandleR * 2, kWarpHandleR * 2};
        bool dragging = warpDragCorner_ == i;
        SDL_Color hFill = dragging ? SDL_Color{255, 220, 0, 255} : SDL_Color{255, 220, 0, 180};
        Primitives::fillRect(controlRenderer_, handle, hFill);
        Primitives::strokeRect(controlRenderer_, handle,
                               warpSelPoint_ == i ? SDL_Color{255, 255, 255, 255}
                                                  : SDL_Color{0, 0, 0, 200});
        if (warpSelPoint_ == i) {
          SDL_Rect ring {handle.x - 2, handle.y - 2, handle.w + 4, handle.h + 4};
          Primitives::strokeRect(controlRenderer_, ring, SDL_Color{255, 255, 255, 255});
        }
        drawCenteredText(controlRenderer_, fontSmall_, cornerLabels[i], SDL_Color{0, 0, 0, 255}, handle);
      }
      // Draw crosshair at center
      int ccx = mi.x + mi.w / 2;
      int ccy = mi.y + mi.h / 2;
      SDL_SetRenderDrawColor(controlRenderer_, 255, 220, 0, 80);
      SDL_RenderLine(controlRenderer_, mi.x, ccy, mi.x + mi.w, ccy);
      SDL_RenderLine(controlRenderer_, ccx, mi.y, ccx, mi.y + mi.h);
      // Warp toolbar — horizontal strip below the monitor content
      {
        SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
        const int toolH = std::max(uiScaled(26), textLineHeight(fontSmall_) + uiScaled(8));
        const int toolY = mi.y + mi.h - toolH - uiScaled(4);
        const int toolGap = uiScaled(4);
        // Each button is its label plus padding, so nothing clips at any scale.
        auto toolBtnW = [&](const char* label) {
          return measuredTextWidth(fontSmall_, label) + uiScaled(16);
        };
        // Dark backdrop for the toolbar
        SDL_Rect toolbarBg {mi.x, toolY - 2, mi.w, toolH + 4};
        Primitives::fillRect(controlRenderer_, toolbarBg, SDL_Color{15, 15, 15, 180});

        SDL_Color warpBtnFill {40, 40, 40, 200};
        SDL_Color warpBtnEdge {255, 220, 0, 200};
        SDL_Color warpBtnInk {255, 220, 0, 255};
        SDL_Color warpBtnDim {160, 150, 96, 255};

        // THE SELECTED POINT, AS NUMBERS: a strip above the toolbar naming
        // the point and its X and Y, each a box that opens typed entry.
        // Press a handle to choose it; arrows nudge it a pixel (Shift: ten).
        warpSelXRect_ = {};
        warpSelYRect_ = {};
        {
          float vx = 0.0f;
          float vy = 0.0f;
          std::string pointName;
          bool percent = false;
          if (warpSelectedPointValue(vx, vy, &pointName, &percent)) {
            const int barY = toolY - toolH - uiScaled(6);
            char xs[32];
            char ys[32];
            std::snprintf(xs, sizeof(xs), percent ? "X %+.2f %%" : "X %.0f px", vx);
            std::snprintf(ys, sizeof(ys), percent ? "Y %+.2f %%" : "Y %.0f px", vy);
            const int nameW = std::max(toolBtnW("point 9,9"), toolBtnW(pointName.c_str()));
            const int valW = std::max(toolBtnW("X -99999 px"), toolBtnW("X +200.00 %"));
            const std::string hint = "arrows nudge, shift x10";
            const int hintW = measuredTextWidth(fontSmall_, hint) + uiScaled(12);
            int px = mi.x + 4;
            SDL_Rect barBg {mi.x, barY - 2, std::min(mi.w, nameW + valW * 2 + hintW + toolGap * 4 + 8),
                            toolH + 4};
            Primitives::fillRect(controlRenderer_, barBg, SDL_Color{15, 15, 15, 180});
            SDL_Rect nameRect {px, barY, nameW, toolH};
            Primitives::fillRect(controlRenderer_, nameRect, SDL_Color{255, 220, 0, 200});
            drawCenteredText(controlRenderer_, fontSmall_, pointName, SDL_Color{15, 15, 15, 255}, nameRect);
            px += nameW + toolGap;
            warpSelXRect_ = {px, barY, valW, toolH};
            px += valW + toolGap;
            warpSelYRect_ = {px, barY, valW, toolH};
            px += valW + toolGap;
            for (const auto& [rect, text] : {std::pair<SDL_Rect, const char*>{warpSelXRect_, xs},
                                             std::pair<SDL_Rect, const char*>{warpSelYRect_, ys}}) {
              Primitives::fillRect(controlRenderer_, rect, warpBtnFill);
              Primitives::strokeRect(controlRenderer_, rect, warpBtnEdge);
              drawCenteredText(controlRenderer_, fontSmall_, text, warpBtnInk, rect);
            }
            if (px + hintW <= mi.x + mi.w) {
              drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {px, barY, hintW, toolH},
                           hint, warpBtnDim);
            }
          }
        }

        int bx = mi.x + 4;
        // WHAT THE HANDLES MOVE. Only offered when there is a choice: the
        // focused deck has to be a layer on this output to have a pin.
        if (focusedLayerPin()) {
          const std::string targetLabel = wt.pin
            ? "EDIT: " + deckLabel(project_.focusedDeckIndex) : std::string("EDIT: OUTPUT");
          int labelW = 0;
          textSizeShown(fontSmall_, targetLabel.c_str(), 0, &labelW, nullptr);
          warpTargetBtnRect_ = {bx, toolY, labelW + uiScaled(16), toolH};
          Primitives::fillRect(controlRenderer_, warpTargetBtnRect_, SDL_Color{255, 220, 0, 200});
          Primitives::strokeRect(controlRenderer_, warpTargetBtnRect_, warpBtnEdge);
          drawCenteredText(controlRenderer_, fontSmall_, targetLabel, SDL_Color{15, 15, 15, 255},
                           warpTargetBtnRect_);
          bx += warpTargetBtnRect_.w + toolGap;
        }
        const bool perspective = wt.pin ? wt.pin->warpPerspective
                                        : focusedOutput().warpMode == "perspective";
        std::string modeLabel = perspective ? "PERSP" : "LINEAR";
        // Sized for the LONGER label, so it does not jump when toggled.
        warpModeBtnRect_ = {bx, toolY, std::max(toolBtnW("PERSP"), toolBtnW("LINEAR")), toolH};
        Primitives::fillRect(controlRenderer_, warpModeBtnRect_, warpBtnFill);
        Primitives::strokeRect(controlRenderer_, warpModeBtnRect_, warpBtnEdge);
        drawCenteredText(controlRenderer_, fontSmall_, modeLabel, warpBtnInk, warpModeBtnRect_);
        bx += warpModeBtnRect_.w + toolGap;

        warpResetBtnRect_ = {bx, toolY, toolBtnW("RESET"), toolH};
        Primitives::fillRect(controlRenderer_, warpResetBtnRect_, warpBtnFill);
        Primitives::strokeRect(controlRenderer_, warpResetBtnRect_, warpBtnEdge);
        drawCenteredText(controlRenderer_, fontSmall_, "RESET", warpBtnInk, warpResetBtnRect_);
        bx += warpResetBtnRect_.w + toolGap;

        // GRID and its curve, for the output's warp. A layer pin is four
        // corners only for now.
        warpGridBtnRect_ = {};
        warpGridSmoothBtnRect_ = {};
        if (!wt.pin) {
          const OutputTarget& go = focusedOutput();
          const bool gridOn = warpGridActive(go);
          const std::string gridLabel = gridOn
            ? "GRID " + std::to_string(go.warpGridCols) + "x" + std::to_string(go.warpGridRows)
            : std::string("GRID OFF");
          warpGridBtnRect_ = {bx, toolY, toolBtnW("GRID 9x9"), toolH};
          Primitives::fillRect(controlRenderer_, warpGridBtnRect_,
                               gridOn ? SDL_Color{255, 220, 0, 200} : warpBtnFill);
          Primitives::strokeRect(controlRenderer_, warpGridBtnRect_, warpBtnEdge);
          drawCenteredText(controlRenderer_, fontSmall_, gridLabel,
                           gridOn ? SDL_Color{15, 15, 15, 255} : warpBtnInk, warpGridBtnRect_);
          bx += warpGridBtnRect_.w + toolGap;
          if (gridOn) {
            warpGridSmoothBtnRect_ = {bx, toolY, std::max(toolBtnW("SMOOTH"), toolBtnW("STRAIGHT")), toolH};
            Primitives::fillRect(controlRenderer_, warpGridSmoothBtnRect_, warpBtnFill);
            Primitives::strokeRect(controlRenderer_, warpGridSmoothBtnRect_, warpBtnEdge);
            drawCenteredText(controlRenderer_, fontSmall_, go.warpGridSmooth ? "SMOOTH" : "STRAIGHT",
                             warpBtnInk, warpGridSmoothBtnRect_);
            bx += warpGridSmoothBtnRect_.w + toolGap;
          }
        }

        if (!wt.pin) {
        warpSaveBtnRect_ = {bx, toolY, toolBtnW("SAVE"), toolH};
        Primitives::fillRect(controlRenderer_, warpSaveBtnRect_, warpBtnFill);
        Primitives::strokeRect(controlRenderer_, warpSaveBtnRect_, warpBtnEdge);
        drawCenteredText(controlRenderer_, fontSmall_, "SAVE", warpBtnInk, warpSaveBtnRect_);
        bx += warpSaveBtnRect_.w + toolGap;

        warpCopyBtnRect_ = {bx, toolY, toolBtnW("COPY"), toolH};
        Primitives::fillRect(controlRenderer_, warpCopyBtnRect_, warpBtnFill);
        Primitives::strokeRect(controlRenderer_, warpCopyBtnRect_, warpBtnEdge);
        drawCenteredText(controlRenderer_, fontSmall_, "COPY", warpBtnInk, warpCopyBtnRect_);
        bx += warpCopyBtnRect_.w + toolGap;

        SDL_Color pasteInk = warpSettingsClipboard_ ? warpBtnInk : warpBtnDim;
        warpPasteBtnRect_ = {bx, toolY, toolBtnW("PASTE"), toolH};
        Primitives::fillRect(controlRenderer_, warpPasteBtnRect_, warpBtnFill);
        Primitives::strokeRect(controlRenderer_, warpPasteBtnRect_, warpBtnEdge);
        drawCenteredText(controlRenderer_, fontSmall_, "PASTE", pasteInk, warpPasteBtnRect_);
        bx += warpPasteBtnRect_.w + toolGap;

        if (!warpPresets_.empty()) {
          warpRecallBtnRect_ = {bx, toolY, toolBtnW("P99"), toolH};
          Primitives::fillRect(controlRenderer_, warpRecallBtnRect_, warpBtnFill);
          Primitives::strokeRect(controlRenderer_, warpRecallBtnRect_, warpBtnEdge);
          std::string recallLabel = "P" + std::to_string(warpPresets_.size());
          drawCenteredText(controlRenderer_, fontSmall_, recallLabel, warpBtnInk, warpRecallBtnRect_);
        } else {
          warpRecallBtnRect_ = {};
        }
        } else {
          // Presets, copy and paste hold the OUTPUT's warp; while a pin is
          // the target they would act on something the handles are not showing.
          warpSaveBtnRect_ = warpCopyBtnRect_ = warpPasteBtnRect_ = warpRecallBtnRect_ = {};
        }

        // CHOOSE A CORNER WITHOUT FINDING ITS HANDLE (James 11-24: the bottom
        // left one "can get lost behind all the settings and text there"; "it
        // just needs some other way to be selectable"). TL TR BR BL at the
        // right end select that corner, as pressing its handle does; Tab steps
        // through them; the arrows then nudge it, Shift ten at a time.
        {
          static const char* const kCorner[4] = {"TL", "TR", "BR", "BL"};
          const int chipW = toolBtnW("BR");
          int chipX = mi.x + mi.w - 4 - (chipW + toolGap) * 4 + toolGap;
          for (int i = 0; i < 4; ++i) {
            warpCornerBtnRects_[i] = {chipX + i * (chipW + toolGap), toolY, chipW, toolH};
            const bool on = warpSelPoint_ == i;
            Primitives::fillRect(controlRenderer_, warpCornerBtnRects_[i], on ? SDL_Color {255, 220, 0, 220} : warpBtnFill);
            Primitives::strokeRect(controlRenderer_, warpCornerBtnRects_[i], warpBtnEdge);
            drawCenteredText(controlRenderer_, fontSmall_, kCorner[i], on ? SDL_Color {15, 15, 15, 255} : warpBtnInk,
                             warpCornerBtnRects_[i]);
          }
          const std::string tip = "Tab: next corner  Shift: snap";
          const int tipW = toolBtnW(tip.c_str());
          if (bx + tipW < chipX - toolGap) {
            drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {chipX - toolGap - tipW, toolY, tipW, toolH},
                         tip, SDL_Color {255, 220, 0, 100});
          }
        }

        SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
      }
    }
    if (keyColorPickerArmed_ && warpMonitorInner_.w > 0 && warpMonitorInner_.h > 0) {
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
      Primitives::strokeRect(controlRenderer_, warpMonitorInner_, SDL_Color {255, 220, 0, 220});
      SDL_Rect hintRect {warpMonitorInner_.x + 10, warpMonitorInner_.y + 10,
                         std::max(0, warpMonitorInner_.w - 20), 22};
      Primitives::fillRect(controlRenderer_, hintRect, SDL_Color {18, 24, 18, 200});
      drawCenteredTextSafe(controlRenderer_, fontSmall_, hintRect,
                           "CLICK TO SAMPLE KEY COLOR", pal.light);
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
    }


    if (confirmWarnActive) {
      SDL_Rect warnRect {x, deleteWarnY, innerW, kDeleteWarnH};
      // The same warning look as a warning toast, from the theme's own
      // danger colour -- it was a fixed amber on every theme.
      const PaletteNotice look = paletteNotice(true);
      drawUIPanel(warnRect, look.fill, look.border, look.border);
      double pulse = 0.5 + 0.5 * std::sin(static_cast<double>(animationNow_) / 120.0);
      SDL_Color glow = look.border;
      glow.a = static_cast<Uint8>(60 + pulse * 150.0);
      Primitives::strokeRect(controlRenderer_, insetRect(warnRect, 1), glow);
      Primitives::strokeRect(controlRenderer_, insetRect(warnRect, 2), glow);
      SDL_Rect warnMsgRect {warnRect.x + uiScaled(12), warnRect.y + uiScaled(4),
                            warnRect.w - uiScaled(24), warnRect.h - uiScaled(8)};
      drawCenteredTextSafe(controlRenderer_, fontBase_, warnMsgRect,
                           confirmWarnMessage, look.ink);
    }

    {
      const int kTBtnH = kTransportRowH;
      const int kTBtnGap = uiScaled(4);
      int btnY = transportRowY;
      int btnX = x;
      auto drawTCtrl = [&](const std::string& label, int width, QuickAction action,
                           const std::string& tip, UiImageAsset* icon = nullptr) {
        SDL_Rect btn {btnX, btnY, width, kTBtnH};
        drawUIPanel(btn, pal.light, pal.deep, pal.mid);
        if (icon && icon->texture) {
          int sz = std::min(uiScaled(16), std::min(btn.w - 6, btn.h - 6));
          SDL_Rect ir {btn.x + (btn.w - sz) / 2, btn.y + (btn.h - sz) / 2, sz, sz};
          drawUiImageContain(*icon, ir, 255, pal.deep);
        } else {
          TTF_Font* btnFont = (label == "-30" || label == "-20" || label == "-10") ? fontMono_ : fontSmall_;
          drawCenteredTextSafe(controlRenderer_, btnFont, btn, label, pal.deep);
        }
        quickButtons_.push_back({btn, action, tip});
        btnX += width + kTBtnGap;
      };
      // Widths scaled with the row: raw pixels here overflowed a column drawn
      // at 0.75x and left the trailing note no room at all.
      drawTCtrl("<|", uiScaled(36), QuickAction::TransportSkipPrev, ", — skip to previous cue");
      drawTCtrl("|<", uiScaled(36), QuickAction::TransportSkipStart, "Home — skip to start", &uiBtnRerack_);
      drawTCtrl("<<", uiScaled(42), QuickAction::TransportSkipBack, "Left — skip back 10s");
      bool transportPlaying = false;
      if (MediaEngine* eng = focusedMediaEngine()) {
        transportPlaying = (eng->state() == TransportState::Playing);
      }
      // Reflect state: show a pause glyph/icon while playing, play while paused,
      // so the button's meaning is unambiguous.
      drawTCtrl(transportPlaying ? "||" : "\xe2\x96\xba", uiScaled(52), QuickAction::TransportPlayPause,
                transportPlaying ? "Space — pause" : "Space — play",
                transportPlaying ? &uiBtnPause_ : &uiBtnPlay_);
      drawTCtrl(">>", uiScaled(42), QuickAction::TransportSkipForward, "Right — skip forward 10s");
      drawTCtrl(">|", uiScaled(36), QuickAction::TransportSkipNext, ". — skip to next cue");
      drawTCtrl("-30", uiScaled(46), QuickAction::GotoMinus30, "-30 seconds from end");
      drawTCtrl("-20", uiScaled(46), QuickAction::GotoMinus20, "-20 seconds from end");
      drawTCtrl("-10", uiScaled(46), QuickAction::GotoMinus10, "-10 seconds from end");
      if (activeCue && timelineCue == activeCue &&
          (activeCue->inPointSeconds > 0.001 ||
           (activeCue->outPointSeconds > 0.001 && activeCue->outPointSeconds < timelineDuration - 0.01))) {
        drawTCtrl("RESET", uiScaled(56), QuickAction::TrimReset, "Clear in/out trim points");
      }
      SDL_Rect noteRect {btnX + 8, btnY, std::max(0, innerW - (btnX - x) - 8), kTBtnH};
      std::string note = timelineCue == activeCue
        ? "live lane  |  I/O set trim  |  click or drag to seek"
        : "selected cue lane  |  TAKE to make it live";
      drawTextSafe(controlRenderer_, fontSmall_, noteRect, note, pal.fg);
    }

    renderInspectorBody(inspectorBody);
  }

  // THE CUE INSPECTOR, on its own (2026-11-24): split out of renderMainPanel so
  // a desk layout can put it anywhere -- Classic beside the programme, Operator
  // as an EDIT-only drawer, Compact in a tab.
  void renderInspectorBody(const SDL_Rect& inspectorBody) {
    const Deck& deck = focusedDeck();
    const MediaEngine* engine = focusedMediaEngine();
    const Cue* selectedCue = selectedCuePtr();
    // --- Cue Inspector panel (with thumbnail at top) ---
    // Kept so the creature colonies can find the empty part of this
    // column, the same way they find the empty part of the playlist.
    inspectorBodyRect_ = inspectorBody;
    SDL_Rect ctrl = inspectorBody;
    // Fill the inspector body with shell_inner so the bare row labels (drawn
    // in pal.deep) have the legible fill the palette.hpp contract assumes for
    // dark ink. Without this the labels fall on shell_outer (the case color),
    // which is near-black in most themes → black-on-black. shell_inner is the
    // fill the audit already verifies dark/deep/ink_soft against.
    Primitives::fillRect(controlRenderer_, inspectorBody, pal.shellInner);
    int kCtrlW = ctrl.w;
    // SCALED, like every other metric in the app. These were constexpr
    // literals, so at a 1.5x desktop the FONTS grew and the rows holding them
    // did not: labels clipped inside their own controls and a two-line row
    // overlapped the one below it. A metric that does not scale is a metric
    // that is only right at 100%.
    const int kInspectorInset = uiScaled(14);
    const int kInspectorHeaderGap = uiScaled(18);
    const int kInspectorSectionGap = uiScaled(12);
    const int kInspectorRowH = std::max(uiScaled(36), textLineHeight(fontSmall_) + uiScaled(10));
    const int kInspectorRowStep = kInspectorRowH + uiScaled(12);
    const int kInspectorSectionHeaderH = std::max(uiScaled(32),
                                                  textLineHeight(fontBase_) + uiScaled(8));

    // Thumbnail of selected cue (top portion)
    //
    // SCALED. This was a hardcoded 110 while everything drawn inside it --
    // the line height, the waveform strip -- came from uiScaled(), so at 1.5x
    // the strip took over half the box and at 2x there was barely a picture
    // left. The other kLayout metrics scale; this one was simply missed.
    const int kThumbAreaH = uiScaled(110);
    SDL_Rect thumbArea {ctrl.x + kInspectorInset, ctrl.y + 4, kCtrlW - kInspectorInset * 2, kThumbAreaH};
    // One line height for everything drawn in the thumb area, from the face
    // that draws it. The three empty-state lines were spaced 20px apart and
    // overlapped each other at 1.5x.
    const int thumbLineH = std::max(uiScaled(20), textLineHeight(fontSmall_));
    Primitives::drawFramedPanel(controlRenderer_, thumbArea, pal.deep, pal.deep, pal.dark);

    // RESERVE THE WAVEFORM STRIP BEFORE ANYTHING IS DRAWN INTO THE BOX.
    //
    // The strip used to be drawn at the bottom of thumbArea AFTER the
    // thumbnail had already been fitted to the whole of it, so it sat on top
    // of the picture -- a still with a waveform painted across its bottom
    // third, which is what it looked like. The picture and the strip are
    // neighbours, not layers, so the split happens here and both sides are
    // laid out against their own rect.
    //
    // An Audio cue has no picture and correctly gets the whole box.
    const bool hasWaveStrip = selectedCue && selectedCue->hasAudio &&
                              selectedCue->kind != CueKind::Audio;
    const int waveH = hasWaveStrip
      ? std::min(kThumbAreaH / 3, std::max(uiScaled(26), thumbLineH + uiScaled(6)))
      : 0;
    const int waveGap = hasWaveStrip ? uiScaled(3) : 0;
    SDL_Rect pictureArea {thumbArea.x, thumbArea.y, thumbArea.w,
                          thumbArea.h - waveH - waveGap};

    if (selectedCue && selectedCue->kind == CueKind::Audio) {
      // Audio cue: fill entire thumb area with waveform
      bool pending = false;
      WaveformPeaks peaks = getWaveformPeaks(resolvedCueFilesystemPathString(*selectedCue, currentProjectFile_), pending);
      double dur = selectedCue->duration > 0.0 ? selectedCue->duration : 1.0;
      float inFrac  = static_cast<float>(selectedCue->inPointSeconds / dur);
      float outFrac = selectedCue->outPointSeconds > 0.0
                    ? static_cast<float>(selectedCue->outPointSeconds / dur) : 1.0f;
      float playFrac = -1.0f;
      if (const MediaEngine* eng = focusedMediaEngine())
        playFrac = static_cast<float>(std::clamp(eng->position() / dur, 0.0, 1.0));
      drawWaveform(controlRenderer_, thumbArea, peaks, selectedCue->audioChannels >= 2, playFrac, inFrac, outFrac,
                   selectedCue->pausePoints, dur, waveformGainScale(*selectedCue));
      drawAudioFadeEnvelope(thumbArea, *selectedCue);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect {thumbArea.x + uiScaled(6), thumbArea.y + uiScaled(4),
                             thumbArea.w - uiScaled(12), thumbLineH},
                   selectedCue->name, pal.mid);
    } else if (selectedThumbnailTex_) {
      float aspect = static_cast<float>(selectedThumbnailTexW_) / static_cast<float>(selectedThumbnailTexH_);
      int drawW = pictureArea.w - 4;
      int drawH = static_cast<int>(drawW / aspect);
      if (drawH > pictureArea.h - 4) {
        drawH = pictureArea.h - 4;
        drawW = static_cast<int>(drawH * aspect);
      }
      SDL_Rect dst {pictureArea.x + (pictureArea.w - drawW) / 2,
                    pictureArea.y + (pictureArea.h - drawH) / 2, drawW, drawH};
      SDL_SetTextureBlendMode(selectedThumbnailTex_, SDL_BLENDMODE_NONE);
      SDL_RenderTexture(controlRenderer_, selectedThumbnailTex_, nullptr, &dst);
    } else if (selectedCue && selectedCue->kind == CueKind::Timer) {
      // THE TIMER AS IT RENDERS (board H856G24w): logo, backdrop and digits,
      // from the same builder the output uses, so setting a logo shows it.
      // This said "no still preview", which is true of a generated cue and
      // gave no sign that a logo or backdrop had taken.
      drawTimerInspectorPreview(*selectedCue, pictureArea);
    } else if (selectedCue) {
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect {thumbArea.x + uiScaled(6), thumbArea.y + uiScaled(8),
                             thumbArea.w - uiScaled(12), thumbLineH},
                   selectedCue->name, pal.mid);
      // ONLY SAY "LOADING" WHEN SOMETHING IS LOADING. A pattern, a timer, a
      // tone -- anything generated rather than decoded from a file -- has no
      // still to fetch, so this sat at "loading preview..." for ever and read
      // as a hang. It is the first thing anybody sees in a screenshot of the
      // inspector, which is how it was finally noticed.
      const bool loading = thumbnailLoading_.load(std::memory_order_relaxed);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect {thumbArea.x + uiScaled(6),
                             thumbArea.y + uiScaled(8) + thumbLineH + uiScaled(2),
                             thumbArea.w - uiScaled(12), thumbLineH},
                   loading ? "loading preview..." : "no still preview",
                   pal.mid);
    } else {
      // Three lines centred on the middle one, spaced by the line height
      // rather than a fixed 20px -- at 1.5x they overlapped each other.
      // drawCenteredTextSafe ellipsizes into the rect, so the explicit
      // ellipsize calls were doing the work twice.
      SDL_SetRenderClipRect(controlRenderer_, &pictureArea);
      const int tw = pictureArea.w - uiScaled(16);
      const int midY = pictureArea.y + pictureArea.h / 2 - thumbLineH / 2;
      const char* emptyLines[3] = {"No cue selected", "Drop media here",
                                   "Press A to take cue"};
      for (int n = 0; n < 3; ++n) {
        drawCenteredTextSafe(controlRenderer_, fontSmall_,
                             SDL_Rect {pictureArea.x + uiScaled(8),
                                       midY + (n - 1) * thumbLineH, tw, thumbLineH},
                             emptyLines[n], pal.mid);
      }
      SDL_SetRenderClipRect(controlRenderer_, nullptr);
    }

    // Waveform strip at bottom of thumb area (for video cues with audio — Audio cues get full thumb above)
    if (hasWaveStrip) {
      bool pending = false;
      WaveformPeaks peaks = getWaveformPeaks(resolvedCueFilesystemPathString(*selectedCue, currentProjectFile_), pending);
      SDL_Rect waveRect {thumbArea.x + uiScaled(2),
                         thumbArea.y + thumbArea.h - waveH - uiScaled(2),
                         thumbArea.w - uiScaled(4), waveH};
      double dur = selectedCue->duration > 0.0 ? selectedCue->duration : 1.0;
      float inFrac  = static_cast<float>(selectedCue->inPointSeconds / dur);
      float outFrac = selectedCue->outPointSeconds > 0.0
                    ? static_cast<float>(selectedCue->outPointSeconds / dur) : 1.0f;
      float playFrac = -1.0f;
      if (const MediaEngine* eng = focusedMediaEngine())
        playFrac = static_cast<float>(eng->position() / dur);
      if (!peaks.empty() || pending) {
        drawWaveform(controlRenderer_, waveRect, peaks, selectedCue->audioChannels >= 2, playFrac, inFrac, outFrac,
                     selectedCue->pausePoints, dur, waveformGainScale(*selectedCue));
        drawAudioFadeEnvelope(waveRect, *selectedCue);
      }
    }

    auto cueSummaryDurationLabel = [&](const Cue& cue) {
      if (cue.kind == CueKind::Video || cue.kind == CueKind::Audio) {
        return cue.duration > 0.0 ? formatSeconds(cue.duration) : std::string("--:--");
      }
      if (cue.stillDurationSeconds > 0.0) {
        return formatSeconds(cue.stillDurationSeconds);
      }
      if (cue.kind == CueKind::Mic) {
        return std::string("live");
      }
      return std::string("hold");
    };

    auto cueSummarySourceLine = [&](const Cue& cue) {
      if (cue.kind == CueKind::Browser) {
        return cue.path.empty() ? std::string("(unset url)") : cue.path;
      }
      if (cue.kind == CueKind::Composite) {
        return std::string("Scene  ") + compositeLayoutPresetLabel(cue.compositeLayoutPreset)
          + "  " + std::to_string(cue.compositeSlots.size()) + " slots";
      }
      if (cue.kind == CueKind::Pip) {
        return std::string("PIP  ") + pipSourceDisplayLabel(cue);
      }
      if (isSourceCueKind(cue.kind)) {
        std::string sourceRef = sourceCueRefFromCue(cue);
        if (sourceRef.empty()) {
          sourceRef = defaultSourceRefForKind(cue.kind);
        }
        return deckboy::core::i18n::translate("Source") + "  " + sourceCueRefFriendlyLabel(cue.kind, sourceRef);
      }
      if (cue.kind == CueKind::Pattern) {
        const std::string generator = generatorPatternName(cue.path);
        if (!generator.empty()) {
          return generator + "  made by Deckboy";
        }
        return deckboy::core::i18n::translate("Pattern") + "  " + patternLabelForType(normalizePatternTypeId(cue.path));
      }
      if (cue.path.empty()) {
        return std::string("(no media source)");
      }
      return cue.path;
    };

    auto cueSummaryDetailLine = [&](const Cue& cue) {
      if (cue.kind == CueKind::Composite) {
        if (!cue.compositeAudioSlotId.empty()) {
          for (const CompositeSlot& slot : cue.compositeSlots) {
            if (slot.id == cue.compositeAudioSlotId) {
              return std::string("Audio  ") + slot.name + " · " + compositeSourceDisplayLabel(slot);
            }
          }
        }
        return cue.notes.empty() ? std::string("Use SCENE presets and slot sources in the inspector") : cue.notes;
      }
      if (cue.kind == CueKind::Pip) {
        return std::string("Source  ") + pipSourceTypeLabel(pipSourceTypeTokenFromCue(cue));
      }
      if (cue.kind == CueKind::Video || cue.kind == CueKind::Audio) {
        double outPoint = cue.outPointSeconds > 0.001 ? cue.outPointSeconds : cue.duration;
        return "In " + formatSeconds(cue.inPointSeconds) + "  Out " + formatSeconds(std::max(0.0, outPoint));
      }
      if (!cue.notes.empty()) {
        return cue.notes;
      }
      return std::string();
    };

    auto cueSummaryTechLine = [&](const Cue& cue) {
      std::vector<std::string> parts;
      if ((cue.kind == CueKind::Video || cue.kind == CueKind::Audio) &&
          std::isfinite(cue.fps) && cue.fps > 1.0) {
        char fpsBuf[32];
        if (std::fabs(cue.fps - std::round(cue.fps)) < 0.01) {
          snprintf(fpsBuf, sizeof(fpsBuf), "%d", static_cast<int>(std::lround(cue.fps)));
        } else if (std::fabs(cue.fps - 29.97) < 0.01) {
          snprintf(fpsBuf, sizeof(fpsBuf), "29.97");
        } else {
          snprintf(fpsBuf, sizeof(fpsBuf), cue.fps < 10.0 ? "%.2f" : "%.1f", cue.fps);
        }
        parts.push_back(std::string(fpsBuf) + " fps");
      }
      std::string codecPart;
      if (!cue.videoCodec.empty()) {
        codecPart = cue.videoCodec;
      }
      if (!cue.audioCodec.empty()) {
        codecPart += codecPart.empty() ? cue.audioCodec : " / " + cue.audioCodec;
      }
      if (codecPart.empty() && !cue.formatName.empty()) {
        codecPart = cue.formatName;
      } else if (!cue.formatName.empty()) {
        codecPart += "  " + cue.formatName;
      }
      if (!codecPart.empty()) {
        parts.push_back(codecPart);
      }
      if (cue.audioChannels > 0 || cue.audioSampleRate > 0) {
        std::string audioPart;
        if (cue.audioChannels == 1) {
          audioPart = "mono";
        } else if (cue.audioChannels == 2) {
          audioPart = "stereo";
        } else if (cue.audioChannels > 2) {
          audioPart = std::to_string(cue.audioChannels) + "ch";
        }
        if (cue.audioSampleRate > 0) {
          char rateBuf[32];
          if (cue.audioSampleRate % 1000 != 0) {
            snprintf(rateBuf, sizeof(rateBuf), "%d.%03dk", cue.audioSampleRate / 1000, cue.audioSampleRate % 1000);
          } else {
            snprintf(rateBuf, sizeof(rateBuf), "%dk", cue.audioSampleRate / 1000);
          }
          audioPart += audioPart.empty() ? "" : "  ";
          audioPart += rateBuf;
        }
        if (!audioPart.empty()) {
          parts.push_back(audioPart);
        }
      }
      if (parts.empty()) {
        return std::string();
      }
      std::string line;
      for (size_t i = 0; i < parts.size(); ++i) {
        if (i) {
          line += "  ";
        }
        line += parts[i];
      }
      return line;
    };

    int ctrlSettingsY = ctrl.y + kThumbAreaH + kInspectorHeaderGap;
    if (selectedCue) {
      // THE PANEL'S HEIGHT, FROM THE ROWS IT IS ABOUT TO DRAW: a heading, the
      // name in the larger face, and up to four detail lines. A constant 180
      // was right for one font at one scale and cropped the last two lines at
      // any other -- at a 1.5x desktop the tech line was cut in half by the
      // panel's own bottom edge and the trim line fell outside it entirely.
      // Same fault as every hardcoded card height this pass has taken out.
      const int kCueSummaryHeadingH = std::max(uiScaled(22), textLineHeight(fontSmall_) + 2);
      const int kCueSummaryNameH    = std::max(uiScaled(28), textLineHeight(fontBase_) + uiScaled(4));
      const int kCueSummaryDetailH  = std::max(uiScaled(22), textLineHeight(fontSmall_) + uiScaled(4));
      const int kSummaryBtnGap = uiScaled(6);
      const int kSummaryPad = uiScaled(6);
      auto convReason = cueConvertReason(*selectedCue);
      const bool cueConverting = isCueConverting(selectedCue->path);
      const bool showConvert = convReason.has_value() || cueConverting;
      const int summaryBtnCount = showConvert ? 4 : 3;
      int kSummaryBtnW = uiScaled(60);
      for (const char* label : {"COPY", "PASTE", "RESET", "CONVERT"}) {
        kSummaryBtnW = std::max(kSummaryBtnW, measuredTextWidth(fontSmall_, label) + uiScaled(14));
      }
      const int buttonH = std::max(uiScaled(26), textLineHeight(fontSmall_) + uiScaled(6));
      const int summaryW = kCtrlW - kInspectorInset * 2;
      const int contentW = std::max(1, summaryW - kSummaryPad * 2);
      const int labelNeedW = measuredTextWidth(fontSmall_, "SELECTED CUE") + uiScaled(16);
      const int buttonGroupW = kSummaryBtnW * summaryBtnCount + kSummaryBtnGap * (summaryBtnCount - 1);
      const bool wrapButtons = labelNeedW + kSummaryBtnGap + buttonGroupW > contentW;
      const int buttonColumns = wrapButtons
        ? std::clamp((contentW + kSummaryBtnGap) / (kSummaryBtnW + kSummaryBtnGap), 1, summaryBtnCount)
        : summaryBtnCount;
      const int buttonRows = (summaryBtnCount + buttonColumns - 1) / buttonColumns;
      const int headingAreaH = wrapButtons
        ? kCueSummaryHeadingH + kSummaryBtnGap + buttonRows * (buttonH + kSummaryBtnGap) - kSummaryBtnGap
        : std::max(kCueSummaryHeadingH, buttonH);
      const int kCueSummaryH = kSummaryPad + headingAreaH + uiScaled(4) + kCueSummaryNameH
                            + uiScaled(2) + kCueSummaryDetailH * 4 + kSummaryPad;
      SDL_Rect summaryRect {ctrl.x + kInspectorInset, ctrlSettingsY, summaryW, kCueSummaryH};
      drawUIPanel(summaryRect, pal.tile, pal.deep, pal.mid);
      const int labelAvailW = wrapButtons ? contentW : contentW - buttonGroupW - kSummaryBtnGap;
      SDL_Rect labelRect {summaryRect.x + kSummaryPad, summaryRect.y + kSummaryPad,
                          labelAvailW, kCueSummaryHeadingH};
      const int buttonX = wrapButtons ? labelRect.x : summaryRect.x + summaryRect.w - kSummaryPad - buttonGroupW;
      const int buttonY = wrapButtons ? labelRect.y + labelRect.h + kSummaryBtnGap : labelRect.y;
      auto summaryButton = [&](int index) {
        return SDL_Rect {buttonX + (index % buttonColumns) * (kSummaryBtnW + kSummaryBtnGap),
                         buttonY + (index / buttonColumns) * (buttonH + kSummaryBtnGap),
                         std::min(kSummaryBtnW, contentW), buttonH};
      };
      const SDL_Rect copyRect = summaryButton(0), pasteRect = summaryButton(1);
      const SDL_Rect resetRect = summaryButton(2), convertRect = summaryButton(3);
      drawTextSafe(controlRenderer_, fontSmall_, labelRect, "SELECTED CUE", pal.fgSoft);
      drawUIPanel(copyRect, pal.mid, pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, copyRect, "COPY", paletteInkOnFill(pal.mid));
      SDL_Color pasteFill = cueSettingsClipboard_ ? pal.dark : pal.mid;
      SDL_Color pasteInk = paletteInkOnFill(pasteFill);
      drawUIPanel(pasteRect, pasteFill, pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, pasteRect, "PASTE", pasteInk);
      drawUIPanel(resetRect, pal.mid, pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, resetRect, "RESET", paletteInkOnFill(pal.mid));
      quickButtons_.push_back({copyRect, QuickAction::CopyCueSettings, "Copy inspector settings from the selected cue"});
      quickButtons_.push_back({pasteRect, QuickAction::PasteCueSettings, "Paste copied settings to the current cue selection"});
      quickButtons_.push_back({resetRect, QuickAction::ResetCueSettings, "Reset all inspector settings on the cue selection to defaults"});
      if (showConvert) {
        // Contextual: only shows when Deckboy can't play the cue (or would play
        // it poorly), or while a conversion is running.
        drawUIPanel(convertRect, cueConverting ? pal.mid : pal.dark, pal.deep, pal.light);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, convertRect,
                             cueConverting ? "..." : "CONVERT", paletteInkOnFill(cueConverting ? pal.mid : pal.dark));
        if (!cueConverting) {
          quickButtons_.push_back({convertRect, QuickAction::ConvertCueMedia,
            std::string("May not play well") + (convReason ? (" (" + *convReason + ")") : std::string()) +
            " - convert to a compatible copy"});
        }
      }

      // ── THE SUMMARY LAYS ITSELF OUT ─────────────────────────────────────
      //
      // Every row below the heading used to be at a raw offset from the top of
      // the panel -- +34, +66, +94, +122, +150 -- with raw heights of 28 and
      // 24. The heading row above them already scaled, so at a 1.5x desktop the
      // name was drawn at +34 while the heading it sits under had grown past
      // there, and the two collided.
      //
      // A y that advances by the height of the line just drawn cannot do that,
      // whatever the font is doing.
      // The same three heights the panel was sized from, so the size and the
      // layout are one statement rather than two guesses about each other.
      const int summaryLineH = kCueSummaryDetailH;
      const int summaryNameH = kCueSummaryNameH;
      int summaryY = summaryRect.y + kSummaryPad + headingAreaH + uiScaled(4);

      SDL_Rect nameRect {summaryRect.x + kSummaryPad, summaryY, contentW, summaryNameH};
      // The cue's name is the show's words, whatever language the desk is in.
      drawTextSafe(controlRenderer_, fontBase_, nameRect, selectedCue->name, pal.fg, /*localise=*/false);
      // A long name ellipsizes here same as any other drawTextSafe call, and
      // there was no way to read the rest of it — reported as not being able
      // to see the full name of the selected cue. Only worth a tip when it
      // actually doesn't fit; measuring first keeps this silent for every
      // name that already reads in full.
      if (measuredTextWidth(fontBase_, selectedCue->name) > nameRect.w &&
          pointInRect(mouseX_, mouseY_, nameRect)) {
        drawHoverTip(selectedCue->name, nameRect.x + nameRect.w / 2,
                    nameRect.y + nameRect.h, true);
      }
      summaryY += summaryNameH + uiScaled(2);

      // Each line is drawn only if it has something to say, and each one that
      // does pushes the next one down -- so an absent tech line closes up
      // instead of leaving a gap where it would have been.
      auto summaryLine = [&](const std::string& text, SDL_Color ink) {
        if (text.empty()) return;
        drawTextSafe(controlRenderer_, fontSmall_,
                     SDL_Rect {summaryRect.x + kSummaryPad, summaryY, contentW, summaryLineH},
                     text, ink);
        summaryY += summaryLineH;
      };

      std::string metaLine = cueDisplayToken(*selectedCue, focusedDeck().selectedIndex) + "  " +
                             deckboy::core::i18n::translate(cueTypeLabel(*selectedCue));
      if (selectedCue->width > 0 && selectedCue->height > 0) {
        metaLine += "  " + std::to_string(selectedCue->width) + "x" + std::to_string(selectedCue->height);
      }
      metaLine += "  " + deckboy::core::i18n::translate(cueSummaryDurationLabel(*selectedCue));
      summaryLine(metaLine, pal.fgSoft);
      summaryLine(cueSummarySourceLine(*selectedCue), pal.fgSoft);
      summaryLine(cueSummaryTechLine(*selectedCue), pal.fgSoft);
      summaryLine(cueSummaryDetailLine(*selectedCue), pal.fgSoft);

      ctrlSettingsY = summaryRect.y + summaryRect.h + uiScaled(10);
    } else {
      // Same shape as the populated panel above: measured rows, advancing y.
      const int emptyRowH = std::max(uiScaled(22), textLineHeight(fontSmall_) + uiScaled(4));
      SDL_Rect summaryRect {ctrl.x + kInspectorInset, ctrlSettingsY,
                            kCtrlW - kInspectorInset * 2, emptyRowH * 4 + uiScaled(20)};
      drawUIPanel(summaryRect, pal.light, pal.deep, pal.mid);
      const int sw = summaryRect.w - uiScaled(12);
      const int ex = summaryRect.x + uiScaled(6);
      int ey = summaryRect.y + uiScaled(6);
      SDL_Rect labelRect {ex, ey, sw, emptyRowH};   ey += emptyRowH;
      SDL_Rect titleRect {ex, ey, sw, emptyRowH};   ey += emptyRowH;
      SDL_Rect bodyRectA {ex, ey, sw, emptyRowH};   ey += emptyRowH;
      SDL_Rect bodyRectB {ex, ey, sw, emptyRowH};
      drawTextSafe(controlRenderer_, fontSmall_, labelRect, "SELECTED CUE", pal.inkSoft);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, titleRect, "NO CUE SELECTED", pal.deep);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, bodyRectA,
                           "Choose a cue to inspect it here", pal.dark);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, bodyRectB,
                           "Import or click a cue in the playlist", pal.inkSoft);
      ctrlSettingsY = summaryRect.y + summaryRect.h + uiScaled(10);
    }

    // -- Shared inspector context for floating panel --
    InspectorCtx ix {ctrl, kCtrlW, kInspectorInset, kInspectorRowH, kInspectorRowStep,
                     kInspectorSectionHeaderH, kInspectorSectionGap, fontBase_, fontBase_, fontSmall_, true};

    auto drawQuickRow = [&](int rowY, const std::string& label, QuickAction decAction, const std::string& value,
                            QuickAction incAction, QuickAction toggleAction = QuickAction::ToggleLoop,
                            bool isToggle = false, bool toggleOn = false, std::string tip = "",
                            bool valueEditable = false, QuickAction valueAction = QuickAction::ToggleLoop) {
      rowY += inspDrawQuickRow(ix, rowY, label, decAction, value, incAction, toggleAction, isToggle, toggleOn, tip, valueEditable, valueAction);
    };

    // Label, then the value AS the button. For a row whose whole job is one
    // action -- fire it, cycle it, open it -- rather than a number to step.
    auto drawChoiceRow = [&](int rowY, const std::string& label, const std::string& value,
                             QuickAction action, const std::string& tip,
                             bool emphasise = false) {
      return inspDrawChoiceRow(ix, rowY, label, value, action, tip, -1, emphasise);
    };

    auto drawInspectorMessageRow = [&](int rowY, const std::string& text,
                                       SDL_Color fill = pal.light, SDL_Color ink = pal.deep) {
      return inspDrawMessageRow(ix, rowY, text, fill, ink);
    };

    auto drawInspectorActionRow = [&](int rowY, const std::string& label, QuickAction action, const std::string& tip,
                                      SDL_Color fill = pal.light, SDL_Color ink = pal.deep) {
      return inspDrawActionRow(ix, rowY, label, action, tip, fill, ink);
    };

    auto drawInspectorEditableRow = [&](int rowY, const std::string& label, const std::string& value,
                                        QuickAction action, const std::string& tip,
                                        SDL_Color valueColor = pal.deep) {
      return inspDrawEditableRow(ix, rowY, label, value, action, tip, valueColor);
    };

    auto drawInspectorStatusRow = [&](int rowY, const std::string& label, const std::string& value, bool warning) {
      return inspDrawStatusRow(ix, rowY, label, value, warning);
    };

    auto drawCueTagRow = [&](int rowY, const Cue& cue, const std::string& tip) {
      // The house row shape, and the swatch IS the control: the right-hand
      // cell is filled with the tag's own colour. It used to be a full-width
      // pill reading "tag: none  [K cycle]" -- the question inside the control
      // again, with the keyboard shortcut spliced into the value.
      const int gap = 6;
      const int contentW = ix.ctrlW - ix.inset * 2;
      const int labelW = std::max(uiScaled(56), contentW * 2 / 5);
      SDL_Rect labelRect {ix.ctrl.x + ix.inset, rowY, labelW, ix.rowH};
      SDL_Rect tagBtn {labelRect.x + labelW + gap, rowY,
                       std::max(uiScaled(60), contentW - labelW - gap), ix.rowH};
      const std::string tagStr = cue.colorTag.empty() ? "none" : cue.colorTag;
      const SDL_Color tagFill = colorTagToSdl(cue.colorTag, 200);
      drawTextSafe(controlRenderer_, ix.labelFont, labelRect, "colour tag", pal.fg);
      drawUIPanel(tagBtn, tagFill, pal.deep, pal.mid);
      // INK CHOSEN AGAINST THE SWATCH, not against the theme. A tag can be any
      // colour in the palette, so a fixed light ink was unreadable on the pale
      // ones -- and this is the one control in the inspector whose fill is not
      // a theme role at all.
      const double tagLum = (0.2126 * tagFill.r + 0.7152 * tagFill.g +
                             0.0722 * tagFill.b) / 255.0;
      const SDL_Color tagInk = tagLum > 0.55 ? pal.deep : pal.light;
      drawCenteredTextSafe(controlRenderer_, ix.valueFont, tagBtn, tagStr, tagInk);
      quickButtons_.push_back({tagBtn, QuickAction::CycleColorTag, tip});
      quickButtons_.push_back({labelRect, QuickAction::CycleColorTag, tip});
      return rowY + ix.rowStep;
    };

    auto drawPausePointsRow = [&](int rowY, int pointCount) {
      SDL_Rect tableRect {ix.ctrl.x + ix.inset, rowY, ix.ctrlW - ix.inset * 2, ix.rowH};
      int infoW = std::max(80, tableRect.w - 90 - 50 - 16);
      UITable table(tableRect, {90, 50, infoW}, ix.rowH, 8);
      SDL_Rect addBtn = table.cell(0, 0);
      SDL_Rect clearBtn = table.cell(0, 1);
      SDL_Rect infoRect = table.cell(0, 2);
      drawUIPanel(addBtn, pal.dark, pal.deep, pal.mid);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, addBtn, "+pause pt", pal.light);
      drawUIPanel(clearBtn, pal.deleteBezel, pal.deep, pal.mid);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, clearBtn, "clr", pal.light);
      drawUIPanel(infoRect, pal.light, pal.deep, pal.mid);
      drawTextSafe(controlRenderer_, ix.valueFont, infoRect,
                   "pause points: " + std::to_string(pointCount), pal.inkSoft);
      quickButtons_.push_back({addBtn, QuickAction::AddPausePoint, "Add auto-pause at current playback position"});
      quickButtons_.push_back({clearBtn, QuickAction::ClearPausePoints, "Clear all pause points"});
      return rowY + ix.rowStep;
    };

    // Shared AUDIO section: enable, gain trim, pan, mono, outs pair, independent
    // a-fades, R128 normalize. Used by the Video and Audio cue branches.
    // Returns the Y after the section body (or the collapsed header).
    auto drawCueAudioSection = [&](int secY) {
      auto audioSection = inspBeginSection(ix, secY, "AUDIO", cueSectionAudioOpen_,
                                                QuickAction::CueSectionAudioToggle,
                                                "Per-cue audio: enable, trim, pan, mono, fades, normalize");
      int ay = audioSection.bodyStartY;
      if (cueSectionAudioOpen_) {
        if (!cueCarriesAudio(*selectedCue)) {
          ay = drawInspectorMessageRow(ay, "no audio track", pal.light, pal.deep);
        } else {
          drawQuickRow(ay, "audio", QuickAction::ToggleCueAudio,
                       selectedCue->audioEnabled ? "on" : "off",
                       QuickAction::ToggleCueAudio, QuickAction::ToggleCueAudio, true,
                       selectedCue->audioEnabled, "Toggle cue audio track for this cue");
          ay += kInspectorRowStep;
          if (selectedCue->audioTrackCount > 0) {
            drawChoiceRow(ay, "track",
                          selectedAudioTrackLabel(*selectedCue),
                          QuickAction::AudioTrackCycle,
                          "Choose a sound track, all mono tracks, or the selected track's source channels");
            ay += kInspectorRowStep;
          }
          // A SELECTION OF MANY SAYS SO. The rows draw the primary cue, and
          // every AUDIO control reaches the whole selection -- which nothing
          // on screen admitted, so editing forty cues at once looked like
          // something the app could not do.
          const int audioSelCount = selectedAudioCueCount();
          if (audioSelCount > 1) {
            ay = drawInspectorMessageRow(
              ay, "editing " + std::to_string(audioSelCount) +
                  " cues: - / + move each one's gain", pal.light, pal.deep);
          }
          char gainBuf[24];
          std::snprintf(gainBuf, sizeof(gainBuf), "%+.1f dB", selectedCue->audioGainDb);
          drawQuickRow(ay, audioSelCount > 1 ? "gain (each)" : "gain",
                       QuickAction::AudioGainDec, gainBuf, QuickAction::AudioGainInc,
                       QuickAction::ToggleLoop, false, false,
                       audioSelCount > 1
                         ? "Moves every selected cue's trim by the same dB; typing a value sets them all to it"
                         : "Per-cue audio trim: -40 to +40 dB, applied live");
          ay += kInspectorRowStep;
          std::string panLabel = "center";
          if (selectedCue->audioPan < -0.024f) {
            panLabel = "L " + std::to_string(static_cast<int>(std::lround(-selectedCue->audioPan * 100.0f)));
          } else if (selectedCue->audioPan > 0.024f) {
            panLabel = "R " + std::to_string(static_cast<int>(std::lround(selectedCue->audioPan * 100.0f)));
          }
          drawQuickRow(ay, "pan", QuickAction::AudioPanDec, panLabel, QuickAction::AudioPanInc,
                       QuickAction::ToggleLoop, false, false,
                       "Stereo balance, applied live (snaps to center)");
          ay += kInspectorRowStep;
          drawQuickRow(ay, "mono", QuickAction::ToggleCueMono,
                       selectedCue->audioMono ? "on" : "off",
                       QuickAction::ToggleCueMono, QuickAction::ToggleCueMono, true,
                       selectedCue->audioMono, "Downmix this cue to mono (mono sources / mono PA)");
          ay += kInspectorRowStep;
          if (focusedDeck().audioOutputChannels > 2 && !selectedCue->audioChannelMode) {
            std::string outsLabel = std::to_string(selectedCue->audioOutputPair * 2 + 1)
              + "-" + std::to_string(selectedCue->audioOutputPair * 2 + 2);
            drawQuickRow(ay, "outs", QuickAction::AudioOutPairDec, outsLabel,
                         QuickAction::AudioOutPairInc, QuickAction::ToggleLoop, false, false,
                         "Device output pair this cue's audio plays on");
            ay += kInspectorRowStep;
          }
          // Audio cues only: a video cue's picture is its own, so offering to
          // choose one would be a control that does nothing.
          if (selectedCue->kind == CueKind::Audio) {
            drawQuickRow(ay, "visual", QuickAction::AudioVisualPrev,
                         audioVisualLabel(selectedCue->audioVisual),
                         QuickAction::AudioVisualNext, QuickAction::ToggleLoop, false, false,
                         "What this cue shows while it plays: waveform, scope, "
                         "Lissajous, spectrum, meters or a name card");
            ay += kInspectorRowStep;
          }
          auto audioFadeLabel = [](float v) {
            return v < 0.0f ? std::string("follow")
                 : (v <= 0.001f ? std::string("none") : fmtFloat(v, 2) + "s");
          };
          drawQuickRow(ay, "a-fade in", QuickAction::AudioFadeInDec,
                       audioFadeLabel(selectedCue->audioFadeInSeconds), QuickAction::AudioFadeInInc,
                       QuickAction::ToggleLoop, false, false,
                       "Audio fade-in: follow visual fade, none, or explicit seconds");
          ay += kInspectorRowStep;
          drawQuickRow(ay, "a-fade out", QuickAction::AudioFadeOutDec,
                       audioFadeLabel(selectedCue->audioFadeOutSeconds), QuickAction::AudioFadeOutInc,
                       QuickAction::ToggleLoop, false, false,
                       "Audio fade-out: follow visual fade, none, or explicit seconds");
          ay += kInspectorRowStep;
          if (cueUsesFilesystemMedia(*selectedCue)) {
            SDL_Rect targetBtn {ctrl.x + uiScaled(10), ay, kCtrlW - uiScaled(20), uiScaled(26)};
            Primitives::drawFramedPanel(controlRenderer_, targetBtn, pal.dark, pal.deep, pal.mid);
            drawCenteredTextSafe(controlRenderer_, fontSmall_, targetBtn,
              "target " + fmtFloat(project_.normalizeTargetLufs, 0) + " LUFS", pal.light);
            quickButtons_.push_back({targetBtn, QuickAction::CycleNormalizeTarget,
              "Choose -16, EBU -23, or ATSC -24 LUFS before normalizing"});
            ay += kInspectorRowStep;
            SDL_Rect normBtn {ctrl.x + uiScaled(10), ay, kCtrlW - uiScaled(20), uiScaled(26)};
            Primitives::drawFramedPanel(controlRenderer_, normBtn, pal.dark, pal.deep, pal.mid);
            drawCenteredTextSafe(controlRenderer_, fontSmall_, normBtn,
                                 audioSelCount > 1
                                   ? "normalize " + std::to_string(audioSelCount) + " cues (R128)"
                                   : std::string("normalize loudness (R128)"),
                                 pal.light);
            quickButtons_.push_back({normBtn, QuickAction::NormalizeCueAudio,
                                     "Measure file loudness and set gain for the selected target"});
            ay += kInspectorRowStep;
          }
        }
      }
      inspFinishSection(audioSection, ay);
      return cueSectionAudioOpen_ ? ay : audioSection.bodyStartY;
    };

    auto formatCueStorage = [](std::uintmax_t bytes) {
      if (bytes == 0) {
        return std::string("unknown");
      }
      static const char* kUnits[] = {"B", "KB", "MB", "GB", "TB"};
      double value = static_cast<double>(bytes);
      size_t unitIndex = 0;
      while (value >= 1024.0 && unitIndex + 1 < std::size(kUnits)) {
        value /= 1024.0;
        ++unitIndex;
      }
      char sizeBuf[32];
      if (value < 10.0 && unitIndex > 0) {
        snprintf(sizeBuf, sizeof(sizeBuf), "%.1f %s", value, kUnits[unitIndex]);
      } else {
        snprintf(sizeBuf, sizeof(sizeBuf), "%.0f %s", value, kUnits[unitIndex]);
      }
      return std::string(sizeBuf);
    };

    auto cueTimelineDurationLabel = [&](const Cue& cue) {
      if (cue.kind == CueKind::Video || cue.kind == CueKind::Audio) {
        return cue.duration > 0.0 ? formatSeconds(cue.duration) : std::string("--:--");
      }
      if (cue.stillDurationSeconds > 0.0) {
        return formatSeconds(cue.stillDurationSeconds);
      }
      if (cue.kind == CueKind::Mic) {
        return std::string("live");
      }
      return std::string("hold");
    };

    auto cueTrimSummary = [&](const Cue& cue) {
      if (cue.kind != CueKind::Video && cue.kind != CueKind::Audio &&
          cue.inPointSeconds <= 0.001 && cue.outPointSeconds <= 0.001) {
        return std::string();
      }
      double outPoint = cue.outPointSeconds > 0.001 ? cue.outPointSeconds : cue.duration;
      if (outPoint <= 0.001 && cue.stillDurationSeconds > 0.0) {
        outPoint = cue.stillDurationSeconds;
      }
      return "In " + formatSeconds(cue.inPointSeconds) + "  Out " + formatSeconds(std::max(0.0, outPoint));
    };

    auto drawCueTechnicalRows = [&](int rowY, const Cue& cue) {
      bool showSource = (cue.kind == CueKind::Video || cue.kind == CueKind::Audio || cue.kind == CueKind::Image) &&
                        !cue.path.empty();
      if (showSource) {
        rowY = drawInspectorStatusRow(rowY, "source", cue.path, false);
      }

      std::string mediaSummary = cueTypeLabel(cue);
      if (cue.width > 0 && cue.height > 0) {
        mediaSummary += "  " + std::to_string(cue.width) + "x" + std::to_string(cue.height);
      }
      mediaSummary += "  " + deckboy::core::i18n::translate(cueTimelineDurationLabel(cue));
      rowY = drawInspectorStatusRow(rowY, "media", mediaSummary, false);

      std::string codecSummary;
      if (!cue.formatName.empty()) {
        codecSummary += cue.formatName;
      }
      if (!cue.videoCodec.empty()) {
        if (!codecSummary.empty()) {
          codecSummary += " / ";
        }
        codecSummary += cue.videoCodec;
      }
      if (cue.hasAudio || !cue.audioCodec.empty()) {
        if (!codecSummary.empty()) {
          codecSummary += " / ";
        }
        codecSummary += cue.audioCodec.empty() ? "audio" : cue.audioCodec;
      }
      if (!codecSummary.empty()) {
        rowY = drawInspectorStatusRow(rowY, "codec", codecSummary, false);
      }

      std::string trimSummary = cueTrimSummary(cue);
      if (!trimSummary.empty()) {
        rowY = drawInspectorStatusRow(rowY, "trim", trimSummary, false);
      }

      if (cue.sizeBytes > 0) {
        rowY = drawInspectorStatusRow(rowY, "size", formatCueStorage(cue.sizeBytes), false);
      }
      return rowY;
    };

    int settingsContentTopY = ctrlSettingsY + 22;
    int settingsContentBottomY = ctrl.y + ctrl.h - 10;
    cueSettingsViewportRect_ = {
      ctrl.x + kInspectorInset,
      settingsContentTopY - 2,
      kCtrlW - kInspectorInset * 2,
      std::max(0, settingsContentBottomY - settingsContentTopY + 2)
    };
    cueSettingsScroll_ = std::clamp(cueSettingsScroll_, 0, cueSettingsScrollMax_);
    cueSettingsQuickButtonStartIndex_ = quickButtons_.size();
    cueSettingsScrubZoneStartIndex_ = valueScrubZones_.size();
    inspectorSectionBottomMax_ = settingsContentTopY - cueSettingsScroll_;
    applyInspectorFolding(selectedCuePtr());
    // NO ROOM IS STILL A CLIP. When the header (picture, summary) fills the
    // space the inspector was given, the rows below have nowhere to go: clip
    // them to a single line at the bottom rather than switching clipping off,
    // which drew them over whatever lies below (2026-11-24, a 1366x768 desk).
    SDL_Rect noRoom {cueSettingsViewportRect_.x, ctrl.y + ctrl.h - 1, cueSettingsViewportRect_.w, 1};
    SDL_SetRenderClipRect(controlRenderer_,
      cueSettingsViewportRect_.h > 0 ? &cueSettingsViewportRect_ : &noRoom);

    auto formatFloat = [](float v, int d = 2) { return fmtFloat(v, d); };
    auto formatPercent = [](float v) { return fmtPercent(v); };
    auto formatScaleMode = [](ScaleMode m) { return fmtScaleMode(m); };
    auto fitInspectorText = [&](TTF_Font* font, const std::string& text, int width) {
      return ellipsizeToPixelWidth(font ? font : fontSmall_, text, std::max(0, width));
    };
    auto drawKeyColorRow = [&](int rowY, const Cue& cue) { inspDrawKeyColorRow(ix, rowY, cue); };
    auto drawGeometryRows = [&](int startY, const Cue& cue, bool includeScaleOffset) {
      return inspDrawGeometryRows(ix, startY, cue, includeScaleOffset);
    };
    auto drawColorRows = [&](int startY, const Cue& cue) { return inspDrawColorRows(ix, startY, cue); };
    auto drawKeyRows = [&](int startY, const Cue& cue) { return inspDrawKeyRows(ix, startY, cue); };
    auto drawEffectsRows = [&](int startY, const Cue& cue) { return inspDrawEffectsRows(ix, startY, cue); };
    auto drawAudioEffectRows = [&](int startY, const Cue& cue) { return inspDrawAudioEffectRows(ix, startY, cue); };
    auto drawTimerRows = [&](int startY, const Cue& cue) { return inspDrawTimerRows(ix, startY, cue); };
    auto beginInspectorSection = [&](int rowY, const std::string& title, bool open,
                                     QuickAction toggleAction, const std::string& tip) {
      return inspBeginSection(ix, rowY, title, open, toggleAction, tip);
    };
    auto finishInspectorSection = [&](const InspectorSectionScope& section, int bodyBottom) {
      inspFinishSection(section, bodyBottom);
    };


    std::vector<int> panelSelectedIndices = selectedCue ? selectedCueIndices(deck) : std::vector<int> {};
    std::vector<const Cue*> panelSelectedCues;
    panelSelectedCues.reserve(panelSelectedIndices.size());
    for (int index : panelSelectedIndices) {
      if (index >= 0 && index < static_cast<int>(deck.cues.size())) {
        panelSelectedCues.push_back(&deck.cues[index]);
      }
    }
    bool panelMultiSelection = panelSelectedCues.size() > 1;

    auto allSelectedCues = [&](auto pred) {
      if (panelSelectedCues.empty()) {
        return false;
      }
      for (const Cue* cue : panelSelectedCues) {
        if (!pred(*cue)) {
          return false;
        }
      }
      return true;
    };

    auto boolMixedState = [&](auto getter) {
      bool first = getter(*panelSelectedCues.front());
      bool mixed = false;
      for (const Cue* cue : panelSelectedCues) {
        if (getter(*cue) != first) {
          mixed = true;
          break;
        }
      }
      return std::pair<bool, bool> {mixed, first};
    };

    auto doubleMixedLabel = [&](auto getter, int decimals, const std::string& suffix = std::string()) {
      double first = getter(*panelSelectedCues.front());
      bool mixed = false;
      for (const Cue* cue : panelSelectedCues) {
        if (std::abs(getter(*cue) - first) > 0.0001) {
          mixed = true;
          break;
        }
      }
      if (mixed) {
        return std::string("mixed");
      }
      return fmtFloat(static_cast<float>(first), decimals) + suffix;
    };

    auto intMixedLabel = [&](auto getter, const std::string& suffix = std::string()) {
      int first = getter(*panelSelectedCues.front());
      bool mixed = false;
      for (const Cue* cue : panelSelectedCues) {
        if (getter(*cue) != first) {
          mixed = true;
          break;
        }
      }
      if (mixed) {
        return std::string("mixed");
      }
      return std::to_string(first) + suffix;
    };

    auto stringMixedLabel = [&](auto getter, const std::string& emptyToken = std::string("none")) {
      std::string first = getter(*panelSelectedCues.front());
      bool mixed = false;
      for (const Cue* cue : panelSelectedCues) {
        if (getter(*cue) != first) {
          mixed = true;
          break;
        }
      }
      if (mixed) {
        return std::string("mixed");
      }
      return first.empty() ? emptyToken : first;
    };

    if (panelMultiSelection) {
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      const int kRowStep = kInspectorRowStep;   // scaled now, so not constexpr

      std::vector<std::string> kindLabels;
      for (const Cue* cue : panelSelectedCues) {
        std::string label = cueTypeLabel(*cue);
        if (std::find(kindLabels.begin(), kindLabels.end(), label) == kindLabels.end()) {
          kindLabels.push_back(label);
        }
      }
      std::string kindSummary;
      for (size_t i = 0; i < kindLabels.size(); ++i) {
        if (i > 0) {
          kindSummary += ", ";
        }
        kindSummary += kindLabels[i];
      }

      bool allVideoAudio = allSelectedCues([&](const Cue& cue) {
        return cue.kind == CueKind::Video || cue.kind == CueKind::Audio;
      });
      bool allStillLike = allSelectedCues([&](const Cue& cue) {
        return cue.kind != CueKind::Video && cue.kind != CueKind::Audio;
      });
      bool allSupportsGeometry = allSelectedCues([&](const Cue& cue) {
        return cueSupportsGeometry(&cue);
      });
      bool allSupportsKey = allSelectedCues([&](const Cue& cue) {
        return cueSupportsKeying(&cue);
      });
      bool allHasAudio = allSelectedCues([&](const Cue& cue) {
        return cueCarriesAudio(cue);
      });
      bool allLowerThird = allSelectedCues([&](const Cue& cue) {
        return cue.kind == CueKind::LowerThird;
      });

      auto playbackSection = beginInspectorSection(ry, "PLAYBACK", cueSectionPlaybackOpen_,
                                                   QuickAction::CueSectionPlaybackToggle,
                                                   "Common controls for selected cues");
      int playbackBodyY = playbackSection.bodyStartY;
      if (cueSectionPlaybackOpen_) {
        ry = playbackBodyY;
        drawTextSafe(controlRenderer_, fontSmall_,
                     SDL_Rect {ctrl.x + 10, ry, kCtrlW - 20, kInspectorRowH},
                     fitInspectorText(fontSmall_,
                                      std::to_string(panelSelectedCues.size()) + " cues: " + kindSummary,
                                      kCtrlW - 24),
                     pal.inkSoft);
        ry += kRowStep;

        if (allVideoAudio) {
          drawQuickRow(ry, "fade in", QuickAction::FadeInDec,
                       stringMixedLabel([&](const Cue& cue) { return formatSeconds(cue.fadeInSeconds); }),
                       QuickAction::FadeInInc, QuickAction::ToggleLoop, false, false,
                       "Apply fade-in to selected video/audio cues");
          ry += kRowStep;
          drawQuickRow(ry, "fade out", QuickAction::FadeOutDec,
                       stringMixedLabel([&](const Cue& cue) { return formatSeconds(cue.fadeOutSeconds); }),
                       QuickAction::FadeOutInc, QuickAction::ToggleLoop, false, false,
                       "Apply fade-out to selected video/audio cues");
          ry += kRowStep;

          auto loopState = boolMixedState([&](const Cue& cue) { return cueLoopsAtEnd(cue); });
          drawQuickRow(ry, "loop", QuickAction::ToggleLoop,
                       loopState.first ? "mixed" : (loopState.second ? "on" : "off"),
                       QuickAction::ToggleLoop, QuickAction::ToggleLoop, true, !loopState.first && loopState.second,
                       "Toggle loop for selected cues");
          ry += kRowStep;

          auto holdState = boolMixedState([&](const Cue& cue) { return cueHoldsAtEnd(cue); });
          drawQuickRow(ry, "hold", QuickAction::ToggleHold,
                       holdState.first ? "mixed" : (holdState.second ? "on" : "off"),
                       QuickAction::ToggleHold, QuickAction::ToggleHold, true, !holdState.first && holdState.second,
                       "Toggle hold-at-end for selected cues");
          ry += kRowStep;

          bool mixedEnd = false;
          CueEndAction endAction = panelSelectedCues.front()->endAction;
          for (const Cue* cue : panelSelectedCues) {
            if (cue->endAction != endAction) {
              mixedEnd = true;
              break;
            }
          }
          inspDrawValueRow(ix, ry, "end action", std::string(mixedEnd ? "mixed" : cueEndActionLabel(endAction)),
                           QuickAction::CycleEndAction,
                           "Cycle end action for selected cues");
          ry += kRowStep;

          drawQuickRow(ry, "repeats", QuickAction::LoopCountDec,
                       intMixedLabel([&](const Cue& cue) { return cue.loopCount; }, "x"),
                       QuickAction::LoopCountInc, QuickAction::ToggleLoop, false, false,
                       "Set repeat count for selected cues");
          ry += kRowStep;

          drawQuickRow(ry, "speed", QuickAction::SpeedDec,
                       doubleMixedLabel([&](const Cue& cue) { return cue.playbackSpeed; }, 2, "x"),
                       QuickAction::SpeedInc, QuickAction::ToggleLoop, false, false,
                       "Set playback speed for selected cues");
          ry += kRowStep;
        }

        if (allStillLike) {
          drawQuickRow(ry, "duration", QuickAction::DurDec,
                       stringMixedLabel([&](const Cue& cue) {
                         return cue.stillDurationSeconds > 0.0 ? formatSeconds(cue.stillDurationSeconds) : std::string("hold");
                       }),
                       QuickAction::DurInc, QuickAction::ToggleLoop, false, false,
                       "Set still/pattern/browser duration for selected cues");
          ry += kRowStep;
        }

        drawQuickRow(ry, "transition", QuickAction::TransDec,
                     stringMixedLabel([&](const Cue& cue) {
                       return cue.cueTransitionSeconds >= 0.0 ? formatSeconds(cue.cueTransitionSeconds) : std::string("deck");
                     }),
                     QuickAction::TransInc, QuickAction::ToggleLoop, false, false,
                     "Set per-cue transition duration");
        ry += kRowStep;
        // Transition style (own row). The MULTI-SELECT branch, so the value
        // may be "deck" for a mixed selection -- the row reads as lit, because
        // in a multi-select there is no single cue to be following.
        {
          const std::string styleLabel = stringMixedLabel([&](const Cue& cue) {
            return cue.cueTransitionStyle.empty() ? focusedDeck().transitionStyle : cue.cueTransitionStyle;
          }, "deck");
          inspDrawTransitionStyleRow(ctrl.x + kInspectorInset, kCtrlW - kInspectorInset * 2, ry,
                                     kInspectorRowH, styleLabel, true);
        }
        ry += kRowStep;

        auto pauseBeginState = boolMixedState([&](const Cue& cue) { return cue.pauseAtBeginning; });
        drawQuickRow(ry, "pause begin", QuickAction::TogglePauseBegin,
                     pauseBeginState.first ? "mixed" : (pauseBeginState.second ? "on" : "off"),
                     QuickAction::TogglePauseBegin, QuickAction::TogglePauseBegin, true,
                     !pauseBeginState.first && pauseBeginState.second,
                     "Toggle pause-at-beginning for selected cues");
        ry += kRowStep;

        if (allHasAudio) {
          auto audioState = boolMixedState([&](const Cue& cue) { return cue.audioEnabled; });
          drawQuickRow(ry, "audio", QuickAction::ToggleCueAudio,
                       audioState.first ? "mixed" : (audioState.second ? "on" : "off"),
                       QuickAction::ToggleCueAudio, QuickAction::ToggleCueAudio, true,
                       !audioState.first && audioState.second,
                       "Toggle audio enable for selected cues");
          ry += kRowStep;
        }

        // GAIN AND NORMALIZE FOR THE WHOLE SELECTION. This branch had the
        // audio on/off row and nothing else, so selecting thirty cues to bring
        // them down together took the gain control off the screen -- the
        // single-cue AUDIO section is not drawn for a selection. Shown when
        // ANY selected cue has audio; the edits skip the ones that do not.
        {
          double lowDb = 0.0;
          double highDb = 0.0;
          int withAudio = 0;
          bool anyFileAudio = false;
          for (const Cue* each : panelSelectedCues) {
            const Cue& cue = *each;
            if (!cue.hasAudio) {
              continue;
            }
            lowDb = withAudio == 0 ? cue.audioGainDb : std::min(lowDb, static_cast<double>(cue.audioGainDb));
            highDb = withAudio == 0 ? cue.audioGainDb : std::max(highDb, static_cast<double>(cue.audioGainDb));
            anyFileAudio = anyFileAudio || cueUsesFilesystemMedia(cue);
            ++withAudio;
          }
          if (withAudio > 0) {
            char gainBuf[48];
            if (highDb - lowDb < 0.05) {
              std::snprintf(gainBuf, sizeof(gainBuf), "%+.1f dB", lowDb);
            } else {
              std::snprintf(gainBuf, sizeof(gainBuf), "%+.1f .. %+.1f dB", lowDb, highDb);
            }
            drawQuickRow(ry, "gain (each)", QuickAction::AudioGainDec, gainBuf,
                         QuickAction::AudioGainInc, QuickAction::ToggleLoop, false, false,
                         "Moves every selected cue's trim by the same dB, keeping the "
                         "differences between them; typing a value sets them all to it");
            ry += kRowStep;
            if (anyFileAudio) {
              ry = drawInspectorActionRow(
                ry, "normalize " + std::to_string(withAudio) + " cues to " +
                      fmtFloat(project_.normalizeTargetLufs, 0) + " LUFS",
                QuickAction::NormalizeCueAudio,
                "Measure each selected cue's loudness and set its gain to the target "
                "(the target is chosen in a single cue's AUDIO section)");
            }
          }
        }

        auto nextTransState = boolMixedState([&](const Cue& cue) { return cue.transitionToNext; });
        drawQuickRow(ry, "next xfade", QuickAction::ToggleNextTransition,
                     nextTransState.first ? "mixed" : (nextTransState.second ? "on" : "off"),
                     QuickAction::ToggleNextTransition, QuickAction::ToggleNextTransition, true,
                     !nextTransState.first && nextTransState.second,
                     "Toggle transition-to-next for selected cues");
        ry += kRowStep;

        std::string gotoDisplay = stringMixedLabel([&](const Cue& cue) { return cue.gotoTarget; }, "(next cue)");
        ry = inspDrawEditableRow(ix, ry, "goto target", gotoDisplay,
                                 QuickAction::EditGotoTarget,
                                 "Set goto target for selected cues",
                                 pal.deep);

        if (allLowerThird) {
          drawQuickRow(ry, "bg alpha", QuickAction::LowerBgDec,
                       intMixedLabel([&](const Cue& cue) { return cue.lowerThirdBgAlpha; }),
                       QuickAction::LowerBgInc, QuickAction::ToggleLoop, false, false,
                       "Set Lower Third background alpha");
          ry += kRowStep;
        }

        std::string tagStr = stringMixedLabel([&](const Cue& cue) { return cue.colorTag; }, "none");
        // The swatch IS the control, in the house row shape; the ink is picked
        // against the swatch because a tag can be any colour in the palette.
        {
          const int gap = 6;
          const int contentW = ix.ctrlW - ix.inset * 2;
          const int labelW = std::max(uiScaled(56), contentW * 2 / 5);
          SDL_Rect tagLabelRect {ix.ctrl.x + ix.inset, ry, labelW, ix.rowH};
          SDL_Rect tagBtn {tagLabelRect.x + labelW + gap, ry,
                           std::max(uiScaled(60), contentW - labelW - gap), ix.rowH};
          const SDL_Color tagFill = colorTagToSdl(tagStr == "mixed" ? std::string() : tagStr, 200);
          drawTextSafe(controlRenderer_, ix.labelFont, tagLabelRect, "colour tag", pal.fg);
          drawUIPanel(tagBtn, tagFill, pal.deep, pal.mid);
          const double tagLum = (0.2126 * tagFill.r + 0.7152 * tagFill.g +
                                 0.0722 * tagFill.b) / 255.0;
          drawCenteredTextSafe(controlRenderer_, ix.valueFont, tagBtn, tagStr,
                               tagLum > 0.55 ? pal.deep : pal.light);
          quickButtons_.push_back({tagBtn, QuickAction::CycleColorTag, "Cycle color tag for selected cues"});
          quickButtons_.push_back({tagLabelRect, QuickAction::CycleColorTag, "Cycle color tag for selected cues"});
        }
        ry += kRowStep;

        std::string notesDisplay = stringMixedLabel([&](const Cue& cue) { return cue.notes; }, "(no notes)");
        ry = inspDrawEditableRow(ix, ry, "notes", notesDisplay,
                                 QuickAction::EditNotes,
                                 "Edit notes for selected cues",
                                 colorFromRgba(notesDisplay == "(no notes)" ? kScreenInkSoftColor : kScreenDeepColor));

        std::string cueIdDisplay = stringMixedLabel([&](const Cue& cue) { return cue.cueId; }, "(none)");
        ry = inspDrawEditableRow(ix, ry, "cue id", cueIdDisplay,
                                 QuickAction::EditCueNumber,
                                 "Set cue ID for selected cues",
                                 pal.deep);
      }
      finishInspectorSection(playbackSection, ry);

      auto geometrySection = beginInspectorSection(ry, "GEOMETRY", cueSectionGeometryOpen_,
                                                   QuickAction::CueSectionGeometryToggle,
                                                   "Common geometry controls");
      ry = geometrySection.bodyStartY;
      if (cueSectionGeometryOpen_) {
        if (allSupportsGeometry) {
          inspMixedCues_ = &panelSelectedCues;
          ry = drawGeometryRows(ry, *selectedCue, true);
          ry = drawColorRows(ry, *selectedCue);
          inspMixedCues_ = nullptr;
        } else {
          drawTextSafe(controlRenderer_, fontSmall_,
                       SDL_Rect {ctrl.x + 10, ry, kCtrlW - 20, kInspectorRowH},
                       fitInspectorText(fontSmall_, "mixed selection: geometry unavailable", kCtrlW - 24),
                       pal.inkSoft);
          ry += kRowStep;
        }
      }
      finishInspectorSection(geometrySection, ry);

      auto keySection = beginInspectorSection(ry, "KEY", cueSectionKeyOpen_,
                                              QuickAction::CueSectionKeyToggle,
                                              "Common key controls");
      ry = keySection.bodyStartY;
      if (cueSectionKeyOpen_) {
        if (allSupportsKey) {
          ry = drawKeyRows(ry, *selectedCue);
        } else {
          drawTextSafe(controlRenderer_, fontSmall_,
                       SDL_Rect {ctrl.x + 10, ry, kCtrlW - 20, kInspectorRowH},
                       fitInspectorText(fontSmall_, "mixed selection: key unavailable", kCtrlW - 24),
                       pal.inkSoft);
          ry += kRowStep;
        }
      }
      finishInspectorSection(keySection, ry);


    } else if (selectedCue && selectedCue->kind == CueKind::Video) {
      int volPct = static_cast<int>(std::round((engine ? engine->volume() : 1.0f) * 100.0f));
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      const int kRowStep = kInspectorRowStep;   // scaled now, so not constexpr
      auto playbackSection = beginInspectorSection(ry, "PLAYBACK", cueSectionPlaybackOpen_,
                                                   QuickAction::CueSectionPlaybackToggle,
                                                   "Collapse/expand playback settings");
      int playbackBodyY = playbackSection.bodyStartY;
      int playbackRowsUsed = 8;
      if (cueSectionPlaybackOpen_) {
        ry = playbackBodyY;
      drawQuickRow(ry,                "deck fader",  QuickAction::VolDec,     std::to_string(volPct) + "%",               QuickAction::VolInc,    QuickAction::ToggleLoop, false, false, "DECK playback level (live, not saved with the cue) - per-cue trim is gain in the AUDIO section");
      drawQuickRow(ry + kRowStep,     "fade in",  QuickAction::FadeInDec,  formatSeconds(selectedCue->fadeInSeconds),  QuickAction::FadeInInc, QuickAction::ToggleLoop, false, false, "[ / ] keys — fade-in duration");
      drawQuickRow(ry + kRowStep * 2, "fade out", QuickAction::FadeOutDec, formatSeconds(selectedCue->fadeOutSeconds), QuickAction::FadeOutInc,QuickAction::ToggleLoop, false, false, "Shift+[ / ] — fade-out duration");
      drawQuickRow(ry + kRowStep * 3, "in",       QuickAction::InDec,      formatSeconds(selectedCue->inPointSeconds), QuickAction::InInc,     QuickAction::ToggleLoop, false, false, "In-point: cue starts playback here");
      {
        double outVal = selectedCue->outPointSeconds > 0.0 ? selectedCue->outPointSeconds : selectedCue->duration;
        drawQuickRow(ry + kRowStep * 4, "out",    QuickAction::OutDec,     formatSeconds(outVal),                      QuickAction::OutInc,    QuickAction::ToggleLoop, false, false, "Out-point: cue stops playback here");
      }
      {
        // Per-cue transition: duration [-][+] on the left, style cycle button on the right
        bool hasCueTrans = selectedCue->cueTransitionSeconds >= 0.0;
        std::string tranVal = hasCueTrans
          ? formatSeconds(selectedCue->cueTransitionSeconds)
          : "deck";
        drawQuickRow(ry + kRowStep * 5, "transition", QuickAction::TransDec, tranVal, QuickAction::TransInc,
                     QuickAction::ToggleLoop, false, false, "Per-cue transition duration override");
        // Transition style (own row)
        {
          const std::string curStyle = selectedCue->cueTransitionStyle.empty()
            ? focusedDeck().transitionStyle : selectedCue->cueTransitionStyle;
          inspDrawTransitionStyleRow(ctrl.x + kInspectorInset, kCtrlW - kInspectorInset * 2, ry + kRowStep * 6,
                                     kInspectorRowH, curStyle, hasCueTrans);
        }
      }
      // loop / hold toggles side by side
      // Two questions, two rows -- they were half-width pills each carrying
      // its own question ("loop: off"), so the eye had to read the whole
      // pill to learn what it was about and read it again for the answer.
      {
        int togY = ry + kRowStep * 7;
        togY += inspDrawQuickRow(ix, togY, "loop", QuickAction::ToggleLoop,
                         cueLoopsAtEnd(*selectedCue) ? "on" : "off", QuickAction::ToggleLoop,
                         QuickAction::ToggleLoop, true, cueLoopsAtEnd(*selectedCue),
                         "L - loop this cue continuously");
        togY += ix.rowStep;
        togY += inspDrawQuickRow(ix, togY, "hold", QuickAction::ToggleHold,
                         cueHoldsAtEnd(*selectedCue) ? "on" : "off",
                         QuickAction::ToggleHold, QuickAction::ToggleHold, true,
                         cueHoldsAtEnd(*selectedCue),
                         "E - freeze on last frame instead of stopping");
      }
      // Slot 9: loop and hold now take a row each (7 and 8) instead of sharing
      // one, so everything below them moved down by one.
      inspDrawValueRow(ix, ry + kRowStep * 9, "end action", cueEndActionLabel(selectedCue->endAction),
                       QuickAction::CycleEndAction,
                       "X — cycle end action: stop / next / loop");
      {
        int rowCursor = 10;
        std::string loopStr = selectedCue->loopCount == 0 ? "inf" : std::to_string(selectedCue->loopCount) + "x";
        drawQuickRow(ry + kRowStep * rowCursor, "repeats", QuickAction::LoopCountDec, loopStr, QuickAction::LoopCountInc,
                     QuickAction::ToggleLoop, false, false, "Fixed repeat count — 0 = loop forever");
        rowCursor += 1;

        drawQuickRow(ry + kRowStep * rowCursor, "speed", QuickAction::SpeedDec, fmtFloat(selectedCue->playbackSpeed, 2) + "x", QuickAction::SpeedInc,
                     QuickAction::ToggleLoop, false, false, "Playback speed: 0.25–4.0×");
        rowCursor += 1;

        if (cueDirectionApplies(*selectedCue)) {
          drawQuickRow(ry + kRowStep * rowCursor, "direction", QuickAction::DirectionPrev,
                       cueDirectionStateText(*selectedCue), QuickAction::DirectionNext,
                       QuickAction::DirectionNext, false, false,
                       "Forward, reverse, or bounce (there and back). Reverse and bounce play a copy "
                       "Deckboy makes once; it plays forwards until the copy is ready");
          rowCursor += 1;
        }

        drawQuickRow(ry + kRowStep * rowCursor, "lock to screen", QuickAction::ToggleLockToScreen,
                     selectedCue->lockToScreen ? "on" : "off",
                     QuickAction::ToggleLockToScreen, QuickAction::ToggleLockToScreen, true,
                     selectedCue->lockToScreen,
                     "Play at the screen's rate when it is within 0.2% (59.94 on 60): "
                     "every frame shown once, the sound up to 3.5 cents sharp or flat");
        rowCursor += 1;

        drawQuickRow(ry + kRowStep * rowCursor, "pause begin", QuickAction::TogglePauseBegin,
                     selectedCue->pauseAtBeginning ? "on" : "off",
                     QuickAction::TogglePauseBegin, QuickAction::TogglePauseBegin, true, selectedCue->pauseAtBeginning,
                     "Load the cue and hold first frame when taken");
        rowCursor += 1;

        // AUDIO is its own collapsible section (shared drawCueAudioSection).
        {
          int audioSecY = ry + kRowStep * rowCursor;
          int audioSecEnd = drawCueAudioSection(audioSecY) + 6;
          rowCursor += std::max(1, (audioSecEnd - audioSecY + kRowStep - 1) / kRowStep);
        }

        drawQuickRow(ry + kRowStep * rowCursor, "next xfade", QuickAction::ToggleNextTransition,
                     selectedCue->transitionToNext ? "on" : "off",
                     QuickAction::ToggleNextTransition, QuickAction::ToggleNextTransition, true,
                     selectedCue->transitionToNext,
                     "Use transition when auto-advancing or goto-taking next cue");
        rowCursor += 1;

        int gotoY = ry + kRowStep * rowCursor;
        std::string gotoDisplay = selectedCue->gotoTarget.empty() ? "(next cue)" : selectedCue->gotoTarget;
        (void)inspDrawEditableRow(ix, gotoY, "goto target", gotoDisplay,
         QuickAction::EditGotoTarget,
         "Set cue token to jump to when cue ends",
         pal.deep);
        rowCursor += 1;

        std::string tagStr = selectedCue->colorTag.empty() ? "none" : selectedCue->colorTag;
        // The swatch IS the control, in the house row shape; the ink is picked
        // against the swatch because a tag can be any colour in the palette.
        {
          const int gap = 6;
          const int contentW = ix.ctrlW - ix.inset * 2;
          const int labelW = std::max(uiScaled(56), contentW * 2 / 5);
          SDL_Rect tagLabelRect {ix.ctrl.x + ix.inset, ry + kRowStep * rowCursor, labelW, ix.rowH};
          SDL_Rect tagBtn {tagLabelRect.x + labelW + gap, ry + kRowStep * rowCursor,
                           std::max(uiScaled(60), contentW - labelW - gap), ix.rowH};
          const SDL_Color tagFill = colorTagToSdl(selectedCue->colorTag, 200);
          drawTextSafe(controlRenderer_, ix.labelFont, tagLabelRect, "colour tag", pal.fg);
          drawUIPanel(tagBtn, tagFill, pal.deep, pal.mid);
          const double tagLum = (0.2126 * tagFill.r + 0.7152 * tagFill.g +
                                 0.0722 * tagFill.b) / 255.0;
          drawCenteredTextSafe(controlRenderer_, ix.valueFont, tagBtn, tagStr,
                               tagLum > 0.55 ? pal.deep : pal.light);
          quickButtons_.push_back({tagBtn, QuickAction::CycleColorTag, "C - cycle cue color tag"});
          quickButtons_.push_back({tagLabelRect, QuickAction::CycleColorTag, "C - cycle cue color tag"});
        }
        rowCursor += 1;

        int notesY = ry + kRowStep * rowCursor;
        std::string notesDisplay = selectedCue->notes.empty() ? "(no notes)" : selectedCue->notes;
        (void)inspDrawEditableRow(ix, notesY, "notes", notesDisplay,
         QuickAction::EditNotes,
         "Click to edit cue notes",
         colorFromRgba(selectedCue->notes.empty() ? kScreenInkSoftColor : kScreenDeepColor));
        rowCursor += 1;

        int cnY = ry + kRowStep * rowCursor;
        // The last hand-written copy of the editable row -- and the worst of
        // them: a 36px label column, which is narrower than the word "id" is
        // at any scale above 1.0.
        std::string cnDisplay = cueDisplayToken(*selectedCue, focusedDeck().selectedIndex);
        (void)inspDrawEditableRow(ix, cnY, "id", cnDisplay,
                                 QuickAction::EditCueNumber,
                                 "Set short cue id for search/goto",
                                 pal.deep);
        rowCursor += 1;

        int ppY = ry + kRowStep * rowCursor;
        int ppCount = static_cast<int>(selectedCue->pausePoints.size());
        constexpr int kPpBtnW = 46, kPpBtnGap = 8, kPpRightMargin = 10;
        SDL_Rect clrBtn {ctrl.x + kCtrlW - kPpRightMargin - kPpBtnW, ppY, kPpBtnW, 26};
        SDL_Rect addBtn {clrBtn.x - kPpBtnGap - kPpBtnW, ppY, kPpBtnW, 26};
        SDL_Rect ppLabel {ctrl.x + 20, ppY, std::max(10, addBtn.x - ctrl.x - 20 - 8), 26};
        drawTextSafe(controlRenderer_, fontSmall_, ppLabel,
                     "pause pts: " + std::to_string(ppCount), pal.inkSoft);
        Primitives::drawFramedPanel(controlRenderer_, addBtn, pal.dark, pal.deep, pal.mid);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, addBtn, "+now", pal.light);
        Primitives::drawFramedPanel(controlRenderer_, clrBtn, pal.deleteBezel, pal.deep, pal.mid);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, clrBtn, "clr", pal.light);
        quickButtons_.push_back({addBtn, QuickAction::AddPausePoint, "Add pause point at current position"});
        quickButtons_.push_back({clrBtn, QuickAction::ClearPausePoints, "Clear all pause points"});
        rowCursor += 1;

        playbackRowsUsed = rowCursor;
      }
      }
      finishInspectorSection(playbackSection, cueSectionPlaybackOpen_ ? (ry + kRowStep * playbackRowsUsed) : playbackBodyY);
      int metadataStartY = cueSectionPlaybackOpen_ ? (ry + kRowStep * playbackRowsUsed + kInspectorSectionGap)
                                                   : (playbackBodyY + kInspectorSectionGap);
      auto metadataSection = beginInspectorSection(metadataStartY, "MEDIA", cueSectionMetadataOpen_,
                                                   QuickAction::CueSectionMetadataToggle,
                                                   "Cue file details and trim summary");
      int metadataY = metadataSection.bodyStartY;
      if (cueSectionMetadataOpen_) {
        metadataY = drawCueTechnicalRows(metadataY, *selectedCue);
      }
      finishInspectorSection(metadataSection, metadataY);

      int geoY = cueSectionMetadataOpen_ ? (metadataY + kInspectorSectionGap)
                                         : (metadataSection.bodyStartY + kInspectorSectionGap);
      auto geometrySection = beginInspectorSection(geoY, "GEOMETRY", cueSectionGeometryOpen_,
                                                   QuickAction::CueSectionGeometryToggle,
                                                   "Collapse/expand geometry controls");
      geoY = geometrySection.bodyStartY;
      if (cueSectionGeometryOpen_) {
        geoY = drawGeometryRows(geoY, *selectedCue, true);
        geoY = drawColorRows(geoY, *selectedCue);
      }
      finishInspectorSection(geometrySection, geoY);

      auto keySection = beginInspectorSection(geoY, "KEY", cueSectionKeyOpen_,
                                              QuickAction::CueSectionKeyToggle,
                                              "Collapse/expand key controls");
      geoY = keySection.bodyStartY;
      if (cueSectionKeyOpen_) {
        geoY = drawKeyRows(geoY, *selectedCue);
      }
      finishInspectorSection(keySection, geoY);

      // TIMER - stage clock controls. Only for Timer cues, and placed FIRST
      // among the effect-ish sections because on a timer cue it is the only
      // section the operator actually reaches for mid-show.
      if (selectedCue->kind == CueKind::Timer) {
        auto timerSection = beginInspectorSection(geoY, "TIMER", cueSectionTimerOpen_,
                                                  QuickAction::CueSectionTimerToggle,
                                                  "Collapse/expand stage timer controls");
        geoY = timerSection.bodyStartY;
        if (cueSectionTimerOpen_) {
          geoY = drawTimerRows(geoY, *selectedCue);
        }
        finishInspectorSection(timerSection, geoY);
      }

      if (selectedCue->kind == CueKind::VideoSynth) {
        auto vsSection = beginInspectorSection(geoY, "VIDEO SYNTH",
                                               cueSectionVideoSynthOpen_,
                                               QuickAction::CueSectionVideoSynthToggle,
                                               "Collapse/expand video synth controls");
        geoY = vsSection.bodyStartY;
        if (cueSectionVideoSynthOpen_) {
          geoY = inspDrawVideoSynthRows(ix, geoY, *selectedCue);
        }
        finishInspectorSection(vsSection, geoY);
      }


      // SYNTH - only for the chip voice, and above TONE because when it is a
      // synth the chip parameters are what the operator is reaching for.
      if (selectedCue->kind == CueKind::Tone &&
          selectedCue->tone.waveform == ToneWaveform::Fds) {
        auto synthSection = beginInspectorSection(geoY, "SYNTH", cueSectionSynthOpen_,
                                                  QuickAction::CueSectionSynthToggle,
                                                  "Collapse/expand chip voice controls");
        geoY = synthSection.bodyStartY;
        if (cueSectionSynthOpen_) {
          geoY = inspDrawSynthRows(ix, geoY, *selectedCue);
        }
        finishInspectorSection(synthSection, geoY);
      }

      // TONE - same reasoning as TIMER: on a tone cue this is the only
      // section the operator touches, so it sits where the eye already is.
      if (selectedCue->kind == CueKind::Tone) {
        auto toneSection = beginInspectorSection(geoY, "TONE", cueSectionToneOpen_,
                                                 QuickAction::CueSectionToneToggle,
                                                 "Collapse/expand tone generator controls");
        geoY = toneSection.bodyStartY;
        if (cueSectionToneOpen_) {
          geoY = inspDrawToneRows(ix, geoY, *selectedCue);
        }
        finishInspectorSection(toneSection, geoY);
      }

    } else if (selectedCue && selectedCue->kind == CueKind::Composite) {
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      const int kRowStep = kInspectorRowStep;   // scaled now, so not constexpr
      auto playbackSection = beginInspectorSection(ry, "PLAYBACK", cueSectionPlaybackOpen_,
                                                   QuickAction::CueSectionPlaybackToggle,
                                                   "Composite scene playback settings");
      int playbackY = playbackSection.bodyStartY;
      if (cueSectionPlaybackOpen_) {
        playbackY = drawInspectorMessageRow(playbackY, "Composite scene cue",
                                            pal.mid,
                                            pal.deep);
        std::string durVal = selectedCue->stillDurationSeconds > 0.0
          ? formatSeconds(selectedCue->stillDurationSeconds)
          : "hold";
        drawQuickRow(playbackY, "duration", QuickAction::DurDec, durVal, QuickAction::DurInc,
                     QuickAction::ToggleLoop, false, false, "Scene dwell time — 0 = hold");
        playbackY += kRowStep;
        drawQuickRow(playbackY, "fade in", QuickAction::FadeInDec, formatSeconds(selectedCue->fadeInSeconds),
                     QuickAction::FadeInInc, QuickAction::ToggleLoop, false, false, "Scene fade-in duration");
        playbackY += kRowStep;
        drawQuickRow(playbackY, "fade out", QuickAction::FadeOutDec, formatSeconds(selectedCue->fadeOutSeconds),
                     QuickAction::FadeOutInc, QuickAction::ToggleLoop, false, false, "Scene fade-out duration");
        playbackY += kRowStep;
        drawQuickRow(playbackY, "hold", QuickAction::ToggleHold,
                     cueHoldsAtEnd(*selectedCue) ? "on" : "off",
                     QuickAction::ToggleHold, QuickAction::ToggleHold, true,
                     cueHoldsAtEnd(*selectedCue),
                     "Hold on the last composite frame when the scene ends");
        playbackY += kRowStep;
        inspDrawValueRow(ix, playbackY, "end action", cueEndActionLabel(selectedCue->endAction),
                         QuickAction::CycleEndAction,
                         "X — cycle end action");
        playbackY += kRowStep;
      }
      finishInspectorSection(playbackSection, playbackY);

      int sceneStartY = cueSectionPlaybackOpen_ ? (playbackY + kInspectorSectionGap)
                                                : (playbackSection.bodyStartY + kInspectorSectionGap);
      auto sceneSection = beginInspectorSection(sceneStartY, "SCENE", cueSectionMetadataOpen_,
                                                QuickAction::CueSectionMetadataToggle,
                                                "Composite slot sources and layout");
      int sceneY = sceneSection.bodyStartY;
      if (cueSectionMetadataOpen_) {
        sceneY = drawInspectorStatusRow(sceneY, "layout",
                                        compositeLayoutPresetLabel(selectedCue->compositeLayoutPreset), false);
        {
          int rx = ctrl.x + 10;
          int gap = 6;
          int btnW = std::max(64, (kCtrlW - 20 - gap * 2) / 3);
          SDL_Rect twoUpRect {rx, sceneY, btnW, kInspectorRowH};
          SDL_Rect ratioRect {rx + btnW + gap, sceneY, btnW, kInspectorRowH};
          SDL_Rect quadRect {rx + (btnW + gap) * 2, sceneY, btnW, kInspectorRowH};
          drawUIPanel(twoUpRect, pal.mid, pal.deep, pal.light);
          drawUIPanel(ratioRect, pal.mid, pal.deep, pal.light);
          drawUIPanel(quadRect, pal.mid, pal.deep, pal.light);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, twoUpRect, "2-UP", pal.deep);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, ratioRect, "70/30", pal.deep);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, quadRect, "QUAD", pal.deep);
          quickButtons_.push_back({twoUpRect, QuickAction::CompositePreset2Up, "Apply a side-by-side 2-up scene preset"});
          quickButtons_.push_back({ratioRect, QuickAction::CompositePreset7030, "Apply a big/small 70/30 scene preset"});
          quickButtons_.push_back({quadRect, QuickAction::CompositePresetQuad, "Apply a four-box scene preset"});
        }
        sceneY += kRowStep;

        const std::array<QuickAction, 4> slotActions {{
          QuickAction::EditCompositeSlot1Source,
          QuickAction::EditCompositeSlot2Source,
          QuickAction::EditCompositeSlot3Source,
          QuickAction::EditCompositeSlot4Source,
        }};
        for (size_t slotIndex = 0; slotIndex < selectedCue->compositeSlots.size() && slotIndex < slotActions.size(); ++slotIndex) {
          const CompositeSlot& slot = selectedCue->compositeSlots[slotIndex];
          std::string label = slot.name.empty() ? compositeSlotDefaultName(static_cast<int>(slotIndex)) : slot.name;
          std::string value = compositeSourceTypeLabel(slot.sourceType) + "  " + compositeSourceDisplayLabel(slot);
          SDL_Color valueColor = trim(slot.source).empty()
            ? pal.inkSoft
            : pal.deep;
          sceneY = drawInspectorEditableRow(sceneY, toLower(label), value,
                                            slotActions[slotIndex],
                                            "Set slot source as media:/path, browser:url, window:name, camera:name, or syphon:name",
                                            valueColor);
        }
        sceneY = drawInspectorEditableRow(sceneY, "audio",
                                          compositeAudioSummaryLabel(*selectedCue),
                                          QuickAction::CycleCompositeAudioSlot,
                                          "Cycle which slot drives scene audio");
        sceneY = drawCueTagRow(sceneY, *selectedCue, "K — cycle cue color tag");
        sceneY = drawInspectorEditableRow(sceneY, "notes",
                                          selectedCue->notes.empty() ? "(no notes)" : selectedCue->notes,
                                          QuickAction::EditNotes,
                                          "Click to edit cue notes",
                                          colorFromRgba(selectedCue->notes.empty() ? kScreenInkSoftColor : kScreenDeepColor));
        sceneY = drawInspectorMessageRow(sceneY,
                                         "Slots are self-contained sources in this first pass",
                                         pal.light,
                                         pal.dark);
      }
      finishInspectorSection(sceneSection, sceneY);
      int overlayStartY = (cueSectionMetadataOpen_ ? sceneY : sceneSection.bodyStartY) + kInspectorSectionGap;
      auto overlaySection = beginInspectorSection(overlayStartY, "OVERLAYS", cueSectionRoutingOpen_,
                                                  QuickAction::CueSectionRoutingToggle,
                                                  "Overlay bin items that fire when this cue is taken");
      int overlayY = overlaySection.bodyStartY;
      if (cueSectionRoutingOpen_) {
        auto attachedColor = [&](const std::string& value) {
          if (value == "(none)") {
            return pal.inkSoft;
          }
          if (value.find("(missing)") != std::string::npos) {
            return SDL_Color {140, 40, 20, 255};
          }
          return pal.deep;
        };
        std::string lowerThirdValue = attachedOverlaySummaryLabel(deck, *selectedCue, CueKind::LowerThird);
        overlayY = drawInspectorEditableRow(overlayY, "lower 3rd",
                                            lowerThirdValue,
                                            QuickAction::EditAttachedLowerThirdCue,
                                            "Choose a Lower Third from the overlay bin to fire on TAKE",
                                            attachedColor(lowerThirdValue));
        std::string pipValue = attachedOverlaySummaryLabel(deck, *selectedCue, CueKind::Pip);
        overlayY = drawInspectorEditableRow(overlayY, "pip",
                                            pipValue,
                                            QuickAction::EditAttachedPipCue,
                                            "Choose a PIP overlay from the overlay bin to fire on TAKE",
                                            attachedColor(pipValue));
        overlayY = drawInspectorMessageRow(overlayY, "Attached overlays fire on TAKE only",
                                           pal.light,
                                           pal.dark);
      }
      finishInspectorSection(overlaySection, overlayY);
    } else if (selectedCue && selectedCue->kind == CueKind::LowerThird) {
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      const int kRowStep = kInspectorRowStep;   // scaled now, so not constexpr
      auto playbackSection = beginInspectorSection(ry, "PLAYBACK", cueSectionPlaybackOpen_,
                                                   QuickAction::CueSectionPlaybackToggle,
                                                   "Lower Third playback and overlay controls");
      int playbackY = playbackSection.bodyStartY;
      if (cueSectionPlaybackOpen_) {
        playbackY = drawInspectorMessageRow(playbackY, "Lower Third overlay cue",
                                            pal.mid,
                                            pal.deep);

        SDL_Rect textPreview {ctrl.x + 10, playbackY, kCtrlW - 20, 30};
        drawUIPanel(textPreview, pal.mid, pal.deep, pal.light);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, textPreview,
                             selectedCue->lowerThirdText.empty() ? selectedCue->name : selectedCue->lowerThirdText,
                             pal.deep);
        playbackY += 34;

        SDL_Rect subPreview {ctrl.x + 10, playbackY, kCtrlW - 20, 28};
        drawUIPanel(subPreview, pal.light, pal.deep, pal.mid);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, subPreview,
                             selectedCue->lowerThirdSubtext.empty() ? "(no subtext)" : selectedCue->lowerThirdSubtext,
                             pal.dark);
        playbackY += 32;
        playbackY = inspDrawBackdropRow(ix, playbackY, cueBackdropShown(*selectedCue));

        // HOW IT ARRIVES, above how it looks: the first question anybody asks
        // of a lower third is whether it moves.
        playbackY = drawChoiceRow(playbackY, "style",
                                  lowerThirdStyleLabel(selectedCue->lowerThirdStyle),
                                  QuickAction::LowerStyleCycle,
                                  "How it comes on and goes off: none, fade, "
                                  "rise, slide or wipe");
        char l3anim[24];
        std::snprintf(l3anim, sizeof(l3anim), "%.2fs",
                      selectedCue->lowerThirdAnimSeconds);
        drawQuickRow(playbackY, "in/out", QuickAction::LowerAnimDec,
                     std::string(l3anim), QuickAction::LowerAnimInc,
                     QuickAction::ToggleLoop, false, false,
                     "How long the move takes, each way. 0 is instant "
                     "whatever the style says");
        playbackY += kRowStep;
        drawQuickRow(playbackY, "bg alpha", QuickAction::LowerBgDec,
                     std::to_string(selectedCue->lowerThirdBgAlpha), QuickAction::LowerBgInc,
                     QuickAction::ToggleLoop, false, false, "Lower Third background opacity (0-255)");
        playbackY += kRowStep;

        playbackY = drawInspectorEditableRow(playbackY, "title",
                                             selectedCue->lowerThirdText.empty() ? selectedCue->name : selectedCue->lowerThirdText,
                                             QuickAction::EditLowerThirdText,
                                             "Edit the main Lower Third title");
        playbackY = drawInspectorEditableRow(playbackY, "sub",
                                             selectedCue->lowerThirdSubtext.empty() ? "(no subtext)" : selectedCue->lowerThirdSubtext,
                                             QuickAction::EditLowerThirdSubtext,
                                             "Edit the secondary Lower Third line",
                                             colorFromRgba(selectedCue->lowerThirdSubtext.empty() ? kScreenInkSoftColor : kScreenDeepColor));

        std::string durVal = selectedCue->stillDurationSeconds > 0.0 ? formatSeconds(selectedCue->stillDurationSeconds) : "hold";
        drawQuickRow(playbackY, "duration", QuickAction::DurDec, durVal, QuickAction::DurInc,
                     QuickAction::ToggleLoop, false, false, "Auto-advance duration — 0 = hold until taken");
        playbackY += kRowStep;

        playbackY = drawInspectorActionRow(playbackY, "CLEAR OVERLAY  [Backspace]",
                                           QuickAction::ClearOverlay,
                                           "Clear the active Lower Third overlay now");
      }
      finishInspectorSection(playbackSection, playbackY);

      int metadataStartY = cueSectionPlaybackOpen_ ? (playbackY + kInspectorSectionGap)
                                                   : (playbackSection.bodyStartY + kInspectorSectionGap);
      auto metadataSection = beginInspectorSection(metadataStartY, "METADATA", cueSectionMetadataOpen_,
                                                   QuickAction::CueSectionMetadataToggle,
                                                   "Cue notes, tags, and control hints");
      int metadataY = metadataSection.bodyStartY;
      if (cueSectionMetadataOpen_) {
        metadataY = drawInspectorMessageRow(metadataY, "Edit title/subtitle here or fire it live with TAKE",
                                            pal.light,
                                            pal.dark);
        metadataY = drawCueTagRow(metadataY, *selectedCue, "K — cycle cue color tag");
        metadataY = drawInspectorEditableRow(metadataY, "notes",
                                             selectedCue->notes.empty() ? "(no notes)" : selectedCue->notes,
                                             QuickAction::EditNotes,
                                             "Click to edit cue notes",
                                             colorFromRgba(selectedCue->notes.empty() ? kScreenInkSoftColor : kScreenDeepColor));
        metadataY = drawInspectorEditableRow(metadataY, "cue id",
                                             cueDisplayToken(*selectedCue, focusedDeck().selectedIndex),
                                             QuickAction::EditCueNumber,
                                             "Set short cue label for search/goto");
      }
      finishInspectorSection(metadataSection, metadataY);
    } else if (selectedCue && (selectedCue->kind == CueKind::Image
                               || selectedCue->kind == CueKind::Pattern
                               || selectedCue->kind == CueKind::Browser
                               || cueUsesLivePictureInspector(selectedCue->kind))) {
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      const int kRowStep = kInspectorRowStep;   // scaled now, so not constexpr
      // CODE, and FIRST when there is one.
      //
      // In THIS branch because it is the one that handles Image, Pattern,
      // Browser and the source kinds; two earlier attempts put it in the
      // video-only branch and then in the multi-selection branch, where a
      // single pattern cue never goes, so it compiled, ran, and was never
      // reached. And at the TOP because the expression IS the cue -- below
      // playback, metadata, geometry and key it took four sections of
      // scrolling to reach the only thing that defines this source, which is
      // the same fault as it living in the pattern picker.
      if (cueIsCodeSource(*selectedCue)) {
        auto codeSection = beginInspectorSection(ry, "CODE", cueSectionCodeOpen_,
                                                 QuickAction::CueSectionCodeToggle,
                                                 "Collapse/expand the live expression");
        int codeY = codeSection.bodyStartY;
        if (cueSectionCodeOpen_) {
          codeY = inspDrawCodeRows(ix, codeY, *selectedCue);
        }
        finishInspectorSection(codeSection, codeY);
        ry = codeY + kInspectorSectionGap;
      }
      if (selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "colour-fill") {
        // Shares the Moire section's open flag (open to begin with): a cue is
        // only ever one of them, and the colour is the whole point of the cue.
        auto cfSection = beginInspectorSection(ry, "COLOUR", cueSectionMoireOpen_,
          QuickAction::CueSectionMoireToggle, "Collapse/expand the colour's controls");
        int cfY = cfSection.bodyStartY;
        if (cueSectionMoireOpen_) {
          cfY = inspDrawColourFillRow(ix, cfY, *selectedCue);
          for (const auto& row : deckboy::params::paramRowsForCue(*selectedCue)) {
            double value = 0.0;
            readNumericParam(*selectedCue, row.id, value);
            char text[24];
            if (row.id == NumericParam::ColourHue) std::snprintf(text, sizeof(text), "%.0f", value);
            else std::snprintf(text, sizeof(text), "%.0f%%", value);
            cfY += inspDrawQuickRow(ix, cfY, row.key, QuickAction::NumericParamDec, text,
              QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
              row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id));
            cfY += kInspectorRowStep;
          }
        }
        finishInspectorSection(cfSection, cfY);
        ry = cfY + kInspectorSectionGap;
      }
      if (selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "sutekh") {
        // Shares the Moire section flag, as Lumia does (a cue is one or the other).
        auto stSection = beginInspectorSection(ry, "SUTEKH TIME TUNNELLER", cueSectionMoireOpen_,
          QuickAction::CueSectionMoireToggle, "Collapse/expand the time tunneller's controls");
        int stY = stSection.bodyStartY;
        if (cueSectionMoireOpen_) {
          const auto& machines = deckboy::sutekh::stations();
          auto machineName = [&](int i) {
            i = std::clamp(i, 0, static_cast<int>(machines.size()) - 1);
            return std::to_string(machines[static_cast<std::size_t>(i)].year) + " " +
                   machines[static_cast<std::size_t>(i)].name;
          };
          // WHERE IT IS NOW, while it travels or glides: the machine row is
          // where it was SET, which says nothing on a journey.
          const double nowAt = MediaEngine::sutekhPositionNow(selectedCue->id);
          int legA = 0, legB = 0;
          double part = 0.0;
          if (nowAt >= 0.0 && MediaEngine::sutekhLegNow(selectedCue->id, legA, legB, part) &&
              (selectedCue->sutekh.travel > 0.0005 || std::fabs(nowAt - selectedCue->sutekh.machine) > 0.02)) {
            // The two it is between: a journey can go from any machine to any other.
            const int last = static_cast<int>(machines.size()) - 1;
            const int a = std::clamp(legA, 0, last), b = std::clamp(legB, 0, last);
            std::string where;
            if (part < 0.02 || a == b) where = machineName(a);
            else if (part > 0.98) where = machineName(b);
            else where = std::string(machines[static_cast<std::size_t>(a)].name) + " > " +
                         machines[static_cast<std::size_t>(b)].name;
            const SDL_Rect nowRect {ix.ctrl.x + ix.inset, stY, ix.ctrlW - 2 * ix.inset, ix.rowH};
            // The machines' names are names: the template is translated, they are not.
            drawTextSafe(controlRenderer_, ix.labelFont, nowRect,
                         deckboy::core::i18n::format("now: {1}", {where}), pal.fg, false);
            stY += ix.rowStep;
          }
          const auto rows = deckboy::params::paramRowsForCue(*selectedCue);
          for (const auto& row : rows) {
            double value = 0.0;
            readNumericParam(*selectedCue, row.id, value);
            char text[64];
            if (row.id == NumericParam::SutekhMachine) {
              // On a machine: its year and name. Between two: both.
              const double at = value - 1.0;
              const int a = static_cast<int>(std::floor(at + 1e-6));
              if (at - a < 0.02 || a + 1 >= static_cast<int>(machines.size())) {
                std::snprintf(text, sizeof(text), "%s", machineName(static_cast<int>(std::lround(at))).c_str());
              } else {
                std::snprintf(text, sizeof(text), "%s > %s", machines[static_cast<std::size_t>(a)].name,
                              machines[static_cast<std::size_t>(a + 1)].name);
              }
            } else if (row.id == NumericParam::SutekhFrom || row.id == NumericParam::SutekhTo) {
              std::snprintf(text, sizeof(text), "%s", machineName(static_cast<int>(value) - 1).c_str());
            } else if (row.id == NumericParam::SutekhBounce) {
              std::snprintf(text, sizeof(text), "%s", value >= 0.5 ? "on" : "off");
            } else if (row.id == NumericParam::SutekhDetail) {
              static const char* kDetail[3] = {"coarse", "normal", "fine"};
              std::snprintf(text, sizeof(text), "%s", kDetail[std::clamp(static_cast<int>(value), 0, 2)]);
            } else {
              std::snprintf(text, sizeof(text), "%.0f%%", value);
            }
            stY += inspDrawQuickRow(ix, stY, row.key, QuickAction::NumericParamDec, text,
              QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
              row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id));
            stY += kInspectorRowStep;
          }
        }
        finishInspectorSection(stSection, stY);
        ry = stY + kInspectorSectionGap;
        // MACHINE: one machine's own controls (James 12-19: "a short set, with
        // unfoldable long settings per machine"). The machine on screen, or
        // the one picked with - and +; its short set; RESET MACHINE; and ALL
        // SETTINGS unfolding below with every number the machine sets. 50 is
        // the machine as built. Each row has its ~ (Cue::paramLfo).
        auto kmSection = beginInspectorSection(ry, "MACHINE", cueSectionSutekhMachineOpen_,
          QuickAction::CueSectionSutekhMachineToggle, "Collapse/expand one machine's own controls");
        int kmY = kmSection.bodyStartY;
        if (cueSectionSutekhMachineOpen_) {
          const auto& machines = deckboy::sutekh::stations();
          const int shown = sutekhKnobMachineShown(*selectedCue);
          const auto& station = machines[static_cast<std::size_t>(shown)];
          const std::string shownName = std::to_string(station.year) + " " + station.name;
          kmY += inspDrawQuickRow(ix, kmY, "machine", QuickAction::SutekhKnobMachineDec, shownName,
            QuickAction::SutekhKnobMachineInc, QuickAction::ToggleLoop, false, false,
            sutekhKnobMachine_ < 0 ? "The machine on screen. - and + pick another"
                                   : "- and + pick another machine; another cue shows the one on screen");
          kmY += kInspectorRowStep;
          auto knobRow = [&](int field) {
            const NumericParam id = deckboy::params::sutekhKnobParam(shown, field);
            double value = 50.0;
            readNumericParam(*selectedCue, id, value);
            char text[24];
            std::snprintf(text, sizeof(text), "%.0f%%", value);
            kmY += inspDrawQuickRow(ix, kmY, deckboy::sutekh::knobLabel(field), QuickAction::NumericParamDec, text,
              QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
              "50 is this machine as built", true, QuickAction::EditNumericParam, static_cast<int>(id));
            kmY += kInspectorRowStep;
          };
          const auto& mine = deckboy::sutekh::shortSet(shown);
          for (int field : mine) knobRow(field);
          kmY += inspDrawQuickRow(ix, kmY, "reset machine", QuickAction::ToggleLoop, "RESET",
            QuickAction::ToggleLoop, QuickAction::SutekhKnobReset, true, false,
            "Every control of this machine back to as built");
          kmY += kInspectorRowStep;
          kmY += inspDrawQuickRow(ix, kmY, "all settings", QuickAction::ToggleLoop, sutekhKnobAllOpen_ ? "hide" : "show",
            QuickAction::ToggleLoop, QuickAction::SutekhKnobAllToggle, true, sutekhKnobAllOpen_,
            "Every number this machine sets, below its short set");
          kmY += kInspectorRowStep;
          if (sutekhKnobAllOpen_) {
            for (int field : deckboy::sutekh::machineFields(shown)) {
              if (std::find(mine.begin(), mine.end(), field) == mine.end()) knobRow(field);
            }
          }
        }
        finishInspectorSection(kmSection, kmY);
        ry = kmY + kInspectorSectionGap;
      }
      if (selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "neondrift") {
        // NEON DRIFT (engine/neon_drift.hpp). Shares the Moire section flag,
        // as the Tunneller does (a cue is one or the other).
        auto ndSection = beginInspectorSection(ry, "NEON DRIFT", cueSectionMoireOpen_,
          QuickAction::CueSectionMoireToggle, "Collapse/expand Neon Drift's controls");
        int ndY = ndSection.bodyStartY;
        if (cueSectionMoireOpen_) {
          for (const auto& row : deckboy::params::paramRowsForCue(*selectedCue)) {
            double value = 0.0;
            readNumericParam(*selectedCue, row.id, value);
            char text[24];
            if (row.id == NumericParam::NeonView) {
              std::snprintf(text, sizeof(text), "%s", neonDriftViewName(static_cast<int>(value)));
            } else if (row.id == NumericParam::NeonLook) {
              std::snprintf(text, sizeof(text), "%.0f deg", value);
            } else if (row.id == NumericParam::NeonDetail) {
              static const char* kDetail[3] = {"coarse", "normal", "fine"};
              std::snprintf(text, sizeof(text), "%s", kDetail[std::clamp(static_cast<int>(value), 0, 2)]);
            } else {
              std::snprintf(text, sizeof(text), "%.0f%%", value);
            }
            ndY += inspDrawQuickRow(ix, ndY, row.key, QuickAction::NumericParamDec, text,
              QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
              row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id));
            ndY += kInspectorRowStep;
          }
        }
        finishInspectorSection(ndSection, ndY);
        ry = ndY + kInspectorSectionGap;
      }
      if (selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "swirl") {
        auto swSection = beginInspectorSection(ry, "SWIRL", cueSectionSwirlOpen_,
          QuickAction::CueSectionSwirlToggle, "Collapse/expand the swirl's controls");
        int swY = swSection.bodyStartY;
        if (cueSectionSwirlOpen_) {
          const auto rows = deckboy::params::paramRowsForCue(*selectedCue);
          for (const auto& row : rows) {
            double value = 0.0;
            readNumericParam(*selectedCue, row.id, value);
            char text[24];
            if (row.id == NumericParam::SwirlPalette)
              std::snprintf(text, sizeof(text), "%s", swirlPaletteName(static_cast<int>(value)));
            else if (row.id == NumericParam::SwirlMode)
              std::snprintf(text, sizeof(text), "%s", swirlModeName(static_cast<int>(value)));
            else if (row.id == NumericParam::SwirlCells || row.id == NumericParam::SwirlBands)
              std::snprintf(text, sizeof(text), "%.0f", value);
            else if (row.id == NumericParam::SwirlHue || row.id == NumericParam::SwirlCentreX ||
                     row.id == NumericParam::SwirlCentreY)
              std::snprintf(text, sizeof(text), "%.0f%%", value * 100);
            else std::snprintf(text, sizeof(text), "%.2f", value);
            swY += inspDrawQuickRow(ix, swY, row.key, QuickAction::NumericParamDec, text,
              QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
              row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id));
            swY += kInspectorRowStep;
          }
        }
        finishInspectorSection(swSection, swY);
        ry = swY + kInspectorSectionGap;
      }
      if (selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "moire-field") {
        auto moSection = beginInspectorSection(ry, "MOIRE", cueSectionMoireOpen_,
          QuickAction::CueSectionMoireToggle, "Collapse/expand the moire's controls");
        int moY = moSection.bodyStartY;
        if (cueSectionMoireOpen_) {
          const MoireSettings& m = selectedCue->moire;
          const auto rows = deckboy::params::paramRowsForCue(*selectedCue);
          for (const auto& row : rows) {
            double value = 0.0;
            readNumericParam(*selectedCue, row.id, value);
            char text[24];
            if (row.id == NumericParam::MoireShape)
              std::snprintf(text, sizeof(text), "%s", moireShapeName(m.shape));
            else if (row.id == NumericParam::MoirePalette)
              std::snprintf(text, sizeof(text), "%s", moirePaletteName(m.palette));
            else if (row.id == NumericParam::MoireTurn || row.id == NumericParam::MoireHue)
              std::snprintf(text, sizeof(text), "%.0f deg", value);
            else std::snprintf(text, sizeof(text), "%.0f%%", value);
            const int slot = moireLfoSlotFor(row.id);
            if (slot < 0) {
              moY += inspDrawQuickRow(ix, moY, row.key, QuickAction::NumericParamDec, text,
                QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
                row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id));
              moY += kInspectorRowStep;
              continue;
            }
            const auto& lfo = m.lfo[static_cast<std::size_t>(slot)];
            moY += inspDrawQuickRow(ix, moY, row.key, QuickAction::NumericParamDec, text,
              QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
              row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id),
              QuickAction::EffectLfoToggle, lfo.on, kMoireLfoPackBase + slot, "~",
              "Put this control on an oscillator");
            moY += kInspectorRowStep;
            if (lfo.on) {
              moY = inspDrawLfoRowFor(ix, moY, lfo, kMoireLfoPackBase + slot);
            }
          }
        }
        finishInspectorSection(moSection, moY);
        ry = moY + kInspectorSectionGap;
      }
      // AN ILLUSION: the shared controls, named for the shape on screen. A row
      // the shape ignores is left out, so nothing on it moves nothing.
      if (selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "illusion") {
        // Shares the Moire section's open flag: a cue is only ever one of them.
        auto ilSection = beginInspectorSection(ry, "ILLUSION", cueSectionMoireOpen_,
          QuickAction::CueSectionMoireToggle, "Collapse/expand the illusion's controls");
        int ilY = ilSection.bodyStartY;
        if (cueSectionMoireOpen_) {
          const IllusionSettings& il = selectedCue->illusion;
          const auto rows = deckboy::params::paramRowsForCue(*selectedCue);
          for (const auto& row : rows) {
            double value = 0.0;
            readNumericParam(*selectedCue, row.id, value);
            char text[24];
            if (row.id == NumericParam::IllusionShape)
              std::snprintf(text, sizeof(text), "%s", illusionShapeName(il.shape));
            else if (row.id == NumericParam::IllusionForm)
              std::snprintf(text, sizeof(text), "%s", illusionFormName(il.form));
            else if (row.id == NumericParam::IllusionFlow)
              std::snprintf(text, sizeof(text), "%s", illusionFlowName(il.flow));
            else if (row.id == NumericParam::IllusionPalette)
              std::snprintf(text, sizeof(text), "%s", illusionPaletteName(il.palette));
            else if (row.id == NumericParam::IllusionFlip)
              std::snprintf(text, sizeof(text), "%s", il.flip ? "on" : "off");
            else if (row.id == NumericParam::IllusionHue1 || row.id == NumericParam::IllusionHue2)
              std::snprintf(text, sizeof(text), "%.0f deg", value);
            else std::snprintf(text, sizeof(text), "%.0f%%", value);
            const int slot = illusionLfoSlotFor(row.id);
            if (slot < 0) {
              ilY += inspDrawQuickRow(ix, ilY, row.key, QuickAction::NumericParamDec, text,
                QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
                row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id));
              ilY += kInspectorRowStep;
              continue;
            }
            const auto& lfo = il.lfo[static_cast<std::size_t>(slot)];
            ilY += inspDrawQuickRow(ix, ilY, row.key, QuickAction::NumericParamDec, text,
              QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
              row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id),
              QuickAction::EffectLfoToggle, lfo.on, kIllusionLfoPackBase + slot, "~",
              "Put this control on an oscillator");
            ilY += kInspectorRowStep;
            if (lfo.on) {
              ilY = inspDrawLfoRowFor(ix, ilY, lfo, kIllusionLfoPackBase + slot);
            }
          }
        }
        finishInspectorSection(ilSection, ilY);
        ry = ilY + kInspectorSectionGap;
      }
      if (selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "lumia") {
        // Shares the Moire section's open flag: a cue is only ever one of them.
        auto luSection = beginInspectorSection(ry, "LUMIA", cueSectionMoireOpen_,
          QuickAction::CueSectionMoireToggle, "Collapse/expand the lumia's controls");
        int luY = luSection.bodyStartY;
        if (cueSectionMoireOpen_) {
          const LumiaSettings& l = selectedCue->lumia;
          // A group header has no control (id None): a small label over its rows.
          const auto rows = deckboy::params::paramRowsForCue(*selectedCue, true);
          for (const auto& row : rows) {
            if (row.id == NumericParam::None) {
              const SDL_Rect head {ix.ctrl.x + ix.inset, luY, ix.ctrlW - ix.inset * 2, ix.rowH};
              drawTextSafe(controlRenderer_, fontSmall_, head, row.key, pal.fgSoft);
              luY += kInspectorRowStep;
              continue;
            }
            double value = 0.0;
            readNumericParam(*selectedCue, row.id, value);
            char text[24];
            if (row.id == NumericParam::LumiaPalette)
              std::snprintf(text, sizeof(text), "%s", lumiaPaletteName(l.palette));
            else if (row.id == NumericParam::LumiaMode)
              std::snprintf(text, sizeof(text), "%s", lumiaModeName(l.mode));
            else if (row.id == NumericParam::LumiaTopBottom || row.id == NumericParam::LumiaListens)
              std::snprintf(text, sizeof(text), "%s", value >= 0.5 ? "on" : "off");
            else if (row.id == NumericParam::LumiaMirrors)
              std::snprintf(text, sizeof(text), "%.0f", value);
            else std::snprintf(text, sizeof(text), "%.0f%%", value);
            const int slot = lumiaLfoSlotFor(row.id);
            if (slot < 0) {
              luY += inspDrawQuickRow(ix, luY, row.key, QuickAction::NumericParamDec, text,
                QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
                row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id));
              luY += kInspectorRowStep;
              continue;
            }
            const auto& lfo = l.lfo[static_cast<std::size_t>(slot)];
            luY += inspDrawQuickRow(ix, luY, row.key, QuickAction::NumericParamDec, text,
              QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
              row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id),
              QuickAction::EffectLfoToggle, lfo.on, kLumiaLfoPackBase + slot, "~",
              "Put this control on an oscillator");
            luY += kInspectorRowStep;
            if (lfo.on) {
              luY = inspDrawLfoRowFor(ix, luY, lfo, kLumiaLfoPackBase + slot);
            }
          }
        }
        finishInspectorSection(luSection, luY);
        ry = luY + kInspectorSectionGap;
      }
      // A SHADER (ISF): the file's own inputs as rows. Shares the Moire
      // section's open flag: a cue is only ever one of them.
      if (selectedCue && isShaderCue(*selectedCue)) {
        auto shSection = beginInspectorSection(ry, "SHADER", cueSectionMoireOpen_,
          QuickAction::CueSectionMoireToggle, "Collapse/expand the shader's controls");
        int shY = shSection.bodyStartY;
        if (cueSectionMoireOpen_) {
          const auto shader = shaderOfCue(*selectedCue);
          const std::string file = deckboy::isf::pathFromCuePath(selectedCue->path);
          const int textX = ix.ctrl.x + ix.inset;
          const int textW = ix.ctrlW - ix.inset * 2;
          drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {textX, shY, textW, ix.rowH},
                       dbfs::path(file).filename().string(), pal.fg);
          shY += kInspectorRowStep;
          // Wrapped prose steps by a line of text, not by a control row.
          const int proseH = (fontSmall_ ? TTF_GetFontHeight(fontSmall_) : uiScaled(14)) + uiScaled(2);
          if (shader && !shader->description.empty()) {
            // Translated WHOLE, before wrapping (lessonText): a wrapped half-sentence
            // matches no catalogue line, so it drew English in every language.
            for (const auto& line : wrapForWidth(fontSmall_, lessonText(shader->description), textW)) {
              drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {textX, shY, textW, proseH}, line, pal.fgSoft);
              shY += proseH;
            }
            shY += uiScaled(6);
          }
          if (!shader || !shader->problem.empty()) {
            const PaletteNotice look = paletteNotice(true);
            const auto lines = wrapForWidth(fontSmall_, shader ? shader->problem : std::string("not loaded"), textW - uiScaled(12));
            SDL_Rect box {textX, shY, textW, static_cast<int>(lines.size()) * proseH + uiScaled(8)};
            drawUIPanel(box, look.fill, look.border, look.border);
            int ly = box.y + uiScaled(4);
            for (const auto& line : lines) {
              drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {textX + uiScaled(6), ly, textW - uiScaled(12), proseH}, line, look.ink);
              ly += proseH;
            }
            shY += box.h + uiScaled(8);
          }
          // The three buttons.
          shY += inspDrawQuickRow(ix, shY, "shader", QuickAction::NumericParamDec, "LOAD .FS", QuickAction::NumericParamInc,
            QuickAction::IsfLoad, true, false, "Pick an ISF shader file (.fs) for this cue");
          shY += kInspectorRowStep;
          shY += inspDrawQuickRow(ix, shY, "folder", QuickAction::NumericParamDec, "SHADER FOLDER", QuickAction::NumericParamInc,
            QuickAction::IsfFolder, true, false, "Open the folder where your own shaders live; they appear in SOURCE");
          shY += kInspectorRowStep;
          shY += inspDrawQuickRow(ix, shY, "edit", QuickAction::NumericParamDec, "EDIT", QuickAction::NumericParamInc,
            QuickAction::IsfEdit, true, false, "Open this file in your editor; save it and the picture follows");
          shY += kInspectorRowStep;
          if (shader && shader->ok()) {
            for (std::size_t i = 0; i < shader->inputs.size(); ++i) {
              const auto& in = shader->inputs[i];
              const int idx = static_cast<int>(i);
              const IsfSetting* set = deckboy::isf::findSetting(*selectedCue, in.name);
              const std::string text = isfValueText(in, set);
              switch (in.type) {
                case deckboy::isf::InputType::Float: {
                  const deckboy::effects::ParamLfo none;
                  const deckboy::effects::ParamLfo& lfo = set ? set->lfo : none;
                  shY += inspDrawQuickRow(ix, shY, deckboy::params::paramRowForCue(*selectedCue, static_cast<NumericParam>(isfParamId(idx, 0))).key, QuickAction::NumericParamDec, text, QuickAction::NumericParamInc,
                    QuickAction::ToggleLoop, false, false, deckboy::params::paramRowForCue(*selectedCue, static_cast<NumericParam>(isfParamId(idx, 0))).tip, true,
                    QuickAction::EditNumericParam, isfParamId(idx, 0), QuickAction::EffectLfoToggle, lfo.on,
                    kIsfLfoPackBase + idx, "~", "Put this control on an oscillator");
                  shY += kInspectorRowStep;
                  if (lfo.on) shY = inspDrawLfoRowFor(ix, shY, lfo, kIsfLfoPackBase + idx);
                  break;
                }
                case deckboy::isf::InputType::Point2D:
                  for (int c = 0; c < 2; ++c) {
                    char one[32];
                    std::snprintf(one, sizeof(one), "%.3g", static_cast<double>(set ? set->v[c] : in.def[c]));
                    shY += inspDrawQuickRow(ix, shY, deckboy::params::paramRowForCue(*selectedCue, static_cast<NumericParam>(isfParamId(idx, c))).key, QuickAction::NumericParamDec, one,
                      QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false, deckboy::params::paramRowForCue(*selectedCue, static_cast<NumericParam>(isfParamId(idx, c))).tip,
                      true, QuickAction::EditNumericParam, isfParamId(idx, c));
                    shY += kInspectorRowStep;
                  }
                  break;
                case deckboy::isf::InputType::Long:
                  shY += inspDrawQuickRow(ix, shY, in.label, QuickAction::IsfChoicePrev, text, QuickAction::IsfChoiceNext,
                    QuickAction::ToggleLoop, false, false, "Step through the choices", true, QuickAction::IsfChoiceNext,
                    idx);
                  shY += kInspectorRowStep;
                  break;
                case deckboy::isf::InputType::Color: {
                  shY += inspDrawQuickRow(ix, shY, in.label, QuickAction::NumericParamDec, text, QuickAction::NumericParamInc,
                    QuickAction::IsfColour, true, false, "Pick the colour");
                  if (quickButtons_.size() >= 2) {
                    quickButtons_[quickButtons_.size() - 1].param = idx;
                    quickButtons_[quickButtons_.size() - 2].param = idx;
                    const SDL_Rect pill = quickButtons_[quickButtons_.size() - 2].rect;
                    const SDL_Rect chip {pill.x + pill.w - pill.h, pill.y, pill.h, pill.h};
                    const float* v = set ? set->v : in.def;
                    drawUIPanel(chip, SDL_Color {static_cast<Uint8>(std::lround(v[0] * 255.0f)),
                                                 static_cast<Uint8>(std::lround(v[1] * 255.0f)),
                                                 static_cast<Uint8>(std::lround(v[2] * 255.0f)), 255},
                                pal.deep, pal.mid);
                  }
                  shY += kInspectorRowStep;
                  break;
                }
                default: {
                  const bool on = (set ? set->v[0] : in.def[0]) >= 0.5f;
                  shY += inspDrawQuickRow(ix, shY, in.label, QuickAction::NumericParamDec, text, QuickAction::NumericParamInc,
                    QuickAction::IsfToggle, true, on, "Switch it on or off");
                  if (quickButtons_.size() >= 2) {
                    quickButtons_[quickButtons_.size() - 1].param = idx;
                    quickButtons_[quickButtons_.size() - 2].param = idx;
                  }
                  shY += kInspectorRowStep;
                  break;
                }
              }
            }
          }
        }
        finishInspectorSection(shSection, shY);
        ry = shY + kInspectorSectionGap;
      }
      // FIRESIDE: how hard it burns. Only on a fireside cue -- these controls
      // mean nothing on a colour-bars pattern and drawing them there would be
      // two more things that cannot do anything. FIRST, like Swirl's and Code's:
      // a generator's own controls are what define it, so they lead.
      if (selectedCue && selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "fireside") {
        int fiY = ry;
        auto fiSection = beginInspectorSection(fiY, "FIRESIDE", cueSectionFiresideOpen_,
                                               QuickAction::CueSectionFiresideToggle,
                                               "Collapse/expand the hearth's controls");
        fiY = fiSection.bodyStartY;
        if (cueSectionFiresideOpen_) {
          char amt[16];
          std::snprintf(amt, sizeof(amt), "%.1fx", selectedCue->firesideIntensity);
          drawQuickRow(fiY, deckboy::params::paramRowForCue(*selectedCue, NumericParam::FireIntensity).key, QuickAction::FireIntensityDec, std::string(amt), QuickAction::FireIntensityInc, QuickAction::ToggleLoop, false, false, deckboy::params::paramRowForCue(*selectedCue, NumericParam::FireIntensity).tip);
          fiY += kInspectorRowStep;
          drawQuickRow(fiY, deckboy::params::paramRowForCue(*selectedCue, NumericParam::FireSparks).key, QuickAction::FireSparksDec, std::to_string(selectedCue->firesideSparks), QuickAction::FireSparksInc, QuickAction::ToggleLoop, false, false, deckboy::params::paramRowForCue(*selectedCue, NumericParam::FireSparks).tip);
          fiY += kInspectorRowStep;
          fiY = drawChoiceRow(fiY, "window",
                              firesideViewLabel(selectedCue->firesideView),
                              QuickAction::FireViewCycle,
                              "What is through the window on the hearth wall: a "
                              "garden, rain, snow or the sea. A room with weather "
                              "outside reads as somewhere rather than as a wall");
        }
        finishInspectorSection(fiSection, fiY);
        ry = fiY + kInspectorSectionGap;
      }

      // PORTAL: the swarm's controls. Only on a portal, for the reason FIRESIDE
      // gives above.
      if (selectedCue && selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "portal") {
        int poY = ry;
        auto poSection = beginInspectorSection(poY, "PORTAL", cueSectionPortalOpen_,
                                               QuickAction::CueSectionPortalToggle,
                                               "Collapse/expand the portal's controls");
        poY = poSection.bodyStartY;
        if (cueSectionPortalOpen_) {
          auto pct = [](double v) {
            return std::to_string(static_cast<int>(std::lround(v * 100.0))) + "%";
          };
          const auto rows = deckboy::params::paramRowsForCue(*selectedCue);
          for (const auto& row : rows) {
            double value = 0.0;
            readNumericParam(*selectedCue, row.id, value);
            char speedText[16];
            std::snprintf(speedText, sizeof(speedText), "%.1fx", value);
            const auto text = row.id == NumericParam::PortalBlobs ? std::to_string(selectedCue->portal.blobs)
                            : row.id == NumericParam::PortalSpeed ? std::string(speedText) : pct(value);
            poY += inspDrawQuickRow(ix, poY, row.key, QuickAction::NumericParamDec, text,
                             QuickAction::NumericParamInc, QuickAction::ToggleLoop,
                             false, false, row.tip, true, QuickAction::EditNumericParam,
                             static_cast<int>(row.id));
            poY += kInspectorRowStep;
          }
          poY = drawInspectorMessageRow(poY, "transparent outside the blobs: put it on a layer",
                                        pal.tile, pal.fgSoft);
        }
        finishInspectorSection(poSection, poY);
        ry = poY + kInspectorSectionGap;
      }

      // DRAW: the brush, the frames and the saves, on a Draw cue
      // (app_draw.ipp).
      if (selectedCue && selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "draw") {
        int drY = ry;
        auto drSection = beginInspectorSection(drY, "DRAW", cueSectionDrawOpen_, QuickAction::CueSectionDrawToggle,
                                               "Collapse/expand the drawing: tools, colours, frames and saves");
        drY = drSection.bodyStartY;
        if (cueSectionDrawOpen_) drY = drawDrawRows(ix, drY);
        finishInspectorSection(drSection, drY);
        ry = drY + kInspectorSectionGap;
      }

      // A SURF (core/surf.hpp): its numbers, NEW BEACH and CLEAR, and THROW IN --
      // the beach things, and this playlist's pictures, videos and words.
      // Buttons run the SURF verb, as Companion would (RunExtraDeskCommand).
      if (selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "surf") {
        // Shares the Moire section's open flag: a cue is only ever one of them.
        auto suSection = beginInspectorSection(ry, "SURF", cueSectionMoireOpen_,
          QuickAction::CueSectionMoireToggle, "Collapse/expand the surf's controls");
        int suY = suSection.bodyStartY;
        if (cueSectionMoireOpen_) {
          const deckboy::surf::Settings& su = selectedCue->surf;
          for (const auto& row : deckboy::params::paramRowsForCue(*selectedCue)) {
            double value = 0.0;
            readNumericParam(*selectedCue, row.id, value);
            char text[24];
            if (row.id == NumericParam::SurfSky)
              std::snprintf(text, sizeof(text), "%s", su.sky == 1 ? "sunset" : su.sky == 2 ? "night" : "day");
            else if (row.id == NumericParam::SurfThrowEvery)
              std::snprintf(text, sizeof(text), value <= 0.0 ? "off" : "%.0f s", value);
            else std::snprintf(text, sizeof(text), "%.0f%%", value);
            suY += inspDrawQuickRow(ix, suY, row.key, QuickAction::NumericParamDec, text,
              QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
              row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id));
            suY += kInspectorRowStep;
          }
          extraDeskCommands_.clear();
          // Lined up with the rows above: their label's left edge to their ~'s right edge.
          const int x0 = ix.ctrl.x + ix.inset;
          const int width = ix.ctrlW - ix.inset * 2;
          const int rowH = std::max(uiScaled(28), textLineHeight(fontSmall_) + uiScaled(8));
          const int gap = uiScaled(4);
          // A row of buttons, each running one SURF command.
          // lit: the one shown as chosen (a choice row), -1 for none.
          auto buttons = [&](const std::vector<std::pair<std::string, std::string>>& row, const std::string& tip, int lit = -1) {
            const int n = static_cast<int>(row.size());
            const int w = (width - gap * (n - 1)) / std::max(1, n);
            for (int k = 0; k < n; ++k) {
              SDL_Rect btn {x0 + k * (w + gap), suY, w, rowH};
              drawUIPanel(btn, paletteToggleFill(k == lit), pal.deep, pal.mid);
              drawCenteredTextSafe(controlRenderer_, fontSmall_, btn, row[static_cast<std::size_t>(k)].first,
                                   paletteToggleInk(k == lit));
              QuickButton qb {btn, QuickAction::RunExtraDeskCommand, tip};
              qb.param = static_cast<int>(extraDeskCommands_.size());
              quickButtons_.push_back(qb);
              extraDeskCommands_.push_back(row[static_cast<std::size_t>(k)].second);
            }
            suY += rowH + gap;
          };
          buttons({{"NEW BEACH", "SURF BEACH"}, {"CLEAR", "SURF CLEAR"}},
                  "NEW BEACH: another beach, land and sky. CLEAR: everything out of the water");
          buttons({{"MUSIC OFF", "SURF MUSIC OFF"}, {"MUSIC ON", "SURF MUSIC ON"}},
                  "The surf's own song. ON: it follows the sky, and the night has its own take", su.music ? 1 : 0);
          const SDL_Rect head {x0, suY, width, textLineHeight(fontSmall_)};
          drawTextSafe(controlRenderer_, fontSmall_, head,
                       surfOnAirCount() ? "THROW IN" : "THROW IN (once it is on air)", pal.fgSoft);
          suY += textLineHeight(fontSmall_) + gap;
          const std::string thingTip = "Throw this in. Or drag a cue from the playlist onto the monitor";
          static const char* const kThingRows[2][5] = {{"duck", "ball", "chicken", "toaster", "melon"},
                                                       {"cone", "bottle", "board", "critter", "surprise"}};
          for (const auto& thingRow : kThingRows) {
            std::vector<std::pair<std::string, std::string>> row;
            for (const char* name : thingRow) row.emplace_back(name, std::string("SURF DROP ") + name);
            buttons(row, thingTip);
          }
          // This playlist's cues that can go in, two to a row, up to eight.
          std::vector<std::pair<std::string, std::string>> cueRow;
          int shown = 0;
          const Deck& here = focusedDeck();
          for (int i = 0; i < static_cast<int>(here.cues.size()) && shown < 8; ++i) {
            const Cue& c = here.cues[static_cast<std::size_t>(i)];
            if (!surfCanThrow(c)) continue;
            // A text cue by its words (what will float), anything else by its name.
            std::string what = c.kind == CueKind::Text ? c.textBody.substr(0, c.textBody.find('\n')) : c.name;
            if (trim(what).empty()) what = c.name;
            cueRow.emplace_back(std::to_string(i + 1) + " " + what, "SURF DROP " + std::to_string(i + 1));
            ++shown;
            if (cueRow.size() == 2) { buttons(cueRow, "Throw this cue in: a picture, a video's first frame, or its words"); cueRow.clear(); }
          }
          if (!cueRow.empty()) buttons(cueRow, "Throw this cue in: a picture, a video's first frame, or its words");
        }
        finishInspectorSection(suSection, suY);
        ry = suY + kInspectorSectionGap;
      }

      // A PRIVATE EXTRA'S OWN CONTROLS (core/private_extras.hpp): its buttons,
      // grouped as it groups them, each running one of its commands.
      if (selectedCue && selectedCue->kind == CueKind::Pattern) {
        const auto* extra = deckboy::extras::findGenerator(
          stripPatternMotionSuffix(normalizePatternTypeId(selectedCue->path)));
        if (extra && generatorAvailable(*extra) && extra->desk) {
          const std::string title = toUpper(extra->name.substr(0, extra->name.find(" (")));
          int exY = ry;
          auto exSection = beginInspectorSection(exY, title, cueSectionExtraOpen_,
                                                 QuickAction::CueSectionExtraToggle,
                                                 "Collapse/expand " + extra->name + "'s controls");
          exY = exSection.bodyStartY;
          if (cueSectionExtraOpen_) {
            extraDeskCommands_.clear();
            const auto controls = extra->desk();
            const int x0 = ctrl.x + kInspectorInset;
            const int width = kCtrlW - kInspectorInset * 2;
            const int rowH = std::max(uiScaled(28), textLineHeight(fontSmall_) + uiScaled(8));
            const int gap = uiScaled(4);
            std::string section;
            for (std::size_t i = 0; i < controls.size();) {
              const auto& first = controls[i];
              if (first.section != section) {
                section = first.section;
                drawTextSafe(controlRenderer_, fontSmall_,
                             SDL_Rect {x0, exY, width, textLineHeight(fontSmall_)}, section, pal.fgSoft);
                exY += textLineHeight(fontSmall_) + gap;
              }
              std::size_t end = i;
              while (end < controls.size() && controls[end].section == first.section &&
                     controls[end].row == first.row) ++end;
              const int n = static_cast<int>(end - i);
              const int w = (width - gap * (n - 1)) / std::max(1, n);
              for (int k = 0; k < n; ++k) {
                const auto& dc = controls[i + static_cast<std::size_t>(k)];
                SDL_Rect btn {x0 + k * (w + gap), exY, w, rowH};
                if (dc.command.empty()) {
                  drawCenteredTextSafe(controlRenderer_, fontSmall_, btn, dc.label, pal.fg);
                } else {
                  drawUIPanel(btn, paletteToggleFill(dc.lit), pal.deep, pal.mid);
                  drawCenteredTextSafe(controlRenderer_, fontSmall_, btn, dc.label, paletteToggleInk(dc.lit));
                  QuickButton qb {btn, QuickAction::RunExtraDeskCommand, dc.command};
                  qb.param = static_cast<int>(extraDeskCommands_.size());
                  quickButtons_.push_back(qb);
                  extraDeskCommands_.push_back(dc.command);
                }
              }
              exY += rowH + gap;
              i = end;
            }
          }
          finishInspectorSection(exSection, exY);
          ry = exY + kInspectorSectionGap;
        }
      }

      auto playbackSection = beginInspectorSection(ry, "PLAYBACK", cueSectionPlaybackOpen_,
                                                   QuickAction::CueSectionPlaybackToggle,
                                                   "Still, pattern, browser, and source playback settings");
      int playbackY = playbackSection.bodyStartY;
      if (cueSectionPlaybackOpen_) {
        // A logo or a still over another playlist: a colour behind its
        // see-through parts, to key out downstream (board H856G24w).
        if (selectedCue->kind == CueKind::Image) {
          playbackY = inspDrawBackdropRow(ix, playbackY, cueBackdropShown(*selectedCue));
        }
        if (selectedCue->kind == CueKind::Pattern &&
            !patternTypeIsGenerator(selectedCue->path)) {
          // TEST SIGNALS ONLY. A generator's controls are its own section
          // above; offering it the list of test cards would turn a Portal
          // into colour bars, and a motion switch on something that always
          // moves would be a control that does nothing.
          std::string typeId = normalizePatternTypeId(selectedCue->path);
          bool motionEnabled = endsWith(typeId, "-motion");
          const bool hasMotion = motionEnabled || isKnownPatternType(typeId + "-motion");
          std::string label = patternLabelForType(typeId);
          // SCALED, and laid out like every other row in this panel. These
          // were raw pixels -- a 92px label column and a 104px offset tuned at
          // 100% -- so at a 1.5x desktop the word "pattern" was wider than the
          // column holding it and spilled out to the left of the panel.
          const int patRowH = std::max(uiScaled(30),
                                       textLineHeight(fontSmall_) + uiScaled(8));
          // Wide enough for this language's word for "pattern", up to 2/5 of the row.
          const int patLabelW = std::min(
              (kCtrlW - kInspectorInset * 2) * 2 / 5,
              std::max(measuredTextWidth(fontSmall_, "transition"),
                       measuredTextWidth(fontSmall_, "pattern")) + uiScaled(10));
          SDL_Rect patternTypeLabel {ctrl.x + kInspectorInset, playbackY,
                                     patLabelW, patRowH};
          SDL_Rect patternTypeBtn {patternTypeLabel.x + patLabelW + uiScaled(8), playbackY,
                                   std::max(uiScaled(60),
                                            kCtrlW - kInspectorInset * 2 - patLabelW - uiScaled(8)),
                                   patRowH};
          drawTextSafe(controlRenderer_, fontSmall_, patternTypeLabel, "pattern", pal.deep);
          drawUIPanel(patternTypeBtn, pal.light, pal.deep, pal.mid);
          drawTextSafe(controlRenderer_, fontSmall_,
                       SDL_Rect {patternTypeBtn.x + uiScaled(6), patternTypeBtn.y,
                                 patternTypeBtn.w - uiScaled(18), patternTypeBtn.h},
                       label, pal.deep);
          drawCenteredTextSafe(controlRenderer_, fontSmall_,
                               SDL_Rect {patternTypeBtn.x + patternTypeBtn.w - uiScaled(14),
                                         patternTypeBtn.y, uiScaled(14), patternTypeBtn.h},
                               "v", pal.deep);
          cuePatternTypeDropdownRect_ = patternTypeBtn;
          playbackY += kRowStep;

          // Only on the cards that have a moving version.
          if (hasMotion) {
            drawQuickRow(playbackY, "motion", QuickAction::TogglePatternMotion,
                         motionEnabled ? "on" : "off", QuickAction::TogglePatternMotion,
                         QuickAction::TogglePatternMotion, true, motionEnabled,
                         "Pattern motion toggle");
            playbackY += kRowStep;
          }

          // The tile size, on the one pattern that is drawn to it. A wall of
          // 168px panels mapped as 128 puts every label in the wrong place,
          // so this is not a preference -- it is the pattern's subject.
          if (stripPatternMotionSuffix(typeId) == "panel-map") {
            playbackY += inspDrawQuickRow(ix, playbackY, deckboy::params::paramRowForCue(*selectedCue, NumericParam::LedPanelWidth).key, QuickAction::NumericParamDec, std::to_string(selectedCue->ledPanelWidth), QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false, deckboy::params::paramRowForCue(*selectedCue, NumericParam::LedPanelWidth).tip, true, QuickAction::EditNumericParam, static_cast<int>(NumericParam::LedPanelWidth));
            playbackY += kRowStep;
            playbackY += inspDrawQuickRow(ix, playbackY, deckboy::params::paramRowForCue(*selectedCue, NumericParam::LedPanelHeight).key, QuickAction::NumericParamDec, std::to_string(selectedCue->ledPanelHeight), QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false, deckboy::params::paramRowForCue(*selectedCue, NumericParam::LedPanelHeight).tip, true, QuickAction::EditNumericParam, static_cast<int>(NumericParam::LedPanelHeight));
            playbackY += kRowStep;
          }
        }

        std::string durVal = selectedCue->stillDurationSeconds > 0.0
          ? formatSeconds(selectedCue->stillDurationSeconds) : "hold";
        drawQuickRow(playbackY, "duration", QuickAction::DurDec, durVal, QuickAction::DurInc,
                     QuickAction::ToggleLoop, false, false, "Auto-advance duration — 0 = hold until taken");
        playbackY += kRowStep;

        bool hasCueTrans = selectedCue->cueTransitionSeconds >= 0.0;
        std::string tranVal = hasCueTrans ? formatSeconds(selectedCue->cueTransitionSeconds) : "deck";
        drawQuickRow(playbackY, "transition", QuickAction::TransDec, tranVal, QuickAction::TransInc,
                     QuickAction::ToggleLoop, false, false, "Per-cue transition duration override");
        playbackY += kRowStep;
        // Transition style (own row)
        {
          const std::string curStyle = selectedCue->cueTransitionStyle.empty()
            ? focusedDeck().transitionStyle : selectedCue->cueTransitionStyle;
          inspDrawTransitionStyleRow(ctrl.x + kInspectorInset, kCtrlW - kInspectorInset * 2, playbackY,
                                     kInspectorRowH, curStyle, hasCueTrans);
        }
        playbackY += kRowStep;

        drawQuickRow(playbackY, "fade in", QuickAction::FadeInDec, formatSeconds(selectedCue->fadeInSeconds),
                     QuickAction::FadeInInc, QuickAction::ToggleLoop, false, false, "Fade-in duration for this cue");
        playbackY += kRowStep;
        drawQuickRow(playbackY, "fade out", QuickAction::FadeOutDec, formatSeconds(selectedCue->fadeOutSeconds),
                     QuickAction::FadeOutInc, QuickAction::ToggleLoop, false, false, "Fade-out duration before next cue");
        playbackY += kRowStep;

        // Two questions, two rows -- they were half-width pills each carrying
        // its own question ("loop: off"), so the eye had to read the whole
        // pill to learn what it was about and read it again for the answer.
        {
          int togY = playbackY;
          togY += inspDrawQuickRow(ix, togY, "loop", QuickAction::ToggleLoop,
                           cueLoopsAtEnd(*selectedCue) ? "on" : "off", QuickAction::ToggleLoop,
                           QuickAction::ToggleLoop, true, cueLoopsAtEnd(*selectedCue),
                           "L - loop this cue continuously");
          togY += ix.rowStep;
          togY += inspDrawQuickRow(ix, togY, "hold", QuickAction::ToggleHold,
                           cueHoldsAtEnd(*selectedCue) ? "on" : "off",
                           QuickAction::ToggleHold, QuickAction::ToggleHold, true,
                           cueHoldsAtEnd(*selectedCue),
                           "E - freeze on last frame instead of stopping");
        }
        // Two rows now, not one: loop and hold each take their own.
        playbackY += kRowStep * 2;

        inspDrawValueRow(ix, playbackY, "end action", cueEndActionLabel(selectedCue->endAction),
                         QuickAction::CycleEndAction,
                         "X — cycle end action");
        playbackY += kRowStep;

        std::string loopStr = selectedCue->loopCount == 0 ? "inf" : std::to_string(selectedCue->loopCount) + "x";
        drawQuickRow(playbackY, "repeats", QuickAction::LoopCountDec, loopStr, QuickAction::LoopCountInc,
                     QuickAction::ToggleLoop, false, false, "Fixed repeat count — 0 = loop forever");
        playbackY += kRowStep;
      }
      finishInspectorSection(playbackSection, playbackY);

      int metadataStartY = cueSectionPlaybackOpen_ ? (playbackY + kInspectorSectionGap)
                                                   : (playbackSection.bodyStartY + kInspectorSectionGap);
      auto metadataSection = beginInspectorSection(metadataStartY, "METADATA", cueSectionMetadataOpen_,
                                                   QuickAction::CueSectionMetadataToggle,
                                                   "Cue metadata and source configuration");
      int metadataY = metadataSection.bodyStartY;
      if (cueSectionMetadataOpen_) {
        if (selectedCue->kind == CueKind::Browser) {
          std::string browserState = browserCueStatusLabel(project_.focusedDeckIndex);
          bool browserWarn = browserState.rfind("failed:", 0) == 0;
          metadataY = drawInspectorStatusRow(metadataY, "state", browserState, browserWarn);
        }

        if (isSourceCueKind(selectedCue->kind)) {
          std::string sourceRef = sourceCueRefFromCue(*selectedCue);
          if (sourceRef.empty()) {
            sourceRef = defaultSourceRefForKind(selectedCue->kind);
          }
          // WindowSource: show a dropdown to pick from available windows
          if (selectedCue->kind == CueKind::WindowSource) {
            SDL_Rect sourceLabelRect {ctrl.x + 10, metadataY, 78, kInspectorRowH};
            SDL_Rect sourceBtn {sourceLabelRect.x + sourceLabelRect.w + 8, metadataY,
                                kCtrlW - 20 - sourceLabelRect.w - 8, kInspectorRowH};
            drawTextSafe(controlRenderer_, fontBase_, sourceLabelRect, "source", pal.inkSoft);
            drawUIPanel(sourceBtn, pal.light, pal.deep, pal.mid);
            drawTextSafe(controlRenderer_, fontBase_,
                         SDL_Rect {sourceBtn.x + 6, sourceBtn.y, sourceBtn.w - 18, sourceBtn.h},
                         ellipsizeToPixelWidth(fontBase_,
                           sourceCueRefFriendlyLabel(selectedCue->kind, sourceRef), sourceBtn.w - 18),
                         pal.deep);
            drawCenteredTextSafe(controlRenderer_, fontSmall_,
                                 SDL_Rect {sourceBtn.x + sourceBtn.w - 14, sourceBtn.y, 14, sourceBtn.h},
                                 "v", pal.deep);
            cueWindowSourceDropdownRect_ = sourceBtn;
            metadataY += kInspectorRowStep;
          } else {
            metadataY = drawInspectorEditableRow(metadataY, "source",
                                                 sourceCueRefFriendlyLabel(selectedCue->kind, sourceRef),
                                                 QuickAction::EditSourceRef,
                                                 "Set capture source from the cue menu");
          }
        }

        if (selectedCue->kind == CueKind::Browser) {
          metadataY = drawInspectorEditableRow(metadataY, "url",
                                               selectedCue->path.empty() ? "(unset)" : selectedCue->path,
                                               QuickAction::EditBrowserUrl,
                                               "Set browser URL/path");
          {
            SDL_Rect rfBtn {ctrl.x + 10, metadataY, kCtrlW - 20, 30};
            SDL_Color rfFill = paletteToggleFill(selectedCue->refreshOnTake);
            SDL_Color rfInk  = paletteToggleInk(selectedCue->refreshOnTake);
            drawUIPanel(rfBtn, rfFill, pal.deep, pal.mid);
            drawCenteredTextSafe(controlRenderer_, fontSmall_, rfBtn,
                                 std::string("refresh on take: ") + (selectedCue->refreshOnTake ? "on" : "off"),
                                 rfInk);
            quickButtons_.push_back({rfBtn, QuickAction::ToggleRefreshOnTake,
                                     "Reload page each time the browser cue is taken"});
            metadataY += kInspectorRowStep;
          }
          // ---- THE HAND ----------------------------------------------------
          //
          // Mitti's idea, and the right one: rather than try to synthesise
          // input, hand the operator the REAL browser window. Cookie walls,
          // consent dialogs and -- the one nothing else solves -- logging in,
          // which needs a keyboard, a password manager and sometimes a phone.
          //
          // Only offered while the cue is actually live, because there is no
          // page to hand over until there is one.
          if (deckHasLiveBrowserCue(project_.focusedDeckIndex)) {
            const bool showing = liveBrowserIsInteractive();
            // THE LABEL HAS TO MATCH WHAT THE PLATFORM ACTUALLY DOES.
            //
            // Windows and macOS show the real browser window. Linux has no
            // window to show -- the page lives on a private Xvfb nobody is
            // looking at -- so hands-on mode routes the KEYBOARD there instead.
            // Calling that "open browser window" would be a promise the Linux
            // build cannot keep.
#if defined(__linux__)
            const char* onLabel  = "hands-on: keys go to the page";
            const char* offLabel = "take control (click, type, log in)";
            const char* onTip    = "Typing goes to the page instead of the desk";
            const char* offTip   = "Send clicks and keystrokes to the page - dismiss a "
                                   "cookie banner, or sign in. The cue stays on air";
#else
            const char* onLabel  = "hide browser window";
            const char* offLabel = "open browser window (click, type, log in)";
            const char* onTip    = "Put the browser back offscreen";
            const char* offTip   = "Show the real browser window - dismiss a cookie "
                                   "banner, or sign in. The cue stays on air";
#endif
            SDL_Rect handBtn {ctrl.x + 10, metadataY, kCtrlW - 20, 30};
            drawUIPanel(handBtn, paletteToggleFill(showing), pal.deep, pal.mid);
            drawCenteredTextSafe(controlRenderer_, fontSmall_, handBtn,
                                 showing ? onLabel : offLabel,
                                 paletteToggleInk(showing));
            quickButtons_.push_back({handBtn, QuickAction::ToggleBrowserInteract,
                                     showing ? onTip : offTip});
            metadataY += kInspectorRowStep;
          }
        }

        // Which card this cue is watching. Chosen from the SOURCE menu when the
        // cue is added, so this reports rather than controls -- but without it a
        // rack with two cards gives no way to tell two DeckLink cues apart.
        if (selectedCue->kind == CueKind::DeckLinkSource) {
          metadataY = drawInspectorStatusRow(metadataY, "device",
                                             deckLinkCueDeviceLabel(*selectedCue), false);
        }

        metadataY = drawCueTechnicalRows(metadataY, *selectedCue);
        metadataY = drawCueTagRow(metadataY, *selectedCue, "K — cycle cue color tag");
        metadataY = drawInspectorEditableRow(metadataY, "notes",
                                             selectedCue->notes.empty() ? "(no notes)" : selectedCue->notes,
                                             QuickAction::EditNotes,
                                             "Click to edit cue notes",
                                             colorFromRgba(selectedCue->notes.empty() ? kScreenInkSoftColor : kScreenDeepColor));
        metadataY = drawInspectorEditableRow(metadataY, "cue id",
                                             cueDisplayToken(*selectedCue, focusedDeck().selectedIndex),
                                             QuickAction::EditCueNumber,
                                             "Set short cue label for search/goto");
      }
      finishInspectorSection(metadataSection, metadataY);

      int sectionY = cueSectionMetadataOpen_ ? (metadataY + kInspectorSectionGap)
                                             : (metadataSection.bodyStartY + kInspectorSectionGap);
      auto geometrySection = beginInspectorSection(sectionY, "GEOMETRY", cueSectionGeometryOpen_,
                                                   QuickAction::CueSectionGeometryToggle,
                                                   "Collapse/expand geometry controls");
      sectionY = geometrySection.bodyStartY;
      if (cueSectionGeometryOpen_) {
        sectionY = drawGeometryRows(sectionY, *selectedCue, true);
        sectionY = drawColorRows(sectionY, *selectedCue);
      }
      finishInspectorSection(geometrySection, sectionY);

      auto keySection = beginInspectorSection(sectionY, "KEY", cueSectionKeyOpen_,
                                              QuickAction::CueSectionKeyToggle,
                                              "Collapse/expand key controls");
      sectionY = keySection.bodyStartY;
      if (cueSectionKeyOpen_) {
        sectionY = drawKeyRows(sectionY, *selectedCue);
      }
      finishInspectorSection(keySection, sectionY);


    } else if (selectedCue && selectedCue->kind == CueKind::Audio) {
      // Audio-only cue settings
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      const int kRowStep = kInspectorRowStep;   // scaled now, so not constexpr
      auto playbackSection = beginInspectorSection(ry, "PLAYBACK", cueSectionPlaybackOpen_,
                                                   QuickAction::CueSectionPlaybackToggle,
                                                   "Audio cue playback settings");
      int playbackY = playbackSection.bodyStartY;
      int volPct = static_cast<int>(std::round((engine ? engine->volume() : 1.0f) * 100.0f));
      if (cueSectionPlaybackOpen_) {
        drawQuickRow(playbackY, "deck fader", QuickAction::VolDec, std::to_string(volPct) + "%", QuickAction::VolInc,
                     QuickAction::ToggleLoop, false, false, "DECK playback level (live, not saved with the cue) - per-cue trim is gain in the AUDIO section");
        playbackY += kRowStep;
        drawQuickRow(playbackY, "fade in", QuickAction::FadeInDec, formatSeconds(selectedCue->fadeInSeconds),
                     QuickAction::FadeInInc, QuickAction::ToggleLoop, false, false, "Fade-in duration");
        playbackY += kRowStep;
        drawQuickRow(playbackY, "fade out", QuickAction::FadeOutDec, formatSeconds(selectedCue->fadeOutSeconds),
                     QuickAction::FadeOutInc, QuickAction::ToggleLoop, false, false, "Fade-out duration");
        playbackY += kRowStep;
        // IN and OUT, which the engine has always honoured for an audio cue and
        // the inspector only ever offered on a video one. loadCue() returns
        // early for Browser, Lower Third and Composite and for nothing else, so
        // an audio cue reaches the same clamp, the same duration_, and the same
        // seek to the in-point as a clip does -- the trim was reachable by
        // editing the show file and by no other means. A music bed that has to
        // start eight bars in is not an unusual ask.
        drawQuickRow(playbackY, "in", QuickAction::InDec, formatSeconds(selectedCue->inPointSeconds),
                     QuickAction::InInc, QuickAction::ToggleLoop, false, false,
                     "In-point: cue starts playback here");
        playbackY += kRowStep;
        {
          double outVal = selectedCue->outPointSeconds > 0.0 ? selectedCue->outPointSeconds
                                                             : selectedCue->duration;
          drawQuickRow(playbackY, "out", QuickAction::OutDec, formatSeconds(outVal),
                       QuickAction::OutInc, QuickAction::ToggleLoop, false, false,
                       "Out-point: cue stops playback here");
        }
        playbackY += kRowStep;
        // Two questions, two rows -- they were half-width pills each carrying
        // its own question ("loop: off"), so the eye had to read the whole
        // pill to learn what it was about and read it again for the answer.
        {
          int togY = playbackY;
          togY += inspDrawQuickRow(ix, togY, "loop", QuickAction::ToggleLoop,
                           cueLoopsAtEnd(*selectedCue) ? "on" : "off", QuickAction::ToggleLoop,
                           QuickAction::ToggleLoop, true, cueLoopsAtEnd(*selectedCue),
                           "L - loop this cue continuously");
          togY += ix.rowStep;
          togY += inspDrawQuickRow(ix, togY, "hold", QuickAction::ToggleHold,
                           cueHoldsAtEnd(*selectedCue) ? "on" : "off",
                           QuickAction::ToggleHold, QuickAction::ToggleHold, true,
                           cueHoldsAtEnd(*selectedCue),
                           "E - freeze on last frame instead of stopping");
        }
        // Two rows now, not one: loop and hold each take their own.
        playbackY += kRowStep * 2;
        {
          inspDrawValueRow(ix, playbackY, "end action", cueEndActionLabel(selectedCue->endAction),
                           QuickAction::CycleEndAction,
                           "X — cycle end action");
        }
        playbackY += kRowStep;
        {
          std::string loopStr = selectedCue->loopCount == 0 ? "inf" : std::to_string(selectedCue->loopCount) + "x";
          drawQuickRow(playbackY, "repeats", QuickAction::LoopCountDec, loopStr, QuickAction::LoopCountInc,
                       QuickAction::ToggleLoop, false, false, "Fixed repeat count — 0 = infinite");
        }
        playbackY += kRowStep;
      }
      finishInspectorSection(playbackSection, playbackY);

      int audioSecStartY = cueSectionPlaybackOpen_ ? (playbackY + kInspectorSectionGap)
                                                   : (playbackSection.bodyStartY + kInspectorSectionGap);
      int audioSecEndY = drawCueAudioSection(audioSecStartY);

      int metadataStartY = audioSecEndY + kInspectorSectionGap;
      auto metadataSection = beginInspectorSection(metadataStartY, "METADATA", cueSectionMetadataOpen_,
                                                   QuickAction::CueSectionMetadataToggle,
                                                   "Audio cue metadata and pause point controls");
      int metadataY = metadataSection.bodyStartY;
      if (cueSectionMetadataOpen_) {
        metadataY = drawCueTechnicalRows(metadataY, *selectedCue);
        metadataY = drawCueTagRow(metadataY, *selectedCue, "K — cycle cue color tag");
        metadataY = drawInspectorEditableRow(metadataY, "notes",
                                             selectedCue->notes.empty() ? "(no notes)" : selectedCue->notes,
                                             QuickAction::EditNotes,
                                             "Click to edit cue notes",
                                             colorFromRgba(selectedCue->notes.empty() ? kScreenInkSoftColor : kScreenDeepColor));
        metadataY = drawInspectorEditableRow(metadataY, "cue id",
                                             cueDisplayToken(*selectedCue, focusedDeck().selectedIndex),
                                             QuickAction::EditCueNumber,
                                             "Set short cue label for search/goto");
        metadataY = drawPausePointsRow(metadataY, static_cast<int>(selectedCue->pausePoints.size()));
      }
      finishInspectorSection(metadataSection, metadataY);

    } else if (selectedCue && selectedCue->kind == CueKind::Pip) {
      // PIP overlay cue (ported from the retired renderCueInspectorPanel —
      // the preset/source actions were still wired in app_quick_action.ipp).
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      auto playbackSection = beginInspectorSection(ry, "PLAYBACK", cueSectionPlaybackOpen_,
                                                   QuickAction::CueSectionPlaybackToggle,
                                                   "Picture-in-picture overlay controls");
      int playbackY = playbackSection.bodyStartY;
      if (cueSectionPlaybackOpen_) {
        auto drawPipPresetButtonsRow = [&](int rowY,
                                           const std::string& label,
                                           const std::vector<std::pair<std::string, QuickAction>>& presets,
                                           const std::string& tip) {
          constexpr int kLabelW = 64;
          constexpr int kGap = 6;
          SDL_Rect labelRect {ctrl.x + 10, rowY, kLabelW, kInspectorRowH};
          drawTextSafe(controlRenderer_, fontSmall_, labelRect, label, pal.inkSoft);
          int buttonsX = labelRect.x + labelRect.w + kGap;
          int buttonsW = std::max(80, (kCtrlW - 20) - kLabelW - kGap);
          int btnW = std::max(38, (buttonsW - kGap * static_cast<int>(presets.size() - 1)) /
                                    std::max(1, static_cast<int>(presets.size())));
          for (size_t presetIndex = 0; presetIndex < presets.size(); ++presetIndex) {
            SDL_Rect btn {
              buttonsX + static_cast<int>(presetIndex) * (btnW + kGap),
              rowY,
              btnW,
              kInspectorRowH
            };
            drawUIPanel(btn, pal.light, pal.deep, pal.mid);
            drawCenteredTextSafe(controlRenderer_, fontSmall_, btn, presets[presetIndex].first, pal.deep);
            quickButtons_.push_back({btn, presets[presetIndex].second, tip});
          }
          return rowY + kInspectorRowStep;
        };

        std::string sourceType = pipSourceTypeTokenFromCue(*selectedCue);
        bool legacyMode = sourceType == "legacy";
        Cue resolvedPipCue;
        bool sourceReady = buildResolvedPipSourceCue(deck, *selectedCue, resolvedPipCue, nullptr);
        playbackY = drawInspectorMessageRow(playbackY, "PIP overlay cue", pal.mid, pal.deep);
        SDL_Rect sourceTypeLabelRect {ctrl.x + 10, playbackY, 72, kInspectorRowH};
        SDL_Rect sourceTypeBtn {sourceTypeLabelRect.x + sourceTypeLabelRect.w + 8, playbackY,
                                kCtrlW - 20 - sourceTypeLabelRect.w - 8, kInspectorRowH};
        drawTextSafe(controlRenderer_, fontSmall_, sourceTypeLabelRect, "type", pal.inkSoft);
        drawUIPanel(sourceTypeBtn, pal.light, pal.deep, pal.mid);
        drawTextSafe(controlRenderer_, fontSmall_,
                     SDL_Rect {sourceTypeBtn.x + 6, sourceTypeBtn.y, sourceTypeBtn.w - 18, sourceTypeBtn.h},
                     ellipsizeToPixelWidth(fontSmall_, pipSourceTypeLabel(sourceType), sourceTypeBtn.w - 18),
                     pal.deep);
        drawCenteredTextSafe(controlRenderer_, fontSmall_,
                             SDL_Rect {sourceTypeBtn.x + sourceTypeBtn.w - 14, sourceTypeBtn.y, 14, sourceTypeBtn.h},
                             "v", pal.deep);
        cueSourceTypeDropdownRect_ = sourceTypeBtn;
        playbackY += kInspectorRowStep;
        std::string sourceLabel = legacyMode
          ? "target"
          : (sourceType == "browser" ? "url"
             : (pipSourceTypeUsesSourceRef(sourceType) ? "source" : "media"));
        QuickAction sourceAction = legacyMode ? QuickAction::EditPipTarget : QuickAction::EditPipSourcePath;
        playbackY = drawInspectorEditableRow(
          playbackY,
          sourceLabel,
          pipSourceDisplayLabel(*selectedCue),
          sourceAction,
          legacyMode
            ? "Choose the legacy cue token to show inside the PIP window"
            : "Set the self-contained PIP source for this overlay",
          sourceReady ? pal.deep : SDL_Color {140, 40, 20, 255});
        playbackY = drawInspectorStatusRow(playbackY, "state",
                                           sourceReady ? "ready" : "source missing",
                                           !sourceReady);
        if (legacyMode) {
          playbackY = drawInspectorMessageRow(playbackY, "Legacy target mode — switch type to convert",
                                              pal.light, pal.dark);
        }
        playbackY = drawPipPresetButtonsRow(playbackY, "corner",
                                            {
                                              {"TL", QuickAction::PipPresetCornerTL},
                                              {"TR", QuickAction::PipPresetCornerTR},
                                              {"BL", QuickAction::PipPresetCornerBL},
                                              {"BR", QuickAction::PipPresetCornerBR},
                                            },
                                            "Snap the PIP window to a corner");
        playbackY = drawPipPresetButtonsRow(playbackY, "size",
                                            {
                                              {"SM", QuickAction::PipPresetSmall},
                                              {"BIG", QuickAction::PipPresetBig},
                                              {"70/30", QuickAction::PipPreset7030},
                                            },
                                            "Apply a common PIP size preset");
        playbackY = drawInspectorMessageRow(playbackY, "Use GEOMETRY for exact placement",
                                            pal.light, pal.dark);
        playbackY = drawInspectorActionRow(playbackY, "CLEAR OVERLAY  [Backspace]",
                                           QuickAction::ClearOverlay,
                                           "Clear the live PIP overlay now");
      }
      finishInspectorSection(playbackSection, playbackY);

      int geometryStartY = cueSectionPlaybackOpen_ ? (playbackY + kInspectorSectionGap)
                                                   : (playbackSection.bodyStartY + kInspectorSectionGap);
      auto geometrySection = beginInspectorSection(geometryStartY, "GEOMETRY", cueSectionGeometryOpen_,
                                                   QuickAction::CueSectionGeometryToggle,
                                                   "PIP size, placement, and color controls");
      int geometryY = geometrySection.bodyStartY;
      if (cueSectionGeometryOpen_) {
        geometryY = drawGeometryRows(geometryY, *selectedCue, true);
        geometryY = drawColorRows(geometryY, *selectedCue);
      }
      finishInspectorSection(geometrySection, geometryY);

      auto keySection = beginInspectorSection(geometryY + kInspectorSectionGap, "KEY", cueSectionKeyOpen_,
                                              QuickAction::CueSectionKeyToggle,
                                              "PIP chroma key controls");
      int keyY = keySection.bodyStartY;
      if (cueSectionKeyOpen_) {
        keyY = drawKeyRows(keyY, *selectedCue);
      }
      finishInspectorSection(keySection, keyY);

      int metadataStartY = keyY + kInspectorSectionGap;
      auto metadataSection = beginInspectorSection(metadataStartY, "METADATA", cueSectionMetadataOpen_,
                                                   QuickAction::CueSectionMetadataToggle,
                                                   "Cue notes and tags");
      int metadataY = metadataSection.bodyStartY;
      if (cueSectionMetadataOpen_) {
        metadataY = drawCueTagRow(metadataY, *selectedCue, "K — cycle cue color tag");
        metadataY = drawInspectorEditableRow(metadataY, "notes",
                                             selectedCue->notes.empty() ? "(no notes)" : selectedCue->notes,
                                             QuickAction::EditNotes,
                                             "Click to edit cue notes",
                                             colorFromRgba(selectedCue->notes.empty() ? kScreenInkSoftColor : kScreenDeepColor));
        metadataY = drawInspectorEditableRow(metadataY, "cue id",
                                             cueDisplayToken(*selectedCue, focusedDeck().selectedIndex),
                                             QuickAction::EditCueNumber,
                                             "Set short cue label for search/goto");
      }
      finishInspectorSection(metadataSection, metadataY);

    } else if (selectedCue && (selectedCue->kind == CueKind::SrtStream
                               || selectedCue->kind == CueKind::NdiSource)) {
      // Live input cues (SRT/RTMP/RTSP/UDP streams and NDI receive) previously
      // fell through to "no per-cue settings for this type".
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      const int kRowStep = kInspectorRowStep;   // scaled now, so not constexpr
      bool isNdi = selectedCue->kind == CueKind::NdiSource;
      auto playbackSection = beginInspectorSection(ry, "PLAYBACK", cueSectionPlaybackOpen_,
                                                   QuickAction::CueSectionPlaybackToggle,
                                                   "Live input playback settings");
      int playbackY = playbackSection.bodyStartY;
      if (cueSectionPlaybackOpen_) {
        playbackY = drawInspectorMessageRow(playbackY, isNdi ? "NDI source cue" : "Live stream cue",
                                            pal.mid, pal.deep);
        drawQuickRow(playbackY, "fade in", QuickAction::FadeInDec, formatSeconds(selectedCue->fadeInSeconds),
                     QuickAction::FadeInInc, QuickAction::ToggleLoop, false, false, "Fade-in duration for this cue");
        playbackY += kRowStep;
        drawQuickRow(playbackY, "fade out", QuickAction::FadeOutDec, formatSeconds(selectedCue->fadeOutSeconds),
                     QuickAction::FadeOutInc, QuickAction::ToggleLoop, false, false, "Fade-out duration for this cue");
        playbackY += kRowStep;
        bool hasCueTrans = selectedCue->cueTransitionSeconds >= 0.0;
        std::string tranVal = hasCueTrans ? formatSeconds(selectedCue->cueTransitionSeconds) : "deck";
        drawQuickRow(playbackY, "transition", QuickAction::TransDec, tranVal, QuickAction::TransInc,
                     QuickAction::ToggleLoop, false, false, "Per-cue transition duration override");
        playbackY += kRowStep;
        // Transition style (own row)
        {
          const std::string curStyle = selectedCue->cueTransitionStyle.empty()
            ? focusedDeck().transitionStyle : selectedCue->cueTransitionStyle;
          inspDrawTransitionStyleRow(ctrl.x + kInspectorInset, kCtrlW - kInspectorInset * 2, playbackY,
                                     kInspectorRowH, curStyle, hasCueTrans);
        }
        playbackY += kRowStep;
        drawQuickRow(playbackY, "audio", QuickAction::ToggleCueAudio,
                     selectedCue->audioEnabled ? "on" : "off",
                     QuickAction::ToggleCueAudio, QuickAction::ToggleCueAudio, true,
                     selectedCue->audioEnabled, "Toggle the live input's audio");
        playbackY += kRowStep;
        if (!isNdi) {
          // What the feed carries: a stream is never probed, so it is said.
          drawQuickRow(playbackY, "HDR input", QuickAction::StreamHdrCycle,
                       liveHdrLabel(selectedCue->liveHdrTransfer), QuickAction::StreamHdrCycle,
                       QuickAction::StreamHdrCycle, true, selectedCue->liveHdrTransfer != 0,
                       "What the stream carries: SDR, PQ (HDR10) or HLG");
          playbackY += kRowStep;
        }
      }
      finishInspectorSection(playbackSection, playbackY);

      int metadataStartY = cueSectionPlaybackOpen_ ? (playbackY + kInspectorSectionGap)
                                                   : (playbackSection.bodyStartY + kInspectorSectionGap);
      auto metadataSection = beginInspectorSection(metadataStartY, "METADATA", cueSectionMetadataOpen_,
                                                   QuickAction::CueSectionMetadataToggle,
                                                   "Live input source and cue metadata");
      int metadataY = metadataSection.bodyStartY;
      if (cueSectionMetadataOpen_) {
        std::string sourceDisplay = selectedCue->path;
        if (isNdi && sourceDisplay.rfind("ndi://", 0) == 0) {
          sourceDisplay = sourceDisplay.substr(6);
        }
        if (sourceDisplay.empty()) {
          sourceDisplay = "(unset)";
        }
        metadataY = drawInspectorEditableRow(metadataY, isNdi ? "source" : "url",
                                             sourceDisplay,
                                             QuickAction::EditBrowserUrl,
                                             isNdi ? "Set the NDI source name to receive"
                                                   : "Set the stream URL (srt://, rtmp://, rtsp://, udp://)");
        metadataY = drawCueTechnicalRows(metadataY, *selectedCue);
        metadataY = drawCueTagRow(metadataY, *selectedCue, "K — cycle cue color tag");
        metadataY = drawInspectorEditableRow(metadataY, "notes",
                                             selectedCue->notes.empty() ? "(no notes)" : selectedCue->notes,
                                             QuickAction::EditNotes,
                                             "Click to edit cue notes",
                                             colorFromRgba(selectedCue->notes.empty() ? kScreenInkSoftColor : kScreenDeepColor));
        metadataY = drawInspectorEditableRow(metadataY, "cue id",
                                             cueDisplayToken(*selectedCue, focusedDeck().selectedIndex),
                                             QuickAction::EditCueNumber,
                                             "Set short cue label for search/goto");
      }
      finishInspectorSection(metadataSection, metadataY);

      // GEOMETRY and KEY, which a stream wants for exactly the reasons a clip
      // does: an incoming feed is composited into the programme like anything
      // else, and framing and keying it are the two things most often needed on
      // one. EFFECTS is drawn after the chain for every kind already.
      //
      // The kinds still without these -- Composite, Lower Third, Timer, Video
      // Synth -- each carry their own layout controls, and two controls for one
      // thing is worse than none. That is a judgement per kind, not an
      // oversight; see AUDIT_ROADMAP.
      int streamGeoY = cueSectionMetadataOpen_ ? (metadataY + kInspectorSectionGap)
                                               : (metadataSection.bodyStartY + kInspectorSectionGap);
      auto streamGeometry = beginInspectorSection(streamGeoY, "GEOMETRY",
                                                  cueSectionGeometryOpen_,
                                                  QuickAction::CueSectionGeometryToggle,
                                                  "Collapse/expand geometry controls");
      streamGeoY = streamGeometry.bodyStartY;
      if (cueSectionGeometryOpen_) {
        streamGeoY = drawGeometryRows(streamGeoY, *selectedCue, true);
        streamGeoY = drawColorRows(streamGeoY, *selectedCue);
      }
      finishInspectorSection(streamGeometry, streamGeoY);

      auto streamKey = beginInspectorSection(streamGeoY, "KEY", cueSectionKeyOpen_,
                                             QuickAction::CueSectionKeyToggle,
                                             "Collapse/expand key controls");
      streamGeoY = streamKey.bodyStartY;
      if (cueSectionKeyOpen_) {
        streamGeoY = drawKeyRows(streamGeoY, *selectedCue);
      }
      finishInspectorSection(streamKey, streamGeoY);

    } else if (selectedCue && selectedCue->kind == CueKind::Timer) {
      // Timer cues get their own branch. They previously fell through to
      // "no per-cue settings for this type", which meant the stage clock was
      // only controllable over the wire.
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      auto timerSection = beginInspectorSection(ry, "TIMER", cueSectionTimerOpen_,
                                                QuickAction::CueSectionTimerToggle,
                                                "Stage timer controls");
      int timerY = timerSection.bodyStartY;
      if (cueSectionTimerOpen_) {
        timerY = inspDrawTimerRows(ix, timerY, *selectedCue);
      }
      finishInspectorSection(timerSection, timerY);

      // Size and position, so a clock on a transparent backdrop can sit in a
      // corner of the programme instead of filling it.
      auto timerGeometry = beginInspectorSection(timerY + kInspectorSectionGap, "GEOMETRY",
                                                 cueSectionGeometryOpen_,
                                                 QuickAction::CueSectionGeometryToggle,
                                                 "Size and position of the clock on the output");
      int timerGeoY = timerGeometry.bodyStartY;
      if (cueSectionGeometryOpen_) {
        timerGeoY = inspDrawGeometryRows(ix, timerGeoY, *selectedCue, true);
      }
      finishInspectorSection(timerGeometry, timerGeoY);

    } else if (selectedCue && selectedCue->kind == CueKind::Tone) {
      // Generated-audio cues need their own branch for the same reason Timer
      // does: this inspector dispatches BY CUE KIND, and anything without a
      // branch falls through to "no per-cue settings for this type". The tone
      // and synth sections were added to the other layout only, so on this one
      // every control was simply absent.
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      if (selectedCue->tone.waveform == ToneWaveform::Fds) {
        auto synthSection = beginInspectorSection(ry, "SYNTH", cueSectionSynthOpen_,
                                                  QuickAction::CueSectionSynthToggle,
                                                  "Chip voice controls");
        int sy = synthSection.bodyStartY;
        if (cueSectionSynthOpen_) {
          sy = inspDrawSynthRows(ix, sy, *selectedCue);
        }
        finishInspectorSection(synthSection, sy);
        ry = sy + kInspectorSectionGap;
      }
      auto toneSection = beginInspectorSection(ry, "TONE", cueSectionToneOpen_,
                                               QuickAction::CueSectionToneToggle,
                                               "Tone generator controls");
      int ty = toneSection.bodyStartY;
      if (cueSectionToneOpen_) {
        ty = inspDrawToneRows(ix, ty, *selectedCue);
      }
      finishInspectorSection(toneSection, ty);

    } else if (selectedCue && selectedCue->kind == CueKind::Mic) {
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      auto micSection = beginInspectorSection(ry, "MIC", cueSectionMicOpen_,
                                              QuickAction::CueSectionMicToggle,
                                              "The live input this cue plays");
      int my = micSection.bodyStartY;
      if (cueSectionMicOpen_) {
        my = inspDrawMicRows(ix, my, *selectedCue);
      }
      finishInspectorSection(micSection, my);

    } else if (selectedCue && selectedCue->kind == CueKind::VideoSynth) {
      int ry = ctrlSettingsY + 22 - cueSettingsScroll_;
      auto vsSection = beginInspectorSection(ry, "VIDEO SYNTH",
                                             cueSectionVideoSynthOpen_,
                                             QuickAction::CueSectionVideoSynthToggle,
                                             "Video synth controls");
      int vy = vsSection.bodyStartY;
      if (cueSectionVideoSynthOpen_) {
        vy = inspDrawVideoSynthRows(ix, vy, *selectedCue);
      }
      finishInspectorSection(vsSection, vy);

    } else if (!selectedCue) {
      // The "SELECTED CUE" summary panel above already renders the
      // NO CUE SELECTED empty state — nothing further to draw here.
    } else if (selectedCue->kind != CueKind::Text && selectedCue->kind != CueKind::Master &&
               selectedCue->kind != CueKind::MidiFile && selectedCue->kind != CueKind::Dmx &&
               selectedCue->kind != CueKind::Fade && selectedCue->kind != CueKind::Midi &&
               selectedCue->kind != CueKind::Network && selectedCue->kind != CueKind::Script &&
               selectedCue->kind != CueKind::Target && selectedCue->kind != CueKind::Timecode &&
               selectedCue->kind != CueKind::Memo && selectedCue->kind != CueKind::Group) {
      // NOT FOR A KIND WITH A SECTION OF ITS OWN FURTHER DOWN. Those are drawn
      // after this chain, so saying "no per-cue settings" was false for every
      // one of them -- and it is drawn at a fixed place, not in the scrolled
      // list, so it sat on top of whichever of their rows scrolled under it.
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect {ctrl.x + 10, ctrlSettingsY + 24, kCtrlW - 20, textLineHeight(fontSmall_)},
                   "no per-cue settings for this type",
                   pal.inkSoft);
    }

    // EFFECTS, for any cue kind at all.
    //
    // OUTSIDE the per-kind chain, for the same reason TEXT MODE is below, and
    // after the same bug twice. It began in the VIDEO branch only; the fix for
    // that COPIED it into the branch that draws stills, patterns and the source
    // kinds, which left the other six picture-producing kinds -- Pip,
    // Composite, Lower Third, the streams, Timer and Video Synth -- carrying an
    // effect stack the engine renders and the inspector would not show. A
    // section that belongs to every kind cannot live in a branch; two copies is
    // the same mistake as one, just harder to notice.
    //
    // Continues from inspectorSectionBottomMax_, wherever the branch finished.
    // GROUP (app_groups.ipp): how it plays its cues, and how many it has.
    if (selectedCue && selectedCue->kind == CueKind::Group) {
      int grY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto grSection = beginInspectorSection(grY, "GROUP", cueSectionGroupOpen_,
                                             QuickAction::CueSectionGroupToggle,
                                             "Collapse/expand how this group plays its cues");
      grY = grSection.bodyStartY;
      if (cueSectionGroupOpen_) {
        const int groupIndex = focusedDeck().selectedIndex;
        drawChoiceRow(grY, "plays", groupModeLabel(selectedCue->groupMode), QuickAction::CueGroupModeCycle,
                      "SEQUENCE: its cues in order. LAYERS: all at once, one over another, cue 1 on top. "
                      "MOSAIC: all at once, side by side. TIMELINE: each at its own start, one over another. "
                      "MULTI-OUT: cue 1 on output 1, cue 2 on output 2");
        grY += kInspectorRowStep;
        if (selectedCue->groupMode == "timeline") grY = drawTimelineEditor(ix, grY, groupIndex);
        if (selectedCue->groupMode == "mosaic") {
          drawChoiceRow(grY, "layout", mosaicLayoutLabel(mosaicLayoutOf(*selectedCue)), QuickAction::CueGroupLayoutCycle,
                        "GRID: rows and columns for any number. 2-UP: two side by side. 70/30: one big, one small. QUAD: four");
          grY += kInspectorRowStep;
        }
        drawInspectorMessageRow(grY, deckboy::core::i18n::format("{1} cues",
                                  {std::to_string(groupChildren(focusedDeck(), groupIndex).size())}));
        grY += kInspectorRowStep;
      }
      finishInspectorSection(grSection, grY);
    }
    // A cue IN a TIMELINE group: when it starts (the group's editor sets it too).
    if (selectedCue && !selectedCue->groupId.empty() && timelineStartTarget() >= 0) {
      int gsY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto gsSection = beginInspectorSection(gsY, "GROUP", cueSectionGroupOpen_,
                                             QuickAction::CueSectionGroupToggle,
                                             "Collapse/expand when this cue starts in its group");
      gsY = gsSection.bodyStartY;
      if (cueSectionGroupOpen_) {
        drawQuickRow(gsY, "starts at", QuickAction::CueGroupStartDec, timelineStartText(selectedCue->groupStartSeconds),
                     QuickAction::CueGroupStartInc, QuickAction::ToggleLoop, false, false,
                     "When this cue starts, in seconds after the group's GO. Click to type it",
                     true, QuickAction::CueGroupStartEdit);
        gsY += kInspectorRowStep;
      }
      finishInspectorSection(gsSection, gsY);
    }
    // OUTPUT, on every cue that puts a picture on air (competitor gap #2):
    // ALL, or one output, where it plays in a lane of its own.
    if (selectedCue && cueCanTargetOneOutput(*selectedCue)) {
      int opY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto opSection = beginInspectorSection(opY, "OUTPUT", cueSectionOutputOpen_,
                                             QuickAction::CueSectionOutputToggle,
                                             "Collapse/expand where this cue plays");
      opY = opSection.bodyStartY;
      if (cueSectionOutputOpen_) {
        drawQuickRow(opY, "output", QuickAction::CueOutputDec, cueOutputLabel(*selectedCue),
                     QuickAction::CueOutputInc, QuickAction::ToggleLoop, false, false,
                     "PLAYLIST'S: every output its playlist feeds. One output: only there; the others keep what they had");
        opY += kInspectorRowStep;
      }
      finishInspectorSection(opSection, opY);
    }
    // MASK, on every cue: what is masked, which mask, and its controls. Drawn
    // after the per-kind chain, like EFFECTS, so no kind goes without it.
    if (selectedCue) {
      int mkY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto mkSection = beginInspectorSection(mkY, "MASK", cueSectionMaskOpen_,
                                             QuickAction::CueSectionMaskToggle,
                                             "Collapse/expand the mask: shapes, pen and its controls");
      mkY = mkSection.bodyStartY;
      if (cueSectionMaskOpen_) {
        mkY = drawMaskRows(ix, mkY);
      }
      finishInspectorSection(mkSection, mkY);
    }
    // STYLE (app_layer_style.ipp): border, shadows, glows, corners, bevel and
    // overlays, on every picture cue.
    if (selectedCue && deckboy::params::cueTakesLayerStyle(*selectedCue)) {
      int stY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto stSection = beginInspectorSection(stY, "STYLE", cueSectionStyleOpen_,
                                             QuickAction::CueSectionStyleToggle,
                                             "Collapse/expand the layer styles: border, shadows, glows, corners, bevel, overlays");
      stY = stSection.bodyStartY;
      if (cueSectionStyleOpen_) {
        stY = drawLayerStyleRows(ix, stY, *selectedCue);
      }
      finishInspectorSection(stSection, stY);
    }
    if (selectedCue && cueSupportsEffectStack(*selectedCue)) {
      // PLUS THE GAP. Every section in the per-kind chain above puts one
      // between itself and the next; these two started flush against whatever
      // came before. With the sections open a body fill hides it, but collapse
      // them and the anchor becomes a header BOTTOM -- so KEY's header and
      // EFFECTS' header met with nothing between them, which is exactly the
      // state an operator collapses their way into to get down here.
      int fxY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      // Recorded in CONTENT space (scroll added back), so it means the same
      // thing whatever the panel is currently scrolled to.
      inspectorEffectsSectionY_ = fxY + cueSettingsScroll_;
      auto fxSection = beginInspectorSection(fxY, "EFFECTS", cueSectionEffectsOpen_,
                                             QuickAction::CueSectionEffectsToggle,
                                             "Collapse/expand per-cue effects");
      fxY = fxSection.bodyStartY;
      if (cueSectionEffectsOpen_) {
        fxY = drawEffectsRows(fxY, *selectedCue);
      }
      finishInspectorSection(fxSection, fxY);
    }

    // MASTER: one row per deck, which is what a master cue IS.
    //
    // A row per DESTINATION, not a second playlist. The UI bottleneck that got
    // masters removed the first time was trying to show several playlists at
    // once; this shows one line per deck saying what that deck will play, with
    // a bypass on the end. Analog Way's master memories look like this for the
    // same reason.
    if (selectedCue && selectedCue->kind == CueKind::Master) {
      int mY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto mSection = beginInspectorSection(mY, "MASTER", cueSectionMasterOpen_,
                                            QuickAction::CueSectionMasterToggle,
                                            "Collapse/expand what this master fires");
      mY = mSection.bodyStartY;
      if (cueSectionMasterOpen_) {
        const int masterDeck = project_.focusedDeckIndex;
        int assigned = 0;
        for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
          if (d == masterDeck) {
            continue;                  // a master deck does not fire itself
          }
          const int idx = masterAssignedIndex(*selectedCue, d);
          const bool bypassed = masterAssignmentBypassed(*selectedCue, d);
          std::string value;
          if (idx >= 0) {
            ++assigned;
            const Cue& target = project_.decks[d].cues[idx];
            value = cueDisplayToken(target, idx) + "  " + target.name;
          } else {
            // Named rather than blank: "not assigned" is a state the operator
            // chose, and an empty cell reads as a control that failed.
            value = hasMasterAssignmentFor(*selectedCue, d) ? "UNRESOLVED" : "none";
          }
          // inspDrawQuickRow directly, not the drawQuickRow lambda above: the
          // lambda stops at the editable-value arguments and the bypass chip
          // lives past them.
          mY += inspDrawQuickRow(ix, mY, project_.decks[d].name.empty()
                             ? ("deck " + std::to_string(d + 1))
                             : project_.decks[d].name,
                       QuickAction::MasterAssignPrev, value,
                       QuickAction::MasterAssignNext,
                       QuickAction::MasterAssignClear, false, false,
                       "Which cue this master fires on that deck; step off the "
                       "end to clear it",
                       false, QuickAction::ToggleLoop, d,
                       QuickAction::MasterBypassToggle, bypassed, d, "B",
                       "Bypass: this master leaves that deck alone");
          mY += kInspectorRowStep;
        }
        // The button that makes it a button. Always offered, because a
        // master with nothing assigned yet is still worth putting somewhere
        // you can reach before the show.
        mY = drawChoiceRow(mY, "dashboard", "put it on a button",
                           QuickAction::MasterToDashboard,
                           "Add a dashboard button that fires this master by "
                           "name, from anywhere");
        if (project_.decks.size() <= 1) {
          drawInspectorMessageRow(mY, "only one playlist - use the routing chip "
                                      "on the header to add another");
          mY += kInspectorRowStep;
        } else if (assigned == 0) {
          drawInspectorMessageRow(mY, "nothing assigned yet");
          mY += kInspectorRowStep;
        } else if (masterCueIsLive(*selectedCue)) {
          drawInspectorMessageRow(mY, "LIVE - every assigned deck matches");
          mY += kInspectorRowStep;
        }
      }
      finishInspectorSection(mSection, mY);
    }

    // MEMO: its note, and what it does (nothing) said plainly.
    if (selectedCue && selectedCue->kind == CueKind::Memo) {
      int meY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto meSection = beginInspectorSection(meY, "MEMO", cueSectionTargetOpen_,
                                             QuickAction::CueSectionTargetToggle,
                                             "A note in the running order");
      meY = meSection.bodyStartY;
      if (cueSectionTargetOpen_) {
        meY = drawInspectorEditableRow(
          meY, "says", trim(selectedCue->notes).empty() ? std::string("(nothing yet)") : selectedCue->notes,
          QuickAction::MemoEditText, "Shown to the operator when GO reaches this cue");
        meY = drawInspectorMessageRow(meY, "GO shows the note; picture and sound carry on");
      }
      finishInspectorSection(meSection, meY);
    }

    // CAPTIONS: what this cue has, on or off, and making them here.
    if (selectedCue && selectedCue->hasAudio &&
        (selectedCue->kind == CueKind::Video || selectedCue->kind == CueKind::Audio)) {
      int cpY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto cpSection = beginInspectorSection(cpY, "CAPTIONS", cueSectionCaptionsOpen_,
                                             QuickAction::CueSectionCaptionsToggle,
                                             "Subtitles for this cue, from a file or made here");
      cpY = cpSection.bodyStartY;
      if (cueSectionCaptionsOpen_) {
        const bool has = !selectedCue->subtitlePath.empty() || !selectedCue->subtitleStreamId.empty();
        const std::string what = !selectedCue->subtitlePath.empty()
          ? fs::path(selectedCue->subtitlePath).filename().string()
          : (!selectedCue->subtitleStreamId.empty() ? std::string("in the file") : std::string("none"));
        cpY = drawInspectorEditableRow(
          cpY, "captions",
          has ? what + (selectedCue->subtitleEnabled ? "  (on)" : "  (off)") : what,
          QuickAction::CaptionsToggle, "Click to show or hide this cue's captions");
        // LOOK (James 2026-12-02, board XpuKJjxtGDk7zCrwaXpwp9): sizes are a
        // share of the PICTURE's height, and the words go with the picture.
        if (has) {
          const SDL_Rect head {ix.ctrl.x + ix.inset, cpY, ix.ctrlW - ix.inset * 2, ix.rowH};
          drawTextSafe(controlRenderer_, fontSmall_, head, "LOOK", pal.fgSoft);
          cpY += kInspectorRowStep;
          auto numberRow = [&](const char* key, NumericParam id, const char* tip) {
            double value = 0.0;
            readNumericParam(*selectedCue, id, value);
            char text[24];
            std::snprintf(text, sizeof(text), "%.1f%%", value);
            cpY += inspDrawQuickRow(ix, cpY, key, QuickAction::NumericParamDec, text, QuickAction::NumericParamInc,
                                    QuickAction::ToggleLoop, false, false, tip, true, QuickAction::EditNumericParam,
                                    static_cast<int>(id));
            cpY += kInspectorRowStep;
            const auto lfo = selectedCue->paramLfo.find(static_cast<int>(id));
            if (lfo != selectedCue->paramLfo.end() && lfo->second.on) {
              cpY = inspDrawLfoRowFor(ix, cpY, lfo->second, kParamLfoPackBase + static_cast<int>(id));
            }
          };
          numberRow("size", NumericParam::SubtitleSize, "A line's height, as a share of the picture's height");
          drawChoiceRow(cpY, "place", selectedCue->subtitlePlace == 1 ? "TOP" : "BOTTOM",
                        QuickAction::SubtitlePlaceCycle, "Click: at the bottom or the top of the picture");
          cpY += kInspectorRowStep;
          numberRow("from the edge", NumericParam::SubtitleEdge,
                    "How far from that edge, as a share of the picture's height");
          static const char* kStyles[3] = {"BOX", "OUTLINE", "SHADOW"};
          drawChoiceRow(cpY, "style", kStyles[std::clamp(selectedCue->subtitleStyle, 0, 2)],
                        QuickAction::SubtitleStyleCycle,
                        "Click: a dark box behind the words, a black edge round each letter, or a soft shadow");
          cpY += kInspectorRowStep;
          cpY = inspDrawSubtitleColourRow(ix, cpY, selectedCue->subtitleColour);
        }
        const auto& model = deckboy::captioning::modelChoice(project_.captionsModel);
        drawChoiceRow(cpY, "language", model.label, QuickAction::CaptionsModelCycle,
                      "Which speech model makes the captions: English, any language, or the "
                      "slower, more accurate pair. Each is a one-time download");
        cpY += kInspectorRowStep;
        const bool mine = captionJobRunning() && captionJobCueId_ == selectedCue->id;
        cpY = drawInspectorActionRow(
          cpY,
          mine ? std::string("listening...")
               : !captioningInstalled()
                   ? std::string(deckboy::captioning::captionsNeedNewerSystem()
                                   ? "make captions here: needs macOS 10.15"
                                   : "make captions here: engine not installed")
                   : (deckboy::captioning::modelPresent(model.token)
                        ? std::string("make captions here")
                        : "make captions here (" + std::to_string(model.megabytes) + " MB, once)"),
          QuickAction::CaptionsGenerate,
          "Listens to the cue on this computer and writes captions beside the file. Nothing is sent anywhere");
      }
      finishInspectorSection(cpSection, cpY);
    }

    // TRIGGERS: what fires this cue besides GO. Every kind, because any cue
    // can want a hotkey. The time-of-day and timecode triggers existed with no
    // control on the desk at all -- reachable only by the network verbs.
    if (selectedCue) {
      int trY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto trSection = beginInspectorSection(trY, "TRIGGERS", cueSectionTriggersOpen_,
                                             QuickAction::CueSectionTriggersToggle,
                                             "What fires this cue besides GO");
      trY = trSection.bodyStartY;
      if (cueSectionTriggersOpen_) {
        const bool learningKey = triggerLearnKeyCueId_ == selectedCue->id;
        const bool learningMidi = triggerLearnMidiCueId_ == selectedCue->id;
        trY = drawInspectorEditableRow(
          trY, "key",
          learningKey ? std::string("press a key...")
                      : (selectedCue->triggerHotkey.empty() ? std::string("none - click to learn")
                                                             : selectedCue->triggerHotkey + "  (click to clear)"),
          QuickAction::TriggerLearnKey,
          "F1-F10, F12 or the number pad fires this cue from anywhere");
        trY = drawInspectorEditableRow(
          trY, "MIDI note",
          learningMidi ? std::string("play a note...")
                       : (selectedCue->triggerMidiNote < 0 ? std::string("none")
                                                           : std::to_string(selectedCue->triggerMidiNote)),
          QuickAction::TriggerEditMidi,
          "A note number, or type LEARN and play it. Notes no cue claims still go to cue N+1");
        trY = drawInspectorEditableRow(
          trY, "OSC", selectedCue->triggerOscAddress.empty() ? std::string("none")
                                                             : selectedCue->triggerOscAddress,
          QuickAction::TriggerEditOsc, "An address sent to Deckboy's OSC port fires this cue");
        trY = drawInspectorEditableRow(
          trY, "time of day",
          selectedCue->scheduledStartSeconds < 0.0 ? std::string("none")
                                                   : formatTimeOfDay(selectedCue->scheduledStartSeconds),
          QuickAction::TriggerEditTime, "Fires at this time on this computer's clock, every day");
        trY = drawInspectorEditableRow(
          trY, "timecode",
          selectedCue->triggerTimecodeSeconds < 0.0
            ? std::string("none")
            : formatTimecode(selectedCue->triggerTimecodeSeconds, focusedDeck().timecodeFps),
          QuickAction::TriggerEditTimecode, "Fires when incoming timecode passes this point");
      }
      finishInspectorSection(trSection, trY);
    }

    // TARGET: the one cue this cue acts on, and what it does to it.
    //
    // Three stepped rows and no typing. A target that points at a cue by a
    // name the operator typed is a link that breaks silently when the name
    // changes; stepping a real list cannot produce one that never existed.
    if (selectedCue && selectedCue->kind == CueKind::Target) {
      int tgY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto tgSection = beginInspectorSection(tgY, "TARGET", cueSectionTargetOpen_,
                                             QuickAction::CueSectionTargetToggle,
                                             "Collapse/expand what this cue acts on");
      tgY = tgSection.bodyStartY;
      if (cueSectionTargetOpen_) {
        const int td = selectedCue->targetDeckIndex;
        const bool deckOk = td >= 0 && td < static_cast<int>(project_.decks.size());
        std::string deckValue = "none";
        if (deckOk) {
          deckValue = project_.decks[td].name.empty()
                        ? ("deck " + std::to_string(td + 1))
                        : project_.decks[td].name;
        }
        drawQuickRow(tgY, "deck", QuickAction::TargetDeckPrev, deckValue,
                     QuickAction::TargetDeckNext, QuickAction::TargetDeckNext,
                     false, false,
                     "Which deck the cue it acts on lives on");
        tgY += kInspectorRowStep;

        std::string cueValue = "none";
        if (deckOk) {
          const int ti = findCueIndexById(td, selectedCue->targetCueId);
          if (ti >= 0) {
            cueValue = cueDisplayToken(project_.decks[td].cues[ti], ti) + "  " +
                       project_.decks[td].cues[ti].name;
          } else if (!selectedCue->targetCueId.empty()) {
            cueValue = "UNRESOLVED";
          }
        }
        drawQuickRow(tgY, "cue", QuickAction::TargetCuePrev, cueValue,
                     QuickAction::TargetCueNext, QuickAction::TargetCueNext,
                     false, false,
                     "Which cue on that deck; step off the end to clear it");
        tgY += kInspectorRowStep;

        drawChoiceRow(tgY, "does", cueTargetVerbLabel(selectedCue->targetVerb),
                      QuickAction::TargetVerbCycle,
                      "Start, Stop, Pause, Resume, Load (stand it by without "
                     "firing), Arm, Disarm, or Devamp it (a loop plays out its "
                     "pass and ends); or Stop all, Pause all, Resume all: every deck");
        tgY += kInspectorRowStep;

        drawChoiceRow(tgY, "fire", std::string("now"),
                      QuickAction::TargetFire,
                      "Do it now, without taking the cue");
        tgY += kInspectorRowStep;

        if (cueTargetVerbIsAll(selectedCue->targetVerb)) {
          drawInspectorMessageRow(tgY, "acts on every deck; deck and cue are ignored");
          tgY += kInspectorRowStep;
        } else if (selectedCue->targetCueId.empty()) {
          drawInspectorMessageRow(tgY, "nothing targeted yet");
          tgY += kInspectorRowStep;
        }
      }
      finishInspectorSection(tgSection, tgY);
    }

    // AUDIO MATRIX: the grid. Drawn for any cue that carries audio, under the
    // audio chain, because it answers "where does it go" after "what does it
    // sound like".
    if (selectedCue && cueCarriesAudio(*selectedCue)) {
      // IN THE PATCH the grid's columns are the named outputs' channels, and
      // the cue sends to names; otherwise they are the device's channels.
      const bool byName = deckInPatch(focusedDeck()) && !project_.namedAudioOutputs.empty();
      const std::vector<MatrixNamedColumn> named = byName ? matrixNamedColumns() : std::vector<MatrixNamedColumn> {};
      const int outs = byName ? static_cast<int>(named.size())
                              : std::clamp(focusedDeck().audioOutputChannels, 2, kMaxAudioOutputs);
      const bool on = !selectedCue->audioMatrix.empty();

      int mxY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto mxSection = beginInspectorSection(mxY, "MATRIX", cueSectionMatrixOpen_,
                                             QuickAction::CueSectionMatrixToggle,
                                             "Collapse/expand where this cue's audio goes");
      mxY = mxSection.bodyStartY;
      if (cueSectionMatrixOpen_) {
        if (!on) {
          // OFF is a real state and says what it is doing instead, rather
          // than showing an empty grid that looks broken.
          if (byName) {
            drawChoiceRow(mxY, "routing", "the playlist's PATCH", QuickAction::MatrixSeed,
                          "Where the playlist's crosspoints send it (Settings > Audio). Click to "
                          "open the matrix by name, starting from exactly that");
          } else {
            drawChoiceRow(mxY, "routing", std::string("outs ") +
                           std::to_string(selectedCue->audioChannelMode ? 1 : selectedCue->audioOutputPair * 2 + 1) + "-" +
                           std::to_string(selectedCue->audioChannelMode ? cueAudioSourceCount(*selectedCue) : selectedCue->audioOutputPair * 2 + 2),
                        QuickAction::MatrixSeed,
                        "Click to open the matrix, starting "
                         "from exactly this routing");
          }
          mxY += kInspectorRowStep;
          drawInspectorMessageRow(mxY, "click to open the grid");
          mxY += kInspectorRowStep;
        } else {
          // ── THE GRID ──────────────────────────────────────────────────
          const int inset = ctrl.x + kInspectorInset;
          const int avail = kCtrlW - kInspectorInset * 2;
          const int labelW = measuredTextWidth(fontSmall_, "R") + uiScaled(10);
          // Square-ish cells that fit the panel. Eight across is the common
          // case and gets generous cells; a 64-out interface gets small ones
          // rather than a grid that runs off the side of the window. Named
          // columns are fewer and carry words, so they may be wider -- but no
          // taller, so the section does not grow.
          const int cell = std::max(uiScaled(10),
                                    std::min(uiScaled(byName ? 64 : 26),
                                             (avail - labelW) / std::max(1, outs) - uiScaled(2)));
          const int cellH = byName ? std::min(cell, uiScaled(26)) : cell;
          const int step = cell + uiScaled(2);
          const int stepY = cellH + uiScaled(2);
          const int lineH = textLineHeight(fontSmall_);

          if (byName) {
            // The name across its channels, then L and R under a pair.
            for (int d = 0; d < outs; ++d) {
              const MatrixNamedColumn& column = named[static_cast<std::size_t>(d)];
              if (column.channel != 0) continue;
              drawCenteredTextSafe(controlRenderer_, fontSmall_,
                                   SDL_Rect {inset + labelW + d * step, mxY,
                                             column.width * step - uiScaled(2), lineH},
                                   column.output, pal.inkSoft);
            }
            mxY += lineH + uiScaled(2);
            for (int d = 0; d < outs; ++d) {
              const MatrixNamedColumn& column = named[static_cast<std::size_t>(d)];
              if (column.width < 2) continue;
              drawCenteredTextSafe(controlRenderer_, fontSmall_,
                                   SDL_Rect {inset + labelW + d * step, mxY, cell, lineH},
                                   column.channel == 0 ? "L" : "R", pal.inkSoft);
            }
          } else {
            // Column numbers, every channel when there is room and every fourth
            // when there is not -- a row of unreadable digits is worse than none.
            const int numberEvery = cell >= uiScaled(16) ? 1 : 4;
            for (int d = 0; d < outs; ++d) {
              if ((d % numberEvery) != 0) {
                continue;
              }
              drawCenteredTextSafe(controlRenderer_, fontSmall_,
                                   SDL_Rect {inset + labelW + d * step, mxY, cell, lineH},
                                   std::to_string(d + 1), pal.inkSoft);
            }
          }
          mxY += lineH + uiScaled(2);

          for (int s = 0; s < cueAudioSourceCount(*selectedCue); ++s) {
            drawCenteredTextSafe(controlRenderer_, fontSmall_,
                                 SDL_Rect {inset, mxY, labelW, cellH},
                                 selectedCue->audioChannelMode ? std::to_string(s + 1) : (s == 0 ? "L" : "R"), pal.fg);
            for (int d = 0; d < outs; ++d) {
              const SDL_Rect box {inset + labelW + d * step, mxY, cell, cellH};
              const MatrixNamedColumn* column = byName ? &named[static_cast<std::size_t>(d)] : nullptr;
              const float gain = column ? cueMatrixGain(*selectedCue, s, column->channel, column->output)
                                        : cueMatrixGain(*selectedCue, s, d);
              // The cell IS the level: an empty square is silence and a full
              // one is unity, so the routing reads as a shape rather than as
              // a table of numbers.
              drawUIPanel(box, pal.tile, pal.deep, pal.mid);
              if (gain > 0.0f) {
                const int fill = std::max(uiScaled(2),
                                          static_cast<int>(std::lround((box.h - uiScaled(4)) * std::min(gain, 1.0f))));
                Primitives::fillRect(controlRenderer_,
                                     SDL_Rect {box.x + uiScaled(2),
                                               box.y + box.h - uiScaled(2) - fill,
                                               box.w - uiScaled(4), fill},
                                     gain > 0.85f ? pal.light : pal.mid);
              }
              // Every cell is a control, so every cell is registered as one.
              // By name the cell is output * 2 + its channel (cycleCueMatrixCell).
              // By name the tip says which, since a long name is cut short
              // above its column.
              quickButtons_.push_back({box, QuickAction::MatrixCellCycle,
                                       (column ? column->output +
                                                   (column->width >= 2 ? (column->channel == 0 ? " L" : " R") : "") +
                                                   ": click"
                                               : std::string("Click")) +
                                         " to walk this crosspoint: off, full, -3, -6, -12",
                                       s * MediaEngine::kMaxAudioMatrixOuts +
                                         (column ? column->outputIndex * 2 + column->channel : d)});
            }
            mxY += stepY;
          }
          mxY += uiScaled(2);

          // A matrix written by channel number before the playlist joined the
          // patch: the patch does not use it, and says so rather than leaving
          // points that look like routing and do nothing.
          if (byName) {
            const auto numbered = std::count_if(selectedCue->audioMatrix.begin(), selectedCue->audioMatrix.end(),
                                                [](const AudioCrosspoint& p) { return p.output.empty(); });
            if (numbered > 0) {
              drawInspectorMessageRow(mxY, std::to_string(numbered) + " point" + (numbered == 1 ? "" : "s") +
                                             " by channel number, which the PATCH does not use");
              mxY += kInspectorRowStep;
            }
          }
          drawChoiceRow(mxY, "matrix", std::to_string(selectedCue->audioMatrix.size()) + " point" +
                         (selectedCue->audioMatrix.size() == 1 ? "" : "s"),
                      QuickAction::MatrixClear,
                      "Click a cell to walk it: off, full, -3, -6, -12. This "
                       "row turns the matrix off again");
          mxY += kInspectorRowStep;
        }
      }
      finishInspectorSection(mxSection, mxY);
    }

    // MIDI FILE: what it will send, and where.
    if (selectedCue && selectedCue->kind == CueKind::MidiFile) {
      int mfY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto mfSection = beginInspectorSection(mfY, "MIDI FILE", cueSectionMidiFileOpen_,
                                             QuickAction::CueSectionMidiFileToggle,
                                             "Collapse/expand the file and its port");
      mfY = mfSection.bodyStartY;
      if (cueSectionMidiFileOpen_) {
        mfY = drawChoiceRow(mfY, "port", midiPortLabel(selectedCue->midiPortName),
                            QuickAction::MidiFilePortCycle,
                            "Which MIDI output this file plays to, or DECKBOY SYNTH: the synth cue "
                            "live on another playlist and any video synth. Step past the end for "
                            "the first one available");
        // WHAT IS ACTUALLY IN THE FILE, read from the parse rather than
        // promised: a cue that says "3 events" when the operator expected
        // three hundred has told them something the moment they look.
        const deckboy::platform::midi::File* parsed =
          loadedMidiFile(resolvedCueFilesystemPathString(*selectedCue, currentProjectFile_));
        if (!parsed || !parsed->ok) {
          drawInspectorMessageRow(mfY, parsed && !parsed->error.empty()
                                         ? parsed->error : "the file cannot be read");
          mfY += kInspectorRowStep;
        } else {
          char summary[120];
          std::snprintf(summary, sizeof(summary),
                        "format %d, %d track%s, %d event%s, %s",
                        parsed->format, parsed->trackCount,
                        parsed->trackCount == 1 ? "" : "s",
                        static_cast<int>(parsed->events.size()),
                        parsed->events.size() == 1 ? "" : "s",
                        formatSeconds(parsed->durationSeconds).c_str());
          drawInspectorMessageRow(mfY, summary);
          mfY += kInspectorRowStep;
        }
      }
      finishInspectorSection(mfSection, mfY);
    }

    // TEXT: the words, how big, and how they move.
    if (selectedCue && selectedCue->kind == CueKind::Text) {
      int txY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto txSection = beginInspectorSection(txY, "TEXT", cueSectionTextOpen_,
                                             QuickAction::CueSectionTextToggle,
                                             "Collapse/expand the words and how they move");
      txY = txSection.bodyStartY;
      if (cueSectionTextOpen_) {
        txY = inspDrawChoiceRow(ix, txY, "layout",
                                selectedCue->lowerThird.on ? "Lower Third" : "card",
                                QuickAction::LowerThirdLayoutToggle,
                                "A card fills the frame; a Lower Third is a name and a "
                                "role, low on a transparent frame, with an in and an out",
                                -1, selectedCue->lowerThird.on);
        txY = inspDrawBackdropRow(ix, txY, cueBackdropShown(*selectedCue));
      }
      if (cueSectionTextOpen_ && selectedCue->lowerThird.on) {
        const LowerThirdDesign& l = selectedCue->lowerThird;
        const std::string title = textBodyLine(selectedCue->textBody, 0);
        const std::string subtitle = textBodyLine(selectedCue->textBody, 1);
        txY = drawInspectorEditableRow(txY, "title", title.empty() ? "(none)" : title,
                                       QuickAction::LowerThirdEditTitle, "The name");
        txY = drawInspectorEditableRow(txY, "subtitle",
                                       subtitle.empty() ? "(none)" : subtitle,
                                       QuickAction::LowerThirdEditSub,
                                       "The role, or leave it empty");
        struct L3Choice {
          const char* label;
          std::string value;
          int which;
          const char* tip;
        };
        const L3Choice choices[] = {
          {"look", lowerThirdLookLabel(l.look), 0,
           "Pick from the list: clean looks for a conference, magical ones for a party"},
          {"side", l.side == 0 ? "left" : l.side == 2 ? "right" : "centre", 1,
           "Which side of the frame it sits on"},
          {"bar", lowerThirdColourName(l.bar), 2,
           "The branded looks use this colour; themed looks keep their own material"},
          {"accent", lowerThirdColourName(l.accent), 3,
           "The edge, rule or highlight where the look uses it; material inks stay fixed"},
          {"in", lowerThirdMoveLabel(l.moveIn), 4, "How it arrives"},
          {"out", lowerThirdMoveLabel(l.moveOut), 5, "How it leaves"},
          {"wiggle", l.look == LowerThirdLook::Arcade ? "always" : l.wiggle ? "on" : "off", 6,
           "Slow bob and tilt while up. Arcade always keeps its original wiggle"},
        };
        for (const L3Choice& c : choices) {
          txY = inspDrawChoiceRow(ix, txY, c.label, c.value, QuickAction::LowerThirdCycle,
                                  c.tip, c.which);
        }
        char hBuf[16], sBuf[16], inBuf[16], outBuf[16], holdBuf[24];
        std::snprintf(hBuf, sizeof(hBuf), "%d%%", static_cast<int>(std::lround(l.height * 100.0)));
        std::snprintf(sBuf, sizeof(sBuf), "%.2fx", l.size);
        std::snprintf(inBuf, sizeof(inBuf), "%.1f s", l.inSeconds);
        std::snprintf(outBuf, sizeof(outBuf), "%.1f s", l.outSeconds);
        if (l.holdSeconds > 0.0) {
          std::snprintf(holdBuf, sizeof(holdBuf), "%.0f s", l.holdSeconds);
        } else {
          std::snprintf(holdBuf, sizeof(holdBuf), "until OUT");
        }
        const auto numbers = deckboy::params::paramRowsForCue(*selectedCue);
        for (const auto& n : numbers) {
          const char* text = "";
          switch (n.id) {
              case NumericParam::L3Height: text = hBuf; break;
              case NumericParam::L3Size: text = sBuf; break;
              case NumericParam::L3InSeconds: text = inBuf; break;
              case NumericParam::L3OutSeconds: text = outBuf; break;
              case NumericParam::L3HoldSeconds: text = holdBuf; break;
              default: break;
          }
          txY += inspDrawQuickRow(ix, txY, n.key, QuickAction::NumericParamDec, text,
                           QuickAction::NumericParamInc, QuickAction::ToggleLoop,
                           false, false, n.tip, true, QuickAction::EditNumericParam,
                           static_cast<int>(n.id));
          txY += kInspectorRowStep;
        }
        txY = inspDrawActionRow(ix, txY, "OUT", QuickAction::LowerThirdOut,
                                "Play the out move now, then take it off",
                                pal.dark, pal.light);
        txY = drawInspectorMessageRow(txY, "transparent: put its playlist on a layer",
                                      pal.tile, pal.fgSoft);
      } else if (cueSectionTextOpen_) {
        // The first line only, and a count when there are more: a body of
        // text does not fit in a row and pretending it does just truncates
        // something the operator then cannot read.
        std::string preview = selectedCue->textBody;
        const std::size_t nl = preview.find('\n');
        std::string more;
        if (nl != std::string::npos) {
          const int extra = static_cast<int>(std::count(selectedCue->textBody.begin(),
                                                        selectedCue->textBody.end(), '\n'));
          preview = preview.substr(0, nl);
          more = "  (+" + std::to_string(extra) + ")";
        }
        drawChoiceRow(txY, "words", preview.empty() ? std::string("none - click to write some")
                                     : (preview + more),
                      QuickAction::TextEditBody,
                      "The text this cue puts on screen");
        txY += kInspectorRowStep;

        drawChoiceRow(txY, "moves", cueTextAnimationLabel(selectedCue->textAnimation),
                      QuickAction::TextAnimCycle,
                      "Still, fade in, typewriter, scroll up, crawl or pulse -- "
                     "all driven by the cue's own transport");
        txY += kInspectorRowStep;

        char pct[16];
        std::snprintf(pct, sizeof(pct), "%.0f%%", selectedCue->textSizePct);
        drawQuickRow(txY, "size", QuickAction::TextSizeDec, std::string(pct),
                     QuickAction::TextSizeInc, QuickAction::ToggleLoop, false, false,
                     "Height of one line as a percent of the raster, so a card "
                     "reads the same on any screen");
        txY += kInspectorRowStep;

        drawChoiceRow(txY, "align", selectedCue->textAlign == 0 ? "Left"
                       : selectedCue->textAlign == 2 ? "Right" : "Centre",
                      QuickAction::TextAlignCycle,
                      "Left, centre or right");
        txY += kInspectorRowStep;

        char sp[16];
        std::snprintf(sp, sizeof(sp), "%.2fx", selectedCue->textSpeed);
        drawQuickRow(txY, "speed", QuickAction::TextSpeedDec, std::string(sp),
                     QuickAction::TextSpeedInc, QuickAction::ToggleLoop, false, false,
                     "How fast it moves; no effect when it is still");
        txY += kInspectorRowStep;

        drawQuickRow(txY, "card", QuickAction::TextBgDec,
                     selectedCue->textBgAlpha == 0
                       ? std::string("over the picture")
                       : (std::to_string(selectedCue->textBgAlpha * 100 / 255) + "%"),
                     QuickAction::TextBgInc, QuickAction::ToggleLoop, false, false,
                     "Black behind the words. Zero leaves it over whatever the "
                     "output already has");
        txY += kInspectorRowStep;
      }
      finishInspectorSection(txSection, txY);
    }

    // DMX: the levels this cue sends, and how fast.
    if (selectedCue && selectedCue->kind == CueKind::Dmx) {
      auto spec = deckboy::platform::parseDmxChannelSpec(selectedCue->dmxChannels);

      int dxY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto dxSection = beginInspectorSection(dxY, "DMX", cueSectionDmxOpen_,
                                             QuickAction::CueSectionDmxToggle,
                                             "Collapse/expand the levels this cue sends");
      dxY = dxSection.bodyStartY;
      if (cueSectionDmxOpen_) {
        drawChoiceRow(dxY, "set by", dmxShowChannels_ ? std::string("CHANNELS") : std::string("BY FIXTURE"),
                      QuickAction::DmxModeToggle,
                      "BY FIXTURE: the lights in the patch (Settings > Network > FIXTURES), by name. "
                      "CHANNELS: channel=level by hand. A cue can carry both; channels go last");
        dxY += kInspectorRowStep;
        if (!dmxShowChannels_) {
          dxY = inspDrawFixtureRows(ix, dxY, *selectedCue);
        }
      }
      if (cueSectionDmxOpen_ && dmxShowChannels_) {
        drawChoiceRow(dxY, "channels", selectedCue->dmxChannels.empty()
                       ? std::string("none - click to set some")
                       : selectedCue->dmxChannels,
                      QuickAction::DmxEditChannels,
                      "Channel=level, comma separated. Ranges too: 1=255, "
                     "10-14=64. Channels count from 1");
        dxY += kInspectorRowStep;
      }
      if (cueSectionDmxOpen_) {

        drawQuickRow(dxY, "fade", QuickAction::DmxFadeDec,
                     selectedCue->dmxFadeSeconds > 0.0
                       ? formatSeconds(selectedCue->dmxFadeSeconds)
                       : std::string("snap"),
                     QuickAction::DmxFadeInc, QuickAction::ToggleLoop,
                     false, false,
                     "How long the levels take to arrive; zero is a snap");
        dxY += kInspectorRowStep;

        const bool sacnCue = selectedCue->dmxProtocol == "sacn";
        drawChoiceRow(dxY, "network", sacnCue ? std::string("sACN (E1.31)") : std::string("Art-Net"),
                      QuickAction::DmxProtocolCycle,
                      "Art-Net or sACN (E1.31): whichever the lighting rig listens to");
        dxY += kInspectorRowStep;

        drawQuickRow(dxY, "universe", QuickAction::DmxUniverseDec,
                     std::to_string(selectedCue->dmxUniverse),
                     QuickAction::DmxUniverseInc, QuickAction::ToggleLoop,
                     false, false, sacnCue ? "sACN universe, 1-63999" : "Art-Net port address, 0-32767");
        dxY += kInspectorRowStep;

        drawChoiceRow(dxY, "to", selectedCue->dmxHost.empty()
                       ? std::string("255.255.255.255")
                       : selectedCue->dmxHost,
                      QuickAction::DmxEditHost,
                      sacnCue ? "An IPv4 address, or 255.255.255.255 for the universe's "
                                "multicast group (239.255.x.y)"
                              : "An IPv4 address, or 255.255.255.255 to broadcast to the "
                                "whole network");
        dxY += kInspectorRowStep;

        drawChoiceRow(dxY, "send", std::string("now"),
                      QuickAction::DmxFireNow,
                      "Send now, without taking the cue");
        dxY += kInspectorRowStep;

        drawChoiceRow(dxY, "blackout", std::string("all to 0"),
                      QuickAction::DmxBlackout,
                      "Every channel on every universe this session has touched");
        dxY += kInspectorRowStep;

        // WHAT WILL ACTUALLY GO OUT, and what is wrong when something is.
        const std::size_t fixtureCount = selectedCue->dmxFixtures.size();
        std::string missing;
        for (const CueFixtureLevel& level : selectedCue->dmxFixtures) {
          if (!patchedFixture(level.fixture)) missing = level.fixture;
        }
        if (!missing.empty()) {
          drawInspectorMessageRow(dxY, missing + " is not in the patch - this cue will not send");
        } else if (!selectedCue->dmxChannels.empty() && (!spec || spec->empty())) {
          drawInspectorMessageRow(dxY, "channel list is not readable");
        } else if (fixtureCount == 0 && selectedCue->dmxChannels.empty()) {
          drawInspectorMessageRow(dxY, "nothing set - this cue sends nothing");
        } else {
          drawInspectorMessageRow(dxY, (fixtureCount ? std::to_string(fixtureCount) + " fixture" +
                                          (fixtureCount == 1 ? "" : "s") + "  " : std::string()) +
            (spec && !spec->empty() ? std::to_string(spec->size()) + " channel" + (spec->size() == 1 ? "" : "s") +
                                        " -> universe " + std::to_string(selectedCue->dmxUniverse)
                                    : std::string()));
        }
        dxY += kInspectorRowStep;
      }
      finishInspectorSection(dxSection, dxY);
    }

    // SCRIPT: the protocol lines this cue runs on GO.
    if (selectedCue && selectedCue->kind == CueKind::Script) {
      const int lineCount = scriptLineCount(selectedCue->scriptText);

      int scY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto scSection = beginInspectorSection(scY, "SCRIPT", cueSectionScriptOpen_,
                                             QuickAction::CueSectionScriptToggle,
                                             "Collapse/expand the lines this cue runs");
      scY = scSection.bodyStartY;
      if (cueSectionScriptOpen_) {
        drawChoiceRow(scY, "lines", lineCount == 0 ? std::string("none - click to write some")
                                    : (std::to_string(lineCount) + " line" +
                                       (lineCount == 1 ? "" : "s")),
                      QuickAction::ScriptEdit,
                      "Deckboy's own remote-protocol verbs, one per line; # is "
                     "a comment");
        scY += kInspectorRowStep;

        drawChoiceRow(scY, "run", std::string("now"),
                      QuickAction::ScriptRunNow,
                      "Run it now, without taking the cue");
        scY += kInspectorRowStep;

        // THE FIRST FEW LINES, so the cue is identifiable without opening it.
        // A cue list full of "Script 7" tells an operator nothing.
        if (lineCount > 0) {
          std::istringstream preview(selectedCue->scriptText);
          std::string line;
          int shown = 0;
          while (std::getline(preview, line) && shown < 3) {
            if (!line.empty() && line.back() == '\r') {
              line.pop_back();
            }
            const std::string trimmed = trim(line);
            if (trimmed.empty() || trimmed.front() == '#' ||
                trimmed.compare(0, 2, "//") == 0) {
              continue;
            }
            drawInspectorMessageRow(scY, trimmed);
            scY += kInspectorRowStep;
            ++shown;
          }
          if (lineCount > shown) {
            drawInspectorMessageRow(scY, "... and " +
              std::to_string(lineCount - shown) + " more");
            scY += kInspectorRowStep;
          }
        }
      }
      finishInspectorSection(scSection, scY);
    }

    // TIMECODE: what this cue does to the LTC generator.
    if (selectedCue && selectedCue->kind == CueKind::Timecode) {
      const std::string action = toLower(trim(selectedCue->tcAction));
      const bool isJam = action == "jam";
      const double fps = focusedDeck().playlistTimebaseFps;

      int tcY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto tcSection = beginInspectorSection(tcY, "TIMECODE", cueSectionTimecodeOpen_,
                                             QuickAction::CueSectionTimecodeToggle,
                                             "Collapse/expand what this cue does to timecode");
      tcY = tcSection.bodyStartY;
      if (cueSectionTimecodeOpen_) {
        drawChoiceRow(tcY, "does", action == "stop" ? std::string("STOP")
                       : isJam ? std::string("JAM") : std::string("START"),
                      QuickAction::TcActionCycle,
                      "Start the LTC carrier, stop it, or jam it to a value");
        tcY += kInspectorRowStep;

        // The jam row only exists for a jam, for the same reason the OSC
        // address row only exists for OSC.
        if (isJam) {
          drawQuickRow(tcY, "jam to", QuickAction::TcJamDec,
                       formatTimecode(selectedCue->tcJamSeconds, fps),
                       QuickAction::TcJamInc, QuickAction::TcEditJam,
                       false, false,
                       "Where the clock reads from this cue on; click the "
                       "value to type one");
          tcY += kInspectorRowStep;
        }

        drawChoiceRow(tcY, "do it", std::string("now"),
                      QuickAction::TcFireNow,
                      "Act now, without taking the cue");
        tcY += kInspectorRowStep;

        // WHETHER THERE IS ANY TIMECODE TO ACT ON. The generator needs libltc
        // and an audio device, and a cue that cannot do anything should say so
        // here rather than at GO.
        drawInspectorMessageRow(tcY,
          project_.ltcOutputEnabled
            ? ("running @ " + fmtFloat(project_.ltcOutputFps, 2) + "fps")
            : std::string("generator is off - a START cue turns it on"));
        tcY += kInspectorRowStep;
      }
      finishInspectorSection(tcSection, tcY);
    }

    // NETWORK: where this cue sends, and what.
    //
    // The OSC address row is drawn only for OSC, because UDP and TCP have no
    // such thing -- the same rule the MIDI section follows. A control that
    // cannot affect anything is worse than a missing one.
    if (selectedCue && selectedCue->kind == CueKind::Network) {
      const std::string proto = toLower(trim(selectedCue->netProtocol));
      const bool isOsc = proto == "osc";

      int nwY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto nwSection = beginInspectorSection(nwY, "NETWORK", cueSectionNetworkOpen_,
                                             QuickAction::CueSectionNetworkToggle,
                                             "Collapse/expand where this cue sends");
      nwY = nwSection.bodyStartY;
      if (cueSectionNetworkOpen_) {
        drawChoiceRow(nwY, "protocol", toUpper(proto.empty() ? std::string("osc") : proto),
                      QuickAction::NetProtocolCycle,
                      "OSC and UDP are fire and forget; TCP connects, so it "
                     "runs off the show thread");
        nwY += kInspectorRowStep;

        drawChoiceRow(nwY, "to", selectedCue->netHost.empty() ? std::string("none")
                                                  : selectedCue->netHost,
                      QuickAction::NetEditHost,
                      "An IPv4 address. Names are not resolved: a DNS lookup "
                     "is a blocking call and GO must not make one");
        nwY += kInspectorRowStep;

        drawQuickRow(nwY, "port", QuickAction::NetPortDec,
                     std::to_string(selectedCue->netPort),
                     QuickAction::NetPortInc, QuickAction::ToggleLoop,
                     false, false, "1-65535");
        nwY += kInspectorRowStep;

        if (isOsc) {
          drawChoiceRow(nwY, "address", selectedCue->netAddress.empty() ? std::string("none")
                                                       : selectedCue->netAddress,
                      QuickAction::NetEditAddress,
                      "The OSC path, e.g. /cue/1/start");
          nwY += kInspectorRowStep;
        }

        drawChoiceRow(nwY, isOsc ? "argument" : "payload", selectedCue->netPayload.empty() ? std::string("(empty)")
                                                     : selectedCue->netPayload,
                      QuickAction::NetEditPayload,
                      "What is sent. Backslash-n, -r, -t and -0 become those "
                     "characters");
        nwY += kInspectorRowStep;

        drawChoiceRow(nwY, "send", std::string("now"),
                      QuickAction::NetSendNow,
                      "Send now, without taking the cue");
        nwY += kInspectorRowStep;

        // WHAT WILL ACTUALLY HAPPEN, spelled out, and what is wrong when
        // something is. A network cue's effect is entirely invisible from
        // here, exactly like a MIDI cue's.
        sockaddr_in probe {};
        const std::string host = trim(selectedCue->netHost);
        std::string verdict;
        if (host.empty()) {
          verdict = "no host - this cue sends nothing";
        } else if (inet_pton(AF_INET, host.c_str(), &probe.sin_addr) != 1) {
          verdict = host + " is not an IPv4 address";
        } else if (isOsc && (trim(selectedCue->netAddress).empty() ||
                             trim(selectedCue->netAddress).front() != '/')) {
          verdict = "an OSC address must start with /";
        } else {
          verdict = toUpper(proto) + " -> " + host + ":" +
                    std::to_string(selectedCue->netPort);
        }
        drawInspectorMessageRow(nwY, verdict);
        nwY += kInspectorRowStep;
      }
      finishInspectorSection(nwSection, nwY);
    }

    // MIDI: the message this cue sends on GO.
    //
    // Only the rows the chosen message actually uses are drawn. A note has a
    // channel and two data bytes; an MSC GO has a device and a cue number and
    // no channel at all. Showing all of them at once would put four controls
    // on screen that cannot affect anything, which is the same fault as a
    // control that does nothing -- just multiplied.
    if (selectedCue && selectedCue->kind == CueKind::Midi) {
      using deckboy::platform::midi::OutMessageKind;
      const OutMessageKind mk =
        deckboy::platform::midi::outMessageKindFromToken(selectedCue->midiMessage);
      const bool isMsc = mk == OutMessageKind::MscGo ||
                         mk == OutMessageKind::MscStop ||
                         mk == OutMessageKind::MscResume;
      const bool isRaw = mk == OutMessageKind::Raw;
      const bool hasChannel = !isMsc && !isRaw;
      const bool hasData2 = hasChannel && mk != OutMessageKind::ProgramChange;

      int mdY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto mdSection = beginInspectorSection(mdY, "MIDI", cueSectionMidiOpen_,
                                             QuickAction::CueSectionMidiToggle,
                                             "Collapse/expand the message this cue sends");
      mdY = mdSection.bodyStartY;
      if (cueSectionMidiOpen_) {
        drawChoiceRow(mdY, "sends", deckboy::platform::midi::outMessageKindLabel(mk),
                      QuickAction::MidiKindCycle,
                      "Note, control change, program change, MIDI Show Control, "
                     "or your own bytes");
        mdY += kInspectorRowStep;

        drawChoiceRow(mdY, "port", selectedCue->midiPortName.empty()
                       ? std::string("first available")
                       : selectedCue->midiPortName,
                      QuickAction::MidiPortCycle,
                      "Which MIDI output; a named port that is missing is "
                     "reported rather than swapped");
        mdY += kInspectorRowStep;

        if (hasChannel) {
          drawQuickRow(mdY, "channel", QuickAction::MidiChannelDec,
                       std::to_string(selectedCue->midiChannel),
                       QuickAction::MidiChannelInc, QuickAction::ToggleLoop,
                       false, false, "1-16, as the desk counts them");
          mdY += kInspectorRowStep;

          // Named for what the byte MEANS in this message, not "data 1".
          const char* d1 = mk == OutMessageKind::ControlChange ? "controller"
                         : mk == OutMessageKind::ProgramChange ? "program"
                                                               : "note";
          drawQuickRow(mdY, d1, QuickAction::MidiData1Dec,
                       std::to_string(selectedCue->midiData1),
                       QuickAction::MidiData1Inc, QuickAction::ToggleLoop,
                       false, false, "0-127");
          mdY += kInspectorRowStep;

          if (hasData2) {
            const char* d2 = mk == OutMessageKind::ControlChange ? "value"
                                                                 : "velocity";
            drawQuickRow(mdY, d2, QuickAction::MidiData2Dec,
                         std::to_string(selectedCue->midiData2),
                         QuickAction::MidiData2Inc, QuickAction::ToggleLoop,
                         false, false, "0-127");
            mdY += kInspectorRowStep;
          }
        }

        if (isMsc) {
          drawQuickRow(mdY, "device", QuickAction::MidiMscDeviceDec,
                       selectedCue->mscDevice == 127
                         ? std::string("127 (all)")
                         : std::to_string(selectedCue->mscDevice),
                       QuickAction::MidiMscDeviceInc, QuickAction::ToggleLoop,
                       false, false,
                       "0-127; 127 addresses every device on the line");
          mdY += kInspectorRowStep;

          drawChoiceRow(mdY, "cue number", selectedCue->mscCue.empty() ? std::string("none")
                                                   : selectedCue->mscCue,
                      QuickAction::MidiEditCueNumber,
                      "The cue number on the other desk, e.g. 12.5");
          mdY += kInspectorRowStep;
        }

        if (isRaw) {
          drawChoiceRow(mdY, "bytes", selectedCue->midiRawHex.empty()
                         ? std::string("none")
                         : selectedCue->midiRawHex,
                      QuickAction::MidiEditRawHex,
                      "Hex, e.g. 90 3C 7F");
          mdY += kInspectorRowStep;
        }

        drawChoiceRow(mdY, "send", std::string("now"),
                      QuickAction::MidiSendNow,
                      "Send now, without taking the cue");
        mdY += kInspectorRowStep;

        // WHAT WILL ACTUALLY GO DOWN THE WIRE, spelled out. A MIDI cue is the
        // one kind whose effect is entirely invisible from here, so the panel
        // says what it would send -- and says so when it cannot build it.
        const auto preview =
          deckboy::platform::midi::encodeOutMessage(midiMessageForCue(*selectedCue));
        if (preview.empty()) {
          drawInspectorMessageRow(mdY, "nothing to send - check the message");
        } else {
          std::string hex;
          for (std::size_t i = 0; i < preview.size() && i < 12; ++i) {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%02X", preview[i]);
            if (!hex.empty()) hex += " ";
            hex += buf;
          }
          if (preview.size() > 12) {
            hex += " ...";
          }
          drawInspectorMessageRow(mdY, hex);
        }
        mdY += kInspectorRowStep;
      }
      finishInspectorSection(mdSection, mdY);
    }

    // FADE: what this cue ramps, to where, how fast and in what shape.
    if (selectedCue && selectedCue->kind == CueKind::Fade) {
      int fdY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto fdSection = beginInspectorSection(fdY, "FADE", cueSectionFadeOpen_,
                                             QuickAction::CueSectionFadeToggle,
                                             "Collapse/expand what this cue fades");
      fdY = fdSection.bodyStartY;
      if (cueSectionFadeOpen_) {
        drawChoiceRow(fdY, "fades", cueFadeWhatLabel(selectedCue->fadeWhat),
                      QuickAction::FadeWhatCycle,
                      "Deck opacity, deck volume, the master dimmer, the active "
                      "cue's own brightness / contrast / saturation / hue, or a knob "
                      "of one of its effects or audio effects");
        fdY += kInspectorRowStep;

        // The deck row is hidden for the master dimmer, which belongs to no
        // deck -- a control that cannot affect anything is worse than none.
        if (selectedCue->fadeWhat != CueFadeWhat::MasterDimmer) {
          const int fd = selectedCue->targetDeckIndex;
          const bool named = fd >= 0 && fd < static_cast<int>(project_.decks.size());
          std::string deckValue = "this deck";
          if (named) {
            deckValue = project_.decks[fd].name.empty()
                          ? ("deck " + std::to_string(fd + 1))
                          : project_.decks[fd].name;
          }
          drawQuickRow(fdY, "on", QuickAction::FadeDeckPrev, deckValue,
                       QuickAction::FadeDeckNext, QuickAction::FadeDeckNext,
                       false, false,
                       "Which deck it acts on; step off the end for the one "
                       "this cue lives on");
          fdY += kInspectorRowStep;
        }

        // A KNOB FADE: which effect, by its place in the stack, and which knob.
        // Named from the cue that deck is playing now, when it has one there;
        // what it moves is settled when the fade fires.
        if (cueFadeWhatIsKnob(selectedCue->fadeWhat)) {
          const bool audioKnob = selectedCue->fadeWhat == CueFadeWhat::CueAudioEffectKnob;
          int victim = selectedCue->targetDeckIndex;
          if (victim < 0 || victim >= static_cast<int>(project_.decks.size())) victim = project_.focusedDeckIndex;
          const Cue* playing = nullptr;
          if (victim >= 0 && victim < static_cast<int>(project_.decks.size())) {
            const Deck& vd = project_.decks[victim];
            if (vd.activeIndex >= 0 && vd.activeIndex < static_cast<int>(vd.cues.size())) {
              playing = &vd.cues[vd.activeIndex];
            }
          }
          const int slot = std::max(1, selectedCue->fadeEffectSlot);
          const auto index = static_cast<std::size_t>(slot - 1);
          std::string effectName;
          const char* knobLabel = nullptr;
          const int knob = std::clamp(selectedCue->fadeEffectKnob, 0, 4);
          if (playing && audioKnob && index < playing->audioEffects.size()) {
            effectName = deckboy::audiofx::audioEffectLabel(playing->audioEffects[index].kind);
            if (knob > 0) knobLabel = deckboy::audiofx::audioEffectParamLabel(playing->audioEffects[index].kind, knob - 1);
          } else if (playing && !audioKnob && index < playing->effects.size()) {
            effectName = deckboy::effects::cueEffectLabel(playing->effects[index].kind);
            if (knob > 0) knobLabel = deckboy::effects::cueEffectParamLabelFor(playing->effects[index], knob - 1);
          }
          drawQuickRow(fdY, "effect", QuickAction::FadeEffectSlotPrev,
                       std::to_string(slot) + "  " + (effectName.empty() ? std::string("(none playing now)") : effectName),
                       QuickAction::FadeEffectSlotNext, QuickAction::FadeEffectSlotNext, false, false,
                       "Which effect, by its place in the stack of the cue that deck is playing "
                       "when this fires. With nothing there, the fade says so and does nothing");
          fdY += kInspectorRowStep;
          drawChoiceRow(fdY, "knob",
                        std::string(cueFadeKnobName(knob)) + (knobLabel ? std::string("  ") + knobLabel : std::string()),
                        QuickAction::FadeEffectKnobCycle, "Its amount, or one of its knobs A to D");
          fdY += kInspectorRowStep;
        }

        // The stored value is always 0-1, normalized the same way for every
        // target (see cueFadeColorRange) -- but "71%" means nothing next to
        // a hue control, and "1.4x" means nothing next to deck opacity. Show
        // whichever unit the selected target actually is.
        char pct[16];
        if (selectedCue->fadeWhat == CueFadeWhat::CueSpeed) {
          std::snprintf(pct, sizeof(pct), "%.2fx", fadeSpeedFromValue(selectedCue->fadeToValue));
        } else if (cueFadeWhatIsColorField(selectedCue->fadeWhat)) {
          const auto [lo, hi] = cueFadeColorRange(selectedCue->fadeWhat);
          const double real = lo + selectedCue->fadeToValue * (hi - lo);
          if (selectedCue->fadeWhat == CueFadeWhat::CueHue) {
            std::snprintf(pct, sizeof(pct), "%d deg", static_cast<int>(std::lround(real)));
          } else {
            std::snprintf(pct, sizeof(pct), "%.2fx", real);
          }
        } else {
          std::snprintf(pct, sizeof(pct), "%d%%",
                        static_cast<int>(std::lround(selectedCue->fadeToValue * 100.0)));
        }
        drawQuickRow(fdY, "to", QuickAction::FadeToDec, std::string(pct),
                     QuickAction::FadeToInc, QuickAction::ToggleLoop, false, false,
                     "Where the ramp ends");
        fdY += kInspectorRowStep;

        drawQuickRow(fdY, "over", QuickAction::FadeOverDec,
                     selectedCue->fadeOverSeconds > 0.0
                       ? formatSeconds(selectedCue->fadeOverSeconds)
                       : std::string("snap"),
                     QuickAction::FadeOverInc, QuickAction::ToggleLoop, false, false,
                     "How long it takes; zero is a snap rather than a fade");
        fdY += kInspectorRowStep;

        drawChoiceRow(fdY, "curve", cueFadeCurveLabel(selectedCue->fadeCurve),
                      QuickAction::FadeCurveCycle,
                      "Linear, ease in, ease out or S-curve");
        fdY += kInspectorRowStep;

        drawQuickRow(fdY, "then stop", QuickAction::FadeStopToggle,
                     selectedCue->fadeStopWhenDone ? "yes" : "no",
                     QuickAction::FadeStopToggle, QuickAction::FadeStopToggle,
                     true, selectedCue->fadeStopWhenDone,
                     "Stop that deck when the ramp lands - the usual "
                     "take-it-down-and-stop-it");
        fdY += kInspectorRowStep;

        drawQuickRow(fdY, "restore at end", QuickAction::FadeRestoreToggle,
                     selectedCue->fadeRestoreAtEnd ? "yes" : "no",
                     QuickAction::FadeRestoreToggle, QuickAction::FadeRestoreToggle,
                     true, selectedCue->fadeRestoreAtEnd,
                     "Put back what it started from once the ramp lands (after the "
                     "stop): a deck left ready for its next cue, a swell that lets go");
        fdY += kInspectorRowStep;

        drawChoiceRow(fdY, "fire", std::string("now"),
                      QuickAction::FadeFire,
                      "Run it now, without taking the cue");
        fdY += kInspectorRowStep;

        // What is actually running, if anything. A fade is the one cue whose
        // effect happens AFTER you fire it, so the panel has to say so.
        if (!fadeRuns_.empty()) {
          drawInspectorMessageRow(fdY, fadeRunSummary());
          fdY += kInspectorRowStep;
        }
      }
      finishInspectorSection(fdSection, fdY);
    }

    // SEQUENCE: the spine, per cue. Pre-wait, post-wait, continue mode, and
    // arming this cue as the standby.
    //
    // OUTSIDE the per-kind chain, for the reason EFFECTS is: these belong to
    // every kind, and there are five PLAYBACK branches. Put in one of them and
    // a timer cue or a pattern would silently have no waits -- which is how
    // EFFECTS and TEXT MODE were both invisible on most kinds once already.
    if (selectedCue) {
      int sqY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto sqSection = beginInspectorSection(sqY, "SEQUENCE", cueSectionSequenceOpen_,
                                             QuickAction::CueSectionSequenceToggle,
                                             "Collapse/expand waits and continue");
      sqY = sqSection.bodyStartY;
      if (cueSectionSequenceOpen_) {
        const int deckIndex = project_.focusedDeckIndex;
        const Deck& sqDeck = project_.decks[deckIndex];

        drawQuickRow(sqY, "pre-wait", QuickAction::CuePreWaitDec,
                     selectedCue->preWaitSeconds > 0.0
                       ? formatSeconds(selectedCue->preWaitSeconds)
                       : std::string("none"),
                     QuickAction::CuePreWaitInc, QuickAction::ToggleLoop, false, false,
                     "Delay between GO and this cue starting");
        sqY += kInspectorRowStep;

        drawQuickRow(sqY, "post-wait", QuickAction::CuePostWaitDec,
                     selectedCue->postWaitSeconds > 0.0
                       ? formatSeconds(selectedCue->postWaitSeconds)
                       : std::string("none"),
                     QuickAction::CuePostWaitInc, QuickAction::ToggleLoop, false, false,
                     "Delay before the continue fires");
        sqY += kInspectorRowStep;

        // Named for what the operator is choosing, not for the enum: "from
        // start" and "from end" say WHAT the post-wait is counted from, which
        // is the only difference between the two and the thing people get
        // wrong.
        const char* contLabel =
          selectedCue->continueMode == CueContinueMode::AutoContinue ? "from start"
          : selectedCue->continueMode == CueContinueMode::AutoFollow ? "from end"
          : "off";
        drawChoiceRow(sqY, "continue", contLabel,
                      QuickAction::CueContinueCycle,
                      "Off, from start (next cue fires when this one starts) "
                     "or from end (when it finishes)");
        sqY += kInspectorRowStep;

        // Standby: the cue GO will fire. Shows whether THIS cue is the armed
        // one, so the row answers "is it me?" rather than only offering to arm.
        const bool isStandby = sqDeck.standbyIndex >= 0 &&
                               sqDeck.standbyIndex == sqDeck.selectedIndex;
        drawChoiceRow(sqY, "standby", isStandby ? std::string("THIS CUE") : std::string("arm"),
                      QuickAction::CueStandbySet,
                      "Arm this cue as the one GO will fire");
        sqY += kInspectorRowStep;

        // Armed. Sits with the spine because it is about whether the running
        // order fires this cue at all, which is the same question the waits
        // and the continue answer.
        drawChoiceRow(sqY, "armed", selectedCue->armed ? std::string("yes") : std::string("NO"),
                      QuickAction::CueArmToggle,
                      "A disarmed cue stays in the list and does nothing; "
                     "GO steps over it");
        sqY += kInspectorRowStep;

        // Audition. Sits with the spine because it is about whether this cue
        // reaches the room, which is the same question arming answers.
        drawQuickRow(sqY, "audition", QuickAction::AuditionSelected,
                     deckIsAuditioning(project_.focusedDeckIndex)
                       ? std::string("HOLDING OFF AIR")
                       : std::string("look at it"),
                     QuickAction::AuditionSelected, QuickAction::AuditionSelected,
                     true, deckIsAuditioning(project_.focusedDeckIndex),
                     "Play this cue to the preview only; the outputs keep what "
                     "they have");
        sqY += kInspectorRowStep;

        // Preload. Next to audition because both hold a deck off the
        // outputs; they differ only in what happens next.
        drawQuickRow(sqY, "preload", QuickAction::PreloadSelected,
                     deckIsPreloading(project_.focusedDeckIndex)
                       ? std::string("RACKED, WARM")
                       : std::string("rack it"),
                     QuickAction::PreloadSelected, QuickAction::PreloadSelected,
                     true, deckIsPreloading(project_.focusedDeckIndex),
                     "Rack this cue paused and off air so GO starts it with no "
                     "decoder spin-up");
        sqY += kInspectorRowStep;

        // What this deck is about to do, when it is about to do something.
        const double pending = pendingTakeRemaining(deckIndex);
        if (pending >= 0.0) {
          drawInspectorMessageRow(sqY, "waiting " + formatSeconds(pending));
          sqY += kInspectorRowStep;
        }
      }
      finishInspectorSection(sqSection, sqY);
    }

    // AUDIO FX, for any cue that HAS audio -- which is the honest test, and
    // not the cue kind. A video cue with a soundtrack wants a high pass on the
    // room as much as an audio cue does; a silent graphic has nothing for a
    // chain to act on and showing it one would be a section full of controls
    // that cannot do anything.
    //
    // Sits directly under EFFECTS, in the same shape, for the same reason the
    // picture stack sits outside the per-kind chain: a section that belongs to
    // more than one kind cannot live inside a branch.
    if (selectedCue && cueCarriesAudio(*selectedCue)) {
      int afxY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      auto afxSection = beginInspectorSection(afxY, "AUDIO FX",
                                              cueSectionAudioFxOpen_,
                                              QuickAction::CueSectionAudioFxToggle,
                                              "Collapse/expand the cue's audio chain");
      afxY = afxSection.bodyStartY;
      if (cueSectionAudioFxOpen_) {
        afxY = drawAudioEffectRows(afxY, *selectedCue);
      }
      finishInspectorSection(afxSection, afxY);
    }

    // Common metadata belongs outside every per-kind branch.
    if (selectedCue) {
      int metadataY = inspectorSectionBottomMax_ + kInspectorSectionGap;
      metadataY = drawInspectorEditableRow(metadataY, "Comment", selectedCue->comment,
          QuickAction::EditComment, "Comment", pal.fg);
      metadataY = drawInspectorEditableRow(metadataY, "Section", selectedCue->section,
          QuickAction::EditSection, "Section", pal.fg);
      inspectorSectionBottomMax_ = metadataY;
    }

    // TEXT MODE, for any cue kind at all.
    //
    // OUTSIDE the per-kind chain above, deliberately. That chain has one
    // branch per CueKind and each draws its own sections, which is why the
    // first attempt at this -- placed next to the VIDEO SYNTH section -- sat
    // inside the Video branch and never drew for the clip, the pattern or the
    // camera it was written for. The whole point of the effect is that the
    // character grid is no longer tied to one cue kind, so its controls must
    // not be either.
    //
    // Continues from wherever the branch above finished, which is what
    // inspectorSectionBottomMax_ already tracks for the scroll extent.
    if (selectedCue && selectedCue->kind != CueKind::VideoSynth &&
        cueHasTextModeEffect(*selectedCue)) {
      int tmY = inspectorSectionBottomMax_ + kInspectorSectionGap;   // see EFFECTS
      auto tmSection = beginInspectorSection(tmY, "TEXT MODE",
                                             cueSectionVideoSynthOpen_,
                                             QuickAction::CueSectionVideoSynthToggle,
                                             "Collapse/expand the character grid controls");
      tmY = tmSection.bodyStartY;
      if (cueSectionVideoSynthOpen_) {
        tmY = inspDrawTextModeRows(ix, tmY, selectedCue->videoSynth, *selectedCue);
      }
      finishInspectorSection(tmSection, tmY);
    }

    SDL_SetRenderClipRect(controlRenderer_, nullptr);
    int settingsContentLogicalBottom = settingsContentTopY;
    for (size_t i = cueSettingsQuickButtonStartIndex_; i < quickButtons_.size(); ++i) {
      settingsContentLogicalBottom = std::max(
        settingsContentLogicalBottom,
        quickButtons_[i].rect.y + quickButtons_[i].rect.h + cueSettingsScroll_);
    }
    // Sections can end with non-interactive rows (status/message) that push no
    // quickButtons_ — fold in the deepest section bottom so they stay reachable.
    settingsContentLogicalBottom = std::max(
      settingsContentLogicalBottom, inspectorSectionBottomMax_ + cueSettingsScroll_);
    int viewportBottom = cueSettingsViewportRect_.y + cueSettingsViewportRect_.h;
    cueSettingsScrollMax_ = std::max(0, settingsContentLogicalBottom - viewportBottom + 6);
    // WHERE THE EFFECTS SECTION ENDED UP, so a scripted capture can scroll to
    // it instead of guessing a pixel offset. Scripted input does not reach
    // SDL3, and a screenshot of the wrong part of a scrolling panel is how a
    // control ships unlooked-at.
    if (auditSettingsLayout_) {
      std::cerr << "inspector scroll_max=" << cueSettingsScrollMax_
                << " effects_at=" << inspectorEffectsSectionY_
                << " scroll_now=" << cueSettingsScroll_ << std::endl;
    }
    cueSettingsScroll_ = std::clamp(cueSettingsScroll_, 0, cueSettingsScrollMax_);
    if (cueSettingsScrollMax_ > 0 && cueSettingsViewportRect_.h > 10) {
      SDL_Rect rail {
        ctrl.x + kCtrlW - 8,
        cueSettingsViewportRect_.y + 2,
        4,
        cueSettingsViewportRect_.h - 4
      };
      if (deckboy::render::gChrome.enabled) {
        Primitives::drawChrome(controlRenderer_, rail, pal.mid, pal.mid, false, deckboy::render::ChromeRole::Control);
      } else {
        Primitives::fillRect(controlRenderer_, rail, pal.mid);
      }
      int thumbH = std::max(24, (cueSettingsViewportRect_.h * cueSettingsViewportRect_.h) /
                                 std::max(1, cueSettingsViewportRect_.h + cueSettingsScrollMax_));
      thumbH = std::min(thumbH, rail.h);
      int travel = std::max(1, rail.h - thumbH);
      int thumbOffset = static_cast<int>(std::lround(
        static_cast<double>(cueSettingsScroll_) / static_cast<double>(cueSettingsScrollMax_) * travel));
      SDL_Rect thumb {rail.x - 1, rail.y + thumbOffset, rail.w + 2, thumbH};
      if (deckboy::render::gChrome.enabled) {
        Primitives::drawChrome(controlRenderer_, thumb, pal.dark, pal.deep, true, deckboy::render::ChromeRole::Control);
      } else {
        Primitives::drawFramedPanel(controlRenderer_, thumb, pal.dark,
                                    pal.deep, pal.light);
      }
      // GRABBABLE. This was a picture of a scrollbar: it sized itself
      // correctly and moved with the wheel, and nothing in the program
      // handled a press on it -- so the one thing an operator instinctively
      // reaches for on a panel this long did nothing at all.
      //
      // Published for the input layer, widened to something a mouse can
      // actually hit: four pixels is a drawing, not a target.
      cueSettingsScrollRailRect_ = SDL_Rect {rail.x - 6, rail.y,
                                             rail.w + 12, rail.h};
      cueSettingsScrollThumbH_ = thumbH;
    } else {
      cueSettingsScrollRailRect_ = SDL_Rect {0, 0, 0, 0};
    }

    // Progress bar tip
    if (pointInRect(mouseX_, mouseY_, progressBarRect_)) {
      drawHoverTip("Click to seek — drag to scrub", progressBarRect_.x + progressBarRect_.w / 2, progressBarRect_.y);
    }
    // Quick button tips
    for (size_t i = 0; i < quickButtons_.size(); ++i) {
      const auto& qb = quickButtons_[i];
      bool isCueSettingsButton = i >= cueSettingsQuickButtonStartIndex_;
      if (isCueSettingsButton && !pointInRect(mouseX_, mouseY_, cueSettingsViewportRect_)) {
        continue;
      }
      if (!qb.tip.empty() && pointInRect(mouseX_, mouseY_, qb.rect)) {
        drawHoverTip(qb.tip, qb.rect.x + qb.rect.w / 2, qb.rect.y);
        break;
      }
    }
  }
