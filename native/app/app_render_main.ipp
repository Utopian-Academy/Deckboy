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
      return std::max(0.0, deckboy::core::utils::finiteAtofD(forced));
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
    // Moods off (Settings > System > FACE): the same face at every hour.
    const bool mellow = project_.face.moods && isFourTwenty();
    const deckboy::face::Mood faceMood =
      project_.face.moods ? deckboy::face::moodFor(mascotUptimeHours(), mellow) : deckboy::face::Mood {};
    const double mood = faceMood.level;
    if (mellow && !fourTwentyGreeted_ && SDL_GetTicks() < 120000) {
      fourTwentyGreeted_ = true;
      mascotGreeting_ = "Oh hey. It's 4:20. Take it easy.";
      mascotGreetUntilMs_ = SDL_GetTicks() + 7000;
    }

    // THE FACE ITSELF -- the hover, the rock, the blink and the wink, the
    // moods, noticing you, flinching from a poke, leaving -- is worked out in
    // core/face.hpp, so Pocket draws the same face. Here it is drawn.
    deckboy::face::Pokes pokes;   // all zero with Pokes off (app_face.ipp clears them)
    pokes.count = mascotPokes_;
    pokes.atMs = mascotPokeAtMs_;
    pokes.dx = mascotPokeDx_;
    pokes.dy = mascotPokeDy_;
    pokes.hold = mascotHoldReaction_;
    pokes.fleeStartedMs = mascotFleeStartedMs_;
    pokes.pointerX = mascotPointerX_;
    pokes.pointerY = mascotPointerY_;
    const deckboy::face::Frame face =
        deckboy::face::layout({area.x, area.y, area.w, area.h}, nowMs, faceMood, pokes, 18, 64, faceStyle());
    if (face.gone) {
      return;
    }
    const SDL_Color glow = faceInk();   // the theme's ink, or the colour you picked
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
      // WHAT IT TALKS ABOUT, as you set it (app_face.ipp): the tips, your own
      // lines, both in turn, or nothing. Your lines are yours: not translated.
      bool ownLine = false;
      if (project_.face.talk != 0 && (!moodTurn || project_.face.talk != 2)) {
        const auto said = faceLineForTurn(tipIdx, full);
        full = said.first;
        ownLine = said.second;
      }
      // TRANSLATE THE LINE, THEN TYPE IT. Drawing translates what it is given,
      // but what it was given here was half a sentence -- "Press I to im" --
      // which no catalogue has, so the face spoke English in every language.
      // A cypher is the exception: it works letter by letter at draw time
      // already, and applying it twice would undo ROT13.
      if (!ownLine && !deckboy::core::i18n::passthrough() && !deckboy::core::i18n::activeIsCypher()) {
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
    const int chevW = std::min(uiScaled(26), std::max(8, styleBtn.w / 6));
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

        // SOUND: what the crossfader does to the decks' sound, off (both at
        // full), smooth (equal power) or cut (app_dj_mix.ipp).
        {
          const std::string soundText = vjSoundLabel();
          int soundNeed = 0;
          if (fontSmall_) {
            textSizeShown(fontSmall_, "SOUND: smooth", 0, &soundNeed, nullptr);
          }
          const int soundW = std::max(uiScaled(90), soundNeed + uiScaled(16));
          if (x2 + soundW <= rowRight) {
            SDL_Rect soundBtn {x2, row2Y, soundW, row2H};
            drawUIPanel(soundBtn, pal.tile, pal.deep, pal.mid);
            drawCenteredTextSafe(controlRenderer_, fontSmall_, soundBtn, soundText,
                                 vjSoundCurve() != deckboy::core::djmix::Curve::Off ? vjEdge : vjInk);
            quickButtons_.push_back({soundBtn, QuickAction::VjCycleSound,
                                     "What the crossfader does to the sound: off leaves both decks at full, "
                                     "smooth fades with even loudness, cut cuts at the very ends"});
            x2 += soundW + gap2;
          }
        }

        // While a take is held: how long until it goes.
        const double waitLeft = vjTakeWaitSeconds();
        if (vjTake_.pending() && x2 + uiScaled(60) <= rowRight) {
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
    
    // On a laptop's narrow monitor the row's roomy boxes ran into each other
    // and INFO covered LIVE; there each is only as wide as its word.
    // In a long language (LIVE INFO MULTI MASKE VERZERREN) the space round the
    // words goes too, before one of them is covered.
    int hdrRoomy = uiScaled(54 + 70 + 76 + 56 + 40), hdrWords = 0, hdrCount = 0;
    const auto hdrShows = [&](const char* word, bool shown, int roomy) {
      if (!shown) return;
      const int w = measuredTextWidth(fontSmall_, word);
      hdrWords += w;
      ++hdrCount;
      if (roomy > 0) hdrRoomy += std::max(uiScaled(roomy), w + uiScaled(28));
    };
    for (const char* word : {"LIVE", "INFO", "MASK", "WARP"}) hdrShows(word, true, 0);
    hdrShows("DRAW", drawCue() != nullptr, 68);
    hdrShows("MOTION", project_.motionEnabled, 74);
    hdrShows("MULTI", project_.decks.size() > 1, 70);
    hdrShows("ARRANGE", normalizeOutputType(focusedOutput().outputType) == "presenter", 90);
    const bool hdrTight = programMonitorRect.w < hdrRoomy;
    const bool hdrTightest = programMonitorRect.w < hdrWords + hdrCount * uiScaled(16) + uiScaled(12);
    const auto hdrGap = [&](int roomy) { return uiScaled(hdrTightest ? 2 : roomy); };
    const auto hdrWord = [&](const char* word, int least, int padding) {
      const int w = measuredTextWidth(fontSmall_, word);
      // The room left, shared by the words' widths: they ease down a size together.
      if (hdrTightest) return std::min(w + std::max(6, w / 5), w * (programMonitorRect.w - uiScaled(8) - uiScaled(2) * hdrCount) / std::max(1, hdrWords));
      return hdrTight ? w + uiScaled(12) : std::max(uiScaled(least), w + uiScaled(padding));
    };
    // Dominant LIVE badge. Where even the words cannot stand side by side
    // (Greek: 490 px of them in 320) it gives its place to the buttons.
    const bool hdrNoBadge = hdrTightest && hdrWords * 4 / 5 > programMonitorRect.w - uiScaled(8) - uiScaled(2) * hdrCount;
    if (hdrNoBadge) {
      hdrWords -= measuredTextWidth(fontSmall_, "LIVE");
      --hdrCount;
    }
    SDL_Rect liveBadge {programMonitorRect.x + uiScaled(4), programMonitorRect.y + uiScaled(3),
                        hdrNoBadge ? 0 : hdrWord("LIVE", 54, 16),
                        std::max(uiScaled(26), textLineHeight(fontSmall_) + uiScaled(6))};
    if (!hdrNoBadge) {
      drawUIPanel(liveBadge, pal.dark, pal.deep, pal.mid);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, liveBadge, "LIVE", pal.light);
    }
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
    const int hdrPad = hdrGap(8);
    const int hdrWarpW = hdrWord("WARP", 76, 28);
    const int hdrWarpX = programMonitorRect.x + programMonitorRect.w - hdrWarpW - hdrPad;
    // MASK sits flush against WARP: the two edit on the same monitor.
    const int hdrMaskW = hdrWord("MASK", 70, 28);
    const int hdrMaskX = hdrWarpX - hdrMaskW - hdrGap(6);
    const int hdrArrangeW = normalizeOutputType(focusedOutput().outputType) == "presenter"
      ? hdrWord("ARRANGE", 84, 20) : 0;
    const int hdrMultiW = project_.decks.size() > 1 ? hdrWord("MULTI", 66, 16) : 0;
    const int hdrActionsLeft = hdrMaskX - (hdrArrangeW ? hdrArrangeW + hdrGap(6) : 0)
      - (hdrMultiW ? hdrMultiW + hdrGap(4) : 0);
    // Live sparkle — gentle pulsing star when output is active
    if (hasLiveVideo && !hdrNoBadge) {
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
        const int drawW = hdrWord("DRAW", 64, 24);
        warpBtnLeft -= drawW + hdrGap(4);
        drawEditBtnRect_ = SDL_Rect {warpBtnLeft, hdrBtnY, drawW, hdrBtnH};
        const bool drawing = drawEditor_.open;
        drawUIPanel(drawEditBtnRect_, paletteToggleFill(drawing), pal.deep, pal.light);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, drawEditBtnRect_, "DRAW", paletteToggleInk(drawing));
      }
      motionLampRect_ = SDL_Rect {};
      if (project_.motionEnabled) {
        const int lampW = hdrWord("MOTION", 70, 20);
        warpBtnLeft -= lampW + hdrGap(4);
        motionLampRect_ = SDL_Rect {warpBtnLeft, hdrBtnY, lampW, hdrBtnH};
        drawUIPanel(motionLampRect_, SDL_Color {120, 84, 14, 255}, pal.deep, SDL_Color {242, 179, 61, 255});
        drawCenteredTextSafe(controlRenderer_, fontSmall_, motionLampRect_, "MOTION",
                             SDL_Color {255, 228, 160, 255});
      }
      // INFO (app_info_panel.ipp): lit while open; RED while a line is red
      // and the panel is closed (James 2026-12-02).
      {
        const int infoW = hdrWord("INFO", 56, 20);
        warpBtnLeft -= infoW + hdrGap(4);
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
      // And one fewer when they don't: a chip left out reads better than
      // three with their words cut ("SPO..." in a small window).
      while (telemetryCount > 1 && naturalWidths(telemetryCount, true).second > availableTelemetryW) {
        --telemetryCount;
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
        presenterLayoutBtnRect_ = {hdrMaskX - btnW - hdrGap(6), hdrBtnY, btnW, hdrBtnH};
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
    int monitorLabelX = monitorTelemetryEndX + (hasLiveVideo && monitorTelemetryEndX <= liveBadge.x + liveBadge.w ? 16 : uiScaled(8));   // clear of the live star
    {
      int monitorLabelAvailW = std::max(0, infoButtonRect_.x - monitorLabelX - uiScaled(4));   // left of INFO, which it covered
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
      // The nine buttons side by side; on a narrow desk all give way alike,
      // where the last one stood out past the column.
      const double rowGive = std::min(1.0, (innerW - kTBtnGap * 8) /
                                             static_cast<double>(uiScaled(36 + 36 + 42 + 52 + 42 + 36 + 46 * 3)));
      auto drawTCtrl = [&](const std::string& label, int width, QuickAction action,
                           const std::string& tip, UiImageAsset* icon = nullptr) {
        width = static_cast<int>(width * rowGive);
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
      drawTCtrl("|<", uiScaled(36), QuickAction::TransportSkipStart, "skip to start", &uiBtnRerack_);
      drawTCtrl("<<", uiScaled(42), QuickAction::TransportSkipBack, "skip back 10s");
      bool transportPlaying = false;
      if (MediaEngine* eng = focusedMediaEngine()) {
        transportPlaying = (eng->state() == TransportState::Playing);
      }
      // Reflect state: show a pause glyph/icon while playing, play while paused,
      // so the button's meaning is unambiguous.
      drawTCtrl(transportPlaying ? "||" : "\xe2\x96\xba", uiScaled(52), QuickAction::TransportPlayPause,
                transportPlaying ? "Space — pause" : "Space — play",
                transportPlaying ? &uiBtnPause_ : &uiBtnPlay_);
      drawTCtrl(">>", uiScaled(42), QuickAction::TransportSkipForward, "skip forward 10s");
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
      // The keys as they are set now (Settings > Keys), not as somebody
      // remembered them: this said "I/O set trim" long after I had become
      // Import and the two trims had moved to Ctrl.
      const std::string inKey = shortcutKeyOf("set_in"), outKey = shortcutKeyOf("set_out");
      std::string note = timelineCue != activeCue
        ? shownText("selected cue lane  |  TAKE to make it live")
        : inKey.empty() || outKey.empty()
        ? shownText("live lane  |  click or drag to seek")
        : deckboy::core::i18n::format("live lane  |  {1} / {2} set trim  |  click or drag to seek", {inKey, outKey});
      // Whole parts or none: "live lan..." told nobody anything.
      while (measuredWidthIn(fontSmall_, note) > safeTextRect(noteRect).w) {
        const std::size_t bar = note.rfind("  |  ");
        note.resize(bar == std::string::npos ? 0 : bar);
      }
      drawTextSafe(controlRenderer_, fontSmall_, noteRect, note, pal.fg, false);
    }

    renderInspectorBody(inspectorBody);
  }
