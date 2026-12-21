// ============================================================================
// app_render_settings.ipp — Settings modal dialog rendering and actions.
//
// Renders the settings modal (opened by the SETTINGS button or Ctrl+,):
//
//   renderSettingsModal()        — entry point: backdrop, tabs, tab content
//   renderSettingsTabGeneral()   — general settings (project name, BPM, etc.)
//   renderSettingsTabOutput()    — output configuration (resolution, displays)
//   renderSettingsTabNetwork()   — network settings (OSC, Companion, NMC, etc.)
//   renderSettingsTabIntegration() — integration backends (ATEM, NDI, LTC, etc.)
//   handleSettingsAction()       — dispatch button presses by action constant
//
// Settings actions are integer constants (kSettingsAction*) defined in the
// App class. Each button/toggle in the settings UI has a unique action ID.
// When clicked, handleSettingsAction() routes to the appropriate handler.
//
// Current highest action constant: 623 (kSettingsActionOutputAoiBDec).
// New actions should be allocated from 624+.
//
// Part of class App — included inside the class body in main.cpp.
// Do NOT compile this file separately.
// ============================================================================

  // Render the settings modal dialog over the main control window.
  // Shared settings chrome: a cartridge-style "label plate" header — dark
  // plate, light title — so every card/section has one strong, scannable
  // anchor (the old headers were dark-on-light text that blended into the
  // card fill). Geometry contract: the header band occupies the same ~50px
  // the old drawCard used (title ~y+6, subtitle ~y+34), so the hardcoded
  // control offsets inside every card are untouched.
  // AOI pixel-rect view of the focused output's crop fractions. The operator
  // edits X/Y/WIDTH/HEIGHT in pixels of the output raster; storage stays the
  // four edge fractions (serialization untouched).
  struct AoiRectPx {
    int x = 0, y = 0, w = 0, h = 0;
    int rasterW = 0, rasterH = 0;
  };

  // ── On-air indicator ───────────────────────────────────────────────────────
  // A little transmitter that actually transmits: a dot with rings pushing out
  // of it while the stream is live. Motion is the point — a static coloured
  // pill cannot distinguish "connected and sending" from "armed and stalled",
  // which is exactly the moment an operator needs to tell them apart. Colours
  // come from existing theme roles, so it stays legible in all 30 colourways
  // without touching a theme file.
  // activeTint MUST come from the caller's background: settings sections fill
  // with shell_inner (so pal.light reads), but the bottom-bar groups fill with
  // pal.tile, where pal.light is light-on-light and the badge vanishes. That is
  // the chrome contract in CLAUDE.md — structural panels ink with fg, small
  // raised controls with light — and a shared widget has to be told which it is
  // sitting on.
  // Whimsy while you wait. Same shape as the boot console pool: a hand of lines
  // picked from a bigger set, advanced on a timer rather than per frame so it
  // reads instead of strobing.
  static const char* encoderWhimsyLine(Uint64 nowMs) {
    static const char* kLines[] = {
      "reticulating macroblocks",
      "convincing B-frames to leave quietly",
      "teaching pixels to forget",
      "negotiating with the chroma planes",
      "aligning the flux capacitor to GOP boundaries",
      "this one has opinions about colour space",
      "counting keyframes, losing count",
      "politely asking the GPU",
      "rewrapping, restacking, re-something",
      "the gremlins are compressing",
    };
    const int n = static_cast<int>(sizeof(kLines) / sizeof(kLines[0]));
    return kLines[static_cast<int>(nowMs / 3200) % n];
  }

  // The encoder's busy surface: the mascot fronting whatever the queue is
  // chewing through, with a real bar per job. Progress < 0 means ffmpeg has not
  // reported yet (it emits roughly once a second), so that reads as a pulse
  // rather than a misleading 0%.
  void drawEncoderBusyPanel(const SDL_Rect& area, Uint64 nowMs) {
    drawUIPanel(area, pal.dark, pal.deep, pal.mid);
    const int pad = uiScaled(6);
    const int lineH = std::max(uiScaled(16), textLineHeight(fontSmall_));
    // The mascot fronts the queue; job labels and progress stay alongside it.
    SDL_Rect face {area.x + pad, area.y + pad,
                   std::max(uiScaled(164), area.w / 5),
                   area.h - pad * 2 - lineH};
    drawStartupMascot(face, nowMs, "");
    drawCenteredTextSafe(controlRenderer_, fontSmall_,
                         SDL_Rect{area.x + pad, area.y + area.h - lineH - pad / 2,
                                  area.w - pad * 2, lineH},
                         encoderWhimsyLine(nowMs), pal.mid);

    int rx = face.x + face.w + uiScaled(10);
    int rw = area.x + area.w - rx - uiScaled(10);
    int ry = area.y + pad;
    const int rowH = lineH + uiScaled(14);
    int shown = 0;
    const int xW = uiScaled(18);
    for (std::size_t jobIndex = 0; jobIndex < conversionJobs_.size(); ++jobIndex) {
      const auto& job = conversionJobs_[jobIndex];
      if (ry + rowH > face.y + face.h || shown >= 4) {
        break;
      }
      double pct = job.progress ? job.progress->load() : -1.0;
      bool running = job.state == ConversionState::Running;
      std::string head = (running ? "" : (job.held ? "held    " : "queued  ")) + job.label;
      const int pctW = uiScaled(42);
      const int textW = rw - pctW - xW * 3 - uiScaled(12);
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{rx, ry, textW, lineH},
                   ellipsizeToPixelWidth(fontSmall_, head, textW), pal.light);
      // Per-row cancel. Only the first four rows get one, matching what the
      // panel can show; the rest are reachable via CANCEL ALL.
      // Row controls, right to left: cancel, hold/release, move up. Only the
      // first four rows get them, matching what the panel can show; the rest
      // are reachable once these clear.
      SDL_Rect xBtn {rx + rw - xW, ry, xW, lineH};
      drawUIPanel(xBtn, pal.mid, pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, xBtn, "x", pal.light);
      settingsBtns_.push_back({xBtn,
                               kSettingsActionEncoderCancelRowBase + static_cast<int>(jobIndex),
                               running ? "cancel this encode" : "remove from queue"});

      SDL_Rect holdBtn {xBtn.x - xW - uiScaled(3), ry, xW, lineH};
      drawUIPanel(holdBtn, job.held ? pal.light : pal.mid, pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, holdBtn,
                           job.held ? ">" : "=",
                           job.held ? pal.deep : pal.light);
      settingsBtns_.push_back({holdBtn,
                               kSettingsActionEncoderHoldRowBase + static_cast<int>(jobIndex),
                               job.held ? "release this job" : "hold this job"});

      if (jobIndex > 0) {
        SDL_Rect upBtn {holdBtn.x - xW - uiScaled(3), ry, xW, lineH};
        drawUIPanel(upBtn, pal.mid, pal.deep, pal.light);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, upBtn, "^", pal.light);
        settingsBtns_.push_back({upBtn,
                                 kSettingsActionEncoderUpRowBase + static_cast<int>(jobIndex),
                                 "move earlier in the queue"});
      }
      if (pct >= 0.0) {
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{rx + rw - xW * 3 - uiScaled(52), ry, uiScaled(42), lineH},
                     std::to_string(static_cast<int>(pct * 100.0 + 0.5)) + "%", pal.light);
      }
      SDL_Rect bar {rx, ry + lineH + uiScaled(3), rw - xW * 3 - uiScaled(12), uiScaled(8)};
      Primitives::fillRect(controlRenderer_, bar, pal.deep);
      if (pct >= 0.0) {
        SDL_Rect fill {bar.x, bar.y, static_cast<int>(bar.w * std::clamp(pct, 0.0, 1.0)), bar.h};
        Primitives::fillRect(controlRenderer_, fill, pal.light);
      } else if (running) {
        // Indeterminate: a block sliding along the track.
        int bw = std::max(24, bar.w / 6);
        double u = std::fmod(static_cast<double>(nowMs) / 1400.0, 1.0);
        int bx = bar.x + static_cast<int>((bar.w + bw) * u) - bw;
        SDL_Rect fill {std::max(bar.x, bx), bar.y,
                       std::min(bw, bar.x + bar.w - std::max(bar.x, bx)), bar.h};
        if (fill.w > 0) Primitives::fillRect(controlRenderer_, fill, pal.mid);
      }
      ry += rowH;
      ++shown;
    }
    if (static_cast<int>(conversionJobs_.size()) > shown) {
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{rx, ry, rw, 14},
                   "+" + std::to_string(static_cast<int>(conversionJobs_.size()) - shown)
                     + " more queued", pal.mid);
    }
  }

  void drawStreamOnAirBadge(const SDL_Rect& rect, bool configured, bool armed,
                            OutputHealthState health, SDL_Color activeTint) {
    const Uint64 nowMs = SDL_GetTicks();
    const int bx = rect.x + rect.w / 2;
    const int by = rect.y + rect.h / 2;
    const int maxR = std::max(4, std::min(rect.w, rect.h) / 2 - 1);

    SDL_Color tint = pal.mid;                 // configured, idle
    if (!configured) {
      tint = pal.dark;                        // nothing set up yet
    } else if (armed) {
      tint = (health == OutputHealthState::Error ||
              health == OutputHealthState::Recovering) ? pal.deleteBezel : activeTint;
    }

    // Core dot. It breathes while live, so the badge is never fully static.
    int dotR = std::max(2, maxR / 3);
    if (armed) {
      const float breathe = 0.5f + 0.5f * std::sin(static_cast<float>(nowMs) * 0.006f);
      dotR = std::max(2, static_cast<int>(std::lround(dotR * (0.85f + 0.3f * breathe))));
    }
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(controlRenderer_, tint.r, tint.g, tint.b, 255);
    for (int dy = -dotR; dy <= dotR; ++dy) {
      const int span = static_cast<int>(std::lround(std::sqrt(
        std::max(0.0, static_cast<double>(dotR) * dotR - static_cast<double>(dy) * dy))));
      SDL_RenderLine(controlRenderer_, static_cast<float>(bx - span), static_cast<float>(by + dy),
                     static_cast<float>(bx + span), static_cast<float>(by + dy));
    }
    if (!armed) {
      return;
    }
    // Two rings half a cycle apart, fading as they expand. Errors pulse faster —
    // a stream in trouble should feel agitated rather than calm.
    const float speed = (health == OutputHealthState::Error) ? 0.0030f : 0.0016f;
    for (int ring = 0; ring < 2; ++ring) {
      const float phase = std::fmod(static_cast<float>(nowMs) * speed + ring * 0.5f, 1.0f);
      const int r = static_cast<int>(std::lround(dotR + phase * (maxR - dotR)));
      if (r <= dotR) {
        continue;
      }
      const Uint8 alpha = static_cast<Uint8>(std::clamp(
        static_cast<int>(std::lround(210.0f * (1.0f - phase))), 0, 255));
      SDL_SetRenderDrawColor(controlRenderer_, tint.r, tint.g, tint.b, alpha);
      constexpr int kSegments = 24;
      float prevX = 0.0f, prevY = 0.0f;
      for (int s = 0; s <= kSegments; ++s) {
        const float a = static_cast<float>(s) / kSegments * 6.2831853f;
        const float px = static_cast<float>(bx) + std::cos(a) * r;
        const float py = static_cast<float>(by) + std::sin(a) * r;
        if (s > 0) {
          SDL_RenderLine(controlRenderer_, prevX, prevY, px, py);
        }
        prevX = px;
        prevY = py;
      }
    }
  }

  AoiRectPx focusedOutputAoiRectPx() {
    const OutputTarget& ot = focusedOutput();
    auto [rasterW, rasterH] = outputRenderSizeForOutput(project_.focusedOutputIndex);
    AoiRectPx rect;
    rect.rasterW = std::max(16, rasterW);
    rect.rasterH = std::max(16, rasterH);
    rect.x = static_cast<int>(std::lround(std::clamp(ot.aoiLeft, 0.0f, kAoiMaxEdge) * rect.rasterW));
    rect.y = static_cast<int>(std::lround(std::clamp(ot.aoiTop, 0.0f, kAoiMaxEdge) * rect.rasterH));
    rect.w = std::max(1, static_cast<int>(std::lround(
      std::clamp(1.0f - ot.aoiLeft - ot.aoiRight, 0.0f, 1.0f) * rect.rasterW)));
    rect.h = std::max(1, static_cast<int>(std::lround(
      std::clamp(1.0f - ot.aoiTop - ot.aoiBottom, 0.0f, 1.0f) * rect.rasterH)));
    return rect;
  }

  // Standard rasters an operator actually asks for by name. "Full" is the
  // output's own raster and is always first; anything larger than the current
  // raster is filtered out at build time so the list never offers a region the
  // output cannot contain.
  std::vector<std::pair<std::string, std::string>> aoiSizeChoices() {
    AoiRectPx cur = focusedOutputAoiRectPx();
    static const std::array<std::pair<int, int>, 10> kRasters {{
      {3840, 2160}, {2560, 1440}, {1920, 1080}, {1600, 1200}, {1280, 1024},
      {1280, 720}, {1024, 768}, {854, 480}, {800, 600}, {640, 480}
    }};
    std::vector<std::pair<std::string, std::string>> choices;
    choices.push_back({"full", "Full  " + std::to_string(cur.rasterW) + "x"
                                        + std::to_string(cur.rasterH)});
    for (const auto& [w, h] : kRasters) {
      if (w > cur.rasterW || h > cur.rasterH) {
        continue;
      }
      std::string token = std::to_string(w) + "x" + std::to_string(h);
      choices.push_back({token, token});
    }
    // LED TILES AND CABINETS. Square and small, which none of the video
    // rasters above are -- and feeding one tile is exactly what an area of
    // interest is for.
    static const std::array<int, 6> kTiles {{128, 160, 192, 256, 384, 512}};
    for (int side : kTiles) {
      if (side > cur.rasterW || side > cur.rasterH) {
        continue;
      }
      const std::string token = std::to_string(side) + "x" + std::to_string(side);
      choices.push_back({token, token + "  LED tile"});
    }
    // And any size at all. The list cannot hold every panel ever made, and
    // the comment above this control promised a typed size that never existed.
    choices.push_back({"custom", "custom size..."});
    return choices;
  }

  // "256x256", "256*256", "256 256" -- however it is typed. False when it is
  // not two positive numbers.
  static bool parseAoiSizeText(const std::string& text, int& w, int& h) {
    std::string t = text;
    for (char& c : t) {
      if (c == 'x' || c == 'X' || c == '*' || c == ',' || c == '/') {
        c = ' ';
      }
    }
    std::istringstream in(t);
    if (!(in >> w >> h)) {
      return false;
    }
    return w > 0 && h > 0;
  }

  // Resize the AOI about its own centre so picking a smaller raster keeps the
  // region where the operator put it instead of snapping back to a corner.
  void applyFocusedOutputAoiSizeToken(const std::string& token) {
    AoiRectPx cur = focusedOutputAoiRectPx();
    if (token == "full") {
      applyFocusedOutputAoiRectPx(0, 0, cur.rasterW, cur.rasterH);
      triggerToast("area of interest: full raster");
      return;
    }
    if (token == "custom") {
      openInlineTextEditor(
        "settings.aoi_custom", "Region size",
        "width x height in pixels, e.g. 256x256 (of " + std::to_string(cur.rasterW) +
          "x" + std::to_string(cur.rasterH) + ")",
        std::to_string(cur.w) + "x" + std::to_string(cur.h),
        [this](const std::string& value) {
          int w = 0;
          int h = 0;
          if (!parseAoiSizeText(value, w, h)) {
            triggerToast("area of interest: type a size like 256x256");
            return;
          }
          applyFocusedOutputAoiSizeToken(std::to_string(w) + "x" + std::to_string(h));
        });
      return;
    }
    size_t xPos = token.find('x');
    if (xPos == std::string::npos) {
      return;
    }
    try {
      int w = std::stoi(token.substr(0, xPos));
      int h = std::stoi(token.substr(xPos + 1));
      int cxCentre = cur.x + cur.w / 2;
      int cyCentre = cur.y + cur.h / 2;
      applyFocusedOutputAoiRectPx(cxCentre - w / 2, cyCentre - h / 2, w, h);
      // What it BECAME: a size larger than the raster is clamped, and saying
      // the asked-for number would be a toast that lies.
      const AoiRectPx now = focusedOutputAoiRectPx();
      const std::string got = std::to_string(now.w) + "x" + std::to_string(now.h);
      triggerToast("area of interest: " + got +
                   (got == token ? std::string()
                                 : " (asked " + token + ", the raster is " +
                                     std::to_string(now.rasterW) + "x" +
                                     std::to_string(now.rasterH) + ")"));
    } catch (...) {
    }
  }

  void centreFocusedOutputAoi() {
    AoiRectPx cur = focusedOutputAoiRectPx();
    applyFocusedOutputAoiRectPx((cur.rasterW - cur.w) / 2,
                                (cur.rasterH - cur.h) / 2, cur.w, cur.h);
    triggerToast("area of interest: centred");
  }

  void applyFocusedOutputAoiRectPx(int x, int y, int w, int h) {
    OutputTarget& ot = focusedOutputMutable();
    AoiRectPx cur = focusedOutputAoiRectPx();
    // SIXTEEN PIXELS, not 5% of the raster. The 5% floor existed to keep each
    // stored edge inside the edge clamp, and on a 4K output it refused a
    // 128x128 LED tile outright. The edge limit is kept by clamping the
    // POSITION instead, which only bites at the far corners of a huge raster.
    w = std::clamp(w, std::min(16, cur.rasterW), cur.rasterW);
    h = std::clamp(h, std::min(16, cur.rasterH), cur.rasterH);
    const int maxEdgeX = static_cast<int>(kAoiMaxEdge * static_cast<float>(cur.rasterW));
    const int maxEdgeY = static_cast<int>(kAoiMaxEdge * static_cast<float>(cur.rasterH));
    x = std::clamp(x, std::max(0, cur.rasterW - w - maxEdgeX),
                   std::max(0, std::min(cur.rasterW - w, maxEdgeX)));
    y = std::clamp(y, std::max(0, cur.rasterH - h - maxEdgeY),
                   std::max(0, std::min(cur.rasterH - h, maxEdgeY)));
    ot.aoiLeft   = static_cast<float>(x) / static_cast<float>(cur.rasterW);
    ot.aoiRight  = static_cast<float>(cur.rasterW - x - w) / static_cast<float>(cur.rasterW);
    ot.aoiTop    = static_cast<float>(y) / static_cast<float>(cur.rasterH);
    ot.aoiBottom = static_cast<float>(cur.rasterH - y - h) / static_cast<float>(cur.rasterH);
    markProjectDirty();
  }

  void openAoiValueEditor(const char* token, const char* title, int currentPx,
                          std::function<void(int)> applyPx) {
    openInlineTextEditor(token, title, "pixels (of the output raster)",
                         std::to_string(currentPx),
                         [this, applyPx](const std::string& rawValue) {
                           try {
                             applyPx(std::stoi(trim(rawValue)));
                           } catch (...) {
                             triggerToast("aoi: invalid number");
                           }
                         });
  }

  // ── Section header contract ───────────────────────────────────────────────
  // Every titled box in Settings — the System tab's cards and the Video tab's
  // sections — gets its title plate from here, so they are inset from the frame
  // by the same margin and sized from the same font metric. Previously the two
  // had independent geometry (26px plate/fontBase_ vs 22px plate/fontSmall_,
  // both with hardcoded text offsets), which is why headers sat at different
  // heights depending on which tab you were looking at.
  int settingsPlateInset() const { return uiScaled(5); }

  int settingsPlateHeight(TTF_Font* font) const {
    return std::max(uiScaled(20), textLineHeight(font ? font : fontSmall_) + uiScaled(6));
  }

  // Vertical space a titled box spends on its header before body content
  // starts. Callers sizing a section from its row count use this instead of
  // the old hardcoded 32 so the box still fits when the font changes.
  int settingsHeaderHeight(TTF_Font* font) const {
    return settingsPlateInset() + settingsPlateHeight(font) + uiScaled(6);
  }

  SDL_Rect settingsPlateRect(const SDL_Rect& rect, TTF_Font* font) const {
    int inset = settingsPlateInset();
    return SDL_Rect {rect.x + inset, rect.y + inset,
                     std::max(0, rect.w - inset * 2),
                     settingsPlateHeight(font)};
  }

  // Draws the plate and returns it, so callers that need to park a control on
  // the header (the CONNECTED DISPLAYS "IDENTIFY" button) can align to the
  // plate itself instead of guessing an offset from the card frame.
  SDL_Rect drawSettingsPlate(const SDL_Rect& rect, const std::string& title, TTF_Font* font) {
    SDL_Rect plate = settingsPlateRect(rect, font);
    Primitives::drawFramedPanel(controlRenderer_, plate, pal.dark, pal.deep, pal.mid);
    drawTextSafe(controlRenderer_, font ? font : fontSmall_, plate, title, pal.light);
    return plate;
  }

  // Thin scrollbar down the right edge of a scrolling settings viewport, so it
  // is obvious there is more below rather than the tab looking truncated.
  void drawSettingsScrollHint(const SDL_Rect& viewport, int scroll, int scrollMax) {
    if (scrollMax <= 0 || viewport.h <= 0) {
      return;
    }
    int trackW = uiScaled(4);
    SDL_Rect track {viewport.x + viewport.w - trackW - uiScaled(3), viewport.y + uiScaled(3),
                    trackW, viewport.h - uiScaled(6)};
    Primitives::fillRect(controlRenderer_, track, pal.mid);
    double visible = static_cast<double>(viewport.h) / (viewport.h + scrollMax);
    int thumbH = std::max(uiScaled(18), static_cast<int>(track.h * visible));
    int travel = std::max(0, track.h - thumbH);
    int thumbY = track.y + (scrollMax > 0 ? travel * scroll / scrollMax : 0);
    Primitives::fillRect(controlRenderer_, SDL_Rect{track.x, thumbY, track.w, thumbH}, pal.deep);
  }

  // ── ONE QUESTION PER ROW ────────────────────────────────────────────────
  //
  // The house shape for every settings card: the question on the left, the
  // control that answers it on the right, one per row. It reads as a sentence
  // and it puts every control on the page at the same x, which is most of what
  // "consistent" means when somebody glances at a panel they have not opened
  // in a month.
  //
  // Before this, the same page mixed three shapes -- full-width pills whose
  // own label carried the question ("HOVER TIPS ON"), bare buttons whose
  // meaning came from position, and label-above-control pairs. Each is fine on
  // its own; together they mean the eye has to work out the grammar of every
  // card separately.
  //
  // Returns the rect for the control and advances y. The label is drawn in the
  // soft ink because it is a caption, not a thing you press.
  SDL_Rect settingsRow(int bodyX, int bodyW, int& y, int rowH,
                       const std::string& label, int gap) {
    const SDL_Rect control =
      settingsRowIn(SDL_Rect{bodyX, y, bodyW, rowH}, label);
    y += rowH + gap;
    return control;
  }

  // The same split, applied to a row a LAYOUT has already handed out.
  //
  // The Video Outputs tab stacks its rows with VerticalLayout rather than by
  // advancing a y, so without this it could not use the house shape at all --
  // which is why it was the one tab where the question lived inside the
  // control ("Hardware Display: Display 1: VG279QM") instead of beside it.
  SDL_Rect settingsRowIn(const SDL_Rect& row, const std::string& label) {
    const int labelW = std::max(uiScaled(92), row.w * 2 / 5);
    const int ctlX = row.x + labelW + uiScaled(8);
    const int ctlW = std::max(uiScaled(72), row.x + row.w - ctlX);
    // pal.fg, not pal.fgSoft. "Secondary ink" is for text that supports
    // something else; the label IS the question, and at 2.44:1 the soft role
    // was the least readable thing on the card.
    drawTextSafe(controlRenderer_, fontSmall_,
                 SDL_Rect{row.x, row.y, labelW, row.h}, label, pal.fg);
    return SDL_Rect{ctlX, row.y, ctlW, row.h};
  }

  // The one way a VALUE is shown on a settings page: a framed well with the
  // current answer in it. Pressing it is how you change it, whether that opens
  // a dropdown, a text prompt or a cycle -- which of those it is belongs to the
  // handler, not to the way it looks.
  //
  // Uniform on purpose. When a value that opens a dropdown looks different from
  // a value that opens a prompt, an operator has to learn which controls are
  // which instead of learning what they do.
  void drawUIValueControl(const SDL_Rect& rect, const std::string& value) {
    // pal.light + pal.deep, which CLAUDE.md names as the pairing for a SMALL
    // RAISED CONTROL and which is the only one here that measures. Filled with
    // pal.mid it read 2.07:1 against its own ink -- below every readability
    // floor there is, and the reason the values on this page were hard work.
    Primitives::drawFramedPanel(controlRenderer_, rect, pal.light, pal.deep, pal.mid);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, rect,
                         value.empty() ? std::string("--") : value, pal.deep);
  }

  // ── ON IS BRIGHT, OFF IS FLAT ───────────────────────────────────────────
  //
  // The one way a switch is shown anywhere in settings. State reads as the
  // BRIGHTNESS OF THE FILL, and the ink stays dark on light in both states.
  //
  // It used to invert -- a dark fill with light ink for the lit state -- which
  // measured 2.21:1 and made the switched-ON controls the hardest to read on
  // the page, which is exactly backwards. That was fixed on one tab and the
  // other five kept their own copies of the old one, each written out again as
  // a lambda, so the same switch looked like two different controls depending
  // on which tab you found it on.
  void drawSettingsToggle(const SDL_Rect& rect, bool on,
                          const std::string& onLabel,
                          const std::string& offLabel) {
    Primitives::drawFramedPanel(controlRenderer_, rect,
                                paletteToggleFill(on),
                                pal.deep, on ? pal.mid : pal.light);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, rect,
                         on ? onLabel : offLabel,
                         paletteToggleInk(on));
  }

  // The same decision for a control that is SELECTED rather than switched on --
  // a chip in a row of chips, a look, an action that is currently armed. Same
  // roles, so "this one is the live one" reads the same wherever it appears.
  void drawSettingsStateFill(const SDL_Rect& rect, bool on) {
    drawUIPanel(rect, paletteToggleFill(on), pal.deep,
                on ? pal.mid : pal.light);
  }

  // The ink that goes on drawSettingsStateFill, so a caller cannot pair a lit
  // fill with the ink for a flat one.
  SDL_Color settingsStateInk(bool on) const { return paletteToggleInk(on); }

  // A NUMBER YOU NUDGE, laid out inside ONE ROW'S control rect.
  //
  // Minus, the value, plus. Steppers used to be written out wherever they were
  // needed, each choosing its own widths, so two of them on the same card did
  // not line up with each other or with anything else. Handed a row's control
  // rect, a stepper now ends where every other control on the card ends.
  // Returns the value box between the two steps, for a row that also
  // clicks there.
  SDL_Rect drawSettingsStepper(const SDL_Rect& rect, const std::string& value,
                               int decAction, int incAction, const char* tag,
                               const char* decGlyph = "-", const char* incGlyph = "+") {
    const int stepW = std::clamp(rect.w / 5, uiScaled(22), uiScaled(34));
    const SDL_Rect dec {rect.x, rect.y, stepW, rect.h};
    const SDL_Rect inc {rect.x + rect.w - stepW, rect.y, stepW, rect.h};
    const SDL_Rect val {dec.x + stepW + uiScaled(4), rect.y,
                        std::max(uiScaled(36), rect.w - stepW * 2 - uiScaled(8)),
                        rect.h};
    drawSettingsStateFill(dec, false);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, dec, decGlyph, settingsStateInk(false));
    settingsBtns_.push_back({dec, decAction, std::string(tag) + "_dec"});
    drawUIValueControl(val, value);
    drawSettingsStateFill(inc, false);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, inc, incGlyph, settingsStateInk(false));
    settingsBtns_.push_back({inc, incAction, std::string(tag) + "_inc"});
    return val;
  }

  // The settings page's row metrics, for card functions drawn outside the
  // renderer's own scope. The same formulas as its sPad/sGap/sLineH/sRowH/
  // sCardHeaderH, or a card drawn here would not line up with its neighbours.
  struct SettingsMetrics {
    int pad = 0;
    int gap = 0;
    int lineH = 0;
    int rowH = 0;
    int cardHeaderH = 0;
  };
  SettingsMetrics settingsMetrics() {
    SettingsMetrics m;
    m.pad = uiScaled(8);
    m.gap = uiScaled(6);
    m.lineH = std::max(uiScaled(16), textLineHeight(fontSmall_));
    m.rowH = std::max(uiScaled(24), textLineHeight(fontSmall_) + uiScaled(9));
    m.cardHeaderH = settingsHeaderHeight(fontBase_) + m.lineH + m.gap;
    return m;
  }

  // ── OUTPUTS AND PATCH (Settings > Audio) ────────────────────────────────
  //
  // The approved design (Audio board, "Named outputs and a patch"): outputs
  // are named once, playlists send to names, and a crosspoint is a level in
  // dB or off -- click to cycle, drag to set.

  int namedOutputsCardH() {
    const SettingsMetrics m = settingsMetrics();
    const int rows = static_cast<int>(project_.namedAudioOutputs.size());
    // the hint, a row per output, + ADD AN OUTPUT
    return m.cardHeaderH + m.pad + m.lineH + (rows + 1) * (m.rowH + m.gap);
  }

  int patchPlaylistCount() const {
    int count = 0;
    for (const Deck& deck : project_.decks) {
      if (!deck.isMasterDeck) ++count;
    }
    return count;
  }

  int patchCardH() {
    const SettingsMetrics m = settingsMetrics();
    if (project_.namedAudioOutputs.empty()) {
      return m.cardHeaderH + m.pad + m.lineH;
    }
    // the outputs' names, a row per playlist, the hint
    return m.cardHeaderH + m.pad + m.lineH + m.gap + patchPlaylistCount() * (m.rowH + m.gap) + m.lineH;
  }

  void drawNamedOutputsCard(const SDL_Rect& rect) {
    const SettingsMetrics m = settingsMetrics();
    drawSettingsCard(rect, "OUTPUTS", "channels on your interfaces, by name");
    const int x = rect.x + m.pad;
    const int w = rect.w - m.pad * 2;
    int y = rect.y + m.cardHeaderH;
    drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {x, y, w, m.lineH},
                 "Name a channel or a pair once. Playlists send to the name, so a different "
                 "interface means changing the names here, not every cue.",
                 pal.inkSoft);
    y += m.lineH + m.gap;
    const int gap = uiScaled(6);
    const int nameW = std::clamp(w / 6, uiScaled(110), uiScaled(190));
    const int chW = std::clamp(w / 8, uiScaled(110), uiScaled(150));
    const int pairW = std::clamp(w / 14, uiScaled(64), uiScaled(84));
    const int xW = std::max(uiScaled(28), m.rowH);
    const int statusW = std::clamp(w / 5, uiScaled(120), uiScaled(260));
    const int devW = std::max(uiScaled(80), w - nameW - chW - pairW - xW - statusW - gap * 5);
    for (std::size_t i = 0; i < project_.namedAudioOutputs.size(); ++i) {
      const NamedAudioOutput named = project_.namedAudioOutputs[i];
      const int base = kSettingsActionNamedOutputRowBase + static_cast<int>(i) * 6;
      int at = x;
      const SDL_Rect nameBtn {at, y, nameW, m.rowH};
      drawUIValueControl(nameBtn, named.name);
      settingsBtns_.push_back({nameBtn, base, "named_output_name"});
      at += nameW + gap;
      const SDL_Rect devBtn {at, y, devW, m.rowH};
      drawUIDropdownValue(devBtn, namedOutputDeviceLabel(named), "settings.named_output_device");
      settingsBtns_.push_back({devBtn, base + 1, "named_output_device"});
      at += devW + gap;
      drawSettingsStepper(SDL_Rect {at, y, chW, m.rowH}, namedOutputChannelsLabel(named),
                          base + 2, base + 3, "named_output_channels");
      at += chW + gap;
      const SDL_Rect pairBtn {at, y, pairW, m.rowH};
      drawUIValueControl(pairBtn, named.width >= 2 ? "PAIR" : "ONE");   // a choice, not a switch
      settingsBtns_.push_back({pairBtn, base + 4, "named_output_width"});
      at += pairW + gap;
      // WHY NOT, where it is not: a missing interface leaves its name
      // unpatched and says so rather than sending somewhere else.
      const NamedOutputReach reach = namedOutputReach(named);
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {at, y, statusW, m.rowH},
                   reach.reachable ? std::string("ok") : "unpatched: " + reach.why,
                   reach.reachable ? pal.inkSoft : paletteNotice(true).border);
      const SDL_Rect remove {x + w - xW, y, xW, m.rowH};
      drawSettingsStateFill(remove, false);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, remove, "x", settingsStateInk(false));
      settingsBtns_.push_back({remove, base + 5, "named_output_remove"});
      y += m.rowH + m.gap;
    }
    const bool full = static_cast<int>(project_.namedAudioOutputs.size()) >= kMaxNamedAudioOutputs;
    const SDL_Rect addBtn {x, y, nameW + gap + devW, m.rowH};
    drawSettingsStateFill(addBtn, false);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, addBtn, "+ ADD AN OUTPUT",
                         full ? pal.inkSoft : settingsStateInk(false));
    settingsBtns_.push_back({addBtn, kSettingsActionNamedOutputAdd, "named_output_add"});
  }

  void drawPatchCard(const SDL_Rect& rect, const SDL_Rect& viewport) {
    const SettingsMetrics m = settingsMetrics();
    drawSettingsCard(rect, "PATCH", "playlists into the named outputs");
    const int x = rect.x + m.pad;
    const int w = rect.w - m.pad * 2;
    int y = rect.y + m.cardHeaderH;
    const int outputs = static_cast<int>(project_.namedAudioOutputs.size());
    if (outputs == 0) {
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {x, y, w, m.lineH},
                   "Add an output above, then send playlists to it here.", pal.inkSoft);
      return;
    }
    const int gap = uiScaled(4);
    const int labelW = std::clamp(w / 5, uiScaled(120), uiScaled(220));
    // Wide enough for a name like PRESS FEED at the label size, where there
    // is room; a squeezed heading would be smaller than its neighbours.
    const int cellW = std::max(uiScaled(40), std::min(uiScaled(140), (w - labelW) / outputs - gap));
    // The names across the top. One that cannot be reached is in the warning
    // colour, so a crosspoint into it is not mistaken for one that sounds.
    std::vector<bool> reachable(static_cast<std::size_t>(outputs));
    for (int o = 0; o < outputs; ++o) {
      const NamedAudioOutput& named = project_.namedAudioOutputs[static_cast<std::size_t>(o)];
      reachable[static_cast<std::size_t>(o)] = namedOutputReach(named).reachable;
      drawCenteredTextSafe(controlRenderer_, fontSmall_,
                           SDL_Rect {x + labelW + o * (cellW + gap), y, cellW, m.lineH}, named.name,
                           reachable[static_cast<std::size_t>(o)] ? pal.fg : paletteNotice(true).border);
    }
    y += m.lineH + m.gap;
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      const Deck& deck = project_.decks[static_cast<std::size_t>(d)];
      if (deck.isMasterDeck) continue;
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {x, y, labelW - gap, m.rowH}, deckLabel(d), pal.fg);
      for (int o = 0; o < outputs; ++o) {
        const NamedAudioOutput& named = project_.namedAudioOutputs[static_cast<std::size_t>(o)];
        const AudioPatchPoint* point = audioPatchPoint(deck, named.name);
        const SDL_Rect cell {x + labelW + o * (cellW + gap), y, cellW, m.rowH};
        drawSettingsStateFill(cell, point != nullptr);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, cell,
                             point ? audioPatchLevelLabel(point->gainDb) : std::string("off"),
                             settingsStateInk(point != nullptr));
        settingsBtns_.push_back({cell, kSettingsActionPatchCellBase + d * kMaxNamedAudioOutputs + o,
                                 "patch_" + std::to_string(d + 1) + "_" + named.name});
        SDL_Rect visible {};
        if (SDL_GetRectIntersection(&cell, &viewport, &visible)) {
          settingsPatchCells_.push_back({cell, d, o});
        }
      }
      y += m.rowH + m.gap;
    }
    drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {x, y, w, m.lineH},
                 "Click a crosspoint to walk it: off, 0, -3, -6, -12 dB. Drag it sideways for any level. "
                 "A playlist with none plays to its own device.",
                 pal.inkSoft);
  }

  // Click: off -> 0 -> -3 -> -6 -> -12 -> off, the steps the cue matrix walks.
  void cyclePatchCell(int deckIndex, int output) {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size()) || output < 0 ||
        output >= static_cast<int>(project_.namedAudioOutputs.size())) {
      return;
    }
    const std::string& name = project_.namedAudioOutputs[static_cast<std::size_t>(output)].name;
    const AudioPatchPoint* point = audioPatchPoint(project_.decks[static_cast<std::size_t>(deckIndex)], name);
    std::optional<float> next;
    if (!point)                      next = 0.0f;
    else if (point->gainDb > -1.5f)  next = -3.0f;
    else if (point->gainDb > -4.5f)  next = -6.0f;
    else if (point->gainDb > -9.0f)  next = -12.0f;
    setAudioPatchPoint(deckIndex, name, next);
    triggerToast(deckLabel(deckIndex) + " -> " + name + ": " +
                 (next ? audioPatchLevelLabel(*next) + " dB" : std::string("off")));
  }

  // DRAG TO SET. Taken on the press, before the settings click; a press that
  // never moves is a click, decided on the release.
  bool beginPatchScrub(int x, int y) {
    for (const PatchCellHit& hit : settingsPatchCells_) {
      if (!pointInRect(x, y, hit.rect)) continue;
      if (hit.output >= static_cast<int>(project_.namedAudioOutputs.size())) return false;
      const AudioPatchPoint* point = audioPatchPoint(
        project_.decks[static_cast<std::size_t>(hit.deck)],
        project_.namedAudioOutputs[static_cast<std::size_t>(hit.output)].name);
      patchScrub_ = PatchScrub {};
      patchScrub_.active = true;
      patchScrub_.deck = hit.deck;
      patchScrub_.output = hit.output;
      patchScrub_.startX = x;
      patchScrub_.startY = y;
      // An OFF crosspoint comes up from the bottom, like a fader.
      patchScrub_.startDb = point ? point->gainDb : kAudioPatchMinDb;
      return true;
    }
    return false;
  }

  void updatePatchScrub(int x, int y) {
    // Right or up is louder; a dB for every four pixels (sixteen with shift).
    const int travel = (x - patchScrub_.startX) - (y - patchScrub_.startY);
    if (!patchScrub_.moved && std::abs(travel) < 5) return;
    patchScrub_.moved = true;
    const bool fine = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
    const float db = std::clamp(std::round(patchScrub_.startDb + static_cast<float>(travel) / (fine ? 16.0f : 4.0f)),
                                kAudioPatchMinDb, kAudioPatchMaxDb);
    if (patchScrub_.output < static_cast<int>(project_.namedAudioOutputs.size())) {
      setAudioPatchPoint(patchScrub_.deck,
                         project_.namedAudioOutputs[static_cast<std::size_t>(patchScrub_.output)].name, db);
    }
  }

  void endPatchScrub() {
    if (!patchScrub_.active) return;
    const PatchScrub done = patchScrub_;
    patchScrub_ = PatchScrub {};
    if (!done.moved) {
      cyclePatchCell(done.deck, done.output);
    }
  }

  void drawSettingsCard(const SDL_Rect& rect, const std::string& title,
                        const std::string& subtitle = std::string()) {
    // Every card records where it is, so the layout audit can tell a control
    // that overflowed its card from one that merely sits near the edge. A card
    // is the thing a control is supposed to stay inside; without knowing where
    // they are, "hidden behind something" is only checkable control-to-control,
    // and the REMOTE CONTROL pill that spilled under the OSC card was neither.
    if (auditSettingsLayout_) {
      settingsCards_.push_back({rect, title});
    }
    Primitives::drawFramedPanel(controlRenderer_, rect, pal.shellInner, pal.deep, pal.light);
    SDL_Rect plate = drawSettingsPlate(rect, title, fontBase_);
    if (!subtitle.empty()) {
      int subH = std::max(uiScaled(14), textLineHeight(fontSmall_));
      int subInset = settingsPlateInset() + uiScaled(7);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect {rect.x + subInset, plate.y + plate.h + uiScaled(4),
                             std::max(0, rect.w - subInset * 2), subH},
                   subtitle, pal.inkSoft);
    }
  }

  void renderSettingsModal() {
    if (!settingsOpen_) return;
    int width = 0, height = 0;
    SDL_GetWindowSize(controlWindow_, &width, &height);

    // Dim backdrop
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(controlRenderer_, 0, 0, 0, 160);
    SDL_Rect full {0, 0, width, height};
    SDL_RenderFillRect(controlRenderer_, &full);
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);

    // Modal panel
    SDL_Rect modal = settingsModalRect();
    Primitives::drawFramedPanel(controlRenderer_, modal, pal.shellInner, pal.deep, pal.shellOuter);

    // Title — pixel face for the Game Boy read
    TTF_Font* modalTitleFont = fontPixel_ ? fontPixel_ : fontBase_;
    int titleH = std::max(uiScaled(28), textLineHeight(modalTitleFont) + uiScaled(4));
    drawTextSafe(controlRenderer_, modalTitleFont,
                 SDL_Rect {modal.x + uiScaled(16), modal.y + uiScaled(8),
                           modal.w - uiScaled(64), titleH},
                 "SETTINGS", pal.fg);

    // Close button [X]
    int closeW = uiScaled(34);
    int closeH = uiScaled(30);
    settingsCloseBtn_ = {modal.x + modal.w - closeW - uiScaled(8), modal.y + uiScaled(6),
                         closeW, closeH};
    Primitives::drawFramedPanel(controlRenderer_, settingsCloseBtn_, pal.mid, pal.deep, pal.light);
    drawCenteredText(controlRenderer_, fontSmall_, "X", pal.deep, settingsCloseBtn_);

    // Tab bar — cartridge-shelf tabs: the active tab is full height and
    // "plugged in" (a joint bar bridges it to the content frame); inactive
    // tabs sit recessed. One glance shows where you are. Tabs size to their
    // labels (with a shared floor) so nothing ellipsizes.
    const int kTabH = std::max(uiScaled(40), textLineHeight(fontSmall_) + uiScaled(18));
    const int kTabGap = uiScaled(6);
    int tabY = modal.y + std::max(uiScaled(44), titleH + uiScaled(12));
    settingsBtns_.clear();
    settingsPatchCells_.clear();
    // By number, shown in this order: Control (6, 2026-11-29) sits after Audio
    // without renumbering the tabs every check and --settings already use.
    const std::vector<std::string> tabs {"System", "Audio", "Network", "Video Outputs", "About", "Encoder", "Control"};
    static constexpr int kTabOrder[] = {0, 1, 6, 2, 3, 4, 5};
    int tabX = modal.x + uiScaled(16);
    for (const int t : kTabOrder) {
      bool active = (t == settingsTab_);
      int recess = active ? 0 : uiScaled(6);
      int labelW = 0;
      int labelH = 0;
      if (fontSmall_) {
        textSizeShown(fontSmall_, tabs[t].c_str(), 0, &labelW, &labelH);
      }
      int tabW = std::max(uiScaled(88), labelW + uiScaled(24));
      SDL_Rect tab {tabX, tabY + recess, tabW, kTabH - recess};
      if (deckboy::render::gChrome.enabled) {
        SDL_Rect face = tab;
        if (active) face.h += uiScaled(8);
        Primitives::drawChrome(controlRenderer_, face, active ? pal.dark : pal.light,
                               pal.deep, active, deckboy::render::ChromeRole::Control);
      } else {
        Primitives::drawFramedPanel(controlRenderer_, tab, active ? pal.dark : pal.light,
                                    pal.deep, active ? pal.light : pal.mid);
      }
      drawCenteredTextSafe(controlRenderer_, fontSmall_, tab, tabs[t],
                           active ? pal.light : pal.deep);
      if (active && !deckboy::render::gChrome.enabled) {
        SDL_Rect joint {tab.x + 2, tab.y + tab.h - 2, tab.w - 4, uiScaled(8)};
        Primitives::fillRect(controlRenderer_, joint, pal.dark);
      }
      settingsBtns_.push_back({tab, 100 + t, tabs[t]});
      // The update download's busy critter (the UPDATES card, System tab)
      // only marks busy while that card is the one actually being drawn --
      // which stops the instant the operator switches to a different tab to
      // keep working while a download that can take minutes runs, which is
      // the ordinary way anyone would use it. Same id as the card's own
      // markBusy call below, so this is the SAME critter relocating to the
      // System tab itself rather than a second one: whichever call runs
      // last in a frame wins, so viewing the card places it there, and
      // viewing any other tab leaves it here instead of letting it vanish.
      if (t == 0 && updateCheckRunning_.load()) {
        markBusy("update", nullptr, tab);
      }
      tabX += tabW + kTabGap;
    }
    // LEARN THE BASICS, at the far end of the tab row so it is on every page
    // of MENU: the tour's way back in once the startup screen has gone.
    {
      const int learnW = std::max(uiScaled(150), measuredTextWidth(fontSmall_, "LEARN THE BASICS") + uiScaled(28));
      const int learnX = modal.x + modal.w - uiScaled(16) - learnW;
      if (learnX > tabX) {
        SDL_Rect learn {learnX, tabY + uiScaled(6), learnW, kTabH - uiScaled(6)};
        Primitives::drawFramedPanel(controlRenderer_, learn, pal.deep, pal.deep, pal.mid);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, learn, "LEARN THE BASICS", pal.light);
        settingsBtns_.push_back({learn, kSettingsActionLearnBasics, "LEARN THE BASICS"});
        // LESSONS (part two) beside it, where there is room.
        const int lessonsW = std::max(uiScaled(96), measuredTextWidth(fontSmall_, "LESSONS") + uiScaled(28));
        const int lessonsX = learnX - uiScaled(8) - lessonsW;
        if (lessonsX > tabX) {
          SDL_Rect lessons {lessonsX, tabY + uiScaled(6), lessonsW, kTabH - uiScaled(6)};
          Primitives::drawFramedPanel(controlRenderer_, lessons, pal.deep, pal.deep, pal.mid);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, lessons, "LESSONS", pal.light);
          settingsBtns_.push_back({lessons, kSettingsActionLessons, "LESSONS"});
        }
      }
    }

    // Content area — tile fill so it reads as a dark frame on terminal themes
    // (= screen_light on light themes, unchanged). All content sits inside
    // cards, so nothing draws text directly on this frame.
    int contentTop = tabY + kTabH + uiScaled(10);
    SDL_Rect content {modal.x + uiScaled(16), contentTop, modal.w - uiScaled(32),
                      std::max(uiScaled(80), modal.y + modal.h - contentTop - uiScaled(16))};
    Primitives::drawFramedPanel(controlRenderer_, content, pal.tile, pal.deep, pal.mid);

    int cx = content.x + uiScaled(12), cy = content.y + uiScaled(10);
    // THE ON-BODY INK ROLES, not the panel colour.
    //
    // Every card and the About masthead are filled with pal.shellInner, and
    // this took its ink from pal.deep -- which IS a panel background. On a
    // light theme deep happens to be dark and it reads; on a dark-cased theme
    // it is dark ink on a dark panel. Reported on game-and-watch, where the
    // About page came out unreadable.
    //
    // pal.fg exists for exactly this: on-body text ink, bright on terminal
    // themes and EQUAL TO deep on light ones -- so light themes are unchanged
    // to the pixel and dark ones stop hiding their own text. Same fix as the
    // dialogs got in v0.79.3, applied to the page that was missed. A theme
    // role, not a renderer hack.
    SDL_Color ink = pal.fg;
    SDL_Color soft = pal.fgSoft;

    // ── Shared layout metrics for every tab ─────────────────────────────────
    // Rows are sized from the font and every constant goes through uiScaled(),
    // so chrome grows with the type instead of staying at 1x and letting labels
    // collide. At uiScale 1.0 these reduce to the values the tabs were
    // originally authored with, so the 1x layout is unchanged.
    const int sPad = uiScaled(8);
    const int sGap = uiScaled(6);
    const int sLineH = std::max(uiScaled(16), textLineHeight(fontSmall_));
    const int sRowH = std::max(uiScaled(24), textLineHeight(fontSmall_) + uiScaled(9));
    const int sTallH = std::max(uiScaled(30), textLineHeight(fontSmall_) + uiScaled(15));
    const int sChipH = std::max(uiScaled(22), textLineHeight(fontSmall_) + uiScaled(7));
    // Header plate + the one-line subtitle the cards carry.
    const int sCardHeaderH = settingsHeaderHeight(fontBase_) + sLineH + sGap;
    auto cardBodyY = [&](const SDL_Rect& card) { return card.y + sCardHeaderH; };
    auto cardBodyX = [&](const SDL_Rect& card) { return card.x + sPad; };
    auto cardBodyW = [&](const SDL_Rect& card) { return card.w - sPad * 2; };
    // A card's height, from the list of rows it is about to draw.
    //
    // Card heights used to be arithmetic -- "sTallH * 2 + sRowH * 4 + sGap * 5"
    // -- written once at the top of a tab and the rows themselves written
    // eighty lines further down. The two drift: APPEARANCE has now been a row
    // short twice (when Pocket 3 arrived, and again when HOVER TIPS and MIAMI
    // CURSOR did), and a card that is shorter than its contents draws the next
    // card straight over its last control. Passing the row heights in the
    // order they are drawn makes the size and the layout the same statement.
    auto stackH = [&](std::initializer_list<int> rows) {
      int h = sCardHeaderH + sPad;
      bool first = true;
      for (int r : rows) {
        if (!first) h += sGap;
        h += r;
        first = false;
      }
      return h;
    };

    if (settingsTab_ == 0) {
      const Deck& tcDeck = focusedDeck();
      auto drawPillToggle = [&](const SDL_Rect& rect, bool on, const std::string& onLabel, const std::string& offLabel) {
        drawSettingsToggle(rect, on, onLabel, offLabel);
      };

      auto drawCard = [&](const SDL_Rect& rect, const std::string& title, const std::string& subtitle = std::string()) {
        drawSettingsCard(rect, title, subtitle);
      };

      // Card heights are computed from their contents rather than being magic
      // numbers, so a taller font pushes the card out instead of overflowing it.
      int colGap = uiScaled(12);
      int colH = content.h - uiScaled(20);
      // The same margin on BOTH sides. The columns were sized from content.w
      // less one margin, so the right column ran to the frame's edge -- under
      // the scroll track -- while the left one sat 12px in.
      int leftW = std::max(uiScaled(320), (content.w - uiScaled(24) - colGap) / 2);
      int rightW = std::max(uiScaled(320), content.w - uiScaled(24) - colGap - leftW);
      int kCardGap = uiScaled(10);

      // APPEARANCE, in the order it is laid out below: theme, SFX, hover tips,
      // Miami cursor, mascot, creatures, UI scale, Pocket 3. Eight rows, and
      // the list says so instead of an arithmetic expression that has to be
      // kept in step by hand -- it was not, twice: the arithmetic still said
      // four standard rows after hover tips and the Miami cursor were added, so
      // SAFETY / TIMECODE was drawn across the bottom of the UI Scale picker.
      // Theme picker, LANGUAGE picker, sfx, tips, cursor, mascot, creatures,
      // ui-scale picker, pocket preset. The language row was added to the card
      // without being added here, so the card kept its old height and the last
      // control drifted across the edge into SAFETY / TIMECODE below -- which
      // is the same way this card ended up a row short once before.
      // Twelve rows, every one the same height now that they all follow the
      // label-and-control shape: theme, language, sound effects, lesson
      // voices, hover tips, Miami cursor, splash, beast mode, creatures,
      // clock, UI scale, Pocket 3. LESSON VOICES arrived without its row
      // here, so Pocket 3 / touch hung off the card's bottom (James,
      // 2026-11-23) -- the third time this card has been a row short.
      int appearanceH = stackH({sRowH, sRowH, sRowH, sRowH, sRowH, sRowH,
                                sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH});
      int safetyH = stackH({sRowH, sRowH, sRowH, sRowH});
      // SHOW FLOW: vj mode, jump mode, global crossfade, TAKE selects next,
      // the Space key, double-GO guard, panic profile, panic now. Eight rows, one each.
      int flowH = stackH({sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH});
      int cueToolsH = sCardHeaderH + sLineH * 2 + sGap + sRowH + sPad;
      int prefsH = stackH({sRowH, sLineH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH});
      // One toggle, one row of two buttons, one status line. Counted rather
      // than guessed: a card whose height does not match what it draws is how
      // the APPEARANCE card ended up a row short once.
      int updateH = stackH({sRowH, sRowH, sLineH});
      // RECORDING: one line naming the destination, one row of two buttons.
      // The destination has always been settable, but only from Video Outputs
      // — nobody looks for "where do my recordings go" under the tab about
      // display routing. It is mirrored here rather than moved, so the control
      // sits beside the RECORD button's own tab AND where people look first.
      int recordH = stackH({sLineH, sRowH, sRowH});
      // A line for the folder in use and a row for the two buttons -- the same
      // shape as RECORDING, because it is the same kind of setting.
      int watchH = stackH({sLineH, sRowH});
      // DEFAULTS: where new shows start, the two buttons, and the line that
      // says the open show is not what they change.
      int defaultsH = stackH({sRowH, sRowH, sRowH, sRowH, sLineH, sLineH});

      // At large UI scales the cards are genuinely taller than the window can
      // show, so the tab scrolls rather than silently cropping the bottom card.
      // At 1x nothing overflows and the scroll is inert.
      int leftNeeded = appearanceH + kCardGap + defaultsH + kCardGap + safetyH + kCardGap + flowH;
      // WATCH FOLDER is the fifth card in this column (cueTools, prefs,
      // update, record, watch) but was missing from this sum -- the scroll
      // range stopped exactly watchH short, so the card drew (watchRect was
      // computed correctly) but nothing could ever scroll far enough to
      // reach it. Reported as "watch folders ... cut off and unable to
      // scroll".
      int rightNeeded = cueToolsH + kCardGap + prefsH + kCardGap + updateH +
                        kCardGap + recordH + kCardGap + watchH;
      // A NEAR MISS IS TAKEN OUT OF THE GAPS, not given a scrollbar. A page
      // that scrolls by four pixels reads as broken: the whole tab moves a
      // hair and nothing new comes into view. When closing the gaps between
      // cards (down to a floor that still separates them) is enough to fit,
      // that is what happens; only a real overflow scrolls.
      {
        const int leftFixed = appearanceH + defaultsH + safetyH + flowH;
        const int rightFixed = cueToolsH + prefsH + updateH + recordH;
        const int floorGap = uiScaled(3);
        const int needed = std::max(leftFixed + 3 * kCardGap, rightFixed + 3 * kCardGap);
        if (needed > colH) {
          const int fitGap = std::min((colH - leftFixed) / 3, (colH - rightFixed) / 3);
          if (fitGap >= floorGap) {
            kCardGap = std::min(kCardGap, fitGap);
            leftNeeded = leftFixed + 3 * kCardGap;
            rightNeeded = rightFixed + 3 * kCardGap;
          }
        }
      }
      // MEASURED, not predicted. These heights are hand-computed constants
      // that must match the controls laid out under them, and when one of
      // them was too small the control that fell outside its card could not be
      // scrolled to either -- the same number produced both faults. The
      // measurement taken while drawing the previous frame wins whenever it is
      // larger, so a stale constant can make a card look cramped but can never
      // put a control out of reach. One frame of lag, which nobody can see.
      settingsSystemScrollMax_ = std::max(
        0, std::max(std::max(leftNeeded, rightNeeded),
                    settingsSystemDrawnH_) - colH);
      settingsSystemScroll_ = std::clamp(settingsSystemScroll_, 0, settingsSystemScrollMax_);
      settingsSystemViewport_ = content;
      // Rebuilt below as the columns are drawn. Read one line above, before
      // this reset, which is what gives the measurement its one-frame lag.
      settingsSystemDrawnH_ = 0;
      bool systemScrolls = settingsSystemScrollMax_ > 0;
      int colTop = cy - settingsSystemScroll_;

      SDL_Rect leftCol {cx, colTop, leftW, colH};
      SDL_Rect rightCol {cx + leftW + colGap, colTop, rightW, colH};

      // Keep cards inside the content frame while scrolled.
      SDL_Rect previousSettingsClip {};
      bool hadSettingsClip = SDL_RenderClipEnabled(controlRenderer_) == true;
      if (hadSettingsClip) {
        SDL_GetRenderClipRect(controlRenderer_, &previousSettingsClip);
      }
      SDL_SetRenderClipRect(controlRenderer_, &content);
      const std::size_t systemButtonStart = settingsBtns_.size();

      int leftY = leftCol.y;
      SDL_Rect appearanceRect {leftCol.x, leftY, leftCol.w, appearanceH};
      leftY += appearanceRect.h + kCardGap;
      SDL_Rect defaultsRect {leftCol.x, leftY, leftCol.w, defaultsH};
      leftY += defaultsRect.h + kCardGap;
      SDL_Rect safetyRect {leftCol.x, leftY, leftCol.w, safetyH};
      leftY += safetyRect.h + kCardGap;
      SDL_Rect flowRect {leftCol.x, leftY, leftCol.w,
                         systemScrolls ? flowH
                                       : std::max(flowH, leftCol.y + leftCol.h - leftY)};

      int rightY = rightCol.y;
      SDL_Rect cueToolsRect {rightCol.x, rightY, rightCol.w, cueToolsH};
      rightY += cueToolsRect.h + kCardGap;
      SDL_Rect prefsRect {rightCol.x, rightY, rightCol.w, prefsH};
      rightY += prefsRect.h + kCardGap;
      SDL_Rect updateRect {rightCol.x, rightY, rightCol.w, updateH};
      rightY += updateRect.h + kCardGap;
      SDL_Rect recordRect {rightCol.x, rightY, rightCol.w, recordH};
      rightY += recordRect.h + kCardGap;
      SDL_Rect watchRect {rightCol.x, rightY, rightCol.w,
                          systemScrolls ? watchH
                                        : std::max(watchH, rightCol.y + rightCol.h - rightY)};

      drawCard(appearanceRect, "APPEARANCE", "Theme and operator feedback");
      std::string themeName = currentThemeName_.empty() ? "gameboy" : currentThemeName_;
      int appY = cardBodyY(appearanceRect);
      const int appX = cardBodyX(appearanceRect);
      const int appW = cardBodyW(appearanceRect);
      SDL_Rect themeBtn = settingsRow(appX, appW, appY, sRowH, "Theme", sGap);
      drawUIValueControl(themeBtn, themeName);
      settingsBtns_.push_back({themeBtn, kSettingsActionThemeDropdown, "theme"});
      // THE LAYOUT, under the theme and apart from it (James 2026-11-24: "a
      // seperate subsection of themes"): where things go, not how they look.
      SDL_Rect layoutBtn = settingsRow(appX, appW, appY, sRowH, "Layout", sGap);
      {
        std::string shown = "Classic";
        for (const auto& c : deskLayoutChoices()) if (c.first == project_.deskLayout) shown = c.second;
        drawUIValueControl(layoutBtn, shown);
      }
      settingsBtns_.push_back({layoutBtn, kSettingsActionLayoutDropdown, "Where the desk's pieces go: Classic, Operator..."});
      // Beside the theme, because it is the same kind of decision: what this
      // desk looks and reads like to whoever is standing at it.
      // THE WAY BACK, and it is never translated.
      //
      // Pick a language you cannot read -- or a cypher, which is the whole
      // point of a cypher -- and every label that could tell you how to undo it
      // is also in that language. So this one is drawn raw, in English, always,
      // and it is next to the control that got you here rather than three menus
      // away. Small, because it is an exit and not a feature.
      const int panicW = uiScaled(58);
      SDL_Rect langRow = settingsRow(appX, appW, appY, sRowH, "Language", sGap);
      SDL_Rect langBtn {langRow.x, langRow.y,
                        std::max(uiScaled(60), langRow.w - panicW - sGap), sRowH};
      SDL_Rect panicBtn {langBtn.x + langBtn.w + sGap, langRow.y, panicW, sRowH};
      drawUIValueControl(langBtn, deckboy::core::i18n::activeName());
      settingsBtns_.push_back({langBtn, kSettingsActionLanguageDropdown, "language"});
      Primitives::drawFramedPanel(controlRenderer_, panicBtn, pal.mid, pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, panicBtn, "Help!", ink,
                           /*localise=*/false);
      settingsBtns_.push_back({panicBtn, kSettingsActionLanguagePanic, "language_panic"});
      // One question per row from here down; see settingsRow. The pills used to
      // carry the question in their own label ("HOVER TIPS ON"), which meant
      // every control on the card was a different width of sentence and the
      // eye had nothing to line up on.
      SDL_Rect sfxBtn = settingsRow(appX, appW, appY, sRowH, "Sound effects", sGap);
      drawPillToggle(sfxBtn, project_.uiSoundsEnabled, "ON", "OFF");
      settingsBtns_.push_back({sfxBtn, 201, "sfx_toggle"});
      // How the lesson characters speak. Beside the sound effects: the same
      // kind of choice, and the same button is on every lesson card.
      SDL_Rect voiceBtn = settingsRow(appX, appW, appY, sRowH, "Lesson voices", sGap);
      drawUIValueControl(voiceBtn, lessonVoiceName());
      settingsBtns_.push_back({voiceBtn, kSettingsActionLessonVoice, "lesson_voice"});
      // Hover tips. Beside SFX because they are the same kind of decision:
      // helpful while you are learning the desk, noise once you know it.
      SDL_Rect tipsBtn = settingsRow(appX, appW, appY, sRowH, "Hover tips", sGap);
      drawPillToggle(tipsBtn, project_.hoverTipsEnabled, "ON", "OFF");
      settingsBtns_.push_back({tipsBtn, kSettingsActionHoverTipsToggle, "hover_tips_toggle"});
      // A picture at the left of each playlist row (app_thumbnails.ipp).
      SDL_Rect picturesBtn = settingsRow(appX, appW, appY, sRowH, "Row pictures", sGap);
      drawPillToggle(picturesBtn, project_.rowPicturesEnabled, "ON", "OFF");
      settingsBtns_.push_back({picturesBtn, kSettingsActionRowPicturesToggle, "row_pictures_toggle"});
      // The pointer, beside the tips: both are "what the desk shows you while
      // you are looking for something", and both are taste.
      SDL_Rect cursorBtn = settingsRow(appX, appW, appY, sRowH, "Miami cursor", sGap);
      drawPillToggle(cursorBtn, project_.miamiCursorEnabled, "ON", "OFF");
      settingsBtns_.push_back({cursorBtn, kSettingsActionMiamiCursorToggle, "miami_cursor_toggle"});
      // The boot splash: shown, or straight to the deck. Stored in the old
      // splashCharacter field ("none" = off) so every saved show still loads.
      SDL_Rect splashBtn = settingsRow(appX, appW, appY, sRowH, "Splash", sGap);
      drawPillToggle(splashBtn, project_.splashCharacter != "none", "ON", "OFF");
      settingsBtns_.push_back({splashBtn, kSettingsActionSplashToggle, "splash_toggle"});
      // Beast mode. James, 2026-11-05: no payoff, "it's funnier if you're not
      // sure if it's doing anything at all". It is saved and it changes
      // nothing. Do not wire it to anything, and do not "fix" it.
      SDL_Rect beastBtn = settingsRow(appX, appW, appY, sRowH, "Beast mode", sGap);
      drawPillToggle(beastBtn, project_.beastMode, "ON", "OFF");
      settingsBtns_.push_back({beastBtn, kSettingsActionBeastModeToggle, "beast_mode_toggle"});
      // The theme's creatures. ALWAYS shown, even on a theme that has none.
      //
      // It was hidden in that case at first, on the "no control for something
      // that cannot happen" rule -- but this is a global PREFERENCE, not a
      // control over the current theme. Hiding it means an operator on the
      // default look, which deliberately has no animals, cannot find the
      // switch to decide about them before changing theme; and a setting that
      // appears and disappears as you browse themes is worse than one that is
      // simply always there.
      SDL_Rect critterBtn = settingsRow(appX, appW, appY, sRowH, "Creatures", sGap);
      // Three states, one button: off, out only when no output is live, or
      // out regardless. The middle one is the default and the safe one; the
      // last exists because an operator who always has an output armed would
      // otherwise never see them at all.
      drawPillToggle(critterBtn, project_.creaturesEnabled,
                     project_.creaturesWhileLive ? "ALWAYS" : "WHEN IDLE",
                     "OFF");
      settingsBtns_.push_back({critterBtn, kSettingsActionCreaturesToggle,
                               "creatures_toggle"});

      // ── THE WALL CLOCK ────────────────────────────────────────────────
      //
      // Off by default. It sits beside the other operator-feedback switches
      // because that is what it is: nothing about the show changes, the
      // operator just gets told the time.
      // "Eddie's Clock", James's name for it.
      SDL_Rect clockBtn = settingsRow(appX, appW, appY, sRowH, "Eddie's Clock", sGap);
      const std::string clockMode =
        project_.clockMode.empty() ? std::string("off") : project_.clockMode;
      drawPillToggle(clockBtn, clockMode != "off",
                     clockMode == "analog" ? "ANALOG"
                       : (clockMode == "12h" ? "12 HOUR" : "24 HOUR"),
                     "OFF");
      settingsBtns_.push_back({clockBtn, kSettingsActionClockCycle, "clock_cycle"});
      // UI scale dropdown — multiplies every font point size at load, and (as
      // of v0.81.0) the settings chrome scales with it too.
      SDL_Rect scaleBtn = settingsRow(appX, appW, appY, sRowH, "UI scale", sGap);
      // Says what it is DOING, not what is stored: "0.00x" would be nonsense
      // on a button and tells the operator nothing about how big the desk is.
      char scaleLabel[40];
      if (project_.uiScale > 0.01 &&
          std::abs(effectiveUiScale() - project_.uiScale) > 0.001) {
        // Chosen, and held smaller because the window cannot hold it. Both
        // numbers, or the operator sees the desk shrink under a setting that
        // says it did not.
        snprintf(scaleLabel, sizeof(scaleLabel), "%.2fx  fit %.2fx",
                 project_.uiScale, effectiveUiScale());
      } else if (project_.uiScale > 0.01) {
        snprintf(scaleLabel, sizeof(scaleLabel), "%.2fx", project_.uiScale);
      } else {
        snprintf(scaleLabel, sizeof(scaleLabel), "auto  %.2fx", effectiveUiScale());
      }
      drawUIValueControl(scaleBtn, scaleLabel);
      settingsBtns_.push_back({scaleBtn, kSettingsActionUiScaleDropdown, "ui_scale"});
      // Pocket 3 preset — one-click ergonomic bundle for the GPD Pocket 3
      // and other small high-DPI handhelds. Pushes uiScale to 2.0 and
      // refreshes fonts. Tap to apply; tap again to revert to 1.0.
      bool pocketActive = std::abs(project_.uiScale - 2.0) < 0.01 &&
                          project_.interactionMode == "touch";
      SDL_Rect pocketBtn =
        settingsRow(appX, appW, appY, sRowH, "Pocket 3 / touch", sGap);
      drawPillToggle(pocketBtn, pocketActive, "ON", "OFF");
      settingsBtns_.push_back({pocketBtn, kSettingsActionPocket3Preset, "pocket3_preset"});

      // What APPEARANCE actually used, measured at the point its last control
      // was placed. Compared against the card it was given so an overflow
      // cannot silently clip.
      // appY has already stepped past the last row AND its gap, so the card's
      // bottom is one gap back up plus the padding -- not a whole row further
      // down, which is what this measured before.
      settingsSystemDrawnH_ = std::max(
        settingsSystemDrawnH_,
        (appY - sGap + sPad) - colTop);

      drawCard(safetyRect, "SAFETY / TIMECODE", "Emergency fade and sync behavior");
      // Four questions, four rows, same shape as APPEARANCE above it. It used
      // to be two rows of mixed parts -- a bare stepper under a caption, a
      // full-width pill whose own label carried the question, and a second
      // stepper at a different width beside a toggle -- so nothing on the card
      // lined up with anything else on it, let alone with the card above.
      const int safetyX = cardBodyX(safetyRect);
      const int safetyW = cardBodyW(safetyRect);
      int safetyY = cardBodyY(safetyRect);

      char panicFadeBuf[32];
      snprintf(panicFadeBuf, sizeof(panicFadeBuf), "%.1fs", project_.panicFadeSeconds);
      drawSettingsStepper(
        settingsRow(safetyX, safetyW, safetyY, sRowH, "Panic fade", sGap),
        panicFadeBuf, 208, 209, "panic_fade");

      SDL_Rect panicRestoreBtn =
        settingsRow(safetyX, safetyW, safetyY, sRowH, "Auto restore", sGap);
      drawPillToggle(panicRestoreBtn, project_.panicAutoRestore, "ON", "OFF");
      settingsBtns_.push_back({panicRestoreBtn, 212, "panic_restore_toggle"});

      SDL_Rect tcJamBtn =
        settingsRow(safetyX, safetyW, safetyY, sRowH, "Timecode jam sync", sGap);
      drawPillToggle(tcJamBtn, tcDeck.timecodeJamSyncEnabled, "ON", "OFF");
      settingsBtns_.push_back({tcJamBtn, 213, "tc_jam_toggle"});

      char tcFwBuf[32];
      snprintf(tcFwBuf, sizeof(tcFwBuf), "%.1fs", tcDeck.timecodeFreewheelSeconds);
      drawSettingsStepper(
        settingsRow(safetyX, safetyW, safetyY, sRowH, "Freewheel", sGap),
        tcFwBuf, 214, 215, "tc_freewheel");

      drawCard(flowRect, "SHOW FLOW", "Global jump and panic behavior");
      // Five questions, five rows. VJ MODE sits at the top because everything
      // else in this card describes how the deck behaves and this one decides
      // how many decks there are -- it changes what the application IS.
      const int flowX = cardBodyX(flowRect);
      const int flowW = cardBodyW(flowRect);
      int flowY = cardBodyY(flowRect);

      SDL_Rect vjModeBtn =
        settingsRow(flowX, flowW, flowY, sRowH, "VJ mode (two decks)", sGap);
      drawPillToggle(vjModeBtn, project_.vjModeEnabled, "ON", "OFF");
      settingsBtns_.push_back({vjModeBtn, kSettingsActionVjModeToggle, "vj_mode"});

      SDL_Rect jumpModeBtn =
        settingsRow(flowX, flowW, flowY, sRowH, "Jump mode", sGap);
      drawUIValueControl(jumpModeBtn, jumpModeLabelFromToken(project_.jumpMode));
      settingsBtns_.push_back({jumpModeBtn, 203, "jump_mode"});

      SDL_Rect jumpTransBtn =
        settingsRow(flowX, flowW, flowY, sRowH, "Global crossfade", sGap);
      drawPillToggle(jumpTransBtn, project_.jumpTransitionEnabled, "ON", "OFF");
      settingsBtns_.push_back({jumpTransBtn, 204, "jump_transition"});

      SDL_Rect takeNextBtn =
        settingsRow(flowX, flowW, flowY, sRowH, "TAKE selects next", sGap);
      drawPillToggle(takeNextBtn, project_.takeSelectsNext, "ON", "OFF");
      settingsBtns_.push_back({takeNextBtn, kSettingsActionTakeSelectsNext,
                               "After a TAKE the next cue is selected, so the next TAKE plays it"});

      SDL_Rect spaceBtn =
        settingsRow(flowX, flowW, flowY, sRowH, "Space key", sGap);
      drawPillToggle(spaceBtn, project_.spaceTakes, "TAKE", "PLAY/PAUSE");
      settingsBtns_.push_back({spaceBtn, kSettingsActionSpaceTakes,
                               "TAKE: Space takes the selected cue, as Enter does, and Shift+Space plays and pauses. "
                               "PLAY/PAUSE: Space plays and pauses"});

      SDL_Rect goGuardBtn =
        settingsRow(flowX, flowW, flowY, sRowH, "Double-GO guard", sGap);
      drawUIValueControl(goGuardBtn, project_.goGuardMs <= 0 ? std::string("OFF")
                                                           : std::to_string(project_.goGuardMs) + " ms");
      settingsBtns_.push_back({goGuardBtn, kSettingsActionGoGuardCycle,
                               "A second GO on the same deck this soon after the first is ignored: "
                               "a bounced clicker or a nervous double tap. OFF, 250, 500 or 1000 ms"});

      drawSettingsStepper(
        settingsRow(flowX, flowW, flowY, sRowH, "Panic profile", sGap),
        panicProfileLabelFromToken(project_.panicProfile),
        205, 206, "panic_profile", "<", ">");

      SDL_Rect panicRunBtn =
        settingsRow(flowX, flowW, flowY, sRowH, "Panic now", sGap);
      drawSettingsStateFill(panicRunBtn, false);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, panicRunBtn, "RUN PANIC",
                           settingsStateInk(false));
      settingsBtns_.push_back({panicRunBtn, 207, "panic_run"});

      drawCard(cueToolsRect, "CUE TOOLS", "Find from the playlist, not from a modal");
      const int cueX = cardBodyX(cueToolsRect);
      const int cueW = cardBodyW(cueToolsRect);
      const int cueToolsLine1Y = cardBodyY(cueToolsRect);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{cueX, cueToolsLine1Y, cueW, sLineH},
                   "Use Ctrl+F or type a cue id/number to search.", soft);
      const int cueToolsLine2Y = cueToolsLine1Y + sLineH;
      std::string findStatus = "find: none";
      if (!lastCueFindToken_.empty() && !lastCueFindMatches_.empty()) {
        int cursor = std::clamp(lastCueFindCursor_, 0, static_cast<int>(lastCueFindMatches_.size()) - 1);
        findStatus = "find \"" + lastCueFindToken_ + "\" " + std::to_string(cursor + 1) + "/" + std::to_string(lastCueFindMatches_.size());
      }
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{cueX, cueToolsLine2Y, cueW, sLineH},
                   findStatus, soft);
      int cueToolsY = cueToolsLine2Y + sLineH + sGap;
      SDL_Rect renumberBtn =
        settingsRow(cueX, cueW, cueToolsY, sRowH, "Cue numbers", sGap);
      drawSettingsStateFill(renumberBtn, false);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, renumberBtn, "RENUMBER...",
                           settingsStateInk(false));
      settingsBtns_.push_back({renumberBtn, 221, "cue_renumber"});

      drawCard(prefsRect, "PLAYLIST PREFERENCES", "Defaults for newly created cues");
      // Seven questions, seven rows. This was six full-width pills in a 2x3
      // grid, each carrying its own question ("PAUSE BEGIN OFF"), which meant
      // the eye had to read the whole pill to find out what it was about and
      // then read it again to find out what it said. The question is now on
      // the left with the rest of them and the answer is just ON or OFF.
      const Deck& prefDeck = focusedDeck();
      const int prefsX = cardBodyX(prefsRect);
      const int prefsW = cardBodyW(prefsRect);
      int prefsY = cardBodyY(prefsRect);

      SDL_Rect prefsEditBtn =
        settingsRow(prefsX, prefsW, prefsY, sRowH, "Timebase / start / fade", sGap);
      drawSettingsStateFill(prefsEditBtn, false);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, prefsEditBtn, "EDIT...",
                           settingsStateInk(false));
      settingsBtns_.push_back({prefsEditBtn, kSettingsActionPlaylistPrefsEdit, "playlist_prefs_edit"});

      std::string prefSummary = "tc " + playlistTimebaseLabel(prefDeck.playlistTimebaseFps)
        + "  start " + formatTimecode(prefDeck.playlistStartOffsetSeconds, prefDeck.playlistTimebaseFps)
        + "  fade " + formatSeconds(prefDeck.playlistDefaultCueFadeSeconds)
        + "  still " + formatSeconds(prefDeck.playlistDefaultStillDurationSeconds);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{prefsX, prefsY, prefsW, sLineH}, prefSummary, soft);
      prefsY += sLineH + sGap;

      // question, field, action id, tag -- one line each, so adding a default
      // is adding a row rather than re-deriving a grid.
      struct PrefToggle {
        const char* label;
        bool on;
        int action;
        const char* tag;
      };
      const PrefToggle prefToggles[] = {
        {"Loop",        prefDeck.playlistDefaultLoop,
         kSettingsActionPlaylistDefaultLoopToggle,          "playlist_default_loop"},
        {"Fade in",     prefDeck.playlistDefaultFadeInEnabled,
         kSettingsActionPlaylistDefaultFadeInToggle,        "playlist_default_fadein"},
        {"Fade out",    prefDeck.playlistDefaultFadeOutEnabled,
         kSettingsActionPlaylistDefaultFadeOutToggle,       "playlist_default_fadeout"},
        {"Audio",       prefDeck.playlistDefaultAudioEnabled,
         kSettingsActionPlaylistDefaultAudioToggle,         "playlist_default_audio"},
        {"Pause at start", prefDeck.playlistDefaultPauseAtBeginning,
         kSettingsActionPlaylistDefaultPauseBeginToggle,    "playlist_default_pausebegin"},
        {"Pause at end",   prefDeck.playlistDefaultPauseAtEnd,
         kSettingsActionPlaylistDefaultPauseEndToggle,      "playlist_default_pauseend"},
        {"Transition to next", prefDeck.playlistDefaultTransitionToNext,
         kSettingsActionPlaylistDefaultNextTransitionToggle,"playlist_default_nexttrans"},
      };
      for (const PrefToggle& t : prefToggles) {
        SDL_Rect row = settingsRow(prefsX, prefsW, prefsY, sRowH, t.label, sGap);
        drawPillToggle(row, t.on, "ON", "OFF");
        settingsBtns_.push_back({row, t.action, t.tag});
      }

      // DEFAULTS. What NEW starts from: this show's setup without its cues,
      // once saved here, or factory settings. Nothing on this card touches the
      // show that is open, and the card says so three times over: "Back to
      // factory settings / RESET DEFAULTS" read as a reset of the open show,
      // when all it ever did was delete the saved file (roadmap).
      drawCard(defaultsRect, "DEFAULTS", "What NEW starts from, never this show");
      {
        const int defX = cardBodyX(defaultsRect);
        const int defW = cardBodyW(defaultsRect);
        int defY = cardBodyY(defaultsRect);
        const bool mine = haveShowDefaults();
        SDL_Rect from = settingsRow(defX, defW, defY, sRowH, "New shows start from", sGap);
        drawSettingsStateFill(from, mine);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, from,
                             mine ? "my defaults, saved " + showDefaultsSavedLabel()
                                  : std::string("factory settings"),
                             settingsStateInk(mine));
        SDL_Rect save = settingsRow(defX, defW, defY, sRowH, "This show's setup, no cues", sGap);
        drawSettingsStateFill(save, false);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, save, "SAVE AS MY DEFAULTS",
                             settingsStateInk(false));
        settingsBtns_.push_back({save, kSettingsActionDefaultsSave, "defaults_save"});
        // Armed between the two presses, so the second one is asked for where
        // the first one was made, not only in a toast.
        const bool forgetArmed = mine && SDL_GetTicks() <= pendingDefaultsResetUntilMs_;
        SDL_Rect forget = settingsRow(defX, defW, defY, sRowH, "Start NEW from factory", sGap);
        drawSettingsStateFill(forget, forgetArmed);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, forget,
                             forgetArmed ? "PRESS AGAIN TO FORGET" : "FORGET MY DEFAULTS",
                             mine ? settingsStateInk(forgetArmed) : pal.inkSoft);
        settingsBtns_.push_back({forget, kSettingsActionDefaultsReset, "defaults_reset"});
        // DESK SETTINGS (James 2026-11-28): the theme, language, sounds, scale
        // and the rest of isDeskSettingKey are this computer's. No show
        // carries them, so NEW and OPEN leave them as they are; this puts
        // them back to factory.
        const bool deskArmed = SDL_GetTicks() <= pendingDeskResetUntilMs_;
        SDL_Rect desk = settingsRow(defX, defW, defY, sRowH, "This computer's settings", sGap);
        drawSettingsStateFill(desk, deskArmed);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, desk,
                             deskArmed ? "PRESS AGAIN TO RESET" : "RESET DESK SETTINGS",
                             settingsStateInk(deskArmed));
        settingsBtns_.push_back({desk, kSettingsActionDeskSettingsReset, "desk_settings_reset"});
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{defX, defY, defW, sLineH},
                     "Nothing here changes the show that is open.", pal.inkSoft);
        defY += sLineH;
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{defX, defY, defW, sLineH},
                     "Theme, language, sounds and scale are this computer's: a show never changes them.",
                     pal.inkSoft);
      }

      // UPDATES. Off by default and deliberately so: this is the only
      // connection Deckboy opens outward of its own accord, and a machine on a
      // venue's network should do nothing nobody asked it to. Checking never
      // installs; installing is the button below it, and it refuses while
      // anything is live.
      drawCard(updateRect, "UPDATES", "Ask GitHub; never installs on its own");
      const int updX = cardBodyX(updateRect);
      const int updW = cardBodyW(updateRect);
      int updY = cardBodyY(updateRect);
      SDL_Rect updToggle =
        settingsRow(updX, updW, updY, sRowH, "Check at startup", sGap);
      drawPillToggle(updToggle, project_.updateCheckEnabled, "ON", "OFF");
      settingsBtns_.push_back({updToggle, kSettingsActionUpdateCheckToggle, "update_check_toggle"});

      std::string updateLine;
      bool updateReady = false;
      {
        std::lock_guard<std::mutex> lock(updateMutex_);
        updateLine = updateStatus_;
        updateReady = !updateReadyInstaller_.empty();
      }
      // The two actions share one row, on the same right edge as every other
      // control on the card rather than spanning the card's full width.
      const SDL_Rect updActionRow =
        settingsRow(updX, updW, updY, sRowH, "Check for one now", sGap);
      const int updHalf = (updActionRow.w - sGap) / 2;
      SDL_Rect updCheckBtn {updActionRow.x, updActionRow.y, updHalf, sRowH};
      SDL_Rect updActBtn {updActionRow.x + updHalf + sGap, updActionRow.y,
                          updActionRow.w - updHalf - sGap, sRowH};
      // An update that is working says so HERE, where the operator pressed.
      // The status line existed already but reads as static text, and "is it
      // downloading or has it hung" was the question it failed to answer.
      //
      // ASKED, NOT SNIFFED. This used to search the operator-facing status
      // text for "download" or "checking" -- so "download failed" and
      // "download was incomplete" matched too, and the animal kept scurrying
      // over an operation that had finished and failed. updateCheckRunning_
      // is true for exactly the span of a check or a download and for nothing
      // else.
      if (updateCheckRunning_.load()) {
        markBusy("update", nullptr, updActionRow);
      }
      drawSettingsStateFill(updCheckBtn, false);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, updCheckBtn, "CHECK NOW",
                           settingsStateInk(false));
      settingsBtns_.push_back({updCheckBtn, kSettingsActionUpdateCheckNow, "update_check_now"});
      // One button that changes what it offers: nothing to fetch until a check
      // has found something, and nothing to install until a fetch has finished.
      const bool updateOffered = !updateLine.empty() &&
        updateLine.find("available") != std::string::npos;
      drawSettingsStateFill(updActBtn, updateReady || updateOffered);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, updActBtn,
                       // One label on all three platforms, because all
                       // three now do the same four things: download, install,
                       // relaunch, delete the installer. This used to read
                       // INSTALL off Windows, over a comment explaining that a
                       // macOS asset is a .dmg to drag and a Linux one an
                       // AppImage to place by hand -- true when it was
                       // written, and untrue since runDownloadedUpdate grew a
                       // real arm for each platform. A menu that describes an
                       // older version of the program is its own kind of bug.
                       updateInstallStage_ != UpdateInstallStage::None ? "INSTALLING..."
                         : updateReady ? "INSTALL & RESTART" : "DOWNLOAD",
                       (updateReady || updateOffered) ? settingsStateInk(true)
                                                      : pal.inkSoft);
      settingsBtns_.push_back({updActBtn,
                               updateReady ? kSettingsActionUpdateInstall
                                           : kSettingsActionUpdateDownload,
                               "update_action"});
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{updX, updY, updW, sLineH},
                   updateLine.empty()
                     ? std::string("running ") + deckboy::core::version::kVersionTag
                     : updateLine,
                   pal.inkSoft);

      // RECORDING. The same destination control the Video Outputs tab carries,
      // mirrored where an operator actually goes looking for it. Both drive
      // project_.recordingDir through the same two actions, so there is one
      // setting with two doors rather than two settings to disagree.
      drawCard(recordRect, "RECORDING", "Where RECORD writes the programme");
      const int recX = cardBodyX(recordRect);
      const int recW = cardBodyW(recordRect);
      int recY = cardBodyY(recordRect);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{recX, recY, recW, sLineH},
                   ellipsizeToPixelWidth(fontSmall_, recordingDirLabel(), recW),
                   pal.inkSoft);
      recY += sLineH + sGap;
      // A set destination lights the FOLDER button, the way an armed control
      // reads on every other card.
      const SDL_Rect recRow = settingsRow(recX, recW, recY, sRowH, "Destination", sGap);
      const int recHalf = (recRow.w - sGap) / 2;
      SDL_Rect recPick {recRow.x, recRow.y, recHalf, sRowH};
      SDL_Rect recClear {recRow.x + recHalf + sGap, recRow.y, recRow.w - recHalf - sGap, sRowH};
      drawSettingsStateFill(recPick, !project_.recordingDir.empty());
      drawCenteredTextSafe(controlRenderer_, fontSmall_, recPick, "FOLDER...",
                           settingsStateInk(!project_.recordingDir.empty()));
      settingsBtns_.push_back({recPick, kSettingsActionRecordDirPick, "record_dir_pick"});
      drawSettingsStateFill(recClear, false);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, recClear, "DEFAULT",
                           settingsStateInk(false));
      settingsBtns_.push_back({recClear, kSettingsActionRecordDirClear, "record_dir_clear"});
      // RENDER TO FILE: the same programme drawn frame by frame, not recorded.
      // (settingsRow above already stepped recY past the Destination row; a
      // second step here put RENDER a row low, under WATCH FOLDER's heading.)
      const SDL_Rect renderRow = settingsRow(recX, recW, recY, sRowH, "Render", sGap);
      drawSettingsStateFill(renderRow, false);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, renderRow, "RENDER TO FILE...", settingsStateInk(false));
      settingsBtns_.push_back({renderRow, kSettingsActionRenderFile, "render_file"});

      // WATCH FOLDER. Media dropped into the folder joins the focused playlist
      // by itself. Under RECORDING because both are "a folder on disk this
      // show reads from or writes to", and an operator looking for one is
      // looking where the other is.
      //
      // It names the playlist it is about. The card acts on whichever playlist
      // has focus, and a card that silently meant "some playlist" would be the
      // control that edits the wrong thing.
      const Deck& watchDeck = focusedDeck();
      drawCard(watchRect, "WATCH FOLDER",
               deckboy::core::i18n::format("New media joins {1} by itself",
                                           {deckboy::core::i18n::translate(watchDeck.name)}));
      const int watX = cardBodyX(watchRect);
      const int watW = cardBodyW(watchRect);
      int watY = cardBodyY(watchRect);
      const std::string watchLabel =
        watchDeck.watchFolder.empty()
          ? std::string("Not watching a folder")
          : fs::path(watchDeck.watchFolder).filename().string();
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{watX, watY, watW, sLineH},
                   ellipsizeToPixelWidth(fontSmall_, watchLabel, watW),
                   pal.inkSoft);
      watY += sLineH + sGap;
      const SDL_Rect watRow = settingsRow(watX, watW, watY, sRowH, "Folder", sGap);
      const int watHalf = (watRow.w - sGap) / 2;
      SDL_Rect watPick {watRow.x, watRow.y, watHalf, sRowH};
      SDL_Rect watClear {watRow.x + watHalf + sGap, watRow.y,
                         watRow.w - watHalf - sGap, sRowH};
      const bool watching = !watchDeck.watchFolder.empty();
      drawSettingsStateFill(watPick, watching);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, watPick, "FOLDER...",
                           settingsStateInk(watching));
      settingsBtns_.push_back({watPick, kSettingsActionWatchFolderPick, "watch_dir_pick"});
      drawSettingsStateFill(watClear, false);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, watClear, "OFF",
                           settingsStateInk(false));
      settingsBtns_.push_back({watClear, kSettingsActionWatchFolderClear, "watch_dir_clear"});

      SDL_SetRenderClipRect(controlRenderer_, hadSettingsClip ? &previousSettingsClip : nullptr);
      // Scrolled-away controls are painted outside the viewport by the clip, so
      // drop their hit rects too — otherwise an off-screen toggle keeps eating
      // clicks that land over whatever is actually visible there.
      if (systemScrolls) {
        settingsBtns_.erase(
          std::remove_if(settingsBtns_.begin() + static_cast<std::ptrdiff_t>(systemButtonStart),
                         settingsBtns_.end(),
                         [&](const SettingsButton& b) {
                           SDL_Rect clipped {};
                           return !SDL_GetRectIntersection(&b.rect, &content, &clipped);
                         }),
          settingsBtns_.end());
      }
      if (settingsSystemScrollMax_ > 0) {
        drawSettingsScrollHint(content, settingsSystemScroll_, settingsSystemScrollMax_);
      }

    } else if (settingsTab_ == 1 && settingsMidiMapOpen_) {
      // The MIDI map takes the whole tab while it is open (BACK returns).
      drawMidiMapPage(content);
    } else if (settingsTab_ == 1) {
      auto drawCard = [&](const SDL_Rect& rect, const std::string& title, const std::string& subtitle = std::string()) {
        drawSettingsCard(rect, title, subtitle);
      };
      auto drawPillToggle = [&](const SDL_Rect& rect, bool on, const std::string& onLabel, const std::string& offLabel) {
        drawSettingsToggle(rect, on, onLabel, offLabel);
      };

      // TWO COLUMNS, AND EVERY CARD SIZED FROM WHAT IT ACTUALLY DRAWS.
      //
      // This tab used to give each card a hand-written height and then let
      // several controls compute their own Y from the same anchor, so:
      //   - the live-input block (Input / GAIN / MONO / MIC->RECORDING) was
      //     drawn from devBtn downwards while rowY ALSO restarted at devBtn,
      //     which put the ASIO dropdown, the buffer row and the hint line
      //     straight through those four controls;
      //   - the MSC id button and the LTC card were placed two pixels apart,
      //     so the card was painted over the button;
      //   - audioH counted neither the input rows nor the ASIO row, so the
      //     card's contents spilled out of its own frame into MIDI CONTROL.
      //
      // Heights are now derived from the same row list that draws them, so a
      // card cannot be the wrong size, and the optional rows (mic live, ASIO
      // build) grow the card instead of overflowing it. Two columns keep the
      // stack inside the modal on every platform.
      const int colGap = uiScaled(10);
      const int fullW = content.w - uiScaled(24);
      const int leftW = (fullW - colGap) / 2;
      const int rightW = fullW - colGap - leftW;
      const int rightX = cx + leftW + colGap;

      const bool micLive = audioInputRunning();

      // Card height from the SAME row list the card draws, in the same order.
      // This used to measure a chip layout that wrapped differently per
      // platform and per window width, so the height and the contents were two
      // separate guesses about the same thing.
      //
      // The monitor rows went in without being added here, so the card came
      // out one row short -- two with a monitor set -- and its last lines
      // were drawn loose below the frame.
      std::vector<int> audioRows {sTallH, sTallH};          // output device, monitor device
      if (!project_.monitorDeviceName.empty()) {
        audioRows.push_back(sTallH);                        // monitor playlist
      }
      audioRows.push_back(sTallH);                          // live input
      if (micLive) {
        audioRows.insert(audioRows.end(), {sRowH, sRowH, sRowH});  // gain, mono, to-recording
      }
#if defined(DECKBOY_HAS_ASIO)
      audioRows.push_back(sTallH);                          // ASIO driver
      audioRows.push_back(sRowH);                           // ASIO outs
#endif
      audioRows.insert(audioRows.end(), {sRowH, sRowH, sRowH, sRowH});  // rate, buffer, A/V delay, outs
      audioRows.insert(audioRows.end(), {sLineH, sLineH});         // two-line hint
      int audioH = sCardHeaderH + sPad;
      for (std::size_t i = 0; i < audioRows.size(); ++i) {
        if (i) audioH += sGap;
        audioH += audioRows[i];
      }

      // SCROLLS WHEN IT DOES NOT FIT, like System and Network. LIVE CAPTIONS
      // made the left column taller than the modal at 1x, and a card that
      // runs off the bottom cannot be reached at all.
      const int kAudioCardGap = uiScaled(10);
      const int capH = stackH({sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sLineH});
      // MOTION CONTROL, under LIVE CAPTIONS: sized here so the scroll reaches it.
      const int motionPicH = std::max(uiScaled(60), (leftW - sPad * 2) * 9 / 16);
      const int motionH = stackH({sRowH, sRowH, motionPicH, sLineH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH});
      {
        const int midiNeedH = stackH({sRowH, sRowH, sLineH, sLineH, sLineH, sLineH, sLineH, sRowH});
        const int ltcNeedH = stackH({sRowH, sRowH, sRowH, sRowH, sRowH, sLineH});
        const OutputLimiterSetting* focusedChain = outputLimiterSetting(deckLimiterDeviceName(project_.focusedDeckIndex));
        const int limiterNeedH = stackH({sLineH, sRowH, sRowH, sRowH, sRowH, sLineH}) +
          static_cast<int>(focusedChain ? std::min(focusedChain->effects.size(), kMaxOutputEffects) : 0) *
            (sRowH + sGap);
        const int colH = content.h - uiScaled(20);
        settingsAudioScrollMax_ = std::max(0, std::max(audioH + kAudioCardGap + capH + kAudioCardGap + motionH,
                                                       midiNeedH + kAudioCardGap + ltcNeedH +
                                                         kAudioCardGap + limiterNeedH) +
                                                kAudioCardGap + namedOutputsCardH() +
                                                kAudioCardGap + patchCardH() - colH);
        settingsAudioScroll_ = std::clamp(settingsAudioScroll_, 0, settingsAudioScrollMax_);
        settingsAudioViewport_ = content;
      }
      cy -= settingsAudioScroll_;
      SDL_Rect previousAudioClip {};
      const bool hadAudioClip = SDL_RenderClipEnabled(controlRenderer_) == true;
      if (hadAudioClip) SDL_GetRenderClipRect(controlRenderer_, &previousAudioClip);
      SDL_SetRenderClipRect(controlRenderer_, &content);
      const std::size_t audioButtonStart = settingsBtns_.size();

      SDL_Rect audioRect {cx, cy, leftW, audioH};
      int audioColumnsBottom = audioRect.y + audioRect.h;   // OUTPUTS and PATCH go under both columns
      drawCard(audioRect, "AUDIO OUTPUT", "Device routing for cue playback");
      const int audioX = cardBodyX(audioRect);
      const int audioW = cardBodyW(audioRect);
      int rowY = cardBodyY(audioRect);

      // Says what was ASKED FOR, and says so when that is not what is playing.
      // The request used to be overwritten by the fallback, so a missing
      // interface looked like a deck that had always been on the default and
      // there was nothing to tell the operator otherwise.
      std::string devName = focusedDeck().audioOutputDeviceName.empty()
        ? std::string("(default system device)")
        : focusedDeck().audioOutputDeviceName;
      if (const DeckRuntime* devRt = runtimeForDeck(project_.focusedDeckIndex)) {
        if (!focusedDeck().audioOutputDeviceName.empty() &&
            devRt->audioDeviceInUse != focusedDeck().audioOutputDeviceName) {
          devName += "  (not found -- on default)";
        }
      }
      // IN THE PATCH the crosspoints decide; the device chosen here is where
      // the playlist goes again when it leaves the patch.
      if (deckInPatch(focusedDeck())) {
        devName += "  (in the PATCH below, which decides)";
      }
      SDL_Rect devBtn = settingsRow(audioX, audioW, rowY, sTallH, "Output device", sGap);
      drawUIDropdownValue(devBtn, devName, "settings.audio_device");
      settingsBtns_.push_back({devBtn, 200, "audio_device"});

      // -- THE MONITOR -------------------------------------------------
      //
      // Directly under the output device, because it is the same question
      // asked about a different pair of ears: that row is where the room
      // hears this playlist, this one is where YOU hear it. Before this
      // there was no second answer at all -- every playlist went to the same
      // default device and arrived mixed together.
      {
        std::string monName = project_.monitorDeviceName.empty()
          ? std::string("(no monitor)")
          : project_.monitorDeviceName;
        // Says when the named device is not actually there, the same way the
        // output device row does. A monitor deliberately does NOT fall back
        // to the system default -- that would put what you are auditioning
        // into the room -- so absent means silent, and silence needs saying.
        if (!project_.monitorDeviceName.empty()) {
          const DeckRuntime* monRt = runtimeForDeck(monitoredDeckIndex());
          if (!monRt || !monRt->mediaEngine ||
              !monRt->mediaEngine->hasMonitorStream()) {
            monName += "  (not found -- nothing is being monitored)";
          }
        }
        SDL_Rect monBtn = settingsRow(audioX, audioW, rowY, sTallH,
                                      "Monitor device", sGap);
        drawUIDropdownValue(monBtn, monName, "settings.monitor_device");
        settingsBtns_.push_back({monBtn, kSettingsActionMonitorDevice,
                                 "Hear one playlist by itself, without "
                                 "sending it to the room"});

        if (!project_.monitorDeviceName.empty()) {
          const std::string monDeck = project_.monitorDeckIndex < 0
            ? ("follows the focused playlist  (" +
               deckLabel(monitoredDeckIndex()) + ")")
            : deckLabel(monitoredDeckIndex());
          SDL_Rect monDeckBtn = settingsRow(audioX, audioW, rowY, sTallH,
                                            "Monitor playlist", sGap);
          drawUIDropdownValue(monDeckBtn, monDeck, "settings.monitor_deck");
          settingsBtns_.push_back({monDeckBtn, kSettingsActionMonitorDeck,
                                   "Which playlist you hear on the monitor"});
        }
      }

      {
        // Live input. Sits with the output device because they are the two ends
        // of the same question: where audio comes from, and where it goes.
        std::string inLabel = micLive
          ? (audioInputActiveDevice_.empty() ? std::string("System default input")
                                             : audioInputActiveDevice_)
          : std::string("off");
        if (micLive) {
          // A live meter: the only question an operator has about a microphone
          // is whether it is hearing anything.
          const int bars = static_cast<int>(audioInputPeak_ * 10.0);
          inLabel += "  ";
          for (int b = 0; b < 10; ++b) inLabel += (b < bars) ? "|" : ".";
        }
        SDL_Rect inBtn = settingsRow(audioX, audioW, rowY, sTallH, "Live input", sGap);
        drawUIDropdownValue(inBtn, inLabel, "settings.audio_input");
        settingsBtns_.push_back({inBtn, kSettingsActionAudioInputDropdown,
                                 "Microphone or line input. Drives the video "
                                 "synth's audio reactivity."});

        if (micLive) {
          // Gain, with the value between the steps. This existed as a setting
          // with NO control at all -- saved, loaded, applied, and unreachable.
          SDL_Rect gainRow = settingsRow(audioX, audioW, rowY, sRowH, "Input gain", sGap);
          char g[48];
          std::snprintf(g, sizeof(g), "%+.1f dB", project_.audioInputGainDb);
          std::string gl = g;
          if (project_.audioInputClipLatch) gl += "   CLIP";
          const SDL_Rect gainValue =
            drawSettingsStepper(gainRow, gl, kSettingsActionAudioInputGainDec,
                                kSettingsActionAudioInputGainInc, "audio_input_gain");
          // CLIP latches, so it needs a way off: clicking it. Nothing sent
          // this action, so once the input clipped, CLIP stayed lit here and
          // on the toolbar's recording meter until Deckboy was restarted.
          if (project_.audioInputClipLatch) {
            settingsBtns_.push_back({gainValue, kSettingsActionAudioInputClipClear,
                                     "Lights when the input reached full scale with this gain. Click to clear."});
          }

          SDL_Rect monoBtn = settingsRow(audioX, audioW, rowY, sRowH, "Input mono", sGap);
          drawPillToggle(monoBtn, project_.audioInputMono, "SUMMED", "STEREO");
          settingsBtns_.push_back({monoBtn, kSettingsActionAudioInputMono,
                                   "A microphone is a mono source. Captured as "
                                   "stereo it lands in one leg with silence in "
                                   "the other."});

          SDL_Rect progBtn =
            settingsRow(audioX, audioW, rowY, sRowH, "Mic to recording", sGap);
          drawPillToggle(progBtn, project_.audioInputToProgram, "ON", "OFF");
          settingsBtns_.push_back({progBtn, kSettingsActionAudioInputToProgram,
                                   "Mix the input into what is streamed and "
                                   "recorded. It does NOT go to the speakers: "
                                   "monitoring a room mic through the machine "
                                   "driving the PA is a feedback loop."});
        }
      }

#if defined(DECKBOY_HAS_ASIO)
      {
        // ASIO sits directly under the system device, because it REPLACES it.
        // Enumerating drivers loads nothing and is safe mid-show; arming is
        // what touches hardware.
        std::string label = project_.asioDriverName.empty()
          ? std::string("System audio (SDL)")
          : project_.asioDriverName;
        if (asioArmed()) {
          label += "  [" + std::to_string(asioOutput_->channels()) + "ch " +
                   std::to_string(asioOutput_->bufferFrames()) + " " +
                   std::to_string(static_cast<int>(
                     asioOutput_->outputLatencySeconds() * 1000.0)) + "ms]";
          if (asioOutput_->resampling()) {
            label += "  " + std::to_string(static_cast<int>(asioOutput_->sampleRate()))
                   + "Hz RESAMPLED";
          }
          const std::uint64_t under = asioUnderruns();
          if (under > 0) {
            // Said out loud. Underruns are audible damage and an operator who
            // is not told will blame the PA.
            label += "  " + std::to_string(under) + " DROPS";
          }
        }
        SDL_Rect asioBtn = settingsRow(audioX, audioW, rowY, sTallH, "ASIO driver", sGap);
        drawUIDropdownValue(asioBtn, label, "settings.asio");
        settingsBtns_.push_back({asioBtn, kSettingsActionAsioDropdown,
                                 "Play through an ASIO driver instead of the "
                                 "system device: lower latency and more "
                                 "channels. The driver comes from your interface."});
      }
#endif

      // THE REST AS ROWS, NOT CHIPS.
      //
      // Buffer, ASIO outs, A/V delay and device outs used to be chips laid end
      // to end and wrapped when the column ran out, so how many were on a line
      // -- and therefore where any of them was -- depended on the platform and
      // the window width. Each is a question with one answer, so each is a row,
      // and they line up with the device pickers above them on every build.
      {
        // THE RATE THE WHOLE DESK RUNS AT, above the buffer because it is the
        // more fundamental of the two: the buffer is how much latency, this is
        // what the numbers mean. 48000 unless the desk is wired into a rig
        // that runs at something else.
        SDL_Rect rateBtn = settingsRow(audioX, audioW, rowY, sRowH, "Sample rate", sGap);
        drawUIDropdown(rateBtn, "",
                       std::to_string(project_.audioSampleRate) + " Hz",
                       "settings.audio_sample_rate");
        settingsBtns_.push_back({rateBtn, kSettingsActionAudioSampleRateDropdown,
                                 "audio_sample_rate"});

        SDL_Rect bufBtn = settingsRow(audioX, audioW, rowY, sRowH, "Buffer", sGap);
        drawUIValueControl(bufBtn, std::to_string(project_.audioBufferSamples) + " smp");
        settingsBtns_.push_back({bufBtn, kSettingsActionAudioBufferCycle, "audio_buffer_samples"});

#if defined(DECKBOY_HAS_ASIO)
        // How many ASIO outputs to open. Saved in the show and settable by
        // nothing, so a multi-output interface could only ever be asked for the
        // two channels the default names.
        SDL_Rect chBtn = settingsRow(audioX, audioW, rowY, sRowH, "ASIO outs", sGap);
        drawUIValueControl(chBtn, std::to_string(project_.asioChannels));
        settingsBtns_.push_back({chBtn, kSettingsActionAsioChannels, "asio_channels"});
#endif

        SDL_Rect delayRow = settingsRow(audioX, audioW, rowY, sRowH, "A/V delay", sGap);
        drawSettingsStepper(delayRow, std::to_string(project_.audioDelayMs) + " ms",
                            kSettingsActionAudioDelayDec, kSettingsActionAudioDelayInc,
                            "audio_delay");

        // Device channel count (2/4/6/8) -- reopens the deck device; cues then
        // route their stereo onto a pair of these outs (AUDIO section: "outs").
        SDL_Rect chanBtn = settingsRow(audioX, audioW, rowY, sRowH, "Output channels", sGap);
        drawUIValueControl(chanBtn,
                           std::to_string(focusedDeck().audioOutputChannels) + " ch" +
                             (deckInPatch(focusedDeck()) ? "  (the PATCH decides)" : ""));
        settingsBtns_.push_back({chanBtn, kSettingsActionAudioChannelsCycle, "audio_channels"});
      }

      // Two short lines rather than one long one: at half-column width a single
      // sentence shrinks its own font to fit and ends up smaller than every
      // other label on the page.
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{audioX, rowY, audioW, sLineH},
                   "Smaller buffer = lower latency.", soft);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{audioX, rowY + sLineH, audioW, sLineH},
                   "A/V delay holds audio back for lagging displays.", soft);

      {
      // LIVE CAPTIONS (app_live_captions.ipp), under AUDIO OUTPUT: what is said, as
      // it is said, on the outputs ticked here. The design James approved
      // 2026-10-14, less its Web Monitor / Recording chips: those carry an
      // output's picture, so they show the captions of the output they carry.
      SDL_Rect capRect {cx, audioRect.y + audioRect.h + kAudioCardGap, leftW, capH};
      audioColumnsBottom = std::max(audioColumnsBottom, capRect.y + capRect.h);
      drawCard(capRect, "LIVE CAPTIONS", "what is said, on screen, made on this computer");
      const int kx = cardBodyX(capRect);
      const int kw = cardBodyW(capRect);
      int ky = cardBodyY(capRect);
      SDL_Rect liveBtn = settingsRow(kx, kw, ky, sRowH, "Live captions", sGap);
      drawPillToggle(liveBtn, project_.liveCaptionsEnabled, "ON", "OFF");
      settingsBtns_.push_back({liveBtn, kSettingsActionLiveCaptionsToggle, "live_captions"});

      SDL_Rect srcBtn = settingsRow(kx, kw, ky, sRowH, "Listen to", sGap);
      drawUIValueControl(srcBtn, liveCaptionsSourceLabel());
      settingsBtns_.push_back({srcBtn, kSettingsActionLiveCaptionsSource, "live_captions"});

      {
        const auto& choice = deckboy::captioning::modelChoice(project_.captionsModel);
        SDL_Rect langBtn = settingsRow(kx, kw, ky, sRowH, "Language", sGap);
        drawUIValueControl(langBtn, std::string(choice.label) + " (" + std::to_string(choice.megabytes) + " MB" +
          (deckboy::captioning::modelPresent(project_.captionsModel) ? std::string(")") : std::string(", fetched once)")));
        settingsBtns_.push_back({langBtn, kSettingsActionLiveCaptionsLanguage, "live_captions"});
      }

      // The four speech models, one chip each, lit when it is on this computer
      // (bundled, ticked in the installer, or fetched). Click one to fetch it.
      {
        SDL_Rect modelsRow = settingsRow(kx, kw, ky, sRowH, "Speech models", sGap);
        static const char* kShort[] = {"ENGLISH", "ANY", "ENGLISH+", "ANY+"};
        const int count = static_cast<int>(std::size(deckboy::captioning::kModelChoices));
        const int chipGap = uiScaled(4);
        const int chipW = (modelsRow.w - chipGap * (count - 1)) / count;
        for (int m = 0; m < count && m < 4; ++m) {
          const auto& choice = deckboy::captioning::kModelChoices[m];
          SDL_Rect chip {modelsRow.x + m * (chipW + chipGap), modelsRow.y, chipW, modelsRow.h};
          const bool here = deckboy::captioning::modelPresent(choice.token);
          const bool fetching = captionModelFetching_ == choice.token;
          drawSettingsToggle(chip, here, kShort[m], fetching ? std::string("...") : std::string(kShort[m]));
          settingsBtns_.push_back({chip, kSettingsActionCaptionModelBase + m,
                                   std::string(choice.label) + ", " + std::to_string(choice.megabytes) +
                                     " MB: lit when it is on this computer; click to download it"});
        }
      }

      // One chip per output (up to eight), lit when it shows the captions.
      SDL_Rect showRow = settingsRow(kx, kw, ky, sRowH, "Show on", sGap);
      {
        const int outs = std::min<int>(8, static_cast<int>(project_.outputs.size()));
        const int chipGap = uiScaled(4);
        const int chipW = outs > 0 ? (showRow.w - chipGap * (outs - 1)) / outs : showRow.w;
        for (int o = 0; o < outs; ++o) {
          SDL_Rect chip {showRow.x + o * (chipW + chipGap), showRow.y, chipW, showRow.h};
          const bool on = (project_.liveCaptionsOutputs >> o & 1u) != 0;
          drawSettingsToggle(chip, on, "OUT " + std::to_string(o + 1), "OUT " + std::to_string(o + 1));
          settingsBtns_.push_back({chip, kSettingsActionLiveCaptionsOutputBase + o, "live_captions"});
        }
      }

      SDL_Rect linesBtn = settingsRow(kx, kw, ky, sRowH, "Lines", sGap);
      drawUIValueControl(linesBtn, std::to_string(project_.liveCaptionsLines));
      settingsBtns_.push_back({linesBtn, kSettingsActionLiveCaptionsLines, "live_captions"});

      SDL_Rect placeBtn = settingsRow(kx, kw, ky, sRowH, "Position", sGap);
      drawUIValueControl(placeBtn, project_.liveCaptionsTop ? "top" : "bottom");
      settingsBtns_.push_back({placeBtn, kSettingsActionLiveCaptionsPosition, "live_captions"});

      SDL_Rect sizeBtn = settingsRow(kx, kw, ky, sRowH, "Size", sGap);
      drawUIValueControl(sizeBtn, std::to_string(project_.liveCaptionsSize) + "%");
      settingsBtns_.push_back({sizeBtn, kSettingsActionLiveCaptionsSize, "live_captions"});

      SDL_Rect srtBtn = settingsRow(kx, kw, ky, sRowH, "Keep a transcript (.srt)", sGap);
      drawPillToggle(srtBtn, project_.liveCaptionsTranscript, "ON", "OFF");
      settingsBtns_.push_back({srtBtn, kSettingsActionLiveCaptionsTranscript, "live_captions"});

      // The status, with a level bar that shows it hears something.
      const auto st = liveCaptioner_.status();
      const int meterW = std::min(uiScaled(60), kw / 5);
      const SDL_Rect meter {kx + kw - meterW, ky + sLineH / 3, meterW, std::max(2, sLineH / 3)};
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{kx, ky, kw - meterW - uiScaled(6), sLineH},
                   liveCaptionsStatusText(), soft);
      Primitives::fillRect(controlRenderer_, meter, pal.tile);
      const int lit = static_cast<int>(std::lround(meter.w * std::clamp(st.level * 4.0, 0.0, 1.0)));
      if (st.running && lit > 0) Primitives::fillRect(controlRenderer_, SDL_Rect{meter.x, meter.y, lit, meter.h}, pal.fg);
      }

      // MOTION CONTROL (app_motion.ipp), under LIVE CAPTIONS: a camera read
      // for movement, which any ~ control can follow. Board DGrGWwFS.
      {
        SDL_Rect motionRect {cx, audioColumnsBottom + kAudioCardGap, leftW, motionH};
        const int mkw = cardBodyW(motionRect);
        const int picH = motionPicH;
        audioColumnsBottom = std::max(audioColumnsBottom, motionRect.y + motionRect.h);
        drawCard(motionRect, "MOTION CONTROL", "a camera moves the ~ controls");
        const int mkx = cardBodyX(motionRect);
        int mky = cardBodyY(motionRect);
        SDL_Rect onBtn = settingsRow(mkx, mkw, mky, sRowH, "Motion", sGap);
        drawSettingsToggle(onBtn, project_.motionEnabled, "ON", "OFF");
        settingsBtns_.push_back({onBtn, kSettingsActionMotionToggle, "motion_on"});
        SDL_Rect srcBtn = settingsRow(mkx, mkw, mky, sRowH, "Reads", sGap);
        drawUIValueControl(srcBtn, motionSourceLabel());
        settingsBtns_.push_back({srcBtn, kSettingsActionMotionSource, "motion_source"});
        motionPicRect_ = SDL_Rect {mkx, mky, mkw, picH};
        drawMotionPicture(motionPicRect_);
        mky += picH + sGap;
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {mkx, mky, mkw, sLineH},
                     ellipsizeToPixelWidth(fontSmall_, motionHint(), mkw), soft);
        mky += sLineH + sGap;
        SDL_Rect levelRow = settingsRow(mkx, mkw, mky, sRowH, "Levels", sGap);
        drawMotionLevels(levelRow);
        char text[32];
        std::snprintf(text, sizeof text, "%.0f%%", project_.motion.sensitivity * 100.0f);
        drawSettingsStepper(settingsRow(mkx, mkw, mky, sRowH, "Sensitivity", sGap), text,
                            kSettingsActionMotionSensDec, kSettingsActionMotionSensInc, "motion_sensitivity");
        std::snprintf(text, sizeof text, "%.2f s", project_.motion.riseSeconds);
        drawSettingsStepper(settingsRow(mkx, mkw, mky, sRowH, "Rise", sGap), text,
                            kSettingsActionMotionRiseDec, kSettingsActionMotionRiseInc, "motion_rise");
        std::snprintf(text, sizeof text, "%.2f s", project_.motion.fallSeconds);
        drawSettingsStepper(settingsRow(mkx, mkw, mky, sRowH, "Fall", sGap), text,
                            kSettingsActionMotionFallDec, kSettingsActionMotionFallInc, "motion_fall");
        SDL_Rect mirrorBtn = settingsRow(mkx, mkw, mky, sRowH, "Mirror", sGap);
        drawSettingsToggle(mirrorBtn, project_.motion.mirror, "ON", "OFF");
        settingsBtns_.push_back({mirrorBtn, kSettingsActionMotionMirror, "motion_mirror"});
        SDL_Rect zonesBtn = settingsRow(mkx, mkw, mky, sRowH, "Zones", sGap);
        drawUIValueControl(zonesBtn, project_.motion.zones.empty()
                                       ? std::string("none: the whole picture")
                                       : std::to_string(project_.motion.zones.size()) + " - clear them");
        settingsBtns_.push_back({zonesBtn, kSettingsActionMotionZonesClear, "motion_zones_clear"});
        // The lesson, where the controls it teaches are.
        SDL_Rect gameBtn = settingsRow(mkx, mkw, mky, sRowH, "Learn it", sGap);
        drawUIValueControl(gameBtn, bugSwat_.active ? std::string("BACK TO BUG SWAT")
                                                    : std::string("PLAY BUG SWAT, a game"));
        settingsBtns_.push_back({gameBtn, kSettingsActionBugSwat, "bug_swat"});
      }

      // Right column: LTC as its own card. MIDI CONTROL is on the Control tab
      // (2026-11-29), with the other control surfaces.

      // SMPTE LTC generator (timecode OUT). Deckboy can chase timecode; this is
      // what lets it BE the master. Individually routable on purpose: LTC is a
      // control signal, so it gets its own device and its own channel, with the
      // rest held silent. Putting it in the programme mix would broadcast a
      // buzzsaw.
      //
      // A sibling card, not a card drawn inside MIDI CONTROL: nested, it was
      // both wider than its parent and laid on top of the MSC id button.
      {
        const int ltcH = stackH({sRowH, sRowH, sRowH, sRowH, sRowH, sLineH});
        SDL_Rect ltcRect {rightX, cy, rightW, ltcH};
        drawCard(ltcRect, "SMPTE LTC OUTPUT", "generate timecode for the rig to chase");
        const int lx = cardBodyX(ltcRect);
        const int lw = cardBodyW(ltcRect);
        int ly = cardBodyY(ltcRect);
        SDL_Rect ltcEnBtn = settingsRow(lx, lw, ly, sRowH, "LTC out", sGap);
        drawPillToggle(ltcEnBtn, project_.ltcOutputEnabled, "ON", "OFF");
        settingsBtns_.push_back({ltcEnBtn, kSettingsActionLtcOutToggle, "ltc_out"});

        SDL_Rect ltcFpsBtn = settingsRow(lx, lw, ly, sRowH, "Rate", sGap);
        drawUIValueControl(ltcFpsBtn, fmtFloat(project_.ltcOutputFps, 2) + " fps");
        settingsBtns_.push_back({ltcFpsBtn, kSettingsActionLtcOutFps, "ltc_out"});

        SDL_Rect ltcDevBtn = settingsRow(lx, lw, ly, sRowH, "Device", sGap);
        drawUIValueControl(ltcDevBtn, project_.ltcOutputDeviceName.empty()
                                        ? std::string("(system default)")
                                        : project_.ltcOutputDeviceName);
        settingsBtns_.push_back({ltcDevBtn, kSettingsActionLtcOutDevice, "ltc_out"});

        SDL_Rect ltcChBtn = settingsRow(lx, lw, ly, sRowH, "Channel", sGap);
        drawUIValueControl(ltcChBtn,
          std::to_string(project_.ltcOutputChannel + 1) + " of "
            + std::to_string(project_.ltcOutputChannelCount));
        settingsBtns_.push_back({ltcChBtn, kSettingsActionLtcOutChannel, "ltc_out"});

        SDL_Rect ltcChCntBtn = settingsRow(lx, lw, ly, sRowH, "Device channels", sGap);
        drawUIValueControl(ltcChCntBtn, std::to_string(project_.ltcOutputChannelCount));
        settingsBtns_.push_back({ltcChCntBtn, kSettingsActionLtcOutChannelCount, "ltc_out"});

        drawTextSafe(controlRenderer_, fontSmall_,
                     SDL_Rect{lx, ly, lw, sLineH},
                     project_.ltcOutputEnabled
                       ? ("emitting " + formatTimecode(ltcOutputTimecodeSeconds(),
                            std::clamp(project_.ltcOutputFps, 23.0, 60.0))
                          + "  -  other channels held silent")
                       : std::string("off - all channels silent"),
                     soft);

        // OUTPUT EFFECTS: a chain on the focused playlist's device, after the
        // mix, ending in the limiter (approved design: Audio board, "Effects
        // on an output"). One row per effect with its first knob in its own
        // units, then the limiter, then + ADD AN EFFECT and BYPASS ALL.
        const std::string limitDevice = deckLimiterDeviceName(project_.focusedDeckIndex);
        const OutputLimiterSetting* limiter = outputLimiterSetting(limitDevice);
        const bool limiterOn = limiter && limiter->enabled;
        const double ceilingDb = limiter ? limiter->ceilingDb : -1.0;
        const bool bypassed = limiter && limiter->bypassAll;
        const std::size_t effectCount = limiter ? std::min(limiter->effects.size(), kMaxOutputEffects) : 0;
        SDL_Rect limitRect {rightX, ltcRect.y + ltcRect.h + uiScaled(10), rightW,
                            stackH({sLineH, sRowH, sRowH, sRowH, sRowH, sLineH}) +
                              static_cast<int>(effectCount) * (sRowH + sGap)};
        drawCard(limitRect, "OUTPUT EFFECTS", "a chain on a device, after the mix");
        audioColumnsBottom = std::max(audioColumnsBottom, limitRect.y + limitRect.h);
        const int qx = cardBodyX(limitRect);
        const int qw = cardBodyW(limitRect);
        int qy = cardBodyY(limitRect);
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {qx, qy, qw, sLineH},
                     deckboy::core::i18n::format("{1} plays to {2}", {
                       deckboy::core::i18n::translate(deckLabel(project_.focusedDeckIndex)),
                       limitDevice.empty() ? deckboy::core::i18n::translate("the system output")
                                           : limitDevice}),
                     pal.fg);
        qy += sLineH + sGap;
        for (std::size_t i = 0; i < effectCount; ++i) {
          const deckboy::audiofx::AudioEffect& fx = limiter->effects[i];
          SDL_Rect row = settingsRow(qx, qw, qy, sRowH, deckboy::audiofx::audioEffectLabel(fx.kind), sGap);
          const int removeW = std::max(uiScaled(28), row.h);
          const int base = kSettingsActionOutputFxRowBase + static_cast<int>(i) * kSettingsActionOutputFxRowStride;
          drawSettingsStepper(SDL_Rect {row.x, row.y, row.w - removeW - uiScaled(4), row.h},
                              outputEffectReadout(fx), base, base + 1,
                              ("output_fx_" + std::to_string(i + 1)).c_str());
          SDL_Rect remove {row.x + row.w - removeW, row.y, removeW, row.h};
          drawSettingsStateFill(remove, false);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, remove, "x", settingsStateInk(false));
          settingsBtns_.push_back({remove, base + 2, "output_fx_" + std::to_string(i + 1) + "_remove"});
        }
        SDL_Rect limitBtn = settingsRow(qx, qw, qy, sRowH, "Limiter", sGap);
        drawPillToggle(limitBtn, limiterOn, "ON", "OFF");
        settingsBtns_.push_back({limitBtn, kSettingsActionOutputLimiterToggle, "output_limiter"});
        char ceilingText[32];
        std::snprintf(ceilingText, sizeof(ceilingText), "%.1f dBFS", ceilingDb);
        {
          // The same width as the effect rows' steppers, whose remove buttons
          // take the last column: one column of value wells, one of readings.
          SDL_Rect ceilingRow = settingsRow(qx, qw, qy, sRowH, "Ceiling", sGap);
          if (effectCount > 0) ceilingRow.w -= std::max(uiScaled(28), ceilingRow.h) + uiScaled(4);
          drawSettingsStepper(ceilingRow, ceilingText, kSettingsActionOutputLimiterCeilingDec,
                              kSettingsActionOutputLimiterCeilingInc, "output_limiter_ceiling");
        }
        // + ADD AN EFFECT and BYPASS ALL share a row, as CHECK NOW and
        // DOWNLOAD do. Bypassed is the warning colour: it takes the limiter
        // out too, which is the point of an A/B and the risk of forgetting one.
        {
          const SDL_Rect chainRow = settingsRow(qx, qw, qy, sRowH, "Chain", sGap);
          const int half = (chainRow.w - sGap) / 2;
          SDL_Rect addBtn {chainRow.x, chainRow.y, half, chainRow.h};
          SDL_Rect bypassBtn {chainRow.x + half + sGap, chainRow.y, chainRow.w - half - sGap, chainRow.h};
          const bool chainFull = effectCount >= kMaxOutputEffects;
          drawSettingsStateFill(addBtn, false);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, addBtn, "+ ADD AN EFFECT",
                               chainFull ? pal.inkSoft : settingsStateInk(false));
          settingsBtns_.push_back({addBtn, kSettingsActionOutputFxAdd, "output_fx_add"});
          if (bypassed) {
            const PaletteNotice look = paletteNotice(true);
            drawUIPanel(bypassBtn, look.fill, look.border, look.border);
            drawCenteredTextSafe(controlRenderer_, fontSmall_, bypassBtn, "BYPASSED", look.ink);
          } else {
            drawSettingsStateFill(bypassBtn, false);
            drawCenteredTextSafe(controlRenderer_, fontSmall_, bypassBtn, "BYPASS ALL", settingsStateInk(false));
          }
          settingsBtns_.push_back({bypassBtn, kSettingsActionOutputFxBypass, "output_fx_bypass"});
        }
        // LIMITING: how much it is taking off now, on the scale of the ceiling.
        SDL_Rect meterRow = settingsRow(qx, qw, qy, sRowH, "Limiting", sGap);
        double reduction = 0.0;
        if (limiterOn) {
          const auto bus = outputLimiterBuses_.find(limitDevice);
          if (bus != outputLimiterBuses_.end() && bus->second) {
            reduction = bus->second->reductionDb.load(std::memory_order_relaxed);
          }
        }
        // Held for a moment, so a peak's reduction can be read before it lets go.
        const Uint64 meterNow = SDL_GetTicks();
        if (reduction <= limiterMeterHeldDb_ || meterNow - limiterMeterHeldAtMs_ > 600) {
          limiterMeterHeldDb_ = reduction;
          limiterMeterHeldAtMs_ = meterNow;
        }
        const double shown = std::min(reduction, limiterMeterHeldDb_);
        const int textW = measuredTextWidth(fontSmall_, "-00.0 dB") + uiScaled(8);
        // The switches' own fills: lit is what is happening, flat is room. On
        // a dark theme pal.deep is the darker of the two greens, so a bar in
        // it read as the empty part and its track as the full one.
        SDL_Rect track {meterRow.x, meterRow.y + meterRow.h / 3, std::max(1, meterRow.w - textW), meterRow.h / 3};
        Primitives::fillRect(controlRenderer_, track, paletteToggleFill(false));
        if (shown < -0.05) {
          const int fillW = static_cast<int>(std::lround(track.w * std::min(1.0, -shown / 12.0)));
          Primitives::fillRect(controlRenderer_, SDL_Rect {track.x, track.y, std::max(1, fillW), track.h},
                               paletteToggleFill(true));
        }
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {track.x + track.w + uiScaled(8), meterRow.y, textW, meterRow.h},
                     !limiterOn ? std::string("off") : shown < -0.05 ? fmtFloat(shown, 1) + " dB" : std::string("0.0 dB"),
                     pal.fg);
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {qx, qy, qw, sLineH},
                     asioArmed() ? std::string("ASIO carries the show's sound, and these are not on it yet")
                     : bypassed  ? std::string("bypassed: nothing here is processed or limited")
                                 : std::string("headphones, desk sounds and LTC stay out of it"),
                     bypassed ? paletteNotice(true).border : soft);

        // SPOKEN COUNTDOWN (app_spoken_countdown.ipp): kept with this
        // machine, not the show. Its quick ON/OFF is also the SPOKEN chip
        // beside OUTPUT over the monitor.
        {
          auto& sc = spokenSettings();
          const bool custom = sc.voice == "CUSTOM";
          const int spokenH = custom ? stackH({sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sLineH})
                                     : stackH({sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sLineH});
          SDL_Rect spokenRect {rightX, limitRect.y + limitRect.h + uiScaled(10), rightW, spokenH};
          drawCard(spokenRect, "SPOKEN COUNTDOWN", "the time left, said aloud; kept with this computer");
          audioColumnsBottom = std::max(audioColumnsBottom, spokenRect.y + spokenRect.h);
          const int sx = cardBodyX(spokenRect);
          const int sw = cardBodyW(spokenRect);
          int sy = cardBodyY(spokenRect);
          SDL_Rect onBtn = settingsRow(sx, sw, sy, sRowH, "Spoken countdown", sGap);
          drawPillToggle(onBtn, sc.on, "ON", "OFF");
          settingsBtns_.push_back({onBtn, kSettingsActionSpokenToggle, "spoken_on"});
          SDL_Rect voiceBtn = settingsRow(sx, sw, sy, sRowH, "Voice", sGap);
          // A computer voice is saved by its id (a registry path on Windows);
          // the list gives its name, so it is asked for as soon as one shows.
          if (deckboy::countdown::isSystemVoice(sc.voice)) listSpokenSystemVoices();
          drawUIValueControl(voiceBtn, spokenVoiceLabel());
          settingsBtns_.push_back({voiceBtn, kSettingsActionSpokenVoice, "spoken_voice"});
          if (custom) {
            SDL_Rect pitchBtn = settingsRow(sx, sw, sy, sRowH, "Pitch", sGap);
            drawUIValueControl(pitchBtn, std::to_string(static_cast<int>(std::lround(sc.pitchHz))) + " Hz");
            settingsBtns_.push_back({pitchBtn, kSettingsActionSpokenPitch, "spoken_pitch"});
            SDL_Rect sizeBtn = settingsRow(sx, sw, sy, sRowH, "Size", sGap);
            drawUIValueControl(sizeBtn, fmtFloat(sc.size, 2));
            settingsBtns_.push_back({sizeBtn, kSettingsActionSpokenSize, "spoken_size"});
            SDL_Rect breathBtn = settingsRow(sx, sw, sy, sRowH, "Breath", sGap);
            drawUIValueControl(breathBtn, std::to_string(static_cast<int>(std::lround(sc.breath * 100.0))) + "%");
            settingsBtns_.push_back({breathBtn, kSettingsActionSpokenBreath, "spoken_breath"});
          }
          SDL_Rect spokenDevBtn = settingsRow(sx, sw, sy, sRowH, "Device", sGap);
          drawUIValueControl(spokenDevBtn, sc.device.empty() ? std::string("(system default)") : sc.device);
          settingsBtns_.push_back({spokenDevBtn, kSettingsActionSpokenDevice, "spoken_device"});
          SDL_Rect volBtn = settingsRow(sx, sw, sy, sRowH, "Volume", sGap);
          drawUIValueControl(volBtn, std::to_string(sc.volume) + "%");
          settingsBtns_.push_back({volBtn, kSettingsActionSpokenVolume, "spoken_volume"});
          SDL_Rect numBtn = settingsRow(sx, sw, sy, sRowH, "Numbers", sGap);
          drawUIValueControl(numBtn, sc.numbers.empty() ? std::string("none")
                                                        : deckboy::countdown::numbersText(sc.numbers));
          settingsBtns_.push_back({numBtn, kSettingsActionSpokenNumbers, "spoken_numbers"});
          SDL_Rect tryBtn = settingsRow(sx, sw, sy, sRowH, "Try it", sGap);
          drawUIValueControl(tryBtn, "SAY 3 2 1");
          settingsBtns_.push_back({tryBtn, kSettingsActionSpokenTry, "spoken_try"});
          drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {sx, sy, sw, sLineH}, spokenStatusText(), soft);
        }
      }

      // ── OUTPUTS AND THE PATCH ───────────────────────────────────────────
      // (approved design: Audio board item 3, "Named outputs and a patch").
      // Full width under both columns, because the patch is a grid and a
      // grid wants the room.
      {
        const SDL_Rect outRect {cx, audioColumnsBottom + kAudioCardGap, fullW, namedOutputsCardH()};
        drawNamedOutputsCard(outRect);
        const SDL_Rect patchRect {cx, outRect.y + outRect.h + kAudioCardGap, fullW, patchCardH()};
        drawPatchCard(patchRect, content);
      }

      SDL_SetRenderClipRect(controlRenderer_, hadAudioClip ? &previousAudioClip : nullptr);
      // As on System and Network: a control scrolled out of view stops taking clicks.
      if (settingsAudioScrollMax_ > 0) {
        settingsBtns_.erase(
          std::remove_if(settingsBtns_.begin() + static_cast<std::ptrdiff_t>(audioButtonStart),
                         settingsBtns_.end(),
                         [&](const SettingsButton& b) {
                           SDL_Rect clipped {};
                           return !SDL_GetRectIntersection(&b.rect, &content, &clipped);
                         }),
          settingsBtns_.end());
        drawSettingsScrollHint(content, settingsAudioScroll_, settingsAudioScrollMax_);
      }
      cy += settingsAudioScroll_;

    } else if (settingsTab_ == 2 || settingsTab_ == 6) {
      // NETWORK and CONTROL (James 2026-11-29, a tester's note: MIDI sat under
      // Audio, away from OSC and Companion). One block draws both, each card
      // on its own tab: Control has the control surfaces -- MIDI, REMOTE
      // CONTROL, OSC QUERY / FEEDBACK, vMix, TALLY TRIGGERS -- and Network
      // keeps what is about the network.
      const bool controlTab = settingsTab_ == 6;
      auto drawCard = [&](const SDL_Rect& rect, const std::string& title, const std::string& subtitle = std::string()) {
        drawSettingsCard(rect, title, subtitle);
      };
      auto drawPill = [&](const SDL_Rect& rect, bool active, const std::string& onLabel, const std::string& offLabel, int action) {
        drawSettingsToggle(rect, active, onLabel, offLabel);
        settingsBtns_.push_back({rect, action, onLabel});
      };

      int colGap = uiScaled(12);
      int leftW = std::max(uiScaled(320), (content.w - uiScaled(12) - colGap) / 2);
      int rightW = std::max(uiScaled(320), content.w - uiScaled(12) - colGap - leftW);
      int colH = content.h - uiScaled(20);
      const int kCardGap = uiScaled(10);

      // Heights, computed before any rect so the scroll range below can see
      // all of them. Same shape and same comments as they had inline.
      // Three rows and two status lines, in the order they are drawn.
      int remoteH = stackH({sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH,
                            sLineH, sLineH, sLineH, sLineH});
      int oscH = stackH({sLineH, sRowH, sRowH, sRowH, sRowH});
      // NMC IN & OUT. Four rows and one line saying what the chosen
      // direction actually does.
      // vMix-compatible surface: a status line and three rows.
      int vmixH = stackH({sLineH, sRowH, sRowH, sRowH});
      // Web monitor: address, ten controls and the remote page path.
      int webMonH = stackH({sLineH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sLineH});
      // Phone & tablet: a status line and seven rows.
      int phoneH = stackH({sLineH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH, sRowH});
      int nmcH = stackH({sRowH, sRowH, sRowH, sRowH, sLineH});
      int notesH = sCardHeaderH + sLineH * 3 + sPad;
      // The adapter grid no longer carries the tally controls, so it needs
      // only the rows it actually has; the rest of the column goes to the
      // tally card below it.
      const int tallyCardH = sCardHeaderH + sLineH + uiScaled(4)
                           + (sChipH + sGap) * 4 + sLineH + sPad;
      // Sized from what it draws: two status lines, eight adapter rows, three
      // port rows and the all-off row.
      const int integrationH = stackH({sLineH, sLineH,
                                       sRowH, sRowH, sRowH, sRowH,
                                       sRowH, sRowH, sRowH, sRowH,
                                       sRowH, sRowH, sRowH, sRowH});

      // THE SCROLL THIS TAB NEVER HAD. System and Video Outputs both learned
      // this lesson (see settingsSystemScroll_ above); Network never got it,
      // so NMC IN & OUT (bottom of the left column) and the TALLY card
      // (bottom of the right, with no fallback height at all -- it was
      // simply positioned past wherever INTEGRATION ADAPTERS ended) ran off
      // the bottom of the modal with nothing able to reach them. Reported as
      // both, by name, in the same sentence.
      //
      // No "near miss closes the gaps" refinement and no measured-height
      // fallback here (see settingsSystemDrawnH_) -- neither has a known
      // drift case on this tab the way APPEARANCE did on System. The
      // predicted sum is what protects this tab; add the refinement if a
      // card here is ever found to drift the way that one did.
      // Two columns of about the same height on each tab.
      // THIS DESK: the name row and the line saying where it is used.
      const int thisDeskH = stackH({sRowH, sLineH});
      // The fixture patch: a row a fixture, the ADD row and a note.
      const int fixturesH = stackH({sLineH, sRowH, sRowH}) +
                            static_cast<int>(project_.fixtures.size()) * (sRowH + sGap);
      // MIDI: on/off, port, map, monitor, the two show-control lines, MSC id.
      const int midiH = stackH({sRowH, sRowH, sRowH, sRowH, sLineH, sLineH, sRowH});
      // KEYBOARD SHORTCUTS: a line, the profile, two rows of buttons, the
      // group, a row an action of that group, and a closing line.
      const int keysRows = std::min(static_cast<int>(shortcutRowsOfGroup(shortcutGroupShown_).size()), kKeysRowSlots);
      const int keysH = stackH({sLineH, sRowH, sRowH, sRowH, sRowH, sLineH}) + keysRows * (sRowH + sGap);
      const int leftNeeded = controlTab ? midiH + remoteH + keysH + 2 * kCardGap
                                        : thisDeskH + webMonH + nmcH + notesH + 3 * kCardGap;
      // CONTROLLERS: a line, a row a connected controller (up to 8), rumble.
      const int controllerRows = std::min(static_cast<int>(controllers_.size()), kControllerMapSlots);
      const int controllersH = stackH({sLineH, sRowH}) + controllerRows * (sRowH + sGap);
      const int rightNeeded = controlTab ? oscH + vmixH + tallyCardH + controllersH + 3 * kCardGap
                                         : integrationH + phoneH + fixturesH + 2 * kCardGap;
      settingsNetworkScrollMax_ = std::max(0, std::max(leftNeeded, rightNeeded) - colH);
      settingsNetworkScroll_ = std::clamp(settingsNetworkScroll_, 0, settingsNetworkScrollMax_);
      settingsNetworkViewport_ = content;
      bool networkScrolls = settingsNetworkScrollMax_ > 0;
      int colTop = cy - settingsNetworkScroll_;

      SDL_Rect leftCol {cx, colTop, leftW, colH};
      SDL_Rect rightCol {cx + leftW + colGap, colTop, rightW, colH};

      SDL_Rect previousSettingsClip {};
      bool hadSettingsClip = SDL_RenderClipEnabled(controlRenderer_) == true;
      if (hadSettingsClip) {
        SDL_GetRenderClipRect(controlRenderer_, &previousSettingsClip);
      }
      SDL_SetRenderClipRect(controlRenderer_, &content);
      const std::size_t networkButtonStart = settingsBtns_.size();

      int leftY = leftCol.y;
      int rightY = rightCol.y;
      auto place = [&](int& y, const SDL_Rect& col, int h) {
        const SDL_Rect r {col.x, y, col.w, h};
        y += h + kCardGap;
        return r;
      };
      SDL_Rect midiRect {}, remoteRect {}, oscRect {}, vmixRect {}, tallyRect {}, controllersRect {}, keysRect {};
      SDL_Rect thisDeskRect {}, webMonRect {}, nmcRect {}, notesRect {}, integrationRect {}, phoneRect {},
               fixturesRect {};
      if (controlTab) {
        midiRect = place(leftY, leftCol, midiH);
        remoteRect = place(leftY, leftCol, remoteH);
        keysRect = place(leftY, leftCol, keysH);
        oscRect = place(rightY, rightCol, oscH);
        vmixRect = place(rightY, rightCol, vmixH);
        tallyRect = place(rightY, rightCol, tallyCardH);
        controllersRect = place(rightY, rightCol, controllersH);
      } else {
        thisDeskRect = place(leftY, leftCol, thisDeskH);
        webMonRect = place(leftY, leftCol, webMonH);
        nmcRect = place(leftY, leftCol, nmcH);
        notesRect = SDL_Rect {leftCol.x, leftY, leftCol.w,
                              networkScrolls ? notesH : std::max(notesH, leftCol.y + leftCol.h - leftY)};
        integrationRect = place(rightY, rightCol, integrationH);
        phoneRect = place(rightY, rightCol, phoneH);
        fixturesRect = place(rightY, rightCol, fixturesH);
      }

      const int netLineH = sLineH;

      if (!controlTab) {   // NETWORK: this desk
      // THIS DESK (James 2026-11-28): one name for this computer on the
      // network. A desk setting, so a show never brings one with it.
      drawCard(thisDeskRect, "THIS DESK", "the name other machines see for this computer");
      {
        const int tdX = cardBodyX(thisDeskRect);
        const int tdW = cardBodyW(thisDeskRect);
        int tdY = cardBodyY(thisDeskRect);
        const bool named = !project_.deskName.empty();
        SDL_Rect nameRow = settingsRow(tdX, tdW, tdY, sRowH, "Desk name", sGap);
        drawSettingsStateFill(nameRow, named);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, nameRow,
                             named ? project_.deskName : std::string("not set (Deckboy)"),
                             settingsStateInk(named));
        settingsBtns_.push_back({nameRow, kSettingsActionDeskNamePrompt, "desk_name"});
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{tdX, tdY, tdW, sLineH},
                     "Used by NMOS, OSC Query, the phone and web pages, FOLLOW and STATUS. NDI names do not change.",
                     pal.inkSoft);
      }
      }   // NETWORK: this desk
      if (controlTab) {   // CONTROL: MIDI, remote control, OSC query, vMix
      // MIDI CONTROL (from the Audio tab, 2026-11-29).
      {
      drawCard(midiRect, "MIDI CONTROL", "Optional external transport and cue control");
      const int midiX = cardBodyX(midiRect);
      const int midiW = cardBodyW(midiRect);
      int midiY = cardBodyY(midiRect);

      SDL_Rect midiEnBtn = settingsRow(midiX, midiW, midiY, sRowH, "MIDI input", sGap);
      drawSettingsToggle(midiEnBtn, midiEnabled_, "ON", "OFF");
      settingsBtns_.push_back({midiEnBtn, 210, "midi_toggle"});

      // A LIST of the inputs connected now (a tester, 2026-11-29: having to
      // run --devices to learn what is connected was cumbersome). Opened by
      // the click (action 211), read fresh each time.
      SDL_Rect midiPortBtn = settingsRow(midiX, midiW, midiY, sRowH, "Port", sGap);
      drawUIDropdownValue(midiPortBtn,
                          midiDeviceName_().empty() ? std::string("set a port...") : midiDeviceName_(),
                          "settings.midi_port");
      settingsBtns_.push_back({midiPortBtn, 211, "midi_port"});

      // What notes, knobs and OSC addresses do: the MIDI map (its own page).
      {
        refreshMidiMapEngine();
        const std::size_t rows = midiMap_.rows(deckboy::midimap::Origin::Computer).size() +
                                 midiMap_.rows(deckboy::midimap::Origin::Show).size();
        SDL_Rect mapBtn = settingsRow(midiX, midiW, midiY, sRowH, "Map", sGap);
        drawUIValueControl(mapBtn, "OPEN THE MAP  (" + std::to_string(rows) + (rows == 1 ? " row)" : " rows)"));
        settingsBtns_.push_back({mapBtn, kSettingsActionMidiMapOpen, "midimap_open"});
      }
      // The monitor, here as well as under REMOTE CONTROL: setting up a
      // controller is when you want to see what it sends (the same tester).
      {
        SDL_Rect monBtn = settingsRow(midiX, midiW, midiY, sRowH, "Monitor", sGap);
        drawUIValueControl(monBtn, "open the monitor");
        settingsBtns_.push_back({monBtn, kSettingsActionInputMonitor, "input_monitor"});
      }
      // Show control is not in the map: it has its own fixed meaning.
      const char* kMidiMappings[] = {
        "MMC Play / Stop / Goto -> transport",
        "MSC Trigger -> cue by id",
      };
      for (const char* line : kMidiMappings) {
        drawTextSafe(controlRenderer_, fontSmall_,
                     SDL_Rect{midiX, midiY, midiW, sLineH}, line, soft);
        midiY += sLineH;
      }
      midiY += sGap;

      // WHICH device on the rig we answer to. 127 is all-call; anything else
      // has to match exactly, because acting on a GO meant for the lighting
      // desk is worse than missing one. Saved in the show, previously with no
      // way to set it.
      {
        SDL_Rect idBtn = settingsRow(midiX, midiW, midiY, sRowH, "MSC device id", sGap);
        drawUIValueControl(idBtn,
          project_.showControlDeviceId >= 127
            ? std::string("127 (all-call)")
            : std::to_string(project_.showControlDeviceId));
        settingsBtns_.push_back({idBtn, kSettingsActionShowControlId, "show_control_device_id"});
      }

      }
      drawCard(remoteRect, "REMOTE CONTROL", "Companion / OSC ingress and HyperDeck emulation");
      // Three questions, three rows, and the running state underneath them.
      // The controls used to sit on the LEFT with a sentence of explanation to
      // their right, which is the mirror image of every other card in the
      // program -- so on this one page the eye had to look left for the answer
      // and right for the question.
      const int remoteX = cardBodyX(remoteRect);
      const int remoteW = cardBodyW(remoteRect);
      int remoteY = cardBodyY(remoteRect);

      SDL_Rect portBtn =
        settingsRow(remoteX, remoteW, remoteY, sRowH, "Companion / OSC port", sGap);
      drawUIValueControl(portBtn, std::to_string(companionPort_));
      settingsBtns_.push_back({portBtn, 220, "osc_port"});

      SDL_Rect hyperToggle =
        settingsRow(remoteX, remoteW, remoteY, sRowH, "HyperDeck emulation", sGap);
      drawPill(hyperToggle, project_.hyperDeckEnabled, "ON", "OFF",
               kSettingsActionHyperDeckToggle);

      SDL_Rect remoteToggle =
        settingsRow(remoteX, remoteW, remoteY, sRowH, "Listen on", sGap);
      drawPill(remoteToggle, project_.allowRemoteNetwork,
               "ALL INTERFACES", "LOCALHOST ONLY", kSettingsActionAllowRemoteToggle);

      // WHO ELSE MAY CONTROL THIS MACHINE, once it listens beyond itself.
      SDL_Rect trustBtn =
        settingsRow(remoteX, remoteW, remoteY, sRowH, "Trusted controllers", sGap);
      drawUIValueControl(trustBtn, trim(project_.trustedControllers).empty()
                                     ? std::string("only this computer")
                                     : project_.trustedControllers);
      settingsBtns_.push_back({trustBtn, kSettingsActionTrustedControllers, "trusted_controllers"});

      SDL_Rect passBtn =
        settingsRow(remoteX, remoteW, remoteY, sRowH, "Companion passphrase", sGap);
      drawUIValueControl(passBtn, project_.companionPassphrase.empty() ? std::string("off")
                                                                       : std::string("set"));
      settingsBtns_.push_back({passBtn, kSettingsActionCompanionPassphrase, "companion_passphrase"});

      SDL_Rect refusedBtn =
        settingsRow(remoteX, remoteW, remoteY, sRowH, "Last refused", sGap);
      if (controlLastRefused_.empty()) {
        drawUIValueControl(refusedBtn, "nobody");
      } else {
        drawPill(refusedBtn, false, "", "ALLOW " + controlLastRefused_, kSettingsActionTrustLastRefused);
      }

      // SYNC: Pockets, Minis and a backup desk FOLLOW this one (SYNC_DESIGN).
      SDL_Rect leadToggle =
        settingsRow(remoteX, remoteW, remoteY, sRowH, "Lead other machines", sGap);
      drawPill(leadToggle, project_.syncLead, "LEADING", "OFF", kSettingsActionSyncLeadToggle);

      // ...or follow one: a BACKUP (dark until the primary fails) or FLEET.
      SDL_Rect followBtn = settingsRow(remoteX, remoteW, remoteY, sRowH, "Follow a desk", sGap);
      drawUIValueControl(followBtn, project_.syncFollowHost.empty() ? std::string("off") : project_.syncFollowHost);
      settingsBtns_.push_back({followBtn, kSettingsActionSyncFollowHost, "sync_follow_host"});
      SDL_Rect roleBtn = settingsRow(remoteX, remoteW, remoteY, sRowH, "Follow as", sGap);
      drawPill(roleBtn, project_.syncFollowRole != "fleet", "BACKUP", "FLEET", kSettingsActionSyncFollowRole);
      SDL_Rect takeoverBtn = settingsRow(remoteX, remoteW, remoteY, sRowH, "Backup takes over after", sGap);
      drawUIValueControl(takeoverBtn, formatSeconds(project_.syncTakeoverMs / 1000.0) + " " +
                                        deckboy::core::i18n::translate("of silence"));
      settingsBtns_.push_back({takeoverBtn, kSettingsActionSyncTakeoverMs, "sync_takeover"});
      SDL_Rect atemCutBtn = settingsRow(remoteX, remoteW, remoteY, sRowH, "Backup cuts the ATEM to", sGap);
      drawUIValueControl(atemCutBtn, project_.syncBackupAtemInput > 0
                                       ? deckboy::core::i18n::format("input {1}", {std::to_string(project_.syncBackupAtemInput)})
                                       : std::string("no cut"));
      settingsBtns_.push_back({atemCutBtn, kSettingsActionSyncBackupAtem, "sync_backup_atem"});
      SDL_Rect drillBtn = settingsRow(remoteX, remoteW, remoteY, sRowH, "Backup", sGap);
      if (!followingAsBackup()) {
        drawUIValueControl(drillBtn, "not a backup");
      } else {
        drawPill(drillBtn, backupLive_, "RE-ARM", "DRILL", kSettingsActionSyncBackupDrill);
      }

      // Every message from a controller, and what Deckboy did with it.
      SDL_Rect monitorBtn =
        settingsRow(remoteX, remoteW, remoteY, sRowH, "MIDI and OSC monitor", sGap);
      drawUIValueControl(monitorBtn, "open the monitor");
      settingsBtns_.push_back({monitorBtn, kSettingsActionInputMonitor, "input_monitor"});

      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{remoteX, remoteY, remoteW, sLineH},
                   project_.hyperDeckEnabled
                     ? deckboy::core::i18n::format(
                         "Answers ATEM Software Control as a deck on TCP 9993 at {1}",
                         {hyperDeckReachableAddress()})
                     : std::string("HyperDeck emulation is off."), soft);
      remoteY += sLineH;
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{remoteX, remoteY, remoteW, sLineH},
                   project_.allowRemoteNetwork
                     ? (trim(project_.trustedControllers).empty()
                          ? "All interfaces, but only this computer is trusted yet."
                          : "All interfaces; trusted machines only.")
                     : "Listening on localhost (127.0.0.1).", soft);
      remoteY += sLineH;
      {
        std::string followers;
        for (const auto& f : syncFollowers_) followers += (followers.empty() ? "" : ", ") + f.name;
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{remoteX, remoteY, remoteW, sLineH},
                     !project_.syncLead ? std::string("Not leading: no other machine can follow this desk.")
                     : syncFollowers_.empty() ? std::string("Leading. Nobody is following yet.")
                     : deckboy::core::i18n::format("Following this desk: {1}", {followers}), soft);
        remoteY += sLineH;
        SDL_Color bannerColour {};
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{remoteX, remoteY, remoteW, sLineH},
                     project_.syncFollowHost.empty() ? std::string("Not following another desk.")
                                                     : deskFollowBanner(&bannerColour), soft);
      }

      drawCard(oscRect, "OSC QUERY / FEEDBACK", "Discovery and mirrored state");
      std::string queryStatus = project_.oscQueryEnabled ? (oscQueryReady_ ? "running" : "error") : "off";
      const int oscX = cardBodyX(oscRect);
      const int oscW = cardBodyW(oscRect);
      int oscY = cardBodyY(oscRect);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{oscX, oscY, oscW, sLineH},
                   "query status: " + queryStatus, soft);
      oscY += sLineH + sGap;

      SDL_Rect queryToggle = settingsRow(oscX, oscW, oscY, sRowH, "OSC Query", sGap);
      drawPill(queryToggle, project_.oscQueryEnabled, "ON", "OFF",
               kSettingsActionOscQueryToggle);

      SDL_Rect queryPortBtn = settingsRow(oscX, oscW, oscY, sRowH, "HTTP port", sGap);
      drawUIValueControl(queryPortBtn, std::to_string(project_.oscQueryPort));
      settingsBtns_.push_back({queryPortBtn, kSettingsActionOscQueryPortPrompt, "osc_query_port"});

      SDL_Rect fbToggle = settingsRow(oscX, oscW, oscY, sRowH, "Mirror state", sGap);
      drawPill(fbToggle, project_.oscFeedbackMirrorEnabled, "ON", "OFF",
               kSettingsActionOscFeedbackMirrorToggle);

      SDL_Rect fbRateBtn = settingsRow(oscX, oscW, oscY, sRowH, "Mirror rate", sGap);
      drawUIValueControl(fbRateBtn, std::to_string(project_.oscFeedbackRateMs) + " ms");
      settingsBtns_.push_back({fbRateBtn, kSettingsActionOscFeedbackRatePrompt, "osc_feedback_rate"});

      // ── vMix-COMPATIBLE SURFACE ─────────────────────────────────────────
      //
      // Deckboy speaks one protocol that nothing else speaks. These are vMix's
      // own ports and vMix's own commands, so a Stream Deck plugin, Companion
      // module or touch panel built for a vMix rig drives this desk with
      // nothing further written by anybody.
      //
      // ON AND LISTENING ARE DIFFERENT THINGS, and the status line says which.
      // A machine that also runs vMix has 8088 taken, and an operator who is
      // told "on" while nothing is bound spends the evening on it.
      drawCard(vmixRect, "vMix API", "Panels built for a vMix rig, unchanged");
      {
        const int vmX = cardBodyX(vmixRect);
        const int vmW = cardBodyW(vmixRect);
        int vmY = cardBodyY(vmixRect);
        const std::string vmixStatus =
          !project_.vmixApiEnabled ? std::string("off")
          : vmixReady_ ? ("listening on " + std::to_string(project_.vmixHttpPort) +
                          " and " + std::to_string(project_.vmixTcpPort))
                       : std::string("on, but neither port could be opened");
        drawTextSafe(controlRenderer_, fontSmall_,
                     SDL_Rect{vmX, vmY, vmW, sLineH},
                     "status: " + vmixStatus, soft);
        vmY += sLineH + sGap;

        SDL_Rect vmixToggle = settingsRow(vmX, vmW, vmY, sRowH, "vMix API", sGap);
        drawPill(vmixToggle, project_.vmixApiEnabled, "ON", "OFF",
                 kSettingsActionVmixToggle);

        SDL_Rect vmixHttpBtn = settingsRow(vmX, vmW, vmY, sRowH, "HTTP port", sGap);
        drawUIValueControl(vmixHttpBtn, std::to_string(project_.vmixHttpPort));
        settingsBtns_.push_back({vmixHttpBtn, kSettingsActionVmixHttpPortPrompt,
                                 "vmix_http_port"});

        SDL_Rect vmixTcpBtn = settingsRow(vmX, vmW, vmY, sRowH, "TCP port", sGap);
        drawUIValueControl(vmixTcpBtn, std::to_string(project_.vmixTcpPort));
        settingsBtns_.push_back({vmixTcpBtn, kSettingsActionVmixTcpPortPrompt,
                                 "vmix_tcp_port"});
      }

      }   // CONTROL: MIDI, remote control, OSC query, vMix
      if (!controlTab) {   // NETWORK: web monitor, phone, NMC, notes, adapters
      // ── WEB MONITOR ─────────────────────────────────────────────────────
      //
      // Every output, live, in a browser. The address is printed here, in
      // full, because "it is on" is no use to someone standing at a phone.
      drawCard(webMonRect, "WEB MONITOR", "Programme with sound in any browser");
      {
        const int wmX = cardBodyX(webMonRect);
        const int wmW = cardBodyW(webMonRect);
        int wmY = cardBodyY(webMonRect);
        const std::string wmStatus =
          !project_.webMonitorEnabled ? std::string("off")
          : webMonitorReady_ ? webMonitorUrl()
          : project_.webMonitorShareLan && project_.webMonitorPin.size() < 8
              ? "network sharing needs an 8+ character passphrase"
          : project_.webMonitorShareLan && webMonitorLanAddress().empty()
              ? "no active private Ethernet/Wi-Fi address"
              : "port " + std::to_string(project_.webMonitorPort) + " is busy";
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{wmX, wmY, wmW, sLineH},
                     "open: " + wmStatus, soft);
        wmY += sLineH + sGap;
        SDL_Rect wmToggle = settingsRow(wmX, wmW, wmY, sRowH, "Web monitor", sGap);
        drawPill(wmToggle, project_.webMonitorEnabled, "ON", "OFF", kSettingsActionWebMonitorToggle);
        // What it carries is chosen where every destination's picture is: on
        // its output, in Video Outputs. This says what it is and goes there.
        SDL_Rect wmSource = settingsRow(wmX, wmW, wmY, sRowH, "Shows", sGap);
        {
          const int webOut = findStreamOutputForProtocol("web");
          drawUIValueControl(wmSource, webOut < 0 ? std::string("programme")
            : outputSourceLabel(project_.outputs[static_cast<std::size_t>(webOut)].mirrorSourceOutputIndex));
          settingsBtns_.push_back({wmSource, kSettingsActionWebMonitorSource, "web_monitor_source"});
        }
        SDL_Rect wmMode = settingsRow(wmX, wmW, wmY, sRowH, "Mode", sGap);
        drawPill(wmMode, project_.webMonitorLowLatency, "LOW LATENCY", "WITH SOUND",
                 kSettingsActionWebMonitorLowLatency);
        SDL_Rect wmShare = settingsRow(wmX, wmW, wmY, sRowH, "Who can see it", sGap);
        drawPill(wmShare, project_.webMonitorShareLan, "THE NETWORK", "THIS COMPUTER",
                 kSettingsActionWebMonitorShareToggle);
        SDL_Rect wmQuality = settingsRow(wmX, wmW, wmY, sRowH, "Maximum quality",
                                        sGap);
        drawUIValueControl(wmQuality, std::to_string(project_.webMonitorMaxHeight) + "p");
        settingsBtns_.push_back({wmQuality, kSettingsActionWebMonitorQualityDropdown,
                                 "web_monitor_quality"});
        SDL_Rect wmClients = settingsRow(wmX, wmW, wmY, sRowH, "Viewers at once", sGap);
        drawUIValueControl(wmClients, std::to_string(project_.webMonitorMaxClients));
        settingsBtns_.push_back({wmClients, kSettingsActionWebMonitorClientsPrompt,
                                 "How many live pictures are sent at once. Pages and phone control "
                                 "always get through"});
        SDL_Rect wmPort = settingsRow(wmX, wmW, wmY, sRowH, "Port", sGap);
        drawUIValueControl(wmPort, std::to_string(project_.webMonitorPort));
        settingsBtns_.push_back({wmPort, kSettingsActionWebMonitorPortPrompt, "web_monitor_port"});
        SDL_Rect wmPin = settingsRow(wmX, wmW, wmY, sRowH, "Passphrase", sGap);
        drawUIValueControl(wmPin, project_.webMonitorPin.empty() ? std::string("none")
                                                                  : std::string("set"));
        settingsBtns_.push_back({wmPin, kSettingsActionWebMonitorPinPrompt, "web_monitor_pin"});
        // A phone in the booth should not have to be typed into.
        SDL_Rect wmQr = settingsRow(wmX, wmW, wmY, sRowH, "Phone access", sGap);
        drawSettingsStateFill(wmQr, false);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, wmQr, "QR CODE", settingsStateInk(false));
        settingsBtns_.push_back({wmQr, kSettingsActionWebMonitorQr, "web_monitor_qr"});
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{wmX, wmY, wmW, sLineH},
                     "Phone control is in PHONE & TABLET", soft);
      }

      // ── PHONE & TABLET ──────────────────────────────────────────────────
      //
      // A controller for the whole desk, not a Web Monitor setting: its own
      // switch, working with the monitor off. It shares the monitor's port and
      // passphrase; a phone that scans SCAN TO PAIR connects with no typing
      // and keeps its own key, which FORGET ALL takes back.
      drawCard(phoneRect, "PHONE & TABLET", "Run the show from a phone");
      {
        const int phX = cardBodyX(phoneRect);
        const int phW = cardBodyW(phoneRect);
        int phY = cardBodyY(phoneRect);
        const std::string phStatus = !project_.webRemoteEnabled ? (project_.crewPagesEnabled ? crewPagesStatus() : std::string("off"))
          : webMonitorReady_ ? webRemoteUrl()
          : project_.webMonitorPin.size() < 8 ? std::string("needs an 8+ character passphrase")
          : webMonitorLanAddress().empty() ? std::string("no active private Ethernet/Wi-Fi address")
          : "port " + std::to_string(project_.webMonitorPort) + " is busy";
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{phX, phY, phW, sLineH}, "open: " + phStatus, soft);
        phY += sLineH + sGap;
        SDL_Rect phOn = settingsRow(phX, phW, phY, sRowH, "Phone control", sGap);
        drawPill(phOn, project_.webRemoteEnabled, "ON", "OFF", kSettingsActionWebRemoteToggle);
        SDL_Rect phCrew = settingsRow(phX, phW, phY, sRowH, "Crew pages", sGap);
        drawPill(phCrew, project_.crewPagesEnabled, "ON", "OFF", kSettingsActionCrewPages);
        SDL_Rect phPin = settingsRow(phX, phW, phY, sRowH, "Passphrase (shared)", sGap);
        drawUIValueControl(phPin, project_.webMonitorPin.empty() ? std::string("none") : std::string("set"));
        settingsBtns_.push_back({phPin, kSettingsActionWebMonitorPinPrompt, "web_monitor_pin"});
        SDL_Rect phPair = settingsRow(phX, phW, phY, sRowH, "Pair a phone", sGap);
        drawSettingsStateFill(phPair, false);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, phPair, "SCAN TO PAIR", settingsStateInk(false));
        settingsBtns_.push_back({phPair, kSettingsActionPhonePair,
                                 "A QR code a phone scans to connect with no typing; works once, for two minutes"});
        SDL_Rect phForget = settingsRow(phX, phW, phY, sRowH, "Paired phones", sGap);
        const int paired = pairedPhoneCount();
        drawSettingsStateFill(phForget, false);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, phForget,
                             paired == 0 ? std::string("NONE") : std::to_string(paired) + "  FORGET ALL",
                             settingsStateInk(false));
        settingsBtns_.push_back({phForget, kSettingsActionPhoneForget,
                                 "Forget every paired phone: each needs the QR code or the passphrase again"});
        // FROM ANYWHERE, through Tailscale: the address, and a pairing code for it.
        SDL_Rect phTail = settingsRow(phX, phW, phY, sRowH, "From anywhere", sGap);
        const std::string tailUrl = webRemoteTailnetUrl();
        drawUIValueControl(phTail, !project_.webRemoteEnabled ? std::string("turn phone control on")
                                   : tailUrl.empty() ? std::string("install Tailscale here and on the phone")
                                   : "SCAN TO PAIR  " + tailUrl);
        settingsBtns_.push_back({phTail, kSettingsActionPhoneTailnet,
                                 "Through Tailscale (a private network between your own devices): the phone "
                                 "reaches the desk from anywhere, with nothing opened to the internet"});
        SDL_Rect phHaptics = settingsRow(phX, phW, phY, sRowH, "Haptics", sGap);
        drawPill(phHaptics, project_.webRemoteHaptics, "ON", "OFF", kSettingsActionPhoneHaptics);
      }

      // ── NMC IN & OUT ────────────────────────────────────────────────────
      //
      // Both directions were built and both were reachable only by setting
      // environment variables before launch, which meant they could not be
      // saved with a show and effectively did not exist on a show floor.
      //
      // IN receives transport from another machine; OUT sends ours to one. The
      // direction decides which of the two address fields matters, so only the
      // relevant one is offered -- a target host in input mode and a source
      // filter in output mode are each just something else to get wrong.
      drawCard(nmcRect, "NMC IN & OUT", "Transport sync with another machine");
      {
        const int nmcX = cardBodyX(nmcRect);
        const int nmcW = cardBodyW(nmcRect);
        int nmcY = cardBodyY(nmcRect);
        const bool nmcOut = resolvedNmcSyncMode() == "output";

        SDL_Rect nmcOnBtn = settingsRow(nmcX, nmcW, nmcY, sRowH, "NMC sync", sGap);
        drawPill(nmcOnBtn, project_.nmcSyncEnabled, "ON", "OFF",
                 kSettingsActionIntegrationNmcToggle);

        SDL_Rect nmcDirBtn = settingsRow(nmcX, nmcW, nmcY, sRowH, "Direction", sGap);
        drawUIValueControl(nmcDirBtn, nmcOut ? "SENDING OUT" : "LISTENING IN");
        settingsBtns_.push_back({nmcDirBtn, kSettingsActionNmcModeCycle, "nmc_mode"});

        SDL_Rect nmcPortBtn = settingsRow(nmcX, nmcW, nmcY, sRowH, "Port", sGap);
        drawUIValueControl(nmcPortBtn, std::to_string(resolvedNmcSyncPort()));
        settingsBtns_.push_back({nmcPortBtn, kSettingsActionNmcPortPrompt, "nmc_port"});

        // The direction decides which of the two address fields matters, so
        // only the relevant one is offered -- a target host in input mode and a
        // source filter in output mode are each just something else to get wrong.
        SDL_Rect nmcAddrBtn =
          settingsRow(nmcX, nmcW, nmcY, sRowH, nmcOut ? "Send to" : "Accept from", sGap);
        std::string nmcAddrValue;
        if (nmcOut) {
          nmcAddrValue = resolvedNmcSyncTargetHost();
        } else {
          const std::string filter = resolvedNmcSyncSourceFilter();
          nmcAddrValue = filter.empty() ? std::string("anyone") : filter;
        }
        drawUIValueControl(nmcAddrBtn, nmcAddrValue);
        settingsBtns_.push_back({nmcAddrBtn,
                                 nmcOut ? kSettingsActionNmcTargetPrompt
                                        : kSettingsActionNmcSourcePrompt,
                                 "nmc_addr"});

        drawTextSafe(controlRenderer_, fontSmall_,
                     SDL_Rect{nmcX, nmcY, nmcW, sLineH},
                     nmcOut ? "Sends PLAY / PAUSE / STOP / LOCATE as the transport moves."
                            : "Incoming transport arrives as NMCEVENT.", soft);
      }

      drawCard(notesRect, "DISCOVERY / NOTES", "Network-facing runtime notes");
      const int notesX = cardBodyX(notesRect);
      const int notesLineY = cardBodyY(notesRect);
      int notesTextW = cardBodyW(notesRect);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{notesX, notesLineY, notesTextW, sLineH},
                   "OSC subscribe: send /deckboy/subscribe from your controller.", soft);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{notesX, notesLineY + netLineH, notesTextW, sLineH},
                   "NDI transport is configured per output in Video Outputs.", soft);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{notesX, notesLineY + netLineH * 2, notesTextW, sLineH},
                   "NMC mode / host / port are runtime-configurable for sync work.", soft);

      drawCard(integrationRect, "INTEGRATION ADAPTERS", "ATEM, NDI trigger, NMC, MTC, LTC, Art-Net, and Tally/TSL");
      IntegrationBackendRuntimeRoute integrationRoute = resolveIntegrationBackendRuntimeRoute();
      const int integX = cardBodyX(integrationRect);
      const int integrationLineY = cardBodyY(integrationRect);
      int integTextW = cardBodyW(integrationRect);
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{integX, integrationLineY, integTextW, sLineH},
                   integrationRoute.summary, soft);
      int atemBridgePortDisplay = atemTallyBridge_.port();
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect{integX, integrationLineY + netLineH, integTextW, sLineH},
                   "atem " + std::to_string(atemBridgePortDisplay) + "  artnet " + std::to_string(project_.artNetPort), soft);

      // EIGHT ADAPTERS, EIGHT ROWS, then the two ports they need.
      //
      // This was a 2x4 grid of pills, each carrying its own question ("TSL
      // TALLY OFF"), and the ports and the all-off switch were pinned to the
      // bottom of the card in a separate two-row footer at yet another width.
      // A grid reads as a keypad; these are eight independent questions, and
      // eight rows is what eight independent questions look like everywhere
      // else in the program.
      //
      // NMC IS NOT HERE. It has its own card on this page, with the direction,
      // the port and the address it needs -- and a second switch for the same
      // thing, eight rows away from the first, is how an operator ends up
      // turning something on twice and off once.
      int integY = integrationLineY + netLineH * 2 + sGap;

      struct AdapterRow {
        const char* label;
        bool on;
        int action;
      };
      const AdapterRow adapterRows[] = {
        {"ATEM tally",     project_.atemTriggerEnabled,
         kSettingsActionIntegrationAtemToggle},
        {"NDI trigger",    project_.ndiTriggerEnabled,
         kSettingsActionIntegrationNdiTriggerToggle},
        {"MTC in",         project_.mtcIngestEnabled,
         kSettingsActionIntegrationMtcToggle},
        {"LTC in",         project_.ltcIngestEnabled,
         kSettingsActionIntegrationLtcToggle},
        {"Art-Net / DMX",  project_.dmxArtNetEnabled,
         kSettingsActionIntegrationArtNetToggle},
        {"TSL tally out",  project_.tslTallyEnabled,
         kSettingsActionIntegrationTslToggle},
        {"Timecode chase", focusedDeck().timecodeChaseEnabled,
         kSettingsActionIntegrationTimecodeChaseToggle},
        {"Timecode run",   focusedDeck().timecodeRunEnabled,
         kSettingsActionIntegrationTimecodeRunToggle},
      };
      for (const AdapterRow& a : adapterRows) {
        SDL_Rect row = settingsRow(integX, integTextW, integY, sRowH, a.label, sGap);
        drawPill(row, a.on, "ON", "OFF", a.action);
      }

      SDL_Rect tslPortBtn = settingsRow(integX, integTextW, integY, sRowH, "Tally port", sGap);
      drawUIValueControl(tslPortBtn, std::to_string(project_.tslTallyPort));
      settingsBtns_.push_back({tslPortBtn, kSettingsActionIntegrationTslPortPrompt, "integration_tsl_port"});

      SDL_Rect tslAddrBtn = settingsRow(integX, integTextW, integY, sRowH, "Tally address", sGap);
      drawUIValueControl(tslAddrBtn, project_.tslTallyAddress.empty()
                                       ? std::string("255.255.255.255")
                                       : project_.tslTallyAddress);
      settingsBtns_.push_back({tslAddrBtn, kSettingsActionIntegrationTslAddrPrompt, "integration_tsl_address"});

      SDL_Rect artNetPortBtn = settingsRow(integX, integTextW, integY, sRowH, "Art-Net port", sGap);
      drawUIValueControl(artNetPortBtn, std::to_string(project_.artNetPort));
      settingsBtns_.push_back({artNetPortBtn, kSettingsActionIntegrationArtNetPortPrompt, "integration_artnet_port"});

      bool allAdaptersEnabled = project_.atemTriggerEnabled && project_.ndiTriggerEnabled &&
                                project_.nmcSyncEnabled && project_.mtcIngestEnabled &&
                                project_.ltcIngestEnabled && project_.dmxArtNetEnabled;
      SDL_Rect allToggleBtn = settingsRow(integX, integTextW, integY, sRowH, "Every adapter", sGap);
      drawPill(allToggleBtn, allAdaptersEnabled, "ALL ON", "ALL OFF",
               kSettingsActionIntegrationAllToggle);

      // ── TALLY TRIGGERS ──────────────────────────────────────────────────
      //
      // Its own card, in labelled rows, because this is a FEATURE rather than
      // a bag of switches. The adapter grid above is the right shape for
      // things that are only on or off; tally is a trigger, a source, an input
      // and a decision about what happens on the way back down, and four pills
      // in a two-by-two grid say none of that.
      //
      // Label on the left, control on the right, one row per question -- so it
      // reads as the sentence it is: watch THIS switcher, on THIS input, and
      // when we come off air, do THIS.
      }   // NETWORK: web monitor, phone, NMC, notes, adapters
      if (controlTab) {   // CONTROL: tally triggers
      drawCard(tallyRect, "TALLY TRIGGERS", "Roll when the show cuts to you");
      {
        const int tX = cardBodyX(tallyRect);
        const int tW = cardBodyW(tallyRect);
        int tY = cardBodyY(tallyRect);
        const int labelW = std::max(uiScaled(96), tW / 3);
        const int ctlX = tX + labelW + sPad;
        const int ctlW = std::max(uiScaled(80), tX + tW - ctlX);

        auto row = [&](const std::string& label) {
          drawTextSafe(controlRenderer_, fontSmall_,
                       SDL_Rect{tX, tY, labelW, sChipH}, label, soft);
          SDL_Rect r {ctlX, tY, ctlW, sChipH};
          tY += sChipH + sGap;
          return r;
        };

        // ATEM: the switcher, the input, and whether we are watching.
        SDL_Rect atemOnRow = row("ATEM switcher");
        const int halfW = (ctlW - sPad) / 2;
        SDL_Rect atemOnBtn {atemOnRow.x, atemOnRow.y, halfW, sChipH};
        SDL_Rect atemHostBtn {atemOnRow.x + halfW + sPad, atemOnRow.y,
                              ctlW - halfW - sPad, sChipH};
        drawPill(atemOnBtn, project_.atemTallyTriggerEnabled, "WATCHING", "OFF",
                 kSettingsActionAtemTallyTriggerToggle);
        Primitives::drawFramedPanel(controlRenderer_, atemHostBtn, pal.mid, pal.deep, pal.light);
        drawCenteredText(controlRenderer_, fontSmall_,
                         project_.atemSwitcherHost.empty() ? "address..."
                                                           : project_.atemSwitcherHost,
                         ink, atemHostBtn);
        settingsBtns_.push_back({atemHostBtn, kSettingsActionAtemSwitcherHostPrompt,
                                 "atem_switcher_host"});

        // LINKED is the only thing that separates a wrong address from a right
        // address and a wrong input, so it rides on the input row.
        SDL_Rect inputRow = row("Deckboy is input");
        Primitives::drawFramedPanel(controlRenderer_, inputRow, pal.mid, pal.deep, pal.light);
        std::string inputLabel = "choose...";
        if (project_.atemTallyInput > 0) {
          inputLabel = std::to_string(project_.atemTallyInput);
          for (const auto& [id, name] : atemSwitcher_.inputList()) {
            if (id == project_.atemTallyInput) { inputLabel += "  " + name; break; }
          }
        }
        if (atemSwitcher_.connected()) inputLabel += "   LINKED";
        drawCenteredText(controlRenderer_, fontSmall_, inputLabel, ink, inputRow);
        settingsBtns_.push_back({inputRow, kSettingsActionAtemTallyInputPrompt,
                                 "atem_tally_input"});

        // NDI needs no address: the receiver tells the sender.
        SDL_Rect ndiRow = row("NDI receiver");
        drawPill(ndiRow, project_.ndiTallyTriggerEnabled, "WATCHING", "OFF",
                 kSettingsActionNdiTallyTriggerToggle);

        // The decision that makes the trigger safe to arm.
        SDL_Rect offRow = row("When taken off air");
        Primitives::drawFramedPanel(controlRenderer_, offRow, pal.mid, pal.deep, pal.light);
        drawCenteredText(controlRenderer_, fontSmall_,
                         tallySwitchOffLabel(project_.tallySwitchOffAction), ink, offRow);
        // The handler cycles on 728; this row used to send 752, which nothing
        // handled, so a click did nothing (tools/check_tally_switch_off.py).
        settingsBtns_.push_back({offRow, kSettingsActionTallySwitchOffCycle, "tally_switch_off"});

        drawTextSafe(controlRenderer_, fontSmall_,
                     SDL_Rect{tX, tY, tW, sLineH},
                     "Going on air takes the cue. Deckboy never sends the switcher a command.",
                     soft);
      }

      // ── FIXTURES ────────────────────────────────────────────────────────
      //
      // The patch: named lights a DMX cue sets by name. A row a fixture --
      // name, type, universe, address, FIND, remove -- with an overlap shown
      // in the danger colour rather than refused, because re-patching passes
      // through a clash on its way to fixing one.
      // CONTROLLERS (app_controllers.ipp): what is connected, each one's map,
      // and the buzz on GO.
      if (controlTab) {
        drawCard(controllersRect, "CONTROLLERS", "Gamepads and flight sticks run the desk");
        const int cx2 = cardBodyX(controllersRect);
        const int cw2 = cardBodyW(controllersRect);
        int cy2 = cardBodyY(controllersRect);
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {cx2, cy2, cw2, sLineH},
                     controllers_.empty()
                       ? std::string("None connected. Pair a gamepad or plug in a stick.")
                       : deckboy::core::i18n::format("{1} connected.",
                                                     {std::to_string(controllers_.size())}),
                     soft);
        cy2 += sLineH + sGap;
        int index = 0;
        for (const auto& [id, slot] : controllers_) {
          (void) id;
          if (index >= kControllerMapSlots) break;
          const std::string mode = controllerMapMode(slot.name);
          SDL_Rect mapBtn = settingsRow(cx2, cw2, cy2, sRowH, slot.name, sGap);
          drawUIDropdownValue(mapBtn,
                              mode == "off" ? std::string("off") : mode == "own" ? std::string("my own (in the map)")
                                                                                 : std::string("ready-made"),
                              "settings.controller_map");
          settingsBtns_.push_back({mapBtn, kSettingsActionControllerMapBase + index, "controller_map"});
          ++index;
        }
        SDL_Rect rumbleBtn = settingsRow(cx2, cw2, cy2, sRowH, "Rumble on GO", sGap);
        drawSettingsToggle(rumbleBtn, project_.controllerRumble, "ON", "OFF");
        settingsBtns_.push_back({rumbleBtn, kSettingsActionControllerRumble, "controller_rumble"});
      }
      // KEYBOARD SHORTCUTS (app_shortcuts.ipp). James 2026-11-30: a card on
      // this tab; a change while Factory is in use makes "My keys"; a key
      // another action has moves here.
      if (controlTab) {
        drawCard(keysRect, "KEYBOARD SHORTCUTS", "Click a key, then press the new one");
        const int kx = cardBodyX(keysRect);
        const int kw = cardBodyW(keysRect);
        int ky = cardBodyY(keysRect);
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {kx, ky, kw, sLineH},
                     "A key another action has moves to the new one. UNDO puts it back.", soft);
        ky += sLineH + sGap;
        auto button = [&](const SDL_Rect& r, const std::string& label, int action, const char* name, bool lit = false) {
          Primitives::drawFramedPanel(controlRenderer_, r, lit ? pal.light : pal.mid, pal.deep, pal.light);
          drawCenteredText(controlRenderer_, fontSmall_, label, ink, r);
          settingsBtns_.push_back({r, action, name});
        };
        SDL_Rect profileBtn = settingsRow(kx, kw, ky, sRowH, "Profile", sGap);
        drawUIDropdownValue(profileBtn, activeShortcutProfile().name, "settings.key_profile");
        settingsBtns_.push_back({profileBtn, kSettingsActionKeysProfile, "key_profile"});
        {
          const int w4 = (kw - 3 * sGap) / 4;
          const char* labels[4] = {"NEW", "RENAME", "DELETE", "RESET ALL"};
          const int actions[4] = {kSettingsActionKeysNew, kSettingsActionKeysRename, kSettingsActionKeysDelete,
                                  kSettingsActionKeysReset};
          const char* names[4] = {"keys_new", "keys_rename", "keys_delete", "keys_reset"};
          for (int b = 0; b < 4; ++b) {
            button(SDL_Rect {kx + b * (w4 + sGap), ky, w4, sChipH}, labels[b], actions[b], names[b]);
          }
          ky += sRowH + sGap;
          const int w2 = (kw - sGap) / 2;
          button(SDL_Rect {kx, ky, w2, sChipH}, "EXPORT...", kSettingsActionKeysExport, "keys_export");
          button(SDL_Rect {kx + w2 + sGap, ky, kw - w2 - sGap, sChipH}, "IMPORT...", kSettingsActionKeysImport,
                 "keys_import");
          ky += sRowH + sGap;
        }
        const auto& groups = shortcutGroupNames();
        SDL_Rect groupBtn = settingsRow(kx, kw, ky, sRowH, "Keys for", sGap);
        drawUIDropdownValue(groupBtn, groups[static_cast<std::size_t>(std::clamp(shortcutGroupShown_, 0,
                                                                                    static_cast<int>(groups.size()) - 1))],
                            "settings.key_group");
        settingsBtns_.push_back({groupBtn, kSettingsActionKeysGroup, "key_group"});
        const auto& profile = activeShortcutProfile();
        const auto rows = shortcutRowsOfGroup(shortcutGroupShown_);
        for (int r = 0; r < static_cast<int>(rows.size()) && r < kKeysRowSlots; ++r) {
          const int action = rows[static_cast<std::size_t>(r)];
          SDL_Rect keysRow = settingsRow(kx, kw, ky, sRowH, shortcutActions()[static_cast<std::size_t>(action)].label, sGap);
          const int half = (keysRow.w - sGap) / 2;
          for (int slot = 0; slot < 2; ++slot) {
            const SDL_Rect chip {keysRow.x + slot * (half + sGap), keysRow.y, slot == 0 ? half : keysRow.w - half - sGap,
                                 sChipH};
            const bool listening = shortcutListenAction_ == action && shortcutListenSlot_ == slot;
            const std::string name = shortcutChordName(profile.keys[static_cast<std::size_t>(action)][static_cast<std::size_t>(slot)]);
            button(chip, listening ? std::string("press a key...") : name.empty() ? std::string("-") : name,
                   kSettingsActionKeysChipBase + r * 2 + slot, "key_chip", listening);
          }
        }
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {kx, ky, kw, sLineH},
                     "Esc, text fields and frame steps keep their keys.", soft);
      }
      }   // CONTROL: tally triggers
      if (!controlTab) {   // NETWORK: fixtures
      drawCard(fixturesRect, "FIXTURES",
               std::to_string(project_.fixtures.size()) + " patched - DMX cues set them by name");
      {
        const int fxX = cardBodyX(fixturesRect);
        const int fxW = cardBodyW(fixturesRect);
        int fxY = cardBodyY(fixturesRect);
        const int g = uiScaled(4);
        const int wName = fxW * 24 / 100, wType = fxW * 19 / 100, wUni = fxW * 8 / 100,
                  wAddr = fxW * 12 / 100, wDip = fxW * 16 / 100, wFind = fxW * 10 / 100;
        const int wDel = fxW - wName - wType - wUni - wAddr - wDip - wFind - g * 6;
        for (std::size_t i = 0; i < project_.fixtures.size(); ++i) {
          const deckboy::fixtures::Fixture& fixture = project_.fixtures[i];
          const int base = kSettingsActionFixtureRowBase + static_cast<int>(i) * kSettingsActionFixtureRowStride;
          const int clash = deckboy::fixtures::clashWith(project_.fixtures, i);
          const int last = fixture.address + deckboy::fixtures::footprint(fixture.type) - 1;
          int x = fxX;
          auto cell = [&](int w, const std::string& text, int action, const std::string& tip, bool danger = false) {
            SDL_Rect r {x, fxY, w, sRowH};
            drawUIPanel(r, danger ? pal.deleteBezel : pal.tile, pal.deep, pal.mid);
            drawCenteredTextSafe(controlRenderer_, fontSmall_, r, text, danger ? pal.light : pal.fg);
            settingsBtns_.push_back({r, action, tip});
            x += w + g;
          };
          cell(wName, fixture.name, base + 0, "Rename this fixture; every DMX cue follows the new name");
          cell(wType, deckboy::fixtures::fixtureTypeLabel(fixture.type), base + 1,
               "Dimmer, RGB, RGBW, RGBA, Dimmer + RGB, Dimmer + temperature");
          cell(wUni, "U" + std::to_string(fixture.universe), base + 2, "Universe (Art-Net port address or sACN universe)");
          cell(wAddr, last > fixture.address ? std::to_string(fixture.address) + "-" + std::to_string(last)
                                             : std::to_string(fixture.address),
               base + 3,
               clash >= 0 ? "Overlaps " + project_.fixtures[static_cast<std::size_t>(clash)].name
                          : std::string("First channel, 1-512"),
               clash >= 0);
          cell(wDip, videoDipLabel(fixture.videoDip), base + 6,
               "On a video roll: LEAVE, or how far it dips (OFF, 10, 20, 30, 50%)");
          cell(wFind, "FIND", base + 4, "Flash it to full white for two seconds");
          cell(wDel, "X", base + 5, "Remove it from the patch and from every DMX cue");
          fxY += sRowH + sGap;
        }
        // THE VIDEO-ROLL DIP: one switch and one fade for the whole patch.
        {
          SDL_Rect dipRow {fxX, fxY, fxW, sRowH};
          const int half = (fxW - g) / 2;
          SDL_Rect dipOn {dipRow.x, dipRow.y, half, sRowH};
          SDL_Rect dipFade {dipRow.x + half + g, dipRow.y, fxW - half - g, sRowH};
          drawPill(dipOn, project_.videoDipEnabled, "VIDEO DIP: ON", "VIDEO DIP: OFF", kSettingsActionVideoDipToggle);
          drawUIValueControl(dipFade, "FADE " + fmtFloat(static_cast<float>(project_.videoDipFadeSeconds), 1) + " s");
          settingsBtns_.push_back({dipFade, kSettingsActionVideoDipFade,
                                   "How long the lights take to dip, and to come back"});
          fxY += sRowH + sGap;
        }
        SDL_Rect addRow = settingsRow(fxX, fxW, fxY, sRowH, "Add a light", sGap);
        drawSettingsStateFill(addRow, false);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, addRow, "ADD FIXTURE", settingsStateInk(false));
        settingsBtns_.push_back({addRow, kSettingsActionFixtureAdd,
                                 "A dimmer at the next free address; change its type and address here"});
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{fxX, fxY, fxW, sLineH},
                     "Click a value to change it. A red address overlaps another fixture.", soft);
      }

      }   // NETWORK: fixtures
      SDL_SetRenderClipRect(controlRenderer_, hadSettingsClip ? &previousSettingsClip : nullptr);
      // Same reason as the System tab's identical block: a control clipped
      // out of view by the scroll must also stop taking clicks meant for
      // whatever is actually on screen over it.
      if (networkScrolls) {
        settingsBtns_.erase(
          std::remove_if(settingsBtns_.begin() + static_cast<std::ptrdiff_t>(networkButtonStart),
                         settingsBtns_.end(),
                         [&](const SettingsButton& b) {
                           SDL_Rect clipped {};
                           return !SDL_GetRectIntersection(&b.rect, &content, &clipped);
                         }),
          settingsBtns_.end());
      }
      if (settingsNetworkScrollMax_ > 0) {
        drawSettingsScrollHint(content, settingsNetworkScroll_, settingsNetworkScrollMax_);
      }

    } else if (settingsTab_ == 3) {
      // Video Outputs tab (simplified)
      const OutputTarget& outputTarget = focusedOutput();
      int focusedOutputIndex = std::clamp(project_.focusedOutputIndex, 0, std::max(0, static_cast<int>(project_.outputs.size()) - 1));
      auto [nativeW, nativeH] = displayNativeRenderSize(outputDisplayIndex(project_.focusedOutputIndex));
      auto [targetW, targetH] = outputRenderSizeForOutput(project_.focusedOutputIndex);
      std::string outputTypeLabel = normalizeOutputType(outputTarget.outputType);
      std::string mirrorLabel = outputTarget.mirrorSourceOutputIndex >= 0
        ? outputLabel(outputTarget.mirrorSourceOutputIndex)
        : "off";
      std::string streamProtocol = normalizeOutputStreamProtocol(outputTarget.streamProtocol);
      std::string streamUrl = trim(outputTarget.streamUrl);
      if (streamUrl.empty()) {
        streamUrl = defaultOutputStreamUrl(streamProtocol, focusedOutputIndex);
      }
        int outputDelayMs = std::clamp(outputTarget.outputDelayMs, 0, 5000);
      std::string outputColorSpace = normalizeOutputColorSpace(outputTarget.outputColorSpace);
      std::string outputLayoutMode = normalizeOutputLayoutMode(outputTarget.outputLayoutMode);
      int outputOrientation = normalizeOutputOrientationDegrees(outputTarget.outputOrientationDegrees);
      std::string ndiSource = trim(outputTarget.ndiSourceName).empty()
        ? defaultOutputNdiSourceName(outputTarget, focusedOutputIndex)
        : outputTarget.ndiSourceName;
      const bool allCardsNextOn = allTestCardToggleTurnsOn();
      auto drawActionBtn = [&](const SDL_Rect& rect, const std::string& label, int action, bool active = false) {
        drawSettingsStateFill(rect, active);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, rect, label,
                             settingsStateInk(active));
        settingsBtns_.push_back({rect, action, label});
      };

      // ═══════════════════════════════════════════════════════════════
      // VIDEO OUTPUTS — Sub-tabbed layout
      // ═══════════════════════════════════════════════════════════════

      int availW = content.w - uiScaled(24);
      const int kRowH = sTallH;
      // Was a bare 16 and a bare 14 -- the two constants on this tab that did
      // not scale. At 2x every row, gap and font around them doubled while
      // these stayed put, so the section labels and the gaps between sections
      // shrank to half-size relative to everything else. Same metrics as the
      // other tabs now, which is what makes a section header here line up with
      // a card header there.
      const int kLabelH = sLineH;
      const int kRowGap = uiScaled(5);
      // The gap between two controls sharing a row. Was a bare 4 repeated at
      // twenty sites, so at 2x every pair on this tab sat half a gap apart
      // while the buttons either side had doubled.
      const int kCtlGap = uiScaled(4);
      // How tall a framed section has to be to hold these rows.
      //
      // Every section here reserved `rows * (kRowH + kRowGap)` and every one
      // of them was a few pixels short, because VerticalLayout does not use
      // the numbers it is given verbatim: it snaps each slice UP to the 8px
      // layout grid and snaps the section body DOWN to it. At 1x a 30px row
      // costs 32, so DECKLINK's four rows needed 143px inside a body of 140
      // and the fourth -- the 10-BIT toggle -- was clamped to a squashed
      // sliver on every platform. Reserve what the layout will actually take.
      auto sectionH = [&](const std::vector<int>& rows) {
        int h = settingsHeaderHeight(fontSmall_) + sPad + kLayoutSpacingUnit;
        bool first = true;
        for (int r : rows) {
          if (!first) h += kRowGap;
          h += snapUpToGrid(r);
          first = false;
        }
        return h;
      };
      const int kSectionGap = uiScaled(14);

      // Section frame helper — same cartridge label-plate treatment as
      // drawSettingsCard; body rect is unchanged so section content is
      // untouched.
      // Shares the plate contract with drawSettingsCard so a section header on
      // this tab sits exactly where a card header sits on the System tab.
      auto drawSectionFrame = [&](const SDL_Rect& rect, const std::string& title) {
        Primitives::drawFramedPanel(controlRenderer_, rect, pal.shellInner, pal.deep, pal.light);
        SDL_Rect hdr = drawSettingsPlate(rect, title, fontSmall_);
        int bodyTop = hdr.y + hdr.h + uiScaled(6);
        return SDL_Rect {rect.x + sPad, bodyTop, rect.w - sPad * 2,
                         std::max(0, rect.y + rect.h - bodyTop - sPad)};
      };
      auto sectionHeaderRect = [&](const SDL_Rect& rect) {
        return settingsPlateRect(rect, fontSmall_);
      };

      // ─── Header: Output Selector + Enable Toggle ───
      // ADD OUTPUT sits against the picker it adds to (James, 2026-11-13: it
      // was two sections down, under the playlist buttons).
      const int addOutW = measuredTextWidth(fontSmall_, "ADD OUTPUT") + uiScaled(24);
      const int renameOutW = measuredTextWidth(fontSmall_, "RENAME") + uiScaled(24);
      int headerBtnW = std::min(uiScaled(240), (availW - uiScaled(12) * 4 - addOutW - renameOutW - kCtlGap * 2) / 5);
      SDL_Rect outSelectRect {cx, cy, headerBtnW, std::max(sTallH, uiScaled(32))};
      // A list of the outputs by name, not a click that steps to the next
      // one: with four outputs, reaching the third took two clicks and a
      // guess at which way round it went.
      drawUIDropdown(outSelectRect, "Output", outputLabel(focusedOutputIndex), "settings.focused_output");
      settingsBtns_.push_back({outSelectRect, 251, "choose_output"});
      SDL_Rect renameOutBtn {outSelectRect.x + outSelectRect.w + kCtlGap, cy, renameOutW, outSelectRect.h};
      drawActionBtn(renameOutBtn, "RENAME", kSettingsActionOutputRename, false);
      SDL_Rect addOutBtn {renameOutBtn.x + renameOutBtn.w + kCtlGap, cy, addOutW, outSelectRect.h};
      drawActionBtn(addOutBtn, "ADD OUTPUT", kSettingsActionOutputAdd, false);
      SDL_Rect enableBtn {addOutBtn.x + addOutBtn.w + uiScaled(12), cy, headerBtnW, std::max(sTallH, uiScaled(32))};
      drawActionBtn(enableBtn, outputTarget.enabled ? "OUTPUT ON" : "OUTPUT OFF", kSettingsActionOutputToggle, outputTarget.enabled);
      // THE TEST CARD, where Mitti keeps its button: up on this output in one
      // click, on every sub-tab, and down again in one. It replaces this
      // output's picture only -- no deck or cue is touched.
      SDL_Rect testCardBtn {enableBtn.x + headerBtnW + uiScaled(12), cy, headerBtnW, enableBtn.h};
      // A matching pair, each saying what a press does and where (James
      // 12-09: "two buttons, test pattern and card!?"): CARD ON Output 1 /
      // CARD OFF Output 1 beside CARD ON ALL / CARD OFF ALL.
      drawActionBtn(testCardBtn,
                    deckboy::core::i18n::format(outputTarget.outputTestCardEnabled ? "CARD OFF {1}" : "CARD ON {1}",
                                                {outputLabel(focusedOutputIndex)}),
                    kSettingsActionOutputTestCardToggle, outputTarget.outputTestCardEnabled);
      SDL_Rect testCardAllBtn {testCardBtn.x + headerBtnW + uiScaled(12), cy, headerBtnW, enableBtn.h};
      drawActionBtn(testCardAllBtn, allCardsNextOn ? "CARD ON ALL" : "CARD OFF ALL",
                    kSettingsActionOutputTestCardAllToggle, !allCardsNextOn);
      // The moving card as movie files, for players and processors that stay
      // after the laptop goes: one per output when they share a canvas.
      SDL_Rect testCardExportBtn {testCardAllBtn.x + headerBtnW + uiScaled(12), cy, headerBtnW, enableBtn.h};
      drawActionBtn(testCardExportBtn, testCardExport_ ? "EXPORTING..." : "EXPORT CARD",
                    kSettingsActionOutputTestCardExport, testCardExport_ != nullptr);
      cy += std::max(sTallH, uiScaled(32)) + uiScaled(6);

      // ─── Sub-tab bar ───
      settingsVideoSubTab_ = std::clamp(settingsVideoSubTab_, 0, 4);
      // Standard AV desk vocabulary, the words that appear on a projector menu
      // or in Mitti/QLab/Resolume — not invented ones. "Screen" is the physical
      // panel this output drives, "Geometry" is the projector-menu term for
      // crop/edge shaping, "Devices" is where the frame is sent (NDI/SDI/Spout).
      // The earlier "Shaping"/"Destinations" pair was atypical and overlapping.
      const std::vector<std::string> subTabs {"Screen", "Geometry", "Devices", "Streaming", "Phones"};
      {
        // Same cartridge-shelf treatment as the main tab bar, one size down.
        const int kSubTabH = std::max(uiScaled(30), textLineHeight(fontSmall_) + uiScaled(12));
        int subTabW = (availW - (static_cast<int>(subTabs.size()) - 1) * uiScaled(4)) / static_cast<int>(subTabs.size());
        for (int st = 0; st < static_cast<int>(subTabs.size()); ++st) {
          bool active = (st == settingsVideoSubTab_);
          int recess = active ? 0 : uiScaled(4);
          SDL_Rect stBtn {cx + st * (subTabW + uiScaled(4)), cy + recess, subTabW, kSubTabH - recess};
          Primitives::drawFramedPanel(controlRenderer_, stBtn,
                                      active ? pal.dark : pal.light, pal.deep,
                                      active ? pal.light : pal.mid);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, stBtn, subTabs[st],
                               active ? pal.light : pal.deep);
          settingsBtns_.push_back({stBtn, kSettingsActionVideoSubTabBase + st, subTabs[st]});
        }
        cy += kSubTabH + uiScaled(10);
      }

      // ─── Sub-tab content area ───
      int subContentW = availW;
      int subContentH = content.y + content.h - cy - kCtlGap;
      const int subContentTop = cy;
      // Scrolled, and clipped to the frame while it is. The sections below run
      // past the bottom of the modal on Devices at 1x -- AMWA NMOS was drawn
      // half outside it and, with the scroll switched off, could not be
      // reached by any means -- and every sub-tab runs past it at 2x.
      settingsVideoScroll_ = std::max(0, settingsVideoScroll_);
      int sy = cy - settingsVideoScroll_; // content Y cursor

      SDL_Rect previousVideoClip {};
      bool hadVideoClip = SDL_RenderClipEnabled(controlRenderer_) == true;
      if (hadVideoClip) {
        SDL_GetRenderClipRect(controlRenderer_, &previousVideoClip);
      }
      SDL_Rect videoViewport {content.x, subContentTop, content.w,
                              std::max(0, content.y + content.h - subContentTop)};
      SDL_SetRenderClipRect(controlRenderer_, &videoViewport);
      const std::size_t videoButtonStart = settingsBtns_.size();

      // ═══════════════════════════════════════════════════════════════
      if (settingsVideoSubTab_ == 0) {
      // ─── DISPLAY sub-tab ─────────────────────────────────────────
        int displayCount = deckboyGetNumVideoDisplays();

        // Connected Displays — sized for EVERY display so the operator can
        // see and click all of them at once. Header height comes from the
        // shared plate contract — hardcoding 32 here made the section too
        // short once the header scaled with the font, and the row loop
        // silently dropped the last display.
        //
        // NOT CLAMPED TO THE SPACE LEFT ON SCREEN. It was, from when this tab
        // did not scroll -- and the clamp ignored every section above it but
        // DISPLAY & RASTER, and the list's height never reached `sy`, so the
        // scroll stopped short of it. On a laptop-sized window that left room
        // for one row: a projector plugged into a Mac was never drawn, and no
        // scroll could reach it. The tab scrolls now; the list is as tall as
        // its displays.
        //
        // FIRST ON THE TAB, AND NEVER FEWER THAN THREE ROWS. A projector is
        // usually plugged in after the desk is open: the list sits where the
        // tab opens, with room for the assigned display and two more, so a
        // new one lands in a slot already on screen instead of below the fold.
        const int dispListHeaderH = settingsHeaderHeight(fontSmall_);
        const int dispRowStep = kRowH + uiScaled(4);
        constexpr int kMinDisplayRows = 3;
        const int dispSlots = std::max(kMinDisplayRows, displayCount);
        int dispListH = dispListHeaderH + dispSlots * dispRowStep + sPad;
        SDL_Rect dispListSection {cx, sy, subContentW, dispListH};
        SDL_Rect dispListBody = drawSectionFrame(dispListSection, "CONNECTED DISPLAYS");
        {
          // Sits inside the header plate, sharing its vertical extent — it used
          // to be positioned from the card frame with its own height, which put
          // it over the plate's right end and through the card border.
          SDL_Rect plate = sectionHeaderRect(dispListSection);
          int idW = std::min(uiScaled(96), std::max(0, plate.w - uiScaled(12)));
          SDL_Rect idBtn {plate.x + plate.w - idW - uiScaled(3), plate.y + uiScaled(2),
                          idW, std::max(1, plate.h - uiScaled(4))};
          Primitives::drawFramedPanel(controlRenderer_, idBtn, pal.mid, pal.deep, pal.light);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, idBtn, "IDENTIFY", pal.deep);
          settingsBtns_.push_back({idBtn, kSettingsActionDisplayIdentify,
                                   "Show a number badge on every display"});
        }
        int dispRowY = dispListBody.y;
        int currentDispIdx = outputDisplayIndex(focusedOutputIndex);
        for (int di = 0; di < displayCount; ++di) {
          SDL_Rect dispRow {dispListBody.x, dispRowY, dispListBody.w, kRowH};
          bool selected = di == currentDispIdx;
          Primitives::drawFramedPanel(controlRenderer_, dispRow,
                                      selected ? pal.dark : pal.shellInner, pal.deep, pal.mid);
          const char* dNameRaw = deckboyGetDisplayName(di);
          std::string dNameStr = dNameRaw && *dNameRaw ? dNameRaw : ("Display " + std::to_string(di + 1));
          SDL_Rect dispBounds;
          deckboyGetDisplayBounds(di, &dispBounds);
          std::string dispInfo = std::to_string(di + 1) + ": " + dNameStr
            + "  " + std::to_string(dispBounds.w) + "x" + std::to_string(dispBounds.h);
          std::string arrangement = displayArrangementLabel(di);
          if (!arrangement.empty() && arrangement != "extended") dispInfo += "  " + arrangement;
          if (selected) dispInfo += "  [ASSIGNED]";
          drawTextSafe(controlRenderer_, fontSmall_,
                       SDL_Rect{dispRow.x + uiScaled(6), dispRow.y, dispRow.w - uiScaled(12), dispRow.h},
                       dispInfo, selected ? pal.light : ink);
          settingsBtns_.push_back({dispRow, kSettingsActionOutputDisplaySelectBase + di, "display_select"});
          dispRowY += dispRowStep;
        }
        // The empty slots: framed, unlabelled and not clickable.
        for (int slot = std::max(0, displayCount); slot < dispSlots; ++slot) {
          Primitives::drawFramedPanel(controlRenderer_,
                                      SDL_Rect {dispListBody.x, dispRowY, dispListBody.w, kRowH},
                                      pal.shellInner, pal.mid, pal.mid);
          dispRowY += dispRowStep;
        }
        sy += dispListH + kSectionGap;

        // Display & Raster — 3 rows (display, resolution, fullscreen+orientation)
        // 4 rows now (display, resolution, raster/refresh/depth, fullscreen+orientation).
        // Two more rows than before -- SOURCE DECK and the ADD/REMOVE pair.
        // The deck row is only drawn on a multi-deck show, so its height is
        // given back when there is one deck: a section that reserves rows it
        // does not draw leaves a hole, and one that draws rows it did not
        // reserve clips the last control. That exact fault squashed the
        // DECKLINK card's 10-BIT toggle on every platform.
        // ONE ENTRY PER ROW DRAWN BELOW, in order, so the section is exactly as
        // tall as its contents. This was a hand count of ten while eleven rows
        // were drawn -- Raster mode, Refresh and Bit depth arrived after the
        // count -- and the last row, Orientation, was squeezed to a sliver
        // with its label spilling out of it.
        std::vector<int> dispRows;
        if (project_.decks.size() > 1) dispRows.push_back(kRowH);   // Source deck
        dispRows.push_back(kRowH);                                  // add a playlist
        dispRows.push_back(kRowH);                                  // add / remove output
        dispRows.push_back(kRowH);                                  // Shows
        if (outputTypeLabel == "stream") dispRows.push_back(kRowH); // Source
        for (int i = 0; i < 11; ++i) dispRows.push_back(kRowH);     // display .. orientation, mirror, HDR x3
        int dispSectionH = sectionH(dispRows);
        SDL_Rect displaySection {cx, sy, subContentW, dispSectionH};
        SDL_Rect dBody = drawSectionFrame(displaySection, "DISPLAY & RASTER");
        VerticalLayout dLayout(dBody, kRowGap);

        std::string displayLabel = displayCount <= 0 ? "None" : ("Display " + std::to_string(outputDisplayIndex(focusedOutputIndex) + 1));
        if (focusedOutput().noScreen) {
          displayLabel = "NO SCREEN (feeds only)";
        } else if (displayCount > 0) {
          const char* dName = deckboyGetDisplayName(outputDisplayIndex(focusedOutputIndex));
          if (dName && *dName) displayLabel += ": " + std::string(dName);
        }
        // WHAT THIS OUTPUT SHOWS, first, because it changes what the rest of
        // the card means. It had no control anywhere in the interface -- only
        // a line in the network protocol -- so an operator could not reach the
        // presenter view at all.
        // A DROPDOWN, not a cycling button, and that difference is the whole
        // feature being findable or not. The control was already here and
        // James still could not find the presenter view: the row read
        // "Shows | PROGRAMME" as a plain button, directly above two rows that
        // carry dropdown arrows -- so nothing on it said other choices existed,
        // and it read as a status line reporting what this output is. A status
        // line is not something you click, and every other way in is a network
        // verb. A list names all four, which is also the only way "prompter"
        // gets found by somebody who was not looking for it.
        // WHICH DECK THIS OUTPUT SHOWS, above everything else on the card,
        // because it decides what all of it is describing. A second deck used
        // to have nowhere to go at all: adding one created no output, and
        // every output composited deck 1 regardless of this field. Measured,
        // not assumed -- deck 2 showing full white recorded a mean of 0 while
        // deck 1 showing the same pattern recorded 251.
        //
        // Only drawn when there IS more than one deck. On the single-deck show
        // that most of them are, a row offering a choice of one is noise.
        if (project_.decks.size() > 1) {
          const int hostDeck = std::clamp(outputTarget.hostDeckIndex, 0,
                                          static_cast<int>(project_.decks.size()) - 1);
          SDL_Rect hostBtn = settingsRowIn(dLayout.takeFixed(kRowH), "Source deck");
          const std::string hostLabel =
            project_.decks[hostDeck].name.empty()
              ? ("DECK " + std::to_string(hostDeck + 1))
              : project_.decks[hostDeck].name;
          drawUIDropdownValue(hostBtn, hostLabel, "settings.output_host_deck");
          settingsBtns_.push_back({hostBtn, kSettingsActionOutputHostDeckCycle,
                                   "Which deck's picture this output carries"});
        }

        // ── AND A WAY TO MAKE A PLAYLIST ──────────────────────────────
        //
        // OUTSIDE the "more than one deck" test above, deliberately: that
        // test hides the Source deck row on a single-deck show, and this is
        // the button that creates the second deck. Putting it inside meant it
        // appeared only once it was no longer needed -- which is how the
        // first version of this went in, and it is the same shape of mistake
        // as every other one on this list.
        //
        // James, on the released build: "it seems to refer to a 2nd deck, but
        // i still only see the one deck and no way to add more." The playlist
        // header's routing chip is the main door; this is the one at the
        // place the question is actually asked.
        drawActionBtn(dLayout.takeFixed(kRowH),
                      project_.decks.size() > 1
                        ? "ADD ANOTHER PLAYLIST" : "ADD A SECOND PLAYLIST",
                      kSettingsActionDeckAdd, false);

        // REMOVE, for this output. (ADD is beside the output picker at the
        // top.) REMOVE IS NOT DRAWN WHEN IT CANNOT WORK. The last output has
        // to stay -- an app with no outputs has no picture and no way back to
        // one, because this card is drawn FROM the focused output -- and a
        // greyed button that still looks live is the control-that-does-
        // nothing bug wearing a disabled coat.
        if (project_.outputs.size() > 1) {
          drawActionBtn(dLayout.takeFixed(kRowH), "REMOVE OUTPUT", kSettingsActionOutputRemove, false);
        }

        SDL_Rect typeBtn = settingsRowIn(dLayout.takeFixed(kRowH), "Shows");
        drawUIDropdownValue(typeBtn,
          outputTypeLabel == "presenter" ? "PRESENTER VIEW"
            : outputTypeLabel == "multiview" ? "MULTIVIEW"
            : outputTypeLabel == "prompter" ? "PROMPTER"
            : outputTypeLabel == "scopes" ? "SCOPES"
            : (outputTypeLabel == "stream" ? "STREAM" : "PROGRAMME"),
          "settings.output_type");
        settingsBtns_.push_back({typeBtn, kSettingsActionOutputTypeCycle,
                                 "Programme picture, a presenter view for the "
                                 "operator, a prompter for the talent, the picture scopes, or a stream"});
        // WHAT A STREAM CARRIES. A stream, a recording or the Web Monitor is a
        // destination; this is the picture it is given -- programme, the
        // multiview, a presenter view, any other output.
        if (outputTypeLabel == "stream") {
          SDL_Rect srcBtn = settingsRowIn(dLayout.takeFixed(kRowH), "Source");
          drawUIDropdownValue(srcBtn, outputSourceLabel(outputTarget.mirrorSourceOutputIndex),
                              "settings.output_mirror");
          settingsBtns_.push_back({srcBtn, kSettingsActionOutputMirrorDropdown,
                                   "The picture this stream carries"});
        }

        SDL_Rect dBtn = settingsRowIn(dLayout.takeFixed(kRowH), "Hardware display");
        drawUIDropdownValue(dBtn, displayLabel, "settings.output_display");
        settingsBtns_.push_back({dBtn, kSettingsActionOutputDisplayDropdown, "output_display"});

        SDL_Rect rBtn = settingsRowIn(dLayout.takeFixed(kRowH), "Resolution");
        const bool noScreenFocused = focusedOutput().noScreen;
        std::string resLabel = noScreenFocused
          ? std::to_string(focusedOutput().noScreenWidth) + "x" + std::to_string(focusedOutput().noScreenHeight) + " (its own)"
          : std::to_string(targetW) + "x" + std::to_string(targetH) + (project_.outputFollowDisplay ? " (Native)" : " (Fixed)");
        drawUIDropdownValue(rBtn, resLabel, "settings.output_raster");
        settingsBtns_.push_back({rBtn, 237, "custom_raster"});

        // Raster mode / refresh / bit depth. These handlers existed but had NO
        // UI at all -- an audit found them reachable only as dead action ids.
        // That mattered twice over: refresh rate had no control anywhere, and
        // once a fixed raster was set there was no way back to display-native
        // (the Resolution row above only ever sets FIXED). Fixed raster and
        // refresh are also what qualify an output for exclusive fullscreen, so
        // losing them quietly cost a real capability.
        //
        // One question per row now, rather than three answers side by side
        // under no questions at all.
        {
          SDL_Rect modeBtn = settingsRowIn(dLayout.takeFixed(kRowH), "Raster mode");
          const bool nativeMode = project_.outputFollowDisplay;
          // Native is action 230; FIXED is the custom-raster editor (237), so
          // the button offers whichever the operator is not currently in.
          // NO SCREEN has no screen to be native to: its own size (237 offers
          // the standard ones).
          if (noScreenFocused) {
            drawActionBtn(modeBtn, "ITS OWN SIZE (no screen to follow)", 237, false);
          } else {
            drawActionBtn(modeBtn, nativeMode ? "NATIVE" : "FIXED",
                          nativeMode ? 237 : 230, nativeMode);
          }

          SDL_Rect refreshBtn = settingsRowIn(dLayout.takeFixed(kRowH), "Refresh rate");
          drawActionBtn(refreshBtn,
                        noScreenFocused
                          ? (focusedOutput().noScreenRateHz > 1.0
                               ? formatRefreshRateLabel(focusedOutput().noScreenRateHz) + " (its own)"
                               : "auto (" + formatRefreshRateLabel(noScreenRateHz(focusedOutput())) + ")")
                          : outputRefreshRateLabel(),
                        241);

          // Cycle auto -> 8 -> 10 -> auto by dispatching the existing per-value
          // handlers; no new action id needed.
          const int depth = project_.outputBitDepth;
          const int depthAction = (depth == 0) ? 243 : (depth == 8) ? 244 : 242;
          SDL_Rect depthBtn = settingsRowIn(dLayout.takeFixed(kRowH), "Bit depth");
          drawActionBtn(depthBtn, outputBitDepthModeLabel(), depthAction);

          // HDR (OUTPUT HDR): what was asked, and what the output is really
          // doing -- a renderer or screen that cannot falls back to SDR, and the
          // button says so rather than showing an ON that is not happening.
          const bool hdrAsked = focusedOutputIndex < 32 &&
                                ((project_.hdrOutputs >> focusedOutputIndex) & 1u) != 0;
          const OutputRuntime* hdrRt = runtimeForOutput(focusedOutputIndex);
          std::string hdrLabel = "OFF";
          const bool hdrAuto = focusedOutputIndex < 32 &&
                               ((project_.hdrAutoOutputs >> focusedOutputIndex) & 1u) != 0;
          if (hdrAuto) {
            const bool screenHdr = outputScreenInHdr(focusedOutputIndex);
            hdrLabel = !screenHdr ? "AUTO - screen is SDR, running SDR"
                     : hdrRt && hdrRt->hdr ? "AUTO - screen in HDR, running HDR"
                     : hdrRt && hdrRt->hdrUnavailable ? "AUTO - not available, running SDR"
                     : "AUTO - HDR when the output is on";
          } else if (hdrAsked) {
            if (!hdrRt || !hdrRt->outputWindow) {
              hdrLabel = "ON (when the output is on)";
            } else if (!hdrRt->hdr) {
              hdrLabel = "ON - not available, running SDR";
            } else {
              const SDL_PropertiesID wp = SDL_GetWindowProperties(hdrRt->outputWindow);
              const float headroom = SDL_GetFloatProperty(wp, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f);
              const float white = SDL_GetFloatProperty(wp, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 1.0f);
              hdrLabel = headroom > 1.01f
                ? "ON - screen peak about " + std::to_string(static_cast<int>(std::lround(headroom * white * 80.0f))) + " nits"
                : "ON - this screen is not in HDR";
            }
          }
          SDL_Rect hdrBtn = settingsRowIn(dLayout.takeFixed(kRowH), "HDR");
          const bool hdrApplies = outputTypeLabel == "window" ||
            outputStreamProtocolIsFile(normalizeOutputStreamProtocol(outputTarget.streamProtocol));
          drawActionBtn(hdrBtn, hdrApplies ? hdrLabel : std::string("window and recording outputs only"),
                        kSettingsActionOutputHdrToggle, hdrAsked || hdrAuto);

          SDL_Rect whiteBtn = settingsRowIn(dLayout.takeFixed(kRowH), "SDR material at");
          drawActionBtn(whiteBtn, std::to_string(project_.hdrSdrWhiteNits) + " nits" +
                                    (project_.hdrSdrWhiteNits == 203 ? " (BT.2408)" : ""),
                        kSettingsActionOutputHdrWhite);

          // How the HDR LEAVES (OUTPUT HDR SIGNAL): the recording, the stream,
          // the send. The screen itself takes scRGB either way.
          SDL_Rect signalBtn = settingsRowIn(dLayout.takeFixed(kRowH), "HDR signal");
          drawActionBtn(signalBtn, hdrSignalHlg(focusedOutputIndex) ? "HLG - live broadcast (BT.2100)"
                                                                   : "PQ - HDR10",
                        kSettingsActionOutputHdrSignal);
        }

        SDL_Rect fsBtn = settingsRowIn(dLayout.takeFixed(kRowH), "Fullscreen");
        drawActionBtn(fsBtn, "TOGGLE", 236);

        SDL_Rect orientBtn = settingsRowIn(dLayout.takeFixed(kRowH), "Orientation");
        std::string orientLabel = outputOrientation == 0 ? "0 deg (Normal)"
                                : std::to_string(outputOrientation) + " deg";
        drawActionBtn(orientBtn, orientLabel, kSettingsActionOutputOrientationCycle);

        SDL_Rect flipBtn = settingsRowIn(dLayout.takeFixed(kRowH), "Mirror");
        const bool flipH = outputTarget.outputFlipHorizontal, flipV = outputTarget.outputFlipVertical;
        drawActionBtn(flipBtn, flipH && flipV ? "Both" : flipH ? "Horizontal" : flipV ? "Vertical" : "Off",
                      kSettingsActionOutputFlipCycle, flipH || flipV);
        sy += dispSectionH + kSectionGap;

        // ─── PROMPTER ────────────────────────────────────────────────
        //
        // Only when this output IS one, for the same reason the presenter card
        // is conditional: controls that cannot do anything invite somebody to
        // change them and then wonder why nothing moved.
        if (outputTypeLabel == "prompter") {
          const OutputTarget::PrompterOptions& pr = outputTarget.prompter;
          int prSectionH = sectionH({kRowH, kRowH, kRowH, kRowH, kRowH, kRowH});
          SDL_Rect prSection {cx, sy, subContentW, prSectionH};
          SDL_Rect prBody = drawSectionFrame(prSection, "PROMPTER");
          VerticalLayout prLayout(prBody, kRowGap);

          {
            SDL_Rect row = prLayout.takeFixed(kRowH);
            SDL_Rect labelled = settingsRowIn(row, "Transport");
            const int half = std::max(uiScaled(40), (labelled.w - kRowGap) / 2);
            drawActionBtn(SDL_Rect {labelled.x, labelled.y, half, labelled.h},
                          pr.running ? "RUNNING" : "PAUSED",
                          kSettingsActionPrompterRun, pr.running);
            drawActionBtn(SDL_Rect {labelled.x + labelled.w - half, labelled.y,
                                    half, labelled.h},
                          "BACK TO TOP", kSettingsActionPrompterTop);
          }

          {
            SDL_Rect row = settingsRowIn(prLayout.takeFixed(kRowH), "Reading pace");
            char lab[40];
            std::snprintf(lab, sizeof(lab), "%.0f lines / minute", pr.linesPerMinute);
            const int step = std::max(uiScaled(34), row.h);
            drawActionBtn(SDL_Rect {row.x, row.y, step, row.h}, "-",
                          kSettingsActionPrompterSpeedDec);
            drawUIValueControl(SDL_Rect {row.x + step + kRowGap, row.y,
                                         std::max(1, row.w - (step + kRowGap) * 2),
                                         row.h}, lab);
            drawActionBtn(SDL_Rect {row.x + row.w - step, row.y, step, row.h}, "+",
                          kSettingsActionPrompterSpeedInc);
          }

          {
            SDL_Rect row = settingsRowIn(prLayout.takeFixed(kRowH), "Type size");
            char lab[24];
            std::snprintf(lab, sizeof(lab), "%d%%",
                          static_cast<int>(std::lround(pr.fontScale * 100.0)));
            const int step = std::max(uiScaled(34), row.h);
            drawActionBtn(SDL_Rect {row.x, row.y, step, row.h}, "-",
                          kSettingsActionPrompterSizeDec);
            drawUIValueControl(SDL_Rect {row.x + step + kRowGap, row.y,
                                         std::max(1, row.w - (step + kRowGap) * 2),
                                         row.h}, lab);
            drawActionBtn(SDL_Rect {row.x + row.w - step, row.y, step, row.h}, "+",
                          kSettingsActionPrompterSizeInc);
          }

          SDL_Rect mirrorBtn = settingsRowIn(prLayout.takeFixed(kRowH),
                                             "Mirror for the glass");
          drawActionBtn(mirrorBtn,
                        (pr.mirrorHorizontal && pr.mirrorVertical) ? "BOTH AXES"
                        : pr.mirrorHorizontal ? "LEFT TO RIGHT"
                        : pr.mirrorVertical ? "TOP TO BOTTOM" : "OFF",
                        kSettingsActionPrompterMirror,
                        pr.mirrorHorizontal || pr.mirrorVertical);

          {
            SDL_Rect lineBtn = settingsRowIn(prLayout.takeFixed(kRowH),
                                             "Reading line");
            char lab[40];
            std::snprintf(lab, sizeof(lab), "%d%% down the screen",
                          static_cast<int>(std::lround(pr.readingLineFraction * 100.0)));
            drawActionBtn(lineBtn, pr.showReadingLine ? lab : "HIDDEN",
                          kSettingsActionPrompterReadingLine, pr.showReadingLine);
          }

          SDL_Rect scriptBtn = settingsRowIn(prLayout.takeFixed(kRowH), "Script");
          drawActionBtn(scriptBtn,
                        pr.script.empty() ? "FOLLOWING THE LIVE CUE NOTES"
                                          : "OWN SCRIPT  (click to edit)",
                        kSettingsActionPrompterScript);

          sy += prSectionH + kSectionGap;
        }

        // ─── PRESENTER VIEW ──────────────────────────────────────────
        //
        // Only when this output IS one. Every row here is meaningless on a
        // programme output, and a card full of controls that do nothing is
        // worse than no card: it invites somebody to change them and then
        // wonder why the projector did not move.
        if (outputTypeLabel == "presenter") {
          const OutputTarget::PresenterOptions& pv = outputTarget.presenter;
          int pvSectionH = sectionH({kRowH, kRowH, kRowH, kRowH, kRowH, kRowH,
                                     kRowH, kRowH, kRowH, kRowH, kRowH});
          SDL_Rect pvSection {cx, sy, subContentW, pvSectionH};
          SDL_Rect pvBody = drawSectionFrame(pvSection, "PRESENTER VIEW");
          VerticalLayout pvLayout(pvBody, kRowGap);

          {
            SDL_Rect row = settingsRowIn(pvLayout.takeFixed(kRowH), "Layout");
            const std::string layoutLabel =
              pv.layout == "filmstrip" ? "FILMSTRIP  (three across)"
              : pv.layout == "notes"   ? "NOTES  (notes dominate)"
              : pv.layout == "custom"  ? "CUSTOM  (arranged)"
                                       : "WIDE  (live large)";
            // ARRANGE closes the modal, because the arranger it opens is drawn
            // in the program monitor -- which this modal is sitting on top of.
            const int arrangeW = std::max(uiScaled(76), row.w / 4);
            drawActionBtn(SDL_Rect {row.x, row.y,
                                    std::max(1, row.w - arrangeW - kRowGap), row.h},
                          layoutLabel, kSettingsActionPresenterLayout);
            drawActionBtn(SDL_Rect {row.x + row.w - arrangeW, row.y, arrangeW, row.h},
                          "ARRANGE...", kSettingsActionPresenterArrange,
                          presenterLayoutEditMode_);
          }

          // The four panels, as four switches rather than one combined
          // "what to show": an operator turning the clock off should not have
          // to work out which of six presets happens to have the clock off.
          SDL_Rect liveBtn = settingsRowIn(pvLayout.takeFixed(kRowH),
                                           "Show live picture");
          drawActionBtn(liveBtn, pv.showLive ? "ON" : "OFF",
                        kSettingsActionPresenterShowLive, pv.showLive);

          SDL_Rect prevBtn = settingsRowIn(pvLayout.takeFixed(kRowH),
                                           "Show previous cue");
          drawActionBtn(prevBtn, pv.showPrevious ? "ON" : "OFF",
                        kSettingsActionPresenterShowPrevious, pv.showPrevious);

          SDL_Rect nextBtn = settingsRowIn(pvLayout.takeFixed(kRowH),
                                           "Show next cue");
          drawActionBtn(nextBtn, pv.showNext ? "ON" : "OFF",
                        kSettingsActionPresenterShowNext, pv.showNext);

          SDL_Rect notesBtn = settingsRowIn(pvLayout.takeFixed(kRowH),
                                            "Show notes");
          drawActionBtn(notesBtn, pv.showNotes ? "ON" : "OFF",
                        kSettingsActionPresenterShowNotes, pv.showNotes);

          {
            SDL_Rect row = pvLayout.takeFixed(kRowH);
            SDL_Rect labelled = settingsRowIn(row, "Clock and timers");
            const int half = std::max(uiScaled(40), (labelled.w - kRowGap) / 2);
            drawActionBtn(SDL_Rect {labelled.x, labelled.y, half, labelled.h},
                          pv.showClock ? "CLOCK ON" : "CLOCK OFF",
                          kSettingsActionPresenterShowClock, pv.showClock);
            drawActionBtn(SDL_Rect {labelled.x + labelled.w - half, labelled.y,
                                    half, labelled.h},
                          pv.showTimers ? "TIMERS ON" : "TIMERS OFF",
                          kSettingsActionPresenterShowTimers, pv.showTimers);
          }

          {
            SDL_Rect row = settingsRowIn(pvLayout.takeFixed(kRowH), "Notes take");
            char pct[24];
            std::snprintf(pct, sizeof(pct), "%d%% of the screen",
                          static_cast<int>(std::lround(pv.notesShare * 100.0)));
            const int step = std::max(uiScaled(34), row.h);
            drawActionBtn(SDL_Rect {row.x, row.y, step, row.h}, "-",
                          kSettingsActionPresenterShareDec);
            drawUIValueControl(SDL_Rect {row.x + step + kRowGap, row.y,
                                         std::max(1, row.w - (step + kRowGap) * 2),
                                         row.h},
                               (pv.showLive || pv.showPrevious || pv.showNext)
                                 ? pct : "the whole screen");
            drawActionBtn(SDL_Rect {row.x + row.w - step, row.y, step, row.h}, "+",
                          kSettingsActionPresenterShareInc);
          }

          {
            SDL_Rect row = settingsRowIn(pvLayout.takeFixed(kRowH), "Note size");
            char pct[24];
            std::snprintf(pct, sizeof(pct), "%d%%",
                          static_cast<int>(std::lround(pv.notesScale * 100.0)));
            const int step = std::max(uiScaled(34), row.h);
            drawActionBtn(SDL_Rect {row.x, row.y, step, row.h}, "-",
                          kSettingsActionPresenterScaleDec);
            drawUIValueControl(SDL_Rect {row.x + step + kRowGap, row.y,
                                         std::max(1, row.w - (step + kRowGap) * 2),
                                         row.h},
                               pct);
            drawActionBtn(SDL_Rect {row.x + row.w - step, row.y, step, row.h}, "+",
                          kSettingsActionPresenterScaleInc);
          }

          // THE THREE COLOURS, side by side and each showing its own value --
          // a colour control that does not show the colour is a riddle.
          {
            SDL_Rect row = settingsRowIn(pvLayout.takeFixed(kRowH), "Colours");
            const int third = std::max(uiScaled(40), (row.w - kRowGap * 2) / 3);
            const struct { const char* label; const std::string* value; int action; }
              swatches[] = {
                {"PAPER", &pv.background, kSettingsActionPresenterColourBg},
                {"INK", &pv.ink, kSettingsActionPresenterColourInk},
                {"ACCENT", &pv.accent, kSettingsActionPresenterColourAccent},
              };
            for (int i = 0; i < 3; ++i) {
              SDL_Rect cell {row.x + i * (third + kRowGap), row.y, third, row.h};
              // The swatch IS the button: filled with the colour it sets, with
              // the name written in a readable contrast against it so a dark
              // paper and a light one both stay legible.
              const SDL_Color fill = parseColor(*swatches[i].value);
              Primitives::fillRect(controlRenderer_, cell, fill);
              Primitives::strokeRect(controlRenderer_, cell, pal.deep);
              const int luma = (fill.r * 299 + fill.g * 587 + fill.b * 114) / 1000;
              drawCenteredTextSafe(controlRenderer_, fontSmall_, cell,
                                   swatches[i].label,
                                   luma > 140 ? SDL_Color {16, 16, 20, 255}
                                              : SDL_Color {240, 240, 236, 255});
              settingsBtns_.push_back({cell, swatches[i].action,
                                       *swatches[i].value});
            }
          }

          {
            SDL_Rect row = pvLayout.takeFixed(kRowH);
            SDL_Rect labelled = settingsRowIn(row, "Clicker spends builds");
            const int half = std::max(uiScaled(40), (labelled.w - kRowGap) / 2);
            drawActionBtn(SDL_Rect {labelled.x, labelled.y, half, labelled.h},
                          pv.buildsConsumeAdvance ? "ON" : "OFF",
                          kSettingsActionPresenterBuilds,
                          pv.buildsConsumeAdvance);
            drawActionBtn(SDL_Rect {labelled.x + labelled.w - half, labelled.y,
                                    half, labelled.h},
                          "RESET ALL", kSettingsActionPresenterReset);
          }

          sy += pvSectionH + kSectionGap;
        }

        // OUTPUT TRANSITION: this output's own (James 12-09 board, in 432 on
        // 12-11). PLAYLIST'S is the take's transition, as every output had
        // before; a style of its own wins on this output, so a confidence
        // screen can cut while the main screen dissolves. The same list and
        // the same Length stepper as the playlist's DEFAULT TRANSITION.
        if (!project_.outputs.empty()) {
          const int fo = std::clamp(project_.focusedOutputIndex, 0, static_cast<int>(project_.outputs.size()) - 1);
          const OutputTarget& ot = project_.outputs[static_cast<std::size_t>(fo)];
          const bool follows = outputFollowsPlaylist(ot);
          const bool timed = !follows && parseTransitionStyleToken(ot.transitionMode) != TransitionStyle::Cut;
          const int otH = timed ? sectionH({kRowH, kRowH}) : sectionH({kRowH});
          SDL_Rect otSection {cx, sy, subContentW, otH};
          SDL_Rect otBody = drawSectionFrame(otSection, "OUTPUT TRANSITION");
          VerticalLayout otLayout(otBody, kRowGap);
          SDL_Rect otStyle = settingsRowIn(otLayout.takeFixed(kRowH), "Transition");
          drawUIValueControl(otStyle, follows ? std::string("PLAYLIST'S") : transitionStyleLabel(ot.transitionMode));
          settingsBtns_.push_back({otStyle, kSettingsActionOutputTransitionStyle, "output_trans"});
          if (timed) {
            drawSettingsStepper(settingsRowIn(otLayout.takeFixed(kRowH), "Length"),
                                formatSeconds(ot.transitionSeconds),
                                kSettingsActionOutputTransitionSecondsDec, kSettingsActionOutputTransitionSecondsInc,
                                "out_trans");
          }
          sy += otH + kSectionGap;
        }

      // ═══════════════════════════════════════════════════════════════
      } else if (settingsVideoSubTab_ == 1) {
      // ─── PROCESSING sub-tab ──────────────────────────────────────

        // Edge Blending — shown in pixels of the output raster (same scheme
        // as AOI below; operators get px everywhere on this tab). Stored as
        // fractions of the raster dimension, unchanged.
        {
          // THE OUTPUT. Edge blend feathers where two projectors meet,
          // which is a property of the screen, and it moved with warp in
          // 0.99.374. This row kept reading the deck, so it displayed a
          // value the compositor never looks at.
          const OutputTarget& bd = focusedOutput();
          auto [ebRasterW, ebRasterH] = outputRenderSizeForOutput(project_.focusedOutputIndex);
          ebRasterW = std::max(16, ebRasterW);
          ebRasterH = std::max(16, ebRasterH);
          // Sized from the shared header + row metrics, not a magic number: rows are
          // font-derived now, so a fixed height clipped the last control.
          int blendH = sectionH({kRowH, kRowH, kRowH, kRowH, kRowH, kRowH, kRowH, kRowH});
          SDL_Rect blendSection {cx, sy, subContentW, blendH};
          // A real blend now: the PROJECTOR curve fades in light and encodes
          // at the projector's gamma, so two overlapping outputs sum to one
          // (types.hpp, edgeBlendProjectorCurve). LINEAR is the old feather.
          SDL_Rect blendBody = drawSectionFrame(blendSection, "EDGE BLEND");
          // FOUR EDGES, FOUR ROWS. They were four columns side by side, each a
          // caption over a pair of bare buttons, so the value sat above the
          // controls that change it and none of the four lined up with any
          // other control on the tab. They are four independent numbers.
          VerticalLayout blendLayout(blendBody, kRowGap);
          auto drawBlendCtrl = [&](const char* label, float val, int raster,
                                   int decAction, int incAction) {
            const int px = static_cast<int>(std::lround(val * raster));
            drawSettingsStepper(settingsRowIn(blendLayout.takeFixed(kRowH), label),
                                std::to_string(px) + " px", decAction, incAction, "blend");
          };
          drawBlendCtrl("Left", bd.edgeBlendLeft, ebRasterW, kSettingsActionOutputEdgeBlendLDec, kSettingsActionOutputEdgeBlendLInc);
          drawBlendCtrl("Right", bd.edgeBlendRight, ebRasterW, kSettingsActionOutputEdgeBlendRDec, kSettingsActionOutputEdgeBlendRInc);
          drawBlendCtrl("Top", bd.edgeBlendTop, ebRasterH, kSettingsActionOutputEdgeBlendTDec, kSettingsActionOutputEdgeBlendTInc);
          drawBlendCtrl("Bottom", bd.edgeBlendBottom, ebRasterH, kSettingsActionOutputEdgeBlendBDec, kSettingsActionOutputEdgeBlendBInc);
          drawActionBtn(settingsRowIn(blendLayout.takeFixed(kRowH), "Curve"),
                        bd.edgeBlendProjectorCurve ? std::string("PROJECTOR - gamma matched")
                                                   : std::string("LINEAR - a feather, not a blend"),
                        kSettingsActionOutputBlendCurve, bd.edgeBlendProjectorCurve);
          char gammaText[24];
          std::snprintf(gammaText, sizeof(gammaText), "%.1f", bd.edgeBlendGamma);
          drawSettingsStepper(settingsRowIn(blendLayout.takeFixed(kRowH), "Projector gamma"),
                              bd.edgeBlendProjectorCurve ? std::string(gammaText) : std::string("(projector curve only)"),
                              kSettingsActionOutputBlendGammaDec, kSettingsActionOutputBlendGammaInc, "blend gamma");
          drawSettingsStepper(settingsRowIn(blendLayout.takeFixed(kRowH), "Black lift"),
                              std::to_string(static_cast<int>(std::lround(bd.edgeBlendBlackLift * 100.0f))) + "%",
                              kSettingsActionOutputBlendLiftDec, kSettingsActionOutputBlendLiftInc, "black lift");
          // PAIR: this output is the left projector, the next one the right.
          // Each step re-runs BLEND PAIR, which sets both outputs' areas and
          // blends from one overlap, so the two can never disagree.
          const int pairWith = project_.focusedOutputIndex + 1;
          const bool canPair = pairWith < static_cast<int>(project_.outputs.size());
          drawSettingsStepper(settingsRowIn(blendLayout.takeFixed(kRowH), "Pair overlap"),
                              canPair ? std::to_string(static_cast<int>(std::lround(bd.edgeBlendRight * ebRasterW))) +
                                          " px with Output " + std::to_string(pairWith + 1)
                                      : std::string("add a second output to pair"),
                              kSettingsActionOutputBlendPairDec, kSettingsActionOutputBlendPairInc, "pair overlap");
          sy += blendH + kSectionGap;
        }

        // ── MATTE & OVERLAY ────────────────────────────────────────────────
        //
        // Belongs to the OUTPUT, beside AOI and edge feathering, because that
        // is what it is: a property of the screen rather than of the show. Two
        // rows -- the mask on top, the layer under it -- with the height
        // derived from those rows rather than a number that would clip the
        // moment the font changed, which is how DeckLink's 10-bit toggle went
        // missing once.
        {
          const OutputTarget& mo = focusedOutputMutable();
          int moH = sectionH({sRowH, sRowH, sRowH, sRowH, sRowH, sRowH});
          SDL_Rect moSection {cx, sy, subContentW, moH};
          SDL_Rect moBody = drawSectionFrame(moSection, "MATTE & OVERLAY");
          // One question per row. This was two captioned bands of two and
          // three controls, so "BARS 100%" and a bare "100%" sat side by side
          // meaning two different opacities, told apart only by which caption
          // they happened to be under.
          VerticalLayout moLayout(moBody, kRowGap);

          const bool matteOn = !mo.matteAspect.empty() &&
                               toUpper(mo.matteAspect) != "OFF";
          // A mask in the matte slot reads by its name, not its id.
          const MaskModel* matteMask = mo.matteAspect.rfind("mask:", 0) == 0
                                         ? findMask(mo.matteAspect.substr(5)) : nullptr;
          SDL_Rect matteBtn = settingsRowIn(moLayout.takeFixed(sRowH), "Matte aspect");
          drawSettingsStateFill(matteBtn, matteOn);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, matteBtn,
                               matteMask ? "MASK: " + matteMask->name
                                         : matteOn ? toUpper(mo.matteAspect) : std::string("OFF"),
                               settingsStateInk(matteOn));
          settingsBtns_.push_back({matteBtn, kSettingsActionOutputMatteCycle, "matte_aspect"});

          SDL_Rect matteOpBtn = settingsRowIn(moLayout.takeFixed(sRowH), "Bar opacity");
          drawUIValueControl(matteOpBtn,
            std::to_string(static_cast<int>(std::lround(mo.matteOpacity * 100.0))) + "%");
          settingsBtns_.push_back({matteOpBtn, kSettingsActionOutputMatteOpacity, "matte_opacity"});

          // The whole finished picture cut to a mask: the same slot as MASK ON
          // -> "all of Output N" in the cue inspector, here beside the matte
          // so it can be set without a cue selected.
          const MaskModel* outMask = findMask(mo.maskId);
          SDL_Rect outMaskBtn = settingsRowIn(moLayout.takeFixed(sRowH), "Output mask");
          drawSettingsStateFill(outMaskBtn, outMask != nullptr);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, outMaskBtn,
                               outMask ? outMask->name : std::string("none"),
                               settingsStateInk(outMask != nullptr));
          settingsBtns_.push_back({outMaskBtn, kSettingsActionOutputMaskPick, "output_mask"});

          SDL_Rect ovOnBtn = settingsRowIn(moLayout.takeFixed(sRowH), "Overlay still");
          drawSettingsToggle(ovOnBtn, mo.overlayEnabled, "ON", "OFF");
          settingsBtns_.push_back({ovOnBtn, kSettingsActionOutputHouseOverlayToggle, "overlay_on"});

          SDL_Rect ovOpBtn = settingsRowIn(moLayout.takeFixed(sRowH), "Overlay opacity");
          drawUIValueControl(ovOpBtn,
            std::to_string(static_cast<int>(std::lround(mo.overlayOpacity * 100.0))) + "%");
          settingsBtns_.push_back({ovOpBtn, kSettingsActionOutputHouseOverlayOpacity, "overlay_opacity"});

          SDL_Rect ovFileBtn = settingsRowIn(moLayout.takeFixed(sRowH), "Overlay image");
          drawUIValueControl(ovFileBtn,
                             mo.overlayImagePath.empty()
                               ? std::string("choose...")
                               : fs::path(mo.overlayImagePath).filename().string());
          settingsBtns_.push_back({ovFileBtn, kSettingsActionOutputHouseOverlayPick, "overlay_file"});

          sy += moH + kSectionGap;
        }

        // Area of Interest — edited as a pixel rect of the output raster
        // (a resolution + position, the way operators think about slices),
        // not four edge percentages. Fractions remain the storage format.
        {
          const OutputTarget& ot = focusedOutput();
          bool aoiActive = ot.aoiLeft > 0.001f || ot.aoiRight > 0.001f
                        || ot.aoiTop > 0.001f   || ot.aoiBottom > 0.001f;
          AoiRectPx aoi = focusedOutputAoiRectPx();
          // Height is DERIVED from the two label+control rows below, never a
          // magic number — a hardcoded section height is what silently clipped
          // DeckLink's 10-bit toggle once rows became font-derived (v0.81.3).
          // The plate's own height, so the first row sits exactly where a row
          // sits in every other section on this tab.
          const int aoiHdrH = settingsHeaderHeight(fontSmall_);
          const int aoiCtrlH = sRowH;
          int aoiH = sectionH({aoiCtrlH, aoiCtrlH, aoiCtrlH, aoiCtrlH, aoiCtrlH});
          SDL_Rect aoiSection {cx, sy, subContentW, aoiH};
          SDL_Color aoiFill = aoiActive ? pal.light : pal.shellInner;
          SDL_Color aoiInk2 = aoiActive ? pal.deep : ink;
          (void)aoiInk2;
          Primitives::drawFramedPanel(controlRenderer_, aoiSection, aoiFill, pal.deep, pal.light);
          SDL_Rect aoiHdr = settingsPlateRect(aoiSection, fontSmall_);
          Primitives::drawFramedPanel(controlRenderer_, aoiHdr, pal.dark, pal.deep, pal.mid);
          std::string aoiTitle = aoiActive
            ? "AREA OF INTEREST  " + std::to_string(aoi.w) + "x" + std::to_string(aoi.h)
              + " @ " + std::to_string(aoi.x) + "," + std::to_string(aoi.y)
            : "AREA OF INTEREST  full " + std::to_string(aoi.rasterW) + "x" + std::to_string(aoi.rasterH);
          drawTextSafe(controlRenderer_, fontSmall_,
                       SDL_Rect{aoiHdr.x + kCtlGap, aoiHdr.y,
                                aoiHdr.w - uiScaled(72), aoiHdr.h},
                       aoiTitle, pal.light);
          SDL_Rect aoiResetBtn {aoiHdr.x + aoiHdr.w - uiScaled(54), aoiHdr.y + uiScaled(2),
                                uiScaled(50), std::max(uiScaled(14), aoiHdr.h - uiScaled(4))};
          Primitives::drawFramedPanel(controlRenderer_, aoiResetBtn, pal.mid, pal.deep, pal.light);
          drawCenteredText(controlRenderer_, fontSmall_, "FULL", ink, aoiResetBtn);
          settingsBtns_.push_back({aoiResetBtn, kSettingsActionOutputAoiReset, "aoi_reset"});
          // An area of interest is "send THIS resolution out of that raster",
          // so the primary control is a size, not four independent edges.
          // WIDTH/HEIGHT keep typed entry via the size dropdown's custom path,
          // and the nudge actions all still exist for remote/Companion control.
          //
          // Four rows now, each with its question on the left. It was two
          // captioned bands, and the X and Y position controls sat side by side
          // with one-letter captions -- the narrowest labels anywhere in the
          // program, on a control an operator uses while looking at a screen
          // rather than at the dialog.
          SDL_Rect aoiBody {aoiSection.x + sPad * 2, aoiSection.y + aoiHdrH,
                            aoiSection.w - sPad * 4,
                            aoiSection.h - aoiHdrH - sPad};
          VerticalLayout aoiLayout(aoiBody, kRowGap);

          SDL_Rect aoiSizeBtn = settingsRowIn(aoiLayout.takeFixed(aoiCtrlH), "Region size");
          std::string sizeLabel = aoiActive
            ? std::to_string(aoi.w) + "x" + std::to_string(aoi.h)
            : "Full  " + std::to_string(aoi.rasterW) + "x" + std::to_string(aoi.rasterH);
          drawUIDropdownValue(aoiSizeBtn, sizeLabel, "settings.aoi_size");
          settingsBtns_.push_back({aoiSizeBtn, kSettingsActionOutputAoiSizeDropdown, "aoi_size"});

          SDL_Rect aoiCentreBtn = settingsRowIn(aoiLayout.takeFixed(aoiCtrlH), "Place it");
          drawSettingsStateFill(aoiCentreBtn, false);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, aoiCentreBtn, "CENTRE",
                               settingsStateInk(false));
          settingsBtns_.push_back({aoiCentreBtn, kSettingsActionOutputAoiCentre, "aoi_centre"});

          // HOW IT GOES OUT. Scaled to fill the output, or one raster pixel to
          // one output pixel at the top-left -- the second is what an LED
          // processor mapping a single tile from its input corner needs.
          SDL_Rect aoiModeBtn = settingsRowIn(aoiLayout.takeFixed(aoiCtrlH), "Placement");
          drawSettingsStateFill(aoiModeBtn, ot.aoiPixelForPixel);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, aoiModeBtn,
                               ot.aoiPixelForPixel ? "PIXEL FOR PIXEL, TOP-LEFT"
                                                   : "SCALED TO FILL",
                               settingsStateInk(ot.aoiPixelForPixel));
          settingsBtns_.push_back({aoiModeBtn, kSettingsActionOutputAoiPixelMode, "aoi_mode"});

          auto drawAoiPosCtrl = [&](const char* label, int px,
                                    int decAct, int incAct, int editAct) {
            SDL_Rect row = settingsRowIn(aoiLayout.takeFixed(aoiCtrlH), label);
            drawSettingsStepper(row, std::to_string(px), decAct, incAct, "aoi");
            // The readout in the middle of the stepper also opens typed entry,
            // which is the only way to reach an exact pixel without nudging.
            const int stepW = std::clamp(row.w / 5, uiScaled(22), uiScaled(34));
            SDL_Rect valBtn {row.x + stepW + uiScaled(4), row.y,
                             std::max(uiScaled(36), row.w - stepW * 2 - uiScaled(8)),
                             row.h};
            settingsBtns_.push_back({valBtn, editAct, "aoi_edit"});
          };
          drawAoiPosCtrl("Position X", aoi.x, kSettingsActionOutputAoiXDec,
                         kSettingsActionOutputAoiXInc, kSettingsActionOutputAoiXEdit);
          drawAoiPosCtrl("Position Y", aoi.y, kSettingsActionOutputAoiYDec,
                         kSettingsActionOutputAoiYInc, kSettingsActionOutputAoiYEdit);
          sy += aoiH + kSectionGap;
        }

        // ── WARP ─────────────────────────────────────────────────────────
        //
        // The warp is this output's, and its editor lives on the programme
        // monitor (the handles have to sit on the picture). It had no entry
        // here at all, so the one way in was a small button in the monitor's
        // header -- James: "where is all of this warp ui?" This row says what
        // the warp is doing and takes you to it.
        {
          const OutputTarget& wo = focusedOutput();
          int warpH = sectionH({sRowH});
          SDL_Rect warpSection {cx, sy, subContentW, warpH};
          SDL_Rect warpBody = drawSectionFrame(warpSection, "WARP");
          VerticalLayout warpLayout(warpBody, kRowGap);
          SDL_Rect warpBtn = settingsRowIn(warpLayout.takeFixed(sRowH), "Corner pin");
          const std::string warpState = wo.warpEnabled
            ? "on (" + toLower(warpModeLabel(wo.warpMode)) + ") -- edit on monitor"
            : "off -- edit on monitor";
          drawSettingsStateFill(warpBtn, wo.warpEnabled);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, warpBtn, warpState,
                               settingsStateInk(wo.warpEnabled));
          settingsBtns_.push_back({warpBtn, kSettingsActionOutputWarpEdit, "warp_edit"});
          sy += warpH + kSectionGap;
        }

        // ── SLICES ───────────────────────────────────────────────────────
        //
        // Pieces of the programme placed on this output (app_slices.ipp),
        // arranged in the Screens window, which this row opens.
        {
          const OutputTarget& so = focusedOutput();
          const int slicesH = sectionH({sRowH});
          SDL_Rect slicesSection {cx, sy, subContentW, slicesH};
          SDL_Rect slicesBody = drawSectionFrame(slicesSection, "SLICES");
          VerticalLayout slicesLayout(slicesBody, kRowGap);
          SDL_Rect slicesBtn = settingsRowIn(slicesLayout.takeFixed(sRowH), "Slices");
          const std::size_t n = so.slices.size();
          drawSettingsStateFill(slicesBtn, n > 0);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, slicesBtn,
                               (n == 0 ? std::string("none: the one picture")
                                       : std::to_string(n) + (n == 1 ? " slice" : " slices")) +
                                 " -- open Screens",
                               settingsStateInk(n > 0));
          settingsBtns_.push_back({slicesBtn, kSettingsActionOpenScreens, "open_screens"});
          sy += slicesH + kSectionGap;
        }

        // Default Transition — and, once Super Deckboy lands, Canvas Mode
        // beside it. Canvas is a MULTI-OUTPUT SPANNING feature, so it is parked
        // and hidden until that mode exists (see kSuperDeckboySpanningUi).
        // With canvas hidden the transition panel takes the full width rather
        // than leaving a conspicuous empty half.
        {
          int halfW = kSuperDeckboySpanningUi ? (subContentW - sPad) / 2 : subContentW;
          // These two panels wrote their own header -- plain ink on the panel
          // body -- while EDGE FEATHERING and AREA OF INTEREST above them wore
          // the label plate. Three sections stacked in one column, three
          // different headers. They go through drawSectionFrame now, so the
          // plate, the inset and the body origin are the tab's, not each
          // panel's own idea of them.
          int pairH = sectionH({kRowH, kRowH});

          if (kSuperDeckboySpanningUi) {
            SDL_Rect canvasPanel {cx, sy, halfW, pairH};
            SDL_Rect canvasBody = drawSectionFrame(canvasPanel, "CANVAS MODE");
            SDL_Rect canvasToggle {canvasBody.x, canvasBody.y,
                                   std::min(uiScaled(130), canvasBody.w), kRowH};
            drawActionBtn(canvasToggle,
                          project_.outputCanvasEnabled ? "CANVAS: ON" : "CANVAS: OFF",
                          kSettingsActionCanvasToggle, project_.outputCanvasEnabled);
            if (project_.outputCanvasEnabled) {
              int cBtnX = canvasToggle.x + canvasToggle.w + uiScaled(6);
              int cBtnW = std::max(uiScaled(56),
                                   (canvasBody.x + canvasBody.w - cBtnX - kCtlGap) / 2);
              SDL_Rect cwBtn {cBtnX, canvasBody.y, cBtnW, kRowH};
              Primitives::drawFramedPanel(controlRenderer_, cwBtn, pal.light, pal.deep, pal.mid);
              drawCenteredText(controlRenderer_, fontSmall_, "W:" + std::to_string(project_.outputCanvasWidth), ink, cwBtn);
              settingsBtns_.push_back({cwBtn, kSettingsActionCanvasWidthPrompt, "canvas_w"});
              SDL_Rect chBtn {cwBtn.x + cBtnW + kCtlGap, canvasBody.y, cBtnW, kRowH};
              Primitives::drawFramedPanel(controlRenderer_, chBtn, pal.light, pal.deep, pal.mid);
              drawCenteredText(controlRenderer_, fontSmall_, "H:" + std::to_string(project_.outputCanvasHeight), ink, chBtn);
              settingsBtns_.push_back({chBtn, kSettingsActionCanvasHeightPrompt, "canvas_h"});
            }
          }
          {
            const Deck& td = focusedDeck();
            int transX = kSuperDeckboySpanningUi ? cx + halfW + sPad : cx;
            SDL_Rect transPanel {transX, sy, halfW, pairH};
            SDL_Rect transBody = drawSectionFrame(transPanel, "DEFAULT TRANSITION");
            // Two questions -- how long, and what shape -- so two rows. They
            // used to share one, a stepper and a style button end to end, with
            // neither labelled.
            VerticalLayout transLayout(transBody, kRowGap);
            drawSettingsStepper(
              settingsRowIn(transLayout.takeFixed(kRowH), "Length"),
              formatSeconds(td.transitionSeconds),
              kSettingsActionTransitionSecondsDec, kSettingsActionTransitionSecondsInc,
              "trans");
            SDL_Rect tStyleBtn = settingsRowIn(transLayout.takeFixed(kRowH), "Style");
            // The App's own token->label helper, the same one the inspector's
            // style row uses -- so the deck default and the per-cue override
            // spell the style the same way.
            drawUIValueControl(tStyleBtn,
              transitionStyleLabel(td.transitionStyle.empty()
                                     ? std::string("crossfade")
                                     : td.transitionStyle));
            settingsBtns_.push_back({tStyleBtn, kSettingsActionTransitionStyleCycle, "trans_style"});
          }
          // The scroll range is measured from where sy finishes, so a section
          // that does not advance it cannot be scrolled to.
          sy += pairH + kSectionGap;
        }

      // ═══════════════════════════════════════════════════════════════
      } else if (settingsVideoSubTab_ == 2) {
      // ─── BACKENDS sub-tab ────────────────────────────────────────

        // This Output — per-output delivery only. Layout (span/duplicate) and
        // Mirror are MULTI-OUTPUT SPANNING controls, parked until Super Deckboy
        // (kSuperDeckboySpanningUi); Color moved to the Streaming sub-tab,
        // because the stream encoder is the only thing that ever read it.
        {
          int osRows = kSuperDeckboySpanningUi ? 2 : 1;
          int osH = osRows > 1 ? sectionH({kRowH, kRowH}) : sectionH({kRowH});
          SDL_Rect osSection {cx, sy, subContentW, osH};
          SDL_Rect osBody = drawSectionFrame(osSection, "THIS OUTPUT");
          VerticalLayout osLayout(osBody, kRowGap);
          {
            SDL_Rect row = osLayout.takeFixed(kRowH);
            int halfW2 = (row.w - 4) / 2;
            SDL_Rect alphaBtn {row.x, row.y, halfW2, kRowH};
            int alphaPct = static_cast<int>(std::lround(std::clamp(outputTarget.outputAlpha, 0.0f, 1.0f) * 100.0f));
            drawActionBtn(alphaBtn, "Alpha: " + std::to_string(alphaPct) + "%", kSettingsActionOutputAlphaPrompt);
            SDL_Rect delayBtn {row.x + halfW2 + kCtlGap, row.y, row.w - halfW2 - kCtlGap, kRowH};
            drawActionBtn(delayBtn, "Delay: " + std::to_string(outputDelayMs) + "ms", kSettingsActionOutputDelayPrompt);
          }
          if (kSuperDeckboySpanningUi) {
            SDL_Rect row = osLayout.takeFixed(kRowH);
            int halfW2 = (row.w - 4) / 2;
            SDL_Rect layoutBtn {row.x, row.y, halfW2, kRowH};
            drawActionBtn(layoutBtn, "Layout: " + toUpper(outputLayoutMode), kSettingsActionOutputLayoutSpan,
                          outputLayoutMode == "span");
            SDL_Rect mirrorBtn {row.x + halfW2 + kCtlGap, row.y, row.w - halfW2 - kCtlGap, kRowH};
            drawUIDropdown(mirrorBtn, "Mirror", mirrorLabel, "settings.output_mirror");
            settingsBtns_.push_back({mirrorBtn, kSettingsActionOutputMirrorDropdown, "output_mirror"});
          }
          sy += osH + kSectionGap;
        }

        // NDI Network
        {
          int ndiH = sectionH({kRowH, kRowH, kRowH});
          SDL_Rect ndiSection {cx, sy, subContentW, ndiH};
          SDL_Rect nBody = drawSectionFrame(ndiSection, "NDI\xc2\xae NETWORK");
          VerticalLayout nLayout(nBody, kRowGap);
          drawActionBtn(nLayout.takeFixed(kRowH), outputTarget.ndiEnabled ? "NDI SENDING: ON" : "NDI SENDING: OFF", 271, outputTarget.ndiEnabled);
          SDL_Rect nnBtn = nLayout.takeFixed(kRowH);
          std::string ndiName = trim(outputTarget.ndiSourceName).empty() ? "Default" : outputTarget.ndiSourceName;
          drawUIDropdown(nnBtn, "Source", ndiName, "settings.ndi_name");
          settingsBtns_.push_back({nnBtn, 272, "ndi_name"});
          {
            // The key toggle had UI but the key SOURCE NAME did not — its
            // handler (274) was reachable only as a dead action id, so an
            // alpha-key NDI sender could be armed but never named.
            SDL_Rect row = nLayout.takeFixed(kRowH);
            int halfN = (row.w - 4) / 2;
            SDL_Rect ndiKeyBtn {row.x, row.y, halfN, kRowH};
            drawActionBtn(ndiKeyBtn, outputTarget.ndiKeyEnabled ? "NDI KEY: ON" : "NDI KEY: OFF",
                          273, outputTarget.ndiKeyEnabled);
            SDL_Rect keyNameBtn {row.x + halfN + kCtlGap, row.y, row.w - halfN - kCtlGap, kRowH};
            std::string keyName = trim(outputTarget.ndiKeySourceName);
            if (keyName.empty()) {
              keyName = defaultOutputNdiKeySourceName(outputTarget, focusedOutputIndex);
            }
            drawActionBtn(keyNameBtn, "Key name: " + keyName, 274);
          }
          sy += ndiH + kSectionGap;
        }

        // DeckLink + Spout side by side
        {
          int halfW = (subContentW - 8) / 2;

          // DeckLink
          // Six rows now: the four it had, plus key+fill and its device.
          int dlH = sectionH({kRowH, kRowH, kRowH, kRowH, kRowH, kRowH});
          SDL_Rect dlSection {cx, sy, halfW, dlH};
          SDL_Rect dlBody = drawSectionFrame(dlSection, "DECKLINK SDI / HDMI");
          VerticalLayout dlLayout(dlBody, kRowGap);
          SDL_Rect dlToggle = dlLayout.takeFixed(kRowH);
          drawActionBtn(dlToggle,
                        outputTarget.deckLinkEnabled ? "DECKLINK: ON" : "DECKLINK: OFF",
                        kSettingsActionDeckLinkToggle, outputTarget.deckLinkEnabled);
          {
            std::string devLabel = "None";
            if (outputTarget.deckLinkDeviceId >= 0) {
              auto devices = deckboy::platform::video::DeckLinkOutput::listDevices();
              for (const auto& d : devices) {
                if (d.id == outputTarget.deckLinkDeviceId) {
                  devLabel = d.modelName;
                  if (d.supportsSDI && d.supportsHDMI) devLabel += " (SDI+HDMI)";
                  else if (d.supportsSDI) devLabel += " (SDI)";
                  else if (d.supportsHDMI) devLabel += " (HDMI)";
                  break;
                }
              }
            }
            SDL_Rect devBtn = dlLayout.takeFixed(kRowH);
            drawUIDropdown(devBtn, "Device", devLabel, "settings.decklink_device");
            settingsBtns_.push_back({devBtn, kSettingsActionDeckLinkDeviceDropdown, "decklink_device"});
          }
          {
            auto mode = deckboy::platform::video::parseDeckLinkMode(outputTarget.deckLinkMode);
            std::string modeLabel2 = deckboy::platform::video::deckLinkModeLabel(mode);
            SDL_Rect modeBtn = dlLayout.takeFixed(kRowH);
            drawUIDropdown(modeBtn, "Mode", modeLabel2, "settings.decklink_mode");
            settingsBtns_.push_back({modeBtn, kSettingsActionDeckLinkModeDropdown, "decklink_mode"});
          }
          SDL_Rect bitBtn = dlLayout.takeFixed(kRowH);
          drawActionBtn(bitBtn, outputTarget.deckLink10Bit ? "10-BIT: ON" : "10-BIT: OFF",
                        kSettingsActionDeckLink10BitToggle, outputTarget.deckLink10Bit);

          // KEY + FILL. Two signals: the picture, and a matte saying how
          // opaque it is, so a vision mixer downstream can lay a graphic over
          // its programme with real soft edges.
          //
          // It changes what this output IS -- in key+fill the composite is
          // built over transparency rather than black, so everything sampled
          // from it carries alpha. That is why it sits with the output's own
          // settings rather than being a property of the card.
          SDL_Rect kfBtn = dlLayout.takeFixed(kRowH);
          drawActionBtn(kfBtn,
                        outputTarget.deckLinkKeyFill ? "KEY+FILL: ON" : "KEY+FILL: OFF",
                        kSettingsActionDeckLinkKeyFillToggle,
                        outputTarget.deckLinkKeyFill);
          {
            // THE LABEL SAYS WHEN IT CANNOT WORK. Key+fill with no second
            // device sends the fill alone -- a premultiplied picture on black,
            // which looks almost right and is not what was asked for. A
            // control that is on and doing half its job has to say so where
            // the operator is looking.
            std::string keyDevLabel = "None - fill only";
            if (outputTarget.deckLinkKeyDeviceId >= 0) {
              keyDevLabel = "Device " + std::to_string(outputTarget.deckLinkKeyDeviceId);
              auto devices = deckboy::platform::video::DeckLinkOutput::listDevices();
              for (const auto& d : devices) {
                if (d.id == outputTarget.deckLinkKeyDeviceId) {
                  keyDevLabel = d.modelName;
                  break;
                }
              }
            }
            SDL_Rect keyDevBtn = dlLayout.takeFixed(kRowH);
            drawUIDropdown(keyDevBtn, "Key out", keyDevLabel,
                           "settings.decklink_key_device");
            settingsBtns_.push_back({keyDevBtn,
                                     kSettingsActionDeckLinkKeyDeviceDropdown,
                                     "decklink_key_device"});
          }

          // Interprocess texture share. The rest of the app calls this pair
          // "Syphon / Spout" -- the cue kind, the source picker, the remote
          // grammar all do -- and only this section hardcoded the Windows half
          // of the name, so a Mac operator was offered a section advertising a
          // technology that does not exist on their machine. Named for what
          // the running build actually has.
#if defined(DECKBOY_HAS_SPOUT)
          const char* kTextureShareTitle = "SPOUT TEXTURE SHARE";
#elif defined(DECKBOY_HAS_SIPHON)
          const char* kTextureShareTitle = "SYPHON TEXTURE SHARE";
#else
          const char* kTextureShareTitle = "SYPHON / SPOUT TEXTURE SHARE";
#endif
          int spH = dlH; // match DeckLink height
          SDL_Rect spSection {cx + halfW + sPad, sy, halfW, spH};
          SDL_Rect spBody = drawSectionFrame(spSection, kTextureShareTitle);
          VerticalLayout spLayout(spBody, kRowGap);
          SDL_Rect spToggle = spLayout.takeFixed(kRowH);
          drawActionBtn(spToggle,
                        outputTarget.spoutEnabled ? "SPOUT: ON" : "SPOUT: OFF",
                        kSettingsActionSpoutToggle, outputTarget.spoutEnabled);
          {
            std::string spName = trim(outputTarget.spoutSenderName);
            if (spName.empty()) {
              spName = "Deckboy Output " + std::to_string(focusedOutputIndex + 1);
            }
            SDL_Rect spNameBtn = spLayout.takeFixed(kRowH);
            drawUIDropdown(spNameBtn, "Sender", spName, "settings.spout_name");
            settingsBtns_.push_back({spNameBtn, kSettingsActionSpoutNamePrompt, "spout_name"});
          }
#if !defined(DECKBOY_HAS_SPOUT) && !defined(DECKBOY_HAS_SIPHON)
          // The controls stay: this is a SHOW setting, and a show authored here
          // still has to carry it to the machine that can send. But an operator
          // is owed the difference between "armed" and "armed on a build that
          // cannot do it" rather than watching a toggle flip and nothing happen.
          drawTextSafe(controlRenderer_, fontSmall_,
                       SDL_Rect{spBody.x, spLayout.takeFixed(kLabelH).y, spBody.w, kLabelH},
                       "not in this build - saved with the show", soft);
#endif
          sy += dlH + kSectionGap;
        }

        // ST 2110-20 — labelled EXPERIMENTAL on purpose. It is a real, correctly
        // packetised sender, but it is not PTP-locked and not narrow-model
        // paced, so it will not genlock in a broadcast plant. Saying so in the
        // header is cheaper than an operator discovering it at a venue.
        {
          // 3 control rows + 2 status lines. The status lines are the ones that
          // get clipped if this is under-sized, and they are the ones that
          // matter (pacing + clock traceability), so give them real room.
          int stH = sectionH({kRowH, kRowH, kRowH, kRowH, kLabelH, kLabelH});
          SDL_Rect stSection {cx, sy, subContentW, stH};
          SDL_Rect stBody = drawSectionFrame(stSection, "SMPTE ST 2110-20  (EXPERIMENTAL)");
          VerticalLayout stLayout(stBody, kRowGap);

          drawActionBtn(stLayout.takeFixed(kRowH),
                        outputTarget.st2110Enabled ? "ST 2110: ON" : "ST 2110: OFF",
                        kSettingsActionSt2110Toggle, outputTarget.st2110Enabled);
          {
            SDL_Rect row = stLayout.takeFixed(kRowH);
            int addrW = (row.w - 4) * 2 / 3;
            SDL_Rect addrBtn {row.x, row.y, addrW, kRowH};
            std::string addr = trim(outputTarget.st2110Address);
            if (addr.empty()) addr = "239.20.10.1";
            drawActionBtn(addrBtn, "Group: " + addr, kSettingsActionSt2110AddressPrompt);
            SDL_Rect portBtn {row.x + addrW + kCtlGap, row.y, row.w - addrW - kCtlGap, kRowH};
            drawActionBtn(portBtn, "Port: " + std::to_string(outputTarget.st2110Port),
                          kSettingsActionSt2110PortPrompt);
          }
          {
            SDL_Rect row = stLayout.takeFixed(kRowH);
            int halfSt = (row.w - 4) / 2;
            SDL_Rect depthBtn {row.x, row.y, halfSt, kRowH};
            drawActionBtn(depthBtn,
                          outputTarget.st2110TenBit ? "4:2:2  10-BIT" : "4:2:2  8-BIT",
                          kSettingsActionSt2110DepthToggle, outputTarget.st2110TenBit);
            SDL_Rect sdpBtn {row.x + halfSt + kCtlGap, row.y, row.w - halfSt - kCtlGap, kRowH};
            drawActionBtn(sdpBtn, "SHOW SDP", kSettingsActionSt2110CopySdp);
          }
          {
            // The NIC to send from, and the PTP domain the facility runs on.
            // Both were saved in the show and settable by nothing.
            SDL_Rect row = stLayout.takeFixed(kRowH);
            int nicW = (row.w - 4) * 2 / 3;
            std::string nic = trim(outputTarget.st2110Interface);
            drawActionBtn(SDL_Rect{row.x, row.y, nicW, kRowH},
                          "NIC: " + (nic.empty() ? std::string("default route") : nic),
                          kSettingsActionSt2110Interface);
            drawActionBtn(SDL_Rect{row.x + nicW + 4, row.y, row.w - nicW - 4, kRowH},
                          "PTP domain: " + std::to_string(project_.ptpDomain),
                          kSettingsActionPtpDomain);
          }
          {
            SDL_Rect noteRect = stLayout.takeFixed(kLabelH);
            // Live sender telemetry when armed, the caveat when not. Pacing
            // error is the number that says whether the wide-model schedule is
            // actually being met — a burst-sending stream reads near zero here
            // because it never waits, so it is read together with drops.
            std::string note =
              "No PTP lock, wide-model pacing - will not genlock to plant sources";
            const OutputRuntime* strt = runtimeForOutput(focusedOutputIndex);
            if (strt && strt->st2110Sender && strt->st2110Sender->isOpen()) {
              char buf[200];
              // "skipped", not "dropped": the compositor presents at the
              // output's refresh rate while the stream is paced at its DECLARED
              // rate, so surplus arrivals are rate-limited away on purpose. A
              // 60 Hz output feeding a 30 fps stream skips about half, and that
              // is correct — calling it "dropped" reads as packet loss.
              std::snprintf(buf, sizeof(buf),
                            "sent %llu @ %.2f fps   skipped %llu (rate-limited)   pacing +/-%.0f us   no PTP, wide model",
                            static_cast<unsigned long long>(strt->st2110Sender->framesSent()),
                            strt->st2110Sender->config().frameRate,
                            static_cast<unsigned long long>(strt->st2110Sender->framesDropped()),
                            strt->st2110Sender->pacingErrorMicros());
              note = buf;
            }
            drawTextSafe(controlRenderer_, fontSmall_,
                         SDL_Rect{stBody.x, noteRect.y, stBody.w, kLabelH}, note, soft);
          }
          {
            // Media-clock state on its own line. This is the difference between
            // a stream that merely decodes and one a switcher can cut to, so it
            // gets said plainly rather than buried in the caveat above.
            SDL_Rect clockRect = stLayout.takeFixed(kLabelH);
            const bool locked = ptpClient_.locked();
            drawTextSafe(controlRenderer_, fontSmall_,
                         SDL_Rect{stBody.x, clockRect.y, stBody.w, kLabelH},
                         ptpStatusLabel(), locked ? pal.fg : soft);
          }
          sy += stH + kSectionGap;
        }

        // NMOS IS-04/05 — how the 2110 senders above become discoverable and
        // connectable. Sits directly under ST 2110 because it is meaningless
        // without it: with no 2110 output armed this node advertises nothing.
        {
          // 2 control rows + 1 status line.
          int nmH = sectionH({kRowH, kRowH, kLabelH});
          SDL_Rect nmSection {cx, sy, subContentW, nmH};
          SDL_Rect nmBody = drawSectionFrame(nmSection, "AMWA NMOS  IS-04 / IS-05");
          VerticalLayout nmLayout(nmBody, kRowGap);

          {
            SDL_Rect row = nmLayout.takeFixed(kRowH);
            int halfNm = (row.w - kCtlGap) / 2;
            SDL_Rect toggleBtn {row.x, row.y, halfNm, kRowH};
            drawActionBtn(toggleBtn, project_.nmosEnabled ? "NMOS: ON" : "NMOS: OFF",
                          kSettingsActionNmosToggle, project_.nmosEnabled);
            SDL_Rect portBtn {row.x + halfNm + kCtlGap, row.y, row.w - halfNm - kCtlGap, kRowH};
            drawActionBtn(portBtn, "Node port: " + std::to_string(project_.nmosPort),
                          kSettingsActionNmosPortPrompt);
          }
          {
            SDL_Rect row = nmLayout.takeFixed(kRowH);
            int regW = (row.w - kCtlGap) * 2 / 3;
            SDL_Rect regBtn {row.x, row.y, regW, kRowH};
            std::string registry = trim(project_.nmosRegistryUrl);
            const std::string discovered = nmosNode_.discoveredRegistry();
            const std::string registryLabel = !registry.empty() ? "typed: " + registry
              : !discovered.empty() ? "found: " + discovered + " (mDNS)"
              : "Registry: auto (mDNS)";
            drawActionBtn(regBtn, registryLabel, kSettingsActionNmosRegistryPrompt);
            SDL_Rect ifBtn {row.x + regW + kCtlGap, row.y, row.w - regW - kCtlGap, kRowH};
            std::string ifName = trim(project_.nmosInterfaceName);
            if (ifName.empty()) ifName = "eth0";
            drawActionBtn(ifBtn, "NIC: " + ifName, kSettingsActionNmosInterfacePrompt);
          }
          {
            SDL_Rect statusRect = nmLayout.takeFixed(kLabelH);
            const bool good = project_.nmosEnabled && nmosStarted_ && nmosNode_.registered();
            drawTextSafe(controlRenderer_, fontSmall_,
                         SDL_Rect{nmBody.x, statusRect.y, nmBody.w, kLabelH},
                         nmosStatusLabel(), good ? pal.fg : soft);
            // The node URL is the fastest way to check what the plant sees, so
            // make it clickable rather than something to reconstruct by hand.
            if (nmosStarted_) {
              settingsBtns_.push_back({statusRect, kSettingsActionNmosShowUrl, "nmos_url"});
            }
          }
          sy += nmH + kSectionGap;
        }

      // ═══════════════════════════════════════════════════════════════
      } else if (settingsVideoSubTab_ == 3) {
      // ─── STREAMING sub-tab ───────────────────────────────────────

        // -- Two independent destinations ---------------------------------
        // Streaming used to be "whatever output is focused", with protocol as a
        // switch and one shared url/key/bitrate - so SRT and RTMP could never be
        // configured at the same time, let alone run together. The app's own
        // hint told the operator to go add a second output by hand.
        //
        // Each protocol now owns a dedicated stream output, created on demand
        // (ensureStreamOutputForProtocol). Both can be live at once, and each
        // shows only the controls its protocol actually has.
        {
          const char* kProtoIds[2] = {"srt", "rtmp"};
          const char* kProtoNames[2] = {"SRT", "RTMP / RTMPS"};
          // Sized from CONTENT, not by cutting the panel in three. A
          // destination grew a row (the live readout) and the fixed third
          // stopped being enough, so the last two rows drew over the section
          // below them. Text placement is a contract; a section is as tall as
          // what is in it.
          const int recordH = (subContentH - kSectionGap) / 3;
          auto destHeightFor = [&](bool isLive) {
            //  toggle, url, two pairs, bitrate pair, audio = 6, plus the
            //  readout when live. Counted wrong the first time and the audio
            //  bitrate row was clipped off the bottom -- so count the rows the
            //  branch below actually draws, not the ones you remember.
            std::vector<int> rows(6, kRowH);
            if (isLive) rows.push_back(kRowH);
            int h = settingsHeaderHeight(fontSmall_) + sPad + kLayoutSpacingUnit;
            for (std::size_t i = 0; i < rows.size(); ++i) {
              if (i) h += kRowGap;
              h += snapUpToGrid(rows[i]);
            }
            return h;
          };
          for (int dest = 0; dest < 2; ++dest) {
            const std::string protoId = kProtoIds[dest];
            const bool isSrt = (dest == 0);
            int outIdx = findStreamOutputForProtocol(protoId);
            const bool exists = outIdx >= 0;
            const OutputTarget* st = exists ? &project_.outputs[outIdx] : nullptr;
            const bool live = exists && st->enabled && st->streamEnabled;
            const int destH = destHeightFor(live);

            SDL_Rect destSection {cx, sy, subContentW, destH};
            SDL_Rect dBody2 = drawSectionFrame(destSection, kProtoNames[dest]);
            VerticalLayout dl(dBody2, kRowGap);
            auto act = [&](int field) {
              return kSettingsActionStreamDestBase
                   + dest * kSettingsActionStreamDestStride + field;
            };

            {
              SDL_Rect row = dl.takeFixed(kRowH);
              int halfR = (row.w - 4) / 2;
              SDL_Rect onBtn {row.x, row.y, halfR, kRowH};
              drawActionBtn(onBtn, live ? "STOP STREAMING" : "START STREAMING",
                            act(kStreamFieldToggle), live);
              // Animated on-air badge, then the words. The badge carries state
              // at a glance from across a room; the text carries the detail.
              SDL_Rect badge {row.x + halfR + sPad, row.y + uiScaled(2),
                              kRowH - kCtlGap, kRowH - kCtlGap};
              drawStreamOnAirBadge(badge, exists, live,
                                   exists ? outputHealthStateForDisplay(outIdx)
                                          : OutputHealthState::Off,
                                   pal.light);  // on shell_inner
              std::string state = !exists ? "not configured"
                                : (live ? outputHealthLabel(outIdx) : "idle");
              if (exists && isSrt && srtPassphraseTooShort(*st)) {
                // SRT rejects short passphrases outright, so this would surface
                // as an unexplained connection failure. Say it before air.
                state = "passphrase must be 10+ chars";
              }
              drawTextSafe(controlRenderer_, fontSmall_,
                           SDL_Rect{badge.x + badge.w + 8, row.y + 4,
                                    row.w - halfR - badge.w - 16, kRowH},
                           state, soft);
            }
            if (live) {
              // WHAT IT IS ACTUALLY DOING, not what it was asked to do. The
              // panel could only ever read back the settings before this, and
              // a settings readout cannot tell you a stream has died -- which
              // is exactly the failure this one exists to make visible.
              const std::string telemetry = outputStreamTelemetryLine(outIdx);
              if (!telemetry.empty()) {
                SDL_Rect row = dl.takeFixed(kRowH);
                drawTextSafe(controlRenderer_, fontSmall_,
                             SDL_Rect{row.x + 4, row.y + 4, row.w - 8, kRowH},
                             telemetry, soft);
              }
            }
            {
              SDL_Rect row = dl.takeFixed(kRowH);
              std::string url = exists ? trim(st->streamUrl) : std::string();
              if (url.empty()) url = defaultOutputStreamUrl(protoId, 0);
              drawActionBtn(row, (isSrt ? "URL: " : "Server: ") + url,
                            act(kStreamFieldUrl));
            }
            if (!isSrt) {
              // ONE CLICK FOR THE PLACES PEOPLE ACTUALLY STREAM TO.
              //
              // Every service wants the same three things set together -- its
              // ingest URL, a keyframe interval it will accept, and a bitrate
              // that suits it -- and getting any one of them wrong fails in a
              // way the service explains badly or not at all. YouTube rejects
              // a GOP longer than four seconds; both want two.
              SDL_Rect row = dl.takeFixed(kRowH);
              const int third = (row.w - 8) / 3;
              drawActionBtn(SDL_Rect{row.x, row.y, third, kRowH},
                            "YouTube", act(kStreamFieldPresetYouTube));
              drawActionBtn(SDL_Rect{row.x + third + 4, row.y, third, kRowH},
                            "Twitch", act(kStreamFieldPresetTwitch));
              drawActionBtn(SDL_Rect{row.x + third * 2 + 8, row.y,
                                     row.w - third * 2 - 8, kRowH},
                            "Custom", act(kStreamFieldPresetCustom));
            }
            {
              SDL_Rect row = dl.takeFixed(kRowH);
              int halfR = (row.w - 4) / 2;
              if (isSrt) {
                SDL_Rect modeBtn {row.x, row.y, halfR, kRowH};
                std::string mode =
                  (exists && st->srtMode == "listener") ? "LISTENER" : "CALLER";
                drawActionBtn(modeBtn, "Mode: " + mode, act(kStreamFieldSrtMode),
                              exists && st->srtMode == "listener");
                SDL_Rect latBtn {row.x + halfR + kCtlGap, row.y, row.w - halfR - kCtlGap, kRowH};
                drawActionBtn(latBtn, "Latency: "
                              + std::to_string(exists ? st->srtLatencyMs : 120) + " ms",
                              act(kStreamFieldSrtLatency));
              } else {
                // The stream key is a secret; never render it.
                std::string keyText = (exists && !trim(st->streamKey).empty())
                  ? std::string(std::min<std::size_t>(trim(st->streamKey).size(), 24), '*')
                  : std::string("click to set");
                drawActionBtn(row, "Stream key: " + keyText, act(kStreamFieldKey));
              }
            }
            if (isSrt) {
              SDL_Rect row = dl.takeFixed(kRowH);
              int halfR = (row.w - 4) / 2;
              SDL_Rect passBtn {row.x, row.y, halfR, kRowH};
              std::string pass = (exists && !trim(st->srtPassphrase).empty())
                ? std::string(std::min<std::size_t>(trim(st->srtPassphrase).size(), 24), '*')
                : std::string("none");
              drawActionBtn(passBtn, "Passphrase: " + pass,
                            act(kStreamFieldSrtPassphrase));
              SDL_Rect sidBtn {row.x + halfR + kCtlGap, row.y, row.w - halfR - kCtlGap, kRowH};
              std::string sid = exists ? trim(st->srtStreamId) : std::string();
              drawActionBtn(sidBtn, "Stream ID: " + (sid.empty() ? "none" : sid),
                            act(kStreamFieldSrtStreamId));
            }
            {
              SDL_Rect row = dl.takeFixed(kRowH);
              int halfR = (row.w - 4) / 2;
              SDL_Rect brBtn {row.x, row.y, halfR, kRowH};
              drawActionBtn(brBtn, "Bitrate: "
                            + std::to_string(exists ? st->streamBitrateKbps : 6000)
                            + " kbps", act(kStreamFieldBitrate));
              SDL_Rect kfBtn {row.x + halfR + kCtlGap, row.y, row.w - halfR - kCtlGap, kRowH};
              drawActionBtn(kfBtn, "Keyframe: "
                            + std::to_string(exists ? st->streamKeyframeSeconds : 2)
                            + "s", act(kStreamFieldKeyframe));
            }
            {
              // Audio bitrate. Was hardcoded at 160k for every stream and
              // recording -- thin for music, wasteful for a talk.
              SDL_Rect row = dl.takeFixed(kRowH);
              drawActionBtn(row, "Audio: "
                            + std::to_string(exists ? st->streamAudioBitrateKbps : 160)
                            + " kbps", act(kStreamFieldAudioBitrate));
            }
            sy += destH + kSectionGap;
          }

          // -- RECORD TO DISK -----------------------------------------------
          // Recording deserves its own destination rather than hiding as a
          // protocol on some output the operator has to go and find. It is the
          // one egress an operator starts and stops by hand mid-show.
          {
            const bool rec = recordingActive();
            SDL_Rect recSection {cx, sy, subContentW, recordH};
            SDL_Rect rBody = drawSectionFrame(recSection, "RECORD TO DISK");
            VerticalLayout rl(rBody, kRowGap);
            // Drawn first so it is visible without scrolling the section: it
            // changes what you are handed at the END of a take, which is the
            // worst possible moment to discover it was set the other way.
            {
              SDL_Rect row = rl.takeFixed(kRowH);
              drawActionBtn(row,
                            project_.recordingRemuxOnStop
                              ? "On stop: remux to an ordinary MP4"
                              : "On stop: leave the crash-resilient file as it is",
                            kSettingsActionRecordRemux, project_.recordingRemuxOnStop);
            }
            {
              SDL_Rect row = rl.takeFixed(kRowH);
              int halfR = (row.w - 4) / 2;
              SDL_Rect recBtn {row.x, row.y, halfR, kRowH};
              drawActionBtn(recBtn, rec ? "STOP RECORDING" : "START RECORDING",
                            kSettingsActionRecordToggle, rec);
              SDL_Rect badge {row.x + halfR + kCtlGap, row.y, row.w - halfR - kCtlGap, kRowH};
              if (rec) {
                // Elapsed AND bytes on disk. Elapsed alone cannot tell you the
                // encoder is actually writing; a size that climbs can.
                const int secs = static_cast<int>(recordingElapsedSeconds());
                const std::uintmax_t mb = recordingBytesOnDisk() / (1024 * 1024);
                char t[64];
                std::snprintf(t, sizeof(t), "REC  %d:%02d:%02d   %llu MB",
                              secs / 3600, (secs / 60) % 60, secs % 60,
                              static_cast<unsigned long long>(mb));
                drawCenteredText(controlRenderer_, fontSmall_, t, pal.light, badge);
              } else {
                drawCenteredText(controlRenderer_, fontSmall_, "idle", pal.inkSoft, badge);
              }
            }
            {
              SDL_Rect row = rl.takeFixed(kRowH);
              int pickW = row.w / 4;
              SDL_Rect pathRect {row.x, row.y, row.w - pickW * 2 - sPad, kRowH};
              drawTextSafe(controlRenderer_, fontSmall_, pathRect,
                           ellipsizeToPixelWidth(fontSmall_, recordingDirLabel(), pathRect.w),
                           ink);
              SDL_Rect pickBtn {pathRect.x + pathRect.w + kCtlGap, row.y, pickW, kRowH};
              drawActionBtn(pickBtn, "FOLDER...", kSettingsActionRecordDirPick,
                            !project_.recordingDir.empty());
              SDL_Rect clrBtn {pickBtn.x + pickW + kCtlGap, row.y, pickW, kRowH};
              drawActionBtn(clrBtn, "DEFAULT", kSettingsActionRecordDirClear);
            }
            if (recordingSharesAppVolume()) {
              // Stated, not enforced. It is a legitimate choice on a machine
              // with one fast disk -- but it should be a choice.
              SDL_Rect row = rl.takeFixed(kRowH);
              drawTextSafe(controlRenderer_, fontSmall_, row,
                           "same disk as Deckboy - a separate drive is safer",
                           pal.inkSoft);
            }
            sy += recordH + kSectionGap;
          }
        }
      } else if (settingsVideoSubTab_ == 4) {
        sy = renderSettingsPhones(cx, sy, subContentW, kRowH, kRowGap);
      }

      // MEASURED, not predicted: sy is where the last section actually
      // finished, so a section height that is wrong still cannot put a control
      // out of reach -- the same failure the System tab was given this
      // treatment for.
      if (hadVideoClip) {
        SDL_SetRenderClipRect(controlRenderer_, &previousVideoClip);
      } else {
        SDL_SetRenderClipRect(controlRenderer_, nullptr);
      }
      // SCROLLED-AWAY CONTROLS STOP TAKING CLICKS, as on the System and Network
      // tabs. This tab kept every rect, so a press on the backdrop to close
      // settings fired whichever hidden button lay under it.
      settingsBtns_.erase(
        std::remove_if(settingsBtns_.begin() + static_cast<std::ptrdiff_t>(videoButtonStart),
                       settingsBtns_.end(),
                       [&](const SettingsButton& b) {
                         SDL_Rect clipped {};
                         return !SDL_GetRectIntersection(&b.rect, &videoViewport, &clipped);
                       }),
        settingsBtns_.end());
      const int videoDrawnH = (sy + settingsVideoScroll_) - subContentTop;
      settingsVideoViewport_ = videoViewport;
      settingsVideoScrollMax_ = std::max(0, videoDrawnH - videoViewport.h);
      settingsVideoScroll_ = std::clamp(settingsVideoScroll_, 0, settingsVideoScrollMax_);
      drawSettingsScrollHint(videoViewport, settingsVideoScroll_, settingsVideoScrollMax_);

    } else if (settingsTab_ == 4 && nook_.open) {
      drawNookCard(content);
    } else if (settingsTab_ == 4) {
      // About tab — masthead + credits. Two columns of labelled rows sharing
      // one label gutter, so every value starts on the same x. Content is
      // factual only: what this is, who owns it, what it is built on, and what
      // this particular build/session is doing.
      const int aboutLineH = textLineHeight(fontSmall_) + 4;
      int aboutColGap = 12;
      int aboutLeftW = std::max(300, (content.w - 24 - aboutColGap) / 2);
      int aboutRightW = std::max(300, content.w - 24 - aboutColGap - aboutLeftW);

      // ── Masthead: art + wordmark + version ──
      int mastH = std::clamp(content.h * 30 / 100, 96, 190);
      SDL_Rect mastRect {cx, cy, content.w - uiScaled(24), mastH};
      Primitives::drawFramedPanel(controlRenderer_, mastRect, pal.shellInner, pal.deep, pal.light);
      int artW = std::min(mastRect.w / 2 - 16, 300);
      // SWING: three clicks on the version line and the art sways in a slow,
      // swung half-time -- long-short, long-short -- while smoke rings rise
      // off it and thin away. Eight seconds, the desk only, silent.
      int swingDx = 0, swingDy = 0;
      double swingLeft = 0.0;
      if (aboutSwingStartMs_ != 0) {
        const Uint64 since = SDL_GetTicks() - aboutSwingStartMs_;
        if (since >= 8000) {
          aboutSwingStartMs_ = 0;
        } else {
          const double el = static_cast<double>(since) / 1000.0;
          const double envelope = std::min({1.0, el / 0.8, (8.0 - el) / 1.2});
          const double beat = 1.2;                      // half time
          const double pos = std::fmod(el, beat) / beat;
          // Swung: two thirds of the beat one way, one third back.
          const double u = pos < 2.0 / 3.0 ? pos * 1.5 : 1.0 - (pos - 2.0 / 3.0) * 3.0;
          const double eased = u * u * (3.0 - 2.0 * u);
          swingDx = static_cast<int>(std::lround((eased - 0.5) * 2.0 * artW * 0.07 * envelope));
          swingDy = static_cast<int>(std::lround(-std::sin(eased * 3.14159265358979) *
                                                 mastRect.h * 0.05 * envelope));
          swingLeft = el;
        }
      }
      if (uiAboutLogo_.texture || !uiAboutLogo_.path.empty()) {
        ensureUiImageLoaded(uiAboutLogo_);
        drawUiImageContain(uiAboutLogo_,
                           SDL_Rect{mastRect.x + 10 + swingDx, mastRect.y + 8 + swingDy, artW, mastRect.h - 16}, 255);
      } else if (uiPackAvailable_) {
        drawUiImageContain(uiHeaderArt_,
                           SDL_Rect{mastRect.x + 10 + swingDx, mastRect.y + 10 + swingDy, artW, mastRect.h - 20}, 215);
      }
      if (aboutSwingStartMs_ != 0) {
        // Smoke rings: rising from the art, widening, thinning to nothing.
        SDL_Rect previousClip {};
        const bool hadClip = SDL_RenderClipEnabled(controlRenderer_);
        if (hadClip) SDL_GetRenderClipRect(controlRenderer_, &previousClip);
        SDL_SetRenderClipRect(controlRenderer_, &mastRect);
        SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
        const int ox = mastRect.x + 10 + artW / 2 + swingDx;
        const int oy = mastRect.y + mastRect.h / 3;
        for (int ring = 0; ring < 4; ++ring) {
          const double life = std::fmod(swingLeft * 0.4 + ring * 0.25, 1.0);
          if (swingLeft < ring * 0.6) continue;
          const double rx = artW * (0.08 + 0.22 * life);
          const double ry = rx * 0.38;
          const double cxr = ox + std::sin(life * 4.0 + ring) * artW * 0.05;
          const double cyr = oy - life * mastRect.h * 0.55;
          const Uint8 alpha = static_cast<Uint8>(110.0 * (1.0 - life) * std::min(1.0, life * 4.0));
          SDL_SetRenderDrawColor(controlRenderer_, pal.deep.r, pal.deep.g, pal.deep.b, alpha);
          constexpr int kSeg = 36;
          float px = 0.0f, py = 0.0f;
          for (int i = 0; i <= kSeg; ++i) {
            const double a = i * 2.0 * 3.14159265358979 / kSeg;
            const float nx = static_cast<float>(cxr + std::cos(a) * rx);
            const float ny = static_cast<float>(cyr + std::sin(a) * ry);
            if (i > 0) {
              SDL_RenderLine(controlRenderer_, px, py, nx, ny);
              SDL_RenderLine(controlRenderer_, px, py + 1.0f, nx, ny + 1.0f);
            }
            px = nx; py = ny;
          }
        }
        SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_NONE);
        SDL_SetRenderClipRect(controlRenderer_, hadClip ? &previousClip : nullptr);
      }
      {
        TTF_Font* titleFont = fontPixel_ ? fontPixel_ : fontLarge_;
        int textX = mastRect.x + artW + 24;
        int textW = std::max(0, mastRect.x + mastRect.w - 12 - textX);
        int blockH = textLineHeight(titleFont) + aboutLineH * 2 + 6;
        int ty = mastRect.y + std::max(8, (mastRect.h - blockH) / 2);
        drawTextSafe(controlRenderer_, titleFont,
                     SDL_Rect{textX, ty, textW, textLineHeight(titleFont)},
                     std::string(kAppTitle), ink);
        ty += textLineHeight(titleFont) + 4;
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{textX, ty, textW, aboutLineH},
                     "dot-matrix cue deck for live events", soft);
        ty += aboutLineH;
        const SDL_Rect versionRect {textX, ty, textW, aboutLineH};
        drawTextSafe(controlRenderer_, fontSmall_, versionRect,
                     std::string(kAppVersionTag) + "   ("
                       + std::string(__DATE__) + " build)", soft);
        settingsBtns_.push_back({versionRect, kSettingsActionAboutVersion, "about_version"});
      }

      // Shared row renderer: fixed label gutter, value flush against it. Every
      // credit line on this page lands on the same two x positions.
      int aboutY2 = cy + mastH + 10;
      int colsH = std::max(120, content.y + content.h - aboutY2 - 8);
      SDL_Rect leftAbout {cx, aboutY2, aboutLeftW, colsH};
      SDL_Rect rightAbout {cx + aboutLeftW + aboutColGap, aboutY2, aboutRightW, colsH};
      // THE LABEL COLUMN FITS THE WIDEST LABEL, in the language on screen. It
      // was a raw 96 px: unscaled, so at 1.5x even an English label filled it,
      // and every translation longer than the English was cut short.
      static const char* const kAboutLabels[] = {
        "Copyright", "Licence", "Source", "Warranty", "Session", "Media", "Theme",
        "Platform", "Toolkit", "Optional", "Timecode", "Thanks", "Fonts", "Keys"};
      int aboutLabelW = 0;
      for (const char* label : kAboutLabels) {
        aboutLabelW = std::max(aboutLabelW, measuredTextWidth(fontSmall_, label));
      }
      auto aboutRow = [&](const SDL_Rect& card, int& rowY, const std::string& label,
                          const std::string& value) {
        const int gutter = std::min(card.w / 3,
                                    // + the label rect's 8 px and drawTextSafe's own
                                    // inset, or the widest label is shrunk to fit.
                                    std::max(uiScaled(96), aboutLabelW + uiScaled(28)));
        int rowH = aboutLineH;
        if (rowY + rowH > card.y + card.h - 6) {
          return;
        }
        if (!label.empty()) {
          drawTextSafe(controlRenderer_, fontSmall_,
                       SDL_Rect{card.x + 12, rowY, gutter - 8, rowH}, label, soft);
        }
        drawTextSafe(controlRenderer_, fontSmall_,
                     SDL_Rect{card.x + 12 + gutter, rowY,
                              std::max(0, card.w - 24 - gutter), rowH},
                     value, ink);
        rowY += rowH;
      };

      drawSettingsCard(leftAbout, "PROJECT");
      int leftRowY = leftAbout.y + settingsHeaderHeight(fontBase_) + 2;
      aboutRow(leftAbout, leftRowY, "Copyright", "(C) 2026 Deckboy Contributors");
      aboutRow(leftAbout, leftRowY, "Licence", "GPL-3.0-or-later");
      aboutRow(leftAbout, leftRowY, "", "Free software. You may use, study, share");
      aboutRow(leftAbout, leftRowY, "", "and modify it; derivatives stay GPL.");
      aboutRow(leftAbout, leftRowY, "Source", "github.com/Utopian-Academy/Deckboy");
      leftRowY += 6;
      aboutRow(leftAbout, leftRowY, "Warranty", "None. See LICENSE sections 15-16.");
      leftRowY += 6;
      aboutRow(leftAbout, leftRowY, "Session", "Companion " + std::to_string(companionPort_)
                 + (companionReady_ ? " (up)" : " (down)"));
      aboutRow(leftAbout, leftRowY, "",
               project_.allowRemoteNetwork ? "Remote: all interfaces"
                                           : "Remote: localhost only");
      aboutRow(leftAbout, leftRowY, "", "HyperDeck 9993  |  OSC Query "
                 + std::to_string(project_.oscQueryPort));
      aboutRow(leftAbout, leftRowY, "Theme",
               currentThemeName_.empty() ? "gameboy" : currentThemeName_);
      leftRowY += 8;
      {
        SDL_Rect reportBtn {leftAbout.x + 12, leftRowY, leftAbout.w - 24, aboutLineH + 10};
        if (reportBtn.y + reportBtn.h <= leftAbout.y + leftAbout.h - 6) {
          drawSettingsStateFill(reportBtn, false);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, reportBtn, "REPORT A PROBLEM",
                               settingsStateInk(false));
          settingsBtns_.push_back({reportBtn, kSettingsActionReportProblem, "report_problem"});
          leftRowY += reportBtn.h;
        }
      }

      drawSettingsCard(rightAbout, "BUILT WITH");
      int rightRowY = rightAbout.y + settingsHeaderHeight(fontBase_) + 2;
      aboutRow(rightAbout, rightRowY, "Platform",
#if defined(_WIN32)
               "Windows x64"
#elif defined(__APPLE__)
               "macOS"
#else
               "Linux"
#endif
               );
      aboutRow(rightAbout, rightRowY, "Toolkit", "SDL3  +  SDL3_ttf  (FreeType)");
      aboutRow(rightAbout, rightRowY, "Media", "FFmpeg / libav"
#if DECKBOY_INPROC_DECODE
               "  (in-process)"
#endif
               );
      // Only claim the optional SDKs this binary was actually built against —
      // an About page that lists what it cannot do is worse than no page.
      {
        std::vector<std::string> optional;
#if defined(DECKBOY_HAS_NDI_SDK)
        optional.push_back("NDI");
#endif
#if defined(DECKBOY_HAS_DECKLINK)
        optional.push_back("DeckLink");
#endif
#if defined(DECKBOY_HAS_SPOUT)
        optional.push_back("Spout");
#endif
#if defined(DECKBOY_HAS_SIPHON)
        optional.push_back("Syphon");
#endif
#if defined(DECKBOY_HAS_ASIO)
        optional.push_back("ASIO");
#endif
#if defined(DECKBOY_HAS_MIDI)
        optional.push_back("RtMidi");
#endif
#if defined(DECKBOY_HAS_WEBVIEW)
        optional.push_back("WebView2");
#endif
#if defined(DECKBOY_HAS_CEF)
        // Linked, but browser cues do not run on it yet — the off-screen
        // backend is phase 3 of docs/BROWSER_CEF_PLAN.md. Listing a bare "CEF"
        // here read as a working feature when nothing used it at all.
        optional.push_back("CEF (linked, not yet used)");
#endif
        std::string joined;
        for (std::size_t i = 0; i < optional.size(); ++i) {
          joined += (i ? "  " : "") + optional[i];
        }
        aboutRow(rightAbout, rightRowY, "Optional",
                 joined.empty() ? std::string("none compiled in") : joined);
      }
      aboutRow(rightAbout, rightRowY, "Timecode", "libltc (x42)");
      rightRowY += 6;
      aboutRow(rightAbout, rightRowY, "Thanks",
               "the FFmpeg, SDL and FreeType projects,");
      aboutRow(rightAbout, rightRowY, "", "Bitfocus Companion, and x42/libltc.");
      rightRowY += 6;
      aboutRow(rightAbout, rightRowY, "Fonts", "Press Start 2P (Cody Boisclair,");
      aboutRow(rightAbout, rightRowY, "", "SIL Open Font License 1.1)");
      rightRowY += 6;
      aboutRow(rightAbout, rightRowY, "Keys",
               "Enter Take  Space Play/Pause");
      aboutRow(rightAbout, rightRowY, "", "S Stop   C Clear   Esc Panic");
      renderRatDad(SDL_Rect {rightAbout.x + 8, rightRowY + 4, rightAbout.w - 16,
                             rightAbout.y + rightAbout.h - 6 - (rightRowY + 4)});
    } else if (settingsTab_ == 5) {
      // Encoder tab — the built-in media converter surface.
      SDL_Rect encRect {cx, cy, content.w - sPad * 3, content.h - sPad * 2};
      drawSettingsCard(encRect, "MEDIA ENCODER",
                       "Convert cues Deckboy can't play (or plays poorly) to H.264");
      // Body origin from the shared helpers, never a hardcoded header offset:
      // cy + 56 was authored at 1x, so at larger uiScale the first row sat
      // inside the card header. Same failure the display list had with its 32.
      const int ex = cardBodyX(encRect);
      int ey = cardBodyY(encRect);
      const int ew = cardBodyW(encRect);
      struct FlaggedCue { int deck; int cue; std::string label; std::string reason; std::string queueState; };
      std::vector<FlaggedCue> flagged;
      bool anyToConvert = false;
      for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
        const Deck& deck = project_.decks[d];
        for (int c = 0; c < static_cast<int>(deck.cues.size()); ++c) {
          const Cue& cue = deck.cues[c];
          if (auto r = cueConvertReason(cue)) {
            bool cv = isCueConverting(cue.path);
            flagged.push_back({d, c, cue.name, *r, cueQueueStateLabel(cue.path)});
            if (!cv) anyToConvert = true;
          }
        }
      }
      SDL_Rect convAllBtn {ex, ey, uiScaled(190), sTallH};
      drawSettingsStateFill(convAllBtn, anyToConvert);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, convAllBtn,
                           "CONVERT ALL FLAGGED",
                           anyToConvert ? settingsStateInk(true) : pal.inkSoft);
      if (anyToConvert) {
        settingsBtns_.push_back({convAllBtn, kSettingsActionEncoderConvertAll, "convert all flagged cues"});
      }
      SDL_Rect addBtn {ex + uiScaled(200), ey, uiScaled(120), sTallH};
      drawUIPanel(addBtn, pal.mid, pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, addBtn, "ADD FILE...", pal.deep);
      settingsBtns_.push_back({addBtn, kSettingsActionEncoderAddFile, "add file(s) to the show for conversion"});
      if (!conversionJobs_.empty()) {
        const char* pauseLabel = encoderQueuePaused_ ? "RESUME QUEUE" : "PAUSE QUEUE";
        int pw = 0, ph = 0;
        textSizeShown(fontSmall_, pauseLabel, 0, &pw, &ph);
        SDL_Rect pauseBtn {addBtn.x + addBtn.w + sGap, ey, pw + uiScaled(20), sTallH};
        drawSettingsStateFill(pauseBtn, encoderQueuePaused_);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, pauseBtn, pauseLabel,
                             settingsStateInk(encoderQueuePaused_));
        settingsBtns_.push_back({pauseBtn, kSettingsActionEncoderPauseToggle,
                                 "pause/resume the encode queue"});
        int cw = 0, ch = 0;
        textSizeShown(fontSmall_, "CANCEL ALL", 0, &cw, &ch);
        SDL_Rect cancelBtn {pauseBtn.x + pauseBtn.w + sGap, ey, cw + uiScaled(20), sTallH};
        drawUIPanel(cancelBtn, pal.mid, pal.deep, pal.light);
        drawCenteredTextSafe(controlRenderer_, fontSmall_, cancelBtn, "CANCEL ALL", ink);
        settingsBtns_.push_back({cancelBtn, kSettingsActionEncoderCancelAll,
                                 "cancel running job and clear the queue"});
      }
      ey += sTallH + sGap;
      {
        // Preset row. Chips size to their labels so a longer preset name never
        // ellipsizes into nonsense the way the queue whimsy line did.
        struct PresetChip { EncoderPreset preset; int action; };
        const PresetChip chips[] = {
          {EncoderPreset::DeliveryH264,     kSettingsActionEncoderPresetDelivery},
          {EncoderPreset::Proxy,            kSettingsActionEncoderPresetProxy},
          {EncoderPreset::MatchSource,      kSettingsActionEncoderPresetMatch},
          {EncoderPreset::DatamoshFriendly, kSettingsActionEncoderPresetDatamosh},
        };
        int px = ex;
        // Measure the label instead of guessing a width - uiScaled(56) clipped
        // it to "PRES..." at this font. Same trap as the >LIVE chip.
        int labelW = 0, labelH = 0;
        textSizeShown(fontSmall_, "PRESET", 0, &labelW, &labelH);
        drawTextSafe(controlRenderer_, fontSmall_,
                     SDL_Rect{px, ey + (sChipH - sLineH) / 2, labelW + uiScaled(10), sLineH},
                     "PRESET", soft);
        px += labelW + uiScaled(14);
        for (const PresetChip& chip : chips) {
          const char* label = encoderPresetLabel(chip.preset);
          int tw = 0, th = 0;
          textSizeShown(fontSmall_, label, 0, &tw, &th);
          SDL_Rect chipRect {px, ey, tw + uiScaled(18), sChipH};
          bool on = encoderPreset_ == chip.preset;
          drawSettingsStateFill(chipRect, on);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, chipRect, label,
                               settingsStateInk(on));
          settingsBtns_.push_back({chipRect, chip.action, "encode preset"});
          px += chipRect.w + sGap;
        }
        // Datamosh flavour. Both recipes mosh; they differ in how the smear
        // looks, so this is a look switch rather than another preset.
        {
          std::string lookLabel = std::string("MOSH: ") + moshLookLabel();
          int lw = 0, lh = 0;
          textSizeShown(fontSmall_, lookLabel.c_str(), 0, &lw, &lh);
          SDL_Rect lookRect {px, ey, lw + uiScaled(18), sChipH};
          bool moshActive = encoderPreset_ == EncoderPreset::DatamoshFriendly;
          drawSettingsStateFill(lookRect, moshActive);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, lookRect, lookLabel,
                               settingsStateInk(moshActive));
          settingsBtns_.push_back({lookRect, kSettingsActionEncoderMoshLook,
                                   "smooth (H.264) or chunky (MPEG-4 Part 2)"});
        }
        ey += sChipH + sGap;
      }
      {
        // The format matrix. Every catalog row gets a chip; rows whose encoder
        // this ffmpeg does not have are drawn dim and are not clickable, so an
        // unavailable format is visibly unavailable rather than a job that
        // fails later with nothing useful to say.
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{ex, ey, ew, sLineH},
                     "FORMAT", soft);
        ey += sLineH + sGap / 2;
        // Until ffmpeg has listed its encoders every row reads n/a; say that
        // it is still being asked, or why it has no answer, so n/a is not
        // read as "this machine cannot".
        if (const std::string problem = encoderListProblem(); !problem.empty()) {
          drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{ex, ey, ew, sLineH}, problem, soft);
          ey += sLineH + sGap / 2;
        }
        int fx = ex;
        for (const EncoderFormat& fmt : encoderFormatCatalog()) {
          const bool haveFmt = encoderFormatAvailable(fmt);
          // Mark unavailability in the TEXT, not only by dimming: across 30
          // colorways a colour-only signal is not reliably readable, and this
          // has to survive an OLED theme as well as a bright moulded one.
          const std::string chipLabel =
            haveFmt ? std::string(fmt.label) : std::string(fmt.label) + "  n/a";
          int tw = 0, th = 0;
          textSizeShown(fontSmall_, chipLabel.c_str(), 0, &tw, &th);
          int chipW = tw + uiScaled(16);
          if (fx + chipW > ex + ew) {          // wrap
            fx = ex;
            ey += sChipH + sGap / 2;
          }
          SDL_Rect r {fx, ey, chipW, sChipH};
          const bool on = encoderFormatId_ == fmt.id;
          drawSettingsStateFill(r, on);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, r, chipLabel,
                               on ? settingsStateInk(true)
                                  : (haveFmt ? settingsStateInk(false) : soft));
          if (haveFmt) {
            settingsBtns_.push_back({r,
              kSettingsActionEncoderFormatBase + static_cast<int>(&fmt - encoderFormatCatalog().data()),
              fmt.note});
          }
          fx += chipW + sGap / 2;
        }
        ey += sChipH + sGap;
      }
      {
        // OUTPUT: the knobs that used to be hardcoded. Each chip shows its
        // CURRENT value, so "AUTO" states plainly that the format default is in
        // force rather than leaving the operator to guess.
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{ex, ey, ew, sLineH},
                     "OUTPUT", soft);
        ey += sLineH + sGap / 2;
        int ox = ex;
        auto chip = [&](const std::string& label, int action, const char* tip,
                        bool active) {
          int tw = 0, th = 0;
          textSizeShown(fontSmall_, label.c_str(), 0, &tw, &th);
          int cw = tw + uiScaled(16);
          if (ox + cw > ex + ew) { ox = ex; ey += sChipH + sGap / 2; }
          SDL_Rect r {ox, ey, cw, sChipH};
          drawSettingsStateFill(r, active);
          drawCenteredTextSafe(controlRenderer_, fontSmall_, r, label,
                               settingsStateInk(active));
          settingsBtns_.push_back({r, action, tip});
          ox += cw + sGap / 2;
        };

        const EncoderOverrides& ov = encoderOverrides_;
        const bool rateOn = ov.rate != EncoderOverrides::Rate::Auto;
        chip(std::string("RATE: ") + encoderRateModeLabel(), kSettingsActionEncoderRateMode,
             "Auto uses the format's own default. Quality is constant-quality "
             "mapped onto whatever knob the codec has. Bitrate is constant -b:v.",
             rateOn);
        if (ov.rate == EncoderOverrides::Rate::Quality) {
          chip("Q -", kSettingsActionEncoderQualityDec, "Lower quality, smaller file", false);
          chip(std::to_string(ov.quality0to100), kSettingsActionEncoderQualityInc,
               "Quality 0-100. Mapped per codec; profile-only formats ignore it.", true);
          chip("Q +", kSettingsActionEncoderQualityInc, "Higher quality, bigger file", false);
        } else if (ov.rate == EncoderOverrides::Rate::Bitrate) {
          chip("BR -", kSettingsActionEncoderQualityDec, "Lower bitrate", false);
          chip(std::to_string(ov.videoBitrateKbps) + "k", kSettingsActionEncoderQualityInc,
               "Target video bitrate", true);
          chip("BR +", kSettingsActionEncoderQualityInc, "Higher bitrate", false);
        }
        chip(std::string("FPS: ") + encoderFpsLabel(), kSettingsActionEncoderFpsCycle,
             "Output frame rate. SOURCE keeps whatever the file has.", ov.fps > 0.0);
        chip(std::string("SIZE: ") + encoderSizeLabel(), kSettingsActionEncoderSizeCycle,
             "Output raster. SOURCE keeps the original. Merges with any filter "
             "the format already applies.", ov.width > 0);
        chip(std::string("AUDIO: ") + encoderAudioRateLabel(), kSettingsActionEncoderAudioRate,
             "Audio bitrate for the compressed audio codecs.", ov.audioBitrateKbps > 0);
        ey += sChipH + sGap / 2;
        ox = ex;
        chip("DEST...", kSettingsActionEncoderOutDirPick,
             "Choose where converted files are written.", !ov.outputDir.empty());
        if (!ov.outputDir.empty()) {
          chip("DEST: default", kSettingsActionEncoderOutDirClear,
               "Go back to _converted/ beside the show.", false);
        }
        ey += sChipH + sGap;
      }
      if (!conversionJobs_.empty()) {
        SDL_Rect busy {ex, ey, ew, std::max(uiScaled(164), sRowH * 4 + sLineH + sPad * 3)};
        drawEncoderBusyPanel(busy, animationNow_);
        ey += busy.h + sGap;
      }
      // Describe what is ACTUALLY selected. This line used to be hardcoded to
      // "H.264 MP4 -> _converted/ next to show", which stopped being true once
      // the format became selectable and the destination overridable.
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{ex, ey, ew, sLineH},
                   ellipsizeToPixelWidth(fontSmall_,
                     "Target: " + std::string(selectedEncoderFormat().label) +
                     "  ->  " + convertedMediaDir().string() +
                     "   |   active jobs: " +
                     std::to_string(static_cast<int>(conversionJobs_.size())), ew), soft);
      ey += sLineH + sGap;
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{ex, ey, ew, sLineH},
                   flagged.empty() ? "No cues need conversion." :
                     (std::to_string(static_cast<int>(flagged.size())) + " cue(s) flagged:"), ink);
      ey += sLineH + sGap;
      const int rowH = sRowH;
      int maxRows = std::max(0, (encRect.y + encRect.h - sPad - ey) / rowH);
      int shown = 0;
      for (const auto& f : flagged) {
        if (shown >= maxRows) break;
        std::string line = "D" + std::to_string(f.deck + 1) + " Q" + std::to_string(f.cue + 1)
                         + "  " + f.label + "   (" + f.reason + ")"
                         + f.queueState;
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{ex, ey, ew, sLineH},
                     ellipsizeToPixelWidth(fontSmall_, line, ew), f.queueState.empty() ? ink : soft);
        ey += rowH;
        ++shown;
      }
      if (static_cast<int>(flagged.size()) > shown) {
        drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect{ex, ey, ew, sLineH},
                     "  +" + std::to_string(static_cast<int>(flagged.size()) - shown) + " more", soft);
      }
    }

    // ── Is anything hidden behind anything else? ────────────────────────────
    //
    // Every control on this page registers a hit rect. Two rects that overlap
    // mean one control is sitting on top of another: the top one takes the
    // click and the bottom one is unreachable, which is invisible in a
    // screenshot if the paint order happens to be kind and is a dead control
    // either way.
    //
    // This is the machine-checkable form of "some things are hidden behind
    // other things". Reported, not fixed automatically -- the right answer is
    // always a layout change, and a silent nudge would just move the problem.
    if (auditSettingsLayout_) {
      const auto area = [](const SDL_Rect& r) { return r.w * r.h; };
      // A control that leaves its own card is drawn over whatever is below it.
      for (const auto& btn : settingsBtns_) {
        const int btnCx = btn.rect.x + btn.rect.w / 2;
        const int btnCy = btn.rect.y + btn.rect.h / 2;
        for (const auto& card : settingsCards_) {
          const SDL_Rect& c = card.rect;
          const bool centreInside =
            btnCx >= c.x && btnCx < c.x + c.w && btnCy >= c.y && btnCy < c.y + c.h;
          if (!centreInside) continue;
          const bool fullyInside =
            btn.rect.x >= c.x && btn.rect.y >= c.y &&
            btn.rect.x + btn.rect.w <= c.x + c.w &&
            btn.rect.y + btn.rect.h <= c.y + c.h;
          if (!fullyInside) {
            std::cerr << "settings-overflow tab=" << settingsTab_
                      << " \"" << btn.label << "\" escapes card \"" << card.title
                      << "\" (top " << (c.y - btn.rect.y)
                      << "px, bottom " << (btn.rect.y + btn.rect.h - (c.y + c.h))
                      << "px; positive means it escapes that side)\n";
          }
          break;
        }
      }
      int reported = 0;
      for (std::size_t i = 0; i < settingsBtns_.size(); ++i) {
        for (std::size_t j = i + 1; j < settingsBtns_.size(); ++j) {
          const SDL_Rect& a = settingsBtns_[i].rect;
          const SDL_Rect& b = settingsBtns_[j].rect;
          SDL_Rect hit {};
          if (!SDL_GetRectIntersection(&a, &b, &hit)) continue;
          // A shared edge is not an overlap. Anything that actually covers
          // pixels of another control is.
          if (hit.w <= 1 || hit.h <= 1) continue;
          ++reported;
          std::cerr << "settings-overlap tab=" << settingsTab_
                    << " \"" << settingsBtns_[i].label << "\" (" << a.x << "," << a.y
                    << " " << a.w << "x" << a.h << ")"
                    << " over \"" << settingsBtns_[j].label << "\" (" << b.x << "," << b.y
                    << " " << b.w << "x" << b.h << ")"
                    << " by " << hit.w << "x" << hit.h
                    << (area(hit) >= std::min(area(a), area(b)) ? "  FULLY COVERED" : "")
                    << "\n";
        }
      }
      std::cerr << "settings-overlap tab=" << settingsTab_
                << " controls=" << settingsBtns_.size()
                << " overlaps=" << reported << "\n";
      auditSettingsLayout_ = false;   // one report per request, not per frame
      settingsCards_.clear();
    }
  }

  // SYNC's rows in Settings > Control (leading, following, the backup).
  // Their own function: one more branch in the click chain is past MSVC's
  // nesting limit (C1061).
  // Settings > Video Outputs > Phones: every phone following this desk, one
  // row each -- its number and name, how it is doing, what it PLAYS (click
  // to step Focus, Playlist 1..n, Dark) and IDENTIFY. Returns the y below.
  int renderSettingsPhones(int x, int y, int w, int rowH, int rowGap) {
    const int pad = uiScaled(8);
    const int gap = uiScaled(4);
    std::vector<SyncFollower*> phones;
    for (auto& f : syncFollowers_) {
      if (followerIsPhone(f) && static_cast<int>(phones.size()) < kMaxPhoneRows) phones.push_back(&f);
    }
    std::sort(phones.begin(), phones.end(), [](const SyncFollower* a, const SyncFollower* b) { return a->number < b->number; });
    std::vector<std::string> absent;
    for (const auto& p : project_.phonePlays) {
      bool here = false;
      for (const SyncFollower* f : phones) here = here || f->name == p.first;
      if (!here) absent.push_back(p.first + " (" + phonePlaysLabel(p.second) + ")");
    }
    const int lineH = std::max(uiScaled(16), textLineHeight(fontSmall_));
    // The lead line, a row per phone (or the "no phone" line), the absent ones.
    const int bodyH = (rowH + rowGap) +
                      (phones.empty() ? lineH + rowGap : static_cast<int>(phones.size()) * (rowH + rowGap)) +
                      (absent.empty() ? 0 : lineH + rowGap);
    SDL_Rect frame {x, y, w, settingsHeaderHeight(fontSmall_) + uiScaled(6) + bodyH + pad};
    Primitives::drawFramedPanel(controlRenderer_, frame, pal.shellInner, pal.deep, pal.light);
    const SDL_Rect hdr = drawSettingsPlate(frame, "PHONES", fontSmall_);
    int cy = hdr.y + hdr.h + uiScaled(6);
    const int left = x + pad, width = w - pad * 2;
    auto button = [&](const SDL_Rect& r, const std::string& label, int action, bool on) {
      drawSettingsStateFill(r, on);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, r, label, settingsStateInk(on));
      settingsBtns_.push_back({r, action, label});
    };
    // Whether phones can follow at all.
    {
      SDL_Rect line {left, cy, width, rowH};
      if (!project_.syncLead) {
        const int bw = measuredTextWidth(fontSmall_, "LEAD ON") + uiScaled(24);
        button({left + width - bw, cy, bw, rowH}, "LEAD ON", kSettingsActionPhoneLeadOn, false);
        line.w -= bw + gap;
        drawTextSafe(controlRenderer_, fontSmall_, line, "This desk is not leading, so no phone can follow it", pal.inkSoft);
      } else {
        drawTextSafe(controlRenderer_, fontSmall_, line,
                     "On the phone: MENU > SYNC, then type this desk's address", pal.inkSoft);
      }
      cy += rowH + rowGap;
    }
    settingsPhoneRows_.clear();
    if (phones.empty()) {
      drawTextSafe(controlRenderer_, fontSmall_, {left, cy, width, lineH}, "No phone is following this desk", pal.inkSoft);
      cy += lineH + rowGap;
    }
    const int identifyW = measuredTextWidth(fontSmall_, "IDENTIFY") + uiScaled(24);
    const int playsW = std::max(measuredTextWidth(fontSmall_, "PLAYS: Playlist 88 (gone)") + uiScaled(24), width / 4);
    for (std::size_t i = 0; i < phones.size(); ++i) {
      SyncFollower& f = *phones[i];
      settingsPhoneRows_.push_back(f.name);
      const int plays = phonePlaysFor(f.name);
      SDL_Rect idBtn {left + width - identifyW, cy, identifyW, rowH};
      SDL_Rect playsBtn {idBtn.x - gap - playsW, cy, playsW, rowH};
      button(playsBtn, deckboy::core::i18n::format("PLAYS: {1}", {phonePlaysLabel(plays)}),
             kSettingsActionPhonePlaysBase + static_cast<int>(i), plays != 0);
      button(idBtn, "IDENTIFY", kSettingsActionPhoneIdentifyBase + static_cast<int>(i), false);
      const int nameW = std::min(width / 3, measuredTextWidth(fontSmall_, std::to_string(f.number) + "  " + f.name) + uiScaled(16));
      drawTextSafe(controlRenderer_, fontSmall_, {left, cy, nameW, rowH}, std::to_string(f.number) + "  " + f.name, pal.light);
      bool warn = false;
      const std::string state = phoneStateText(f, warn);
      drawTextSafe(controlRenderer_, fontSmall_, {left + nameW, cy, playsBtn.x - gap - left - nameW, rowH}, state,
                   warn ? pal.deleteBezel : pal.inkSoft);
      cy += rowH + rowGap;
    }
    if (!absent.empty()) {
      std::string list;
      for (const auto& a : absent) list += (list.empty() ? "" : ", ") + a;
      drawTextSafe(controlRenderer_, fontSmall_, {left, cy, width, lineH},
                   deckboy::core::i18n::format("Not here now: {1}", {list}), pal.inkSoft);
      cy += lineH + rowGap;
    }
    return frame.y + std::max(frame.h, cy - frame.y + pad) + uiScaled(14);
  }

  void handlePhoneSettingsAction(int action) {
    if (action == kSettingsActionPhoneLeadOn) {
      project_.syncLead = true;
      markProjectDirty();
      triggerToast("This desk leads: phones can follow it");
      return;
    }
    const bool identify = action >= kSettingsActionPhoneIdentifyBase;
    const int row = action - (identify ? kSettingsActionPhoneIdentifyBase : kSettingsActionPhonePlaysBase);
    if (row < 0 || row >= static_cast<int>(settingsPhoneRows_.size())) return;
    SyncFollower* phone = findPhone(settingsPhoneRows_[static_cast<std::size_t>(row)]);
    if (!phone) return;
    if (identify) {
      identifyPhone(*phone);
      return;
    }
    const int plays = nextPhonePlays(phonePlaysFor(phone->name));
    setPhonePlays(phone->name, plays);
    triggerToast(deckboy::core::i18n::format("{1} plays {2}", {phone->name, phonePlaysLabel(plays)}));
  }

  void handleSyncSettingsAction(int action) {
    if (action == kSettingsActionSyncFollowHost) {
      settingsOpen_ = false;
      openInlineTextEditor("settings.sync_follow_host", "Follow a desk",
                           "The leading desk's IP address, like 192.168.1.20 (or 192.168.1.20:5510). Empty = do not follow",
                           project_.syncFollowHost,
                           [this](const std::string& value) {
                             project_.syncFollowHost = trim(value);
                             markProjectDirty();
                             startDeskFollow();
                             triggerToast(project_.syncFollowHost.empty()
                                            ? std::string("Not following another desk")
                                            : deckboy::core::i18n::format("Following {1} as a {2}",
                                                {project_.syncFollowHost, deckboy::core::i18n::translate(project_.syncFollowRole)}));
                           });
    } else if (action == kSettingsActionSyncFollowRole) {
      project_.syncFollowRole = project_.syncFollowRole == "fleet" ? "backup" : "fleet";
      markProjectDirty();
      if (!project_.syncFollowHost.empty()) startDeskFollow();
    } else if (action == kSettingsActionSyncTakeoverMs) {
      static const int steps[] = {500, 1000, 2000, 4000};
      int next = steps[0];
      for (int i = 0; i < 4; ++i) {
        if (steps[i] == project_.syncTakeoverMs) { next = steps[(i + 1) % 4]; break; }
      }
      project_.syncTakeoverMs = next;
      markProjectDirty();
    } else if (action == kSettingsActionSyncBackupAtem) {
      settingsOpen_ = false;
      openInlineTextEditor("settings.sync_backup_atem", "Backup cuts the ATEM to",
                           "The switcher input this desk is on. At a takeover the backup cuts the programme to it. 0 = no cut",
                           std::to_string(project_.syncBackupAtemInput),
                           [this](const std::string& value) {
                             project_.syncBackupAtemInput = std::clamp(std::atoi(trim(value).c_str()), 0, 9999);
                             markProjectDirty();
                           });
    } else if (action == kSettingsActionSyncBackupDrill) {
      if (backupLive_) backupRearm();
      else backupTakeOver("drill", true);
    } else if (action == kSettingsActionSyncLeadToggle) {
      if (project_.syncLead) endSyncLead("the leading desk stopped leading");
      project_.syncLead = !project_.syncLead;
      if (!project_.syncLead) syncFollowers_.clear();
      triggerToast(project_.syncLead ? "Leading: other machines may follow this desk" : "No longer leading");
      markProjectDirty();
    }
  }

  // NO SCREEN's own Resolution (237) and Refresh rate (241): the rows
  // offer the output's own raster and rate instead of the show-wide ones.
  // Its own function: the click chain is at MSVC's nesting limit (C1061).
  bool handleNoScreenSettingsClick(const SettingsButton& sb) {
    if ((sb.action != 237 && sb.action != 241) || !focusedOutput().noScreen) return false;
    if (sb.action == 237) {
        // NO SCREEN: its own raster, the standard ones first.
        const OutputTarget& o = focusedOutput();
        openDropdown("settings.noscreen_raster", sb.rect,
                     {{"1280x720", "1280x720 (720p)"}, {"1920x1080", "1920x1080 (1080p)"},
                      {"3840x2160", "3840x2160 (2160p UHD)"}, {"custom", "Custom..."}},
                     std::to_string(o.noScreenWidth) + "x" + std::to_string(o.noScreenHeight),
                     [this](const std::string& value) {
                       if (value == "custom") {
                         const OutputTarget& f = focusedOutput();
                         openInlineTextEditor("settings.noscreen_raster_custom", "Output Raster",
                                              "WIDTHxHEIGHT (e.g. 2560x1080)",
                                              std::to_string(f.noScreenWidth) + "x" + std::to_string(f.noScreenHeight),
                                              [this](const std::string& raw) {
                                                const std::string t = toUpper(trim(raw));
                                                const auto x = t.find('X');
                                                try {
                                                  if (x != std::string::npos && x > 0 && x + 1 < t.size()) {
                                                    setFocusedNoScreenFormat(std::stoi(t.substr(0, x)), std::stoi(t.substr(x + 1)), -1.0);
                                                    return;
                                                  }
                                                } catch (...) {
                                                }
                                                triggerToast("raster: invalid");
                                              });
                         return;
                       }
                       const auto x = value.find('x');
                       setFocusedNoScreenFormat(std::stoi(value.substr(0, x)), std::stoi(value.substr(x + 1)), -1.0);
                     });
      return true;
    }
    if (sb.action == 241) {
        // NO SCREEN: its own rate, the broadcast ones.
        const double own = focusedOutput().noScreenRateHz;
        openDropdown("settings.noscreen_rate", sb.rect,
                     {{"0", "auto (the show's, or 60)"}, {"23.976", "23.98"}, {"24", "24"}, {"25", "25"},
                      {"29.97", "29.97"}, {"30", "30"}, {"50", "50"}, {"59.94", "59.94"}, {"60", "60"}},
                     own > 1.0 ? formatRefreshRateLabel(own) : std::string("0"),
                     [this](const std::string& value) {
                       try {
                         setFocusedNoScreenFormat(0, 0, std::stod(value));
                       } catch (...) {
                       }
                     });
      return true;
    }
    return false;
  }

  void handleSettingsClick(int mx, int my) {
    // Check close button
    if (pointInRect(mx, my, settingsCloseBtn_)) {
      settingsOpen_ = false;
      uiWatchdogPopupEvent("settings_modal", false);
      return;
    }
    if (!settingsOpen_) return;
    if (settingsTab_ == 4 && nook_.open && handleNookClick(mx, my)) return;

    for (const auto& sb : settingsBtns_) {
      if (!pointInRect(mx, my, sb.rect)) continue;
      if (handleFixtureSettingsClick(sb.action)) continue;
      if (handleMidiMapSettingsClick(sb)) continue;
      if (handleNoScreenSettingsClick(sb)) continue;
      if (sb.action == kSettingsActionEncoderConvertAll) { convertAllFlaggedCues(); continue; }
      if (sb.action == kSettingsActionEncoderPresetDelivery) { setEncoderPreset(EncoderPreset::DeliveryH264); continue; }
      if (sb.action == kSettingsActionEncoderPresetProxy)    { setEncoderPreset(EncoderPreset::Proxy); continue; }
      if (sb.action == kSettingsActionEncoderPresetMatch)    { setEncoderPreset(EncoderPreset::MatchSource); continue; }
      if (sb.action == kSettingsActionEncoderPresetDatamosh) { setEncoderPreset(EncoderPreset::DatamoshFriendly); continue; }
      if (sb.action == kSettingsActionEncoderPauseToggle) { toggleEncoderQueuePaused(); continue; }
      if (sb.action == kSettingsActionEncoderCancelAll)   { cancelAllConversions(); continue; }
      if (sb.action == kSettingsActionEncoderMoshLook)    { toggleMoshLook(); continue; }
      if (sb.action == kSettingsActionRecordToggle)   { toggleRecording(); continue; }
      if (sb.action == kSettingsActionRenderFile) { settingsOpen_ = false; uiWatchdogPopupEvent("settings_modal", false); openRenderDialog(); continue; }
      // ── The five that were saved but unreachable ────────────────────────
      if (sb.action == kSettingsActionRecordRemux) {
        project_.recordingRemuxOnStop = !project_.recordingRemuxOnStop;
        triggerToast(project_.recordingRemuxOnStop
                       ? "recordings remux to MP4 when the take stops"
                       : "recordings are left as written");
        markProjectDirty();
        continue;
      }
      if (sb.action == kSettingsActionAsioChannels) {
        // Cycles the counts an interface actually offers rather than stepping
        // one at a time: stereo, quad, then the two common multi-out widths.
        static const int kCounts[] = {2, 4, 8, 16, 32, 64, kMaxAudioOutputs};
        constexpr int kCountN = static_cast<int>(sizeof(kCounts) / sizeof(kCounts[0]));
        int at = 0;
        for (int i = 0; i < kCountN; ++i) {
          if (kCounts[i] == project_.asioChannels) { at = i; break; }
        }
        project_.asioChannels = kCounts[(at + 1) % kCountN];
        triggerToast("ASIO outputs: " + std::to_string(project_.asioChannels)
                     + " (takes effect when the driver is re-armed)");
        markProjectDirty();
        continue;
      }
      if (sb.action == kSettingsActionInputMonitor) {
        settingsOpen_ = false;
        inputMonitorOpen_ = true;
        return;
      }
      if (sb.action == kSettingsActionShowControlId) {
        openInlineTextEditor("settings.msc_id", "MSC device id",
                             "0-127; 127 is all-call",
                             std::to_string(project_.showControlDeviceId),
                             [this](const std::string& v) {
                               try {
                                 project_.showControlDeviceId =
                                   std::clamp(std::stoi(trim(v)), 0, 127);
                                 markProjectDirty();
                               } catch (...) { triggerToast("MSC id: invalid"); }
                             });
        continue;
      }
      if (sb.action == kSettingsActionPtpDomain) {
        openInlineTextEditor("settings.ptp_domain", "PTP domain",
                             "0-127; the domain the facility's clock runs on",
                             std::to_string(project_.ptpDomain),
                             [this](const std::string& v) {
                               try {
                                 project_.ptpDomain =
                                   std::clamp(std::stoi(trim(v)), 0, 127);
                                 markProjectDirty();
                               } catch (...) { triggerToast("PTP domain: invalid"); }
                             });
        continue;
      }
      if (sb.action == kSettingsActionSt2110Interface) {
        openInlineTextEditor("settings.st2110_nic", "ST 2110 network interface",
                             "NIC address or name; empty = the default route",
                             focusedOutput().st2110Interface,
                             [this](const std::string& v) {
                               project_.outputs[project_.focusedOutputIndex]
                                 .st2110Interface = trim(v);
                               markProjectDirty();
                             });
        continue;
      }
      if (sb.action == kSettingsActionRecordDirPick)  { pickRecordingDir(); continue; }
      if (sb.action == kSettingsActionWatchFolderPick) { pickWatchFolder(); continue; }
      if (sb.action == kSettingsActionWatchFolderClear) {
        Deck& deck = focusedDeckMutable();
        if (deck.watchFolder.empty()) {
          triggerToast(deck.name + " was not watching a folder");
        } else {
          deck.watchFolder.clear();
          markProjectDirty();
          triggerToast(deck.name + ": no longer watching a folder");
        }
        continue;
      }
      if (sb.action == kSettingsActionRecordDirClear) {
        project_.recordingDir.clear();
        markProjectDirty();
        triggerToast("record folder: recordings/ beside the show");
        continue;
      }
      if (sb.action == kSettingsActionEncoderRateMode)    { cycleEncoderRateMode(); continue; }
      if (sb.action == kSettingsActionEncoderQualityDec)  { nudgeEncoderRate(-1); continue; }
      if (sb.action == kSettingsActionEncoderQualityInc)  { nudgeEncoderRate(+1); continue; }
      if (sb.action == kSettingsActionEncoderFpsCycle)    { cycleEncoderFps(); continue; }
      if (sb.action == kSettingsActionEncoderSizeCycle)   { cycleEncoderSize(); continue; }
      if (sb.action == kSettingsActionEncoderAudioRate)   { cycleEncoderAudioRate(); continue; }
      if (sb.action == kSettingsActionEncoderOutDirPick)  { pickEncoderOutputDir(); continue; }
      if (sb.action == kSettingsActionEncoderOutDirClear) {
        encoderOverrides_.outputDir.clear();
        triggerToast("encoder destination: _converted beside the show");
        continue;
      }
      if (sb.action >= kSettingsActionEncoderFormatBase &&
          sb.action < kSettingsActionEncoderFormatBase +
                        static_cast<int>(encoderFormatCatalog().size())) {
        setEncoderFormat(
          encoderFormatCatalog()[sb.action - kSettingsActionEncoderFormatBase].id);
        continue;
      }
      if (sb.action >= kSettingsActionEncoderUpRowBase &&
          sb.action < kSettingsActionEncoderUpRowBase + 4) {
        moveConversionJob(static_cast<std::size_t>(sb.action - kSettingsActionEncoderUpRowBase), -1);
        continue;
      }
      if (sb.action >= kSettingsActionEncoderHoldRowBase &&
          sb.action < kSettingsActionEncoderHoldRowBase + 4) {
        toggleConversionHold(static_cast<std::size_t>(sb.action - kSettingsActionEncoderHoldRowBase));
        continue;
      }
      if (sb.action >= kSettingsActionEncoderCancelRowBase &&
          sb.action < kSettingsActionEncoderCancelRowBase + 4) {
        cancelConversionAt(static_cast<std::size_t>(sb.action - kSettingsActionEncoderCancelRowBase));
        continue;
      }
      if (sb.action == kSettingsActionEncoderAddFile) {
        importWithPicker();  // native async dialog, same as the IMPORT button
        continue;
      }
      if (sb.action >= 100 && sb.action <= 106) {
        // Tab switch
        settingsTab_ = sb.action - 100;
        settingsVideoSubTab_ = 0;
        settingsVideoScroll_ = 0;
        settingsVideoScrollMax_ = 0;
        settingsSystemScroll_ = 0;
        settingsSystemScrollMax_ = 0;
        settingsNetworkScroll_ = 0;
        settingsNetworkScrollMax_ = 0;
        settingsAudioScroll_ = 0;
        settingsAudioScrollMax_ = 0;
      } else if (sb.action == 200) {
        openDropdown(
          "settings.audio_device",
          sb.rect,
          audioOutputDeviceDropdownChoices(),
          focusedDeck().audioOutputDeviceName,
          [this](const std::string& value) {
            setAudioOutputDevice(value);
          });
        return;
      } else if (sb.action == kSettingsActionMonitorDevice) {
        // "(none)" first, so turning the monitor off is a choice in the list
        // rather than something you have to know to type.
        std::vector<std::pair<std::string, std::string>> choices;
        choices.emplace_back("", "(no monitor)");
        for (const auto& option : audioOutputDeviceDropdownChoices()) {
          if (!option.first.empty()) {
            choices.push_back(option);
          }
        }
        openDropdown("settings.monitor_device", sb.rect, choices,
                     project_.monitorDeviceName,
                     [this](const std::string& value) {
                       project_.monitorDeviceName = value;
                       markProjectDirty();
                       // The only part of the monitor that touches hardware,
                       // so the only part that reopens anything.
                       for (int d = 0;
                            d < static_cast<int>(project_.decks.size()); ++d) {
                         reopenDeckAudioOutput(
                           d, project_.decks[d].audioOutputDeviceName);
                       }
                       applyAudioMonitorSelection();
                       triggerToast(value.empty()
                                      ? std::string("monitor off")
                                      : ("monitoring on " + value));
                     });
        return;
      } else if (sb.action == kSettingsActionMonitorDeck) {
        std::vector<std::pair<std::string, std::string>> choices;
        choices.emplace_back("-1", "follow the focused playlist");
        for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
          choices.emplace_back(std::to_string(d), deckLabel(d));
        }
        openDropdown("settings.monitor_deck", sb.rect, choices,
                     std::to_string(project_.monitorDeckIndex),
                     [this](const std::string& value) {
                       project_.monitorDeckIndex = std::atoi(value.c_str());
                       applyAudioMonitorSelection();
                       markProjectDirty();
                       triggerToast(project_.monitorDeckIndex < 0
                         ? std::string("monitor follows the focused playlist")
                         : ("monitoring " + deckLabel(monitoredDeckIndex())));
                     });
        return;
      } else if (sb.action == 201) {
        project_.uiSoundsEnabled = !project_.uiSoundsEnabled;
        markProjectDirty();
      } else if (sb.action == kSettingsActionLessonVoice) {
        setLessonVoice(nextLessonVoice());
      } else if (sb.action == kSettingsActionHoverTipsToggle) {
        project_.hoverTipsEnabled = !project_.hoverTipsEnabled;
        triggerToast(project_.hoverTipsEnabled ? "hover tips on" : "hover tips off");
        markProjectDirty();
      } else if (sb.action == kSettingsActionMiamiCursorToggle) {
        project_.miamiCursorEnabled = !project_.miamiCursorEnabled;
        refreshMiamiCursor();
        triggerToast(project_.miamiCursorEnabled ? "miami cursor on"
                                                 : "system cursor");
        markProjectDirty();
      } else if (sb.action == 203) {
        toggleJumpMode();
      } else if (sb.action == 204) {
        setJumpTransitionEnabled(!project_.jumpTransitionEnabled);
      } else if (sb.action == 205) {
        cyclePanicProfile(-1);
      } else if (sb.action == 206) {
        cyclePanicProfile(1);
      } else if (sb.action == 207) {
        triggerPanicProfile();
      } else if (sb.action == 208) {
        adjustPanicFadeSeconds(-0.1);
      } else if (sb.action == 209) {
        adjustPanicFadeSeconds(0.1);
      } else if (sb.action == 212) {
        setPanicAutoRestoreEnabled(!project_.panicAutoRestore);
      } else if (sb.action == 213) {
        setTimecodeJamSyncEnabled(!focusedDeck().timecodeJamSyncEnabled);
      } else if (sb.action == 214) {
        setTimecodeFreewheelSeconds(focusedDeck().timecodeFreewheelSeconds - 0.1);
      } else if (sb.action == 215) {
        setTimecodeFreewheelSeconds(focusedDeck().timecodeFreewheelSeconds + 0.1);
      } else if (sb.action == 221) {
        settingsOpen_ = false;
        openInlineCueRenumberEditor(true);
      } else if (sb.action == kSettingsActionPlaylistPrefsEdit) {
        editFocusedDeckPlaylistPreferences();
      } else if (sb.action == kSettingsActionPlaylistDefaultLoopToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultLoop = !deck.playlistDefaultLoop;
        triggerToast(std::string("new cues loop: ") + (deck.playlistDefaultLoop ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultFadeInToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultFadeInEnabled = !deck.playlistDefaultFadeInEnabled;
        triggerToast(std::string("new cues fade in: ") + (deck.playlistDefaultFadeInEnabled ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultFadeOutToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultFadeOutEnabled = !deck.playlistDefaultFadeOutEnabled;
        triggerToast(std::string("new cues fade out: ") + (deck.playlistDefaultFadeOutEnabled ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultAudioToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultAudioEnabled = !deck.playlistDefaultAudioEnabled;
        triggerToast(std::string("new cues audio: ") + (deck.playlistDefaultAudioEnabled ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultPauseBeginToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultPauseAtBeginning = !deck.playlistDefaultPauseAtBeginning;
        triggerToast(std::string("new cues pause begin: ") + (deck.playlistDefaultPauseAtBeginning ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultPauseEndToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultPauseAtEnd = !deck.playlistDefaultPauseAtEnd;
        triggerToast(std::string("new cues pause end: ") + (deck.playlistDefaultPauseAtEnd ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionPlaylistDefaultNextTransitionToggle) {
        Deck& deck = focusedDeckMutable();
        deck.playlistDefaultTransitionToNext = !deck.playlistDefaultTransitionToNext;
        triggerToast(std::string("new cues next transition: ") + (deck.playlistDefaultTransitionToNext ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionAudioDelayDec ||
                 sb.action == kSettingsActionAudioDelayInc) {
        int step = sb.action == kSettingsActionAudioDelayInc ? 10 : -10;
        project_.audioDelayMs = std::clamp(project_.audioDelayMs + step, 0, 1000);
        // Applied live next tick (engines sync the atomic alongside master gain).
        triggerToast("A/V delay: " + std::to_string(project_.audioDelayMs) + " ms");
        markProjectDirty();
      } else if (sb.action == kSettingsActionAudioChannelsCycle) {
        // Cycle deck device channels: 2 → 4 → 6 → 8 → 2, reopening the
        // device so the new stream spec applies immediately.
        Deck& deck = focusedDeckMutable();
        // PAST EIGHT NOW. Dante Virtual Soundcard and most ASIO interfaces
        // offer far more, and the crosspoint matrix can only address channels
        // the device was opened wide enough to have.
        int cur = deck.audioOutputChannels;
        deck.audioOutputChannels = (cur <= 2) ? 4 : (cur <= 4) ? 6 : (cur <= 6) ? 8
                                 : (cur <= 8) ? 16 : (cur <= 16) ? 32
                                 : (cur <= 32) ? 64 : (cur <= 64) ? kMaxAudioOutputs : 2;
        reopenDeckAudioOutput(project_.focusedDeckIndex, deck.audioOutputDeviceName);
        triggerToast("audio outs: " + std::to_string(deck.audioOutputChannels)
                     + " ch (" + std::to_string(deck.audioOutputChannels / 2) + " pairs)");
        markProjectDirty();
      } else if (sb.action == kSettingsActionAudioBufferCycle) {
        // Cycle audio buffer: 256 → 512 → 1024 → 2048 → 256
        int cur = project_.audioBufferSamples;
        int next = (cur <= 256) ? 512 : (cur <= 512) ? 1024 : (cur <= 1024) ? 2048 : 256;
        project_.audioBufferSamples = next;
        triggerToast("audio buffer: " + std::to_string(next) + " smp (restart to apply)");
        markProjectDirty();
      } else if (sb.action == 210) {
        // Toggle MIDI
        midiEnabled_ = !midiEnabled_;
        if (midiEnabled_) startMidiInput(); else stopMidiInput();
      } else if (sb.action == 211) {
        // The inputs connected now, in the order Deckboy would pick them
        // (as --devices lists them); a port that is set but unplugged, so
        // it can be seen and kept; and the text box, for a name not here.
        std::vector<std::pair<std::string, std::string>> choices;
        bool setOneListed = midiDeviceName_().empty();
#if defined(DECKBOY_HAS_MIDI)
        for (const auto& dev : deckboy::platform::midi::MidiInput::listDevices()) {
          choices.emplace_back(dev.name, dev.name);
          if (dev.name == midiDeviceName_()) setOneListed = true;
        }
#endif
        if (!setOneListed) {
          choices.emplace_back(midiDeviceName_(), midiDeviceName_() + "  (not connected)");
        }
        static const std::string kTypeAName = std::string("\x01type");
        choices.emplace_back(kTypeAName, "type a name...");
        openDropdown("settings.midi_port", sb.rect, choices, midiDeviceName_(),
                     [this](const std::string& value) {
                       if (value == kTypeAName) {
                         settingsOpen_ = false;
                         openInlineMidiPortEditor();
                         return;
                       }
                       midiDeviceName_() = value;
                       markProjectDirty();
                       if (midiEnabled_) {
                         stopMidiInput();
                         startMidiInput();
                       }
                     });
        return;
      } else if (sb.action == 220) {
        settingsOpen_ = false;
        openInlineCompanionPortEditor();
      } else if (sb.action == kSettingsActionAllowRemoteToggle) {
        project_.allowRemoteNetwork = !project_.allowRemoteNetwork;
        // Restart all network listeners with new bind address
        stopCompanionControl();
        stopOscQueryServer();
        stopHyperDeckServer();
        if (project_.atemTriggerEnabled) stopAtemBridgeListener();
        if (project_.dmxArtNetEnabled) stopArtNetBridgeListener();
        if (project_.nmcSyncEnabled) stopNmcSyncBridge();
        startCompanionControl();
        if (project_.oscQueryEnabled) startOscQueryServer();
        startHyperDeckServer();
        if (project_.atemTriggerEnabled) startAtemBridgeListener();
        if (project_.dmxArtNetEnabled) startArtNetBridgeListener();
        if (project_.nmcSyncEnabled) startNmcSyncBridge();
        triggerToast(project_.allowRemoteNetwork ? "network: remote connections enabled" : "network: local only");
        markProjectDirty();
      } else if (sb.action == kSettingsActionTrustedControllers) {
        settingsOpen_ = false;
        openInlineTextEditor("settings.trusted_controllers", "Trusted controllers",
                             "IPv4 addresses or a.b.c.d/bits, comma separated; empty = only this computer",
                             project_.trustedControllers,
                             [this](const std::string& value) {
                               if (const std::string bad = invalidTrustEntries(value); !bad.empty()) {
                                 triggerToast("not an address: " + bad, ToastKind::Warning, kToastReadableMs);
                                 return;
                               }
                               project_.trustedControllers = trim(value);
                               markProjectDirty();
                               refreshControlTrust();
                               triggerToast(project_.trustedControllers.empty()
                                              ? "trusted controllers: only this computer"
                                              : "trusted controllers: " + project_.trustedControllers);
                             });
      } else if (sb.action == kSettingsActionCompanionPassphrase) {
        settingsOpen_ = false;
        openInlineTextEditor("settings.companion_passphrase", "Companion passphrase",
                             "8+ characters; other machines send AUTH <passphrase> first. Empty = off",
                             project_.companionPassphrase,
                             [this](const std::string& value) {
                               const std::string cleaned = trim(value);
                               if (!cleaned.empty() && cleaned.size() < 8) {
                                 triggerToast("passphrase: use 8 or more characters",
                                              ToastKind::Warning, kToastReadableMs);
                                 return;
                               }
                               project_.companionPassphrase = cleaned;
                               markProjectDirty();
                               refreshControlTrust();
                               triggerToast(cleaned.empty() ? "companion passphrase: off"
                                                            : "companion passphrase: set");
                             });
      } else if (sb.action >= kSettingsActionSyncLeadToggle && sb.action <= kSettingsActionSyncBackupAtem) {
        handleSyncSettingsAction(sb.action);
      } else if (sb.action == kSettingsActionPhoneLeadOn ||
                 (sb.action >= kSettingsActionPhonePlaysBase && sb.action < kSettingsActionPhonePlaysBase + kMaxPhoneRows) ||
                 (sb.action >= kSettingsActionPhoneIdentifyBase && sb.action < kSettingsActionPhoneIdentifyBase + kMaxPhoneRows)) {
        handlePhoneSettingsAction(sb.action);
      } else if (sb.action == kSettingsActionTrustLastRefused) {
        if (!controlLastRefused_.empty()) trustController(controlLastRefused_);
      } else if (sb.action == kSettingsActionOutputHdrToggle) {
        // OFF -> AUTO -> ON -> OFF.
        const int at = std::clamp(project_.focusedOutputIndex, 0, 31);
        const bool on = (project_.hdrOutputs >> at) & 1u, autoOn = (project_.hdrAutoOutputs >> at) & 1u;
        handleRemoteCommand(std::string("OUTPUT HDR ") + (on ? "OFF" : autoOn ? "ON" : "AUTO"));
      } else if (sb.action == kSettingsActionLearnBasics) {
        beginTutorial();
      } else if (sb.action == kSettingsActionOutputHdrSignal) {
        handleRemoteCommand(std::string("OUTPUT HDR SIGNAL ") +
                            (hdrSignalHlg(project_.focusedOutputIndex) ? "PQ" : "HLG"));
      } else if (sb.action == kSettingsActionOutputHdrWhite) {
        static constexpr int kWhites[] = {100, 150, 203, 250, 300};
        int next = kWhites[0];
        for (int w : kWhites) if (w > project_.hdrSdrWhiteNits) { next = w; break; }
        project_.hdrSdrWhiteNits = next;
        markProjectDirty();
      } else if (sb.action == kSettingsActionLiveCaptionsToggle) {
        setLiveCaptionsEnabled(!project_.liveCaptionsEnabled);
      } else if (sb.action == kSettingsActionLiveCaptionsSource) {
        cycleLiveCaptionsSource();
      } else if (sb.action >= kSettingsActionCaptionModelBase && sb.action < kSettingsActionCaptionModelBase + 4) {
        fetchCaptionModel(deckboy::captioning::kModelChoices[sb.action - kSettingsActionCaptionModelBase].token);
      } else if (sb.action == kSettingsActionLiveCaptionsLanguage) {
        cycleCaptionsModel();
      } else if (sb.action == kSettingsActionLiveCaptionsLines) {
        project_.liveCaptionsLines = project_.liveCaptionsLines % 3 + 1;
        markProjectDirty();
      } else if (sb.action == kSettingsActionLiveCaptionsPosition) {
        project_.liveCaptionsTop = !project_.liveCaptionsTop;
        markProjectDirty();
      } else if (sb.action == kSettingsActionLiveCaptionsSize) {
        static constexpr int kSizes[] = {75, 100, 125, 150};
        int next = kSizes[0];
        for (int size : kSizes) if (size > project_.liveCaptionsSize) { next = size; break; }
        project_.liveCaptionsSize = next;
        markProjectDirty();
      } else if (sb.action == kSettingsActionLiveCaptionsTranscript) {
        project_.liveCaptionsTranscript = !project_.liveCaptionsTranscript;
        markProjectDirty();
        if (project_.liveCaptionsTranscript)
          triggerToast("live captions transcript: " + (deckboy::core::Paths::stateDir() / "captions").string());
      } else if (sb.action >= kSettingsActionLiveCaptionsOutputBase &&
                 sb.action < kSettingsActionLiveCaptionsOutputBase + 8) {
        project_.liveCaptionsOutputs ^= 1u << (sb.action - kSettingsActionLiveCaptionsOutputBase);
        markProjectDirty();
      } else if (sb.action == kSettingsActionOscQueryToggle) {
        setOscQueryEnabled(!project_.oscQueryEnabled);
      } else if (sb.action == kSettingsActionAudioSampleRateDropdown) {
        // Only the rates the desk is built for. 48000 is named as the video
        // standard because that is the reason it is the default, and an
        // operator changing it should know what they are leaving.
        std::vector<std::pair<std::string, std::string>> rates {
          {"44100", "44100 Hz  (CD, music rigs)"},
          {"48000", "48000 Hz  (video standard)"},
          {"88200", "88200 Hz"},
          {"96000", "96000 Hz"},
          {"192000", "192000 Hz"},
        };
        openDropdown("settings.audio_sample_rate", sb.rect, rates,
                     std::to_string(project_.audioSampleRate),
                     [this](const std::string& value) {
                       setAudioSampleRate(std::atoi(value.c_str()));
                     });
        return;
      } else if (sb.action == kSettingsActionVmixToggle) {
        setVmixApiEnabled(!project_.vmixApiEnabled);
      } else if (sb.action == kSettingsActionVmixHttpPortPrompt) {
        settingsOpen_ = false;
        openInlineVmixPortEditor(true);
      } else if (sb.action == kSettingsActionVmixTcpPortPrompt) {
        settingsOpen_ = false;
        openInlineVmixPortEditor(false);
      } else if (sb.action == kSettingsActionWebMonitorToggle) {
        setWebMonitorEnabled(!project_.webMonitorEnabled);
      } else if (sb.action == kSettingsActionWebRemoteToggle) {
        setWebRemoteEnabled(!project_.webRemoteEnabled);
      } else if (sb.action == kSettingsActionWebMonitorLowLatency) {
        setWebMonitorLowLatency(!project_.webMonitorLowLatency);
      } else if (sb.action == kSettingsActionWebMonitorQr) {
        openWebMonitorQr();
      } else if (sb.action == kSettingsActionSpaceTakes) {
        project_.spaceTakes = !project_.spaceTakes;
        triggerToast(project_.spaceTakes ? "Space takes (Shift+Space plays and pauses)" : "Space plays and pauses");
        markProjectDirty();
      } else if (sb.action == kSettingsActionTakeSelectsNext) {
        project_.takeSelectsNext = !project_.takeSelectsNext;
        triggerToast(project_.takeSelectsNext ? "TAKE selects the next cue" : "TAKE leaves the selection where it is");
        markProjectDirty();
      } else if (sb.action == kSettingsActionGoGuardCycle) {
        static constexpr int kSteps[] = {0, 250, 500, 1000};
        int next = 0;
        for (int i = 0; i < 4; ++i) {
          if (project_.goGuardMs == kSteps[i]) next = kSteps[(i + 1) % 4];
        }
        project_.goGuardMs = next;
        triggerToast(next == 0 ? "double-GO guard off" : "double-GO guard: " + std::to_string(next) + " ms");
        markProjectDirty();
      } else if (sb.action == kSettingsActionPhonePair) {
        openPhonePairQr();
      } else if (sb.action == kSettingsActionPhoneForget) {
        forgetPairedPhones();
      } else if (sb.action == kSettingsActionPhoneTailnet) {
        if (webRemoteTailnetUrl().empty()) {
          triggerToast("from anywhere: install Tailscale on this computer and the phone, then turn phone control on",
                       ToastKind::Warning, kToastReadableMs);
        } else {
          openPhonePairQr(true);
        }
      } else if (sb.action == kSettingsActionPhoneHaptics) {
        setPhoneHaptics(!project_.webRemoteHaptics);
      } else if (sb.action == kSettingsActionWebMonitorSource) {
        // To the web output's own page, where its Source is chosen.
        if (ensureWebMonitorProgrammeOutput()) {
          project_.focusedOutputIndex = findStreamOutputForProtocol("web");
          settingsTab_ = 3;
        }
      } else if (sb.action == kSettingsActionWebMonitorShareToggle) {
        setWebMonitorShare(!project_.webMonitorShareLan);
      } else if (sb.action == kSettingsActionWebMonitorQualityDropdown) {
        std::vector<std::pair<std::string, std::string>> choices {
          {"720", "720p (lower bandwidth)"},
          {"1080", "1080p (default)"},
          {"1440", "1440p"},
          {"2160", "2160p (highest bandwidth)"},
        };
        openDropdown("settings.web_monitor_quality", sb.rect, choices,
                     std::to_string(project_.webMonitorMaxHeight),
                     [this](const std::string& value) {
                       setWebMonitorMaxHeight(std::atoi(value.c_str()));
                     });
        return;
      } else if (sb.action == kSettingsActionWebMonitorClientsPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("settings.web_monitor_clients", "Web Monitor Viewers",
                             "live pictures sent at once, 1-64 (default 8)",
                             std::to_string(project_.webMonitorMaxClients),
                             [this](const std::string& value) {
                               try {
                                 const int n = std::stoi(trim(value));
                                 if (n >= 1 && n <= 64) { setWebMonitorMaxClients(n); return; }
                               } catch (...) {
                               }
                               triggerToast("web monitor viewers: 1-64", ToastKind::Warning,
                                            kToastReadableMs);
                             });
      } else if (sb.action == kSettingsActionWebMonitorPortPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("settings.web_monitor_port", "Web Monitor Port",
                             "port number (default 8090)", std::to_string(project_.webMonitorPort),
                             [this](const std::string& value) {
                               try {
                                 const int p = std::stoi(trim(value));
                                 if (p > 0 && p < 65536) { setWebMonitorPort(p); return; }
                               } catch (...) {
                               }
                               triggerToast("web monitor port: invalid");
                             });
      } else if (sb.action == kSettingsActionWebMonitorPinPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("settings.web_monitor_pin", "Web Monitor PIN",
                             "8+ characters; letters and symbols are allowed",
                             project_.webMonitorPin,
                             [this](const std::string& value) { setWebMonitorPin(value); });
      } else if (sb.action == kSettingsActionOscQueryPortPrompt) {
        settingsOpen_ = false;
        openInlineOscQueryPortEditor();
      } else if (sb.action == kSettingsActionOscFeedbackMirrorToggle) {
        setOscFeedbackMirrorEnabled(!project_.oscFeedbackMirrorEnabled);
      } else if (sb.action == kSettingsActionOscFeedbackRatePrompt) {
        settingsOpen_ = false;
        openInlineOscFeedbackRateEditor();
      } else if (sb.action == kSettingsActionIntegrationAtemToggle) {
        setIntegrationAdapterEnabled("ATEM", !project_.atemTriggerEnabled);
      } else if (sb.action == kSettingsActionIntegrationNdiTriggerToggle) {
        setIntegrationAdapterEnabled("NDI", !project_.ndiTriggerEnabled);
      } else if (sb.action == kSettingsActionIntegrationNmcToggle) {
        setIntegrationAdapterEnabled("NMC", !project_.nmcSyncEnabled);
      } else if (sb.action == kSettingsActionIntegrationMtcToggle) {
        setIntegrationAdapterEnabled("MTC", !project_.mtcIngestEnabled);
      } else if (sb.action == kSettingsActionIntegrationLtcToggle) {
        setIntegrationAdapterEnabled("LTC", !project_.ltcIngestEnabled);
      } else if (sb.action == kSettingsActionIntegrationArtNetToggle) {
        setIntegrationAdapterEnabled("ARTNET", !project_.dmxArtNetEnabled);
      } else if (sb.action == kSettingsActionIntegrationArtNetPortPrompt) {
        settingsOpen_ = false;
        openInlineArtNetPortEditor();
      } else if (sb.action == kSettingsActionIntegrationTslToggle) {
        project_.tslTallyEnabled = !project_.tslTallyEnabled;
        if (project_.tslTallyEnabled) {
          startTslTally();
          triggerToast("tally: enabled");
        } else {
          stopTslTally();
          triggerToast("tally: disabled");
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionIntegrationTslPortPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("tsl_port", "TSL Tally", "Tally port (default 5800)",
          std::to_string(project_.tslTallyPort),
          [this](const std::string& val) {
            try {
              int p = std::stoi(val);
              project_.tslTallyPort = std::clamp(p, 1, 65535);
            } catch (...) {}
            if (project_.tslTallyEnabled) {
              startTslTally(); // reopen socket on new port
            }
            markProjectDirty();
          });
      } else if (sb.action == kSettingsActionIntegrationTslAddrPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("tsl_address", "TSL Tally", "Target IP (or 255.255.255.255 to broadcast)",
          project_.tslTallyAddress,
          [this](const std::string& val) {
            project_.tslTallyAddress = val.empty() ? "255.255.255.255" : val;
            markProjectDirty();
          });
      } else if (sb.action == kSettingsActionOutputMatteCycle) {
        // The house shapes an operator actually asks for, and OFF first so a
        // cycle always passes back through "no mask" within one pass.
        static const std::array<const char*, 7> kMattes {{
          "off", "16:9", "4:3", "2.39:1", "1.85:1", "1:1", "9:16"
        }};
        // Then every mask in the show's library: a matte of any shape.
        std::vector<std::string> mattes(kMattes.begin(), kMattes.end());
        for (const auto& mask : project_.masks) mattes.push_back("mask:" + mask.id);
        OutputTarget& mo = focusedOutputMutable();
        std::size_t at = 0;
        for (std::size_t i = 0; i < mattes.size(); ++i) {
          if (toUpper(mo.matteAspect) == toUpper(mattes[i])) { at = i; break; }
        }
        mo.matteAspect = mattes[(at + 1) % mattes.size()];
        markProjectDirty();
        const auto* maskMatte = mo.matteAspect.rfind("mask:", 0) == 0 ? findMask(mo.matteAspect.substr(5)) : nullptr;
        triggerToast(toUpper(mo.matteAspect) == "OFF"
                       ? std::string("matte off")
                       : maskMatte ? "matte: mask " + maskMatte->name
                                   : ("matte " + mo.matteAspect));
      } else if (sb.action == kSettingsActionOutputMaskPick) {
        // The mask library's own picker, aimed at this output: a mask, none,
        // or a new one from a shape. The MASK editor follows, so the monitor's
        // MASK button then edits this one.
        if (maskEditor_.drawing) finishMaskPenPath();
        maskEditor_.target = MaskTarget::Output;
        maskEditor_.path = maskEditor_.point = -1;
        maskPickRect_ = sb.rect;
        openMaskPicker();
      } else if (sb.action == kSettingsActionOutputMatteOpacity) {
        OutputTarget& mo = focusedOutputMutable();
        // 100 -> 75 -> 50 -> 25 -> 100. A partial matte dims rather than masks,
        // which is what a rehearsal frame wants.
        int pct = static_cast<int>(std::lround(mo.matteOpacity * 100.0));
        pct = (pct <= 25) ? 100 : (pct - 25);
        mo.matteOpacity = std::clamp(pct / 100.0, 0.0, 1.0);
        markProjectDirty();
        triggerToast("matte bars " + std::to_string(pct) + "%");
      } else if (sb.action == kSettingsActionOutputHouseOverlayToggle) {
        OutputTarget& mo = focusedOutputMutable();
        mo.overlayEnabled = !mo.overlayEnabled;
        markProjectDirty();
        if (mo.overlayEnabled && mo.overlayImagePath.empty()) {
          triggerToast("overlay on -- choose an image", ToastKind::Warning,
                       kToastReadableMs);
        } else {
          triggerToast(mo.overlayEnabled ? "overlay on" : "overlay off");
        }
      } else if (sb.action == kSettingsActionOutputHouseOverlayOpacity) {
        OutputTarget& mo = focusedOutputMutable();
        int pct = static_cast<int>(std::lround(mo.overlayOpacity * 100.0));
        pct = (pct <= 25) ? 100 : (pct - 25);
        mo.overlayOpacity = std::clamp(pct / 100.0, 0.0, 1.0);
        markProjectDirty();
        triggerToast("overlay " + std::to_string(pct) + "%");
      } else if (sb.action == kSettingsActionOutputHouseOverlayPick) {
        // Static lifetime: SDL keeps the filter list until the callback fires,
        // so it must outlive this call -- never a temporary.
        static const std::vector<SDL_DialogFileFilter> kOverlayFilters {
          {"Images", "png;jpg;jpeg;tga;bmp;webp;gif"},
          {"All files", "*"},
        };
        // Captured by INDEX, not by reference: the callback runs later, on the
        // main thread, and the operator may have focused a different output by
        // then. The picture belongs to the output that was asked.
        const int pickedOutput = std::clamp(project_.focusedOutputIndex, 0,
                                            std::max(0, static_cast<int>(project_.outputs.size()) - 1));
        showOpenFileDialog(kOverlayFilters, false,
          [this, pickedOutput](std::vector<std::string> files) {
            if (files.empty()) return;
            if (pickedOutput < 0 ||
                pickedOutput >= static_cast<int>(project_.outputs.size())) {
              return;
            }
            OutputTarget& target = project_.outputs[pickedOutput];
            target.overlayImagePath = files[0];
            target.overlayEnabled = true;
            markProjectDirty();
            triggerToast("overlay: " + fs::path(files[0]).filename().string());
          });
      } else if (sb.action == kSettingsActionNmcModeCycle) {
        // Explicit either way once touched, so the show carries the direction
        // rather than inheriting whatever the launch environment happened to
        // say -- which is the whole point of it being a setting.
        project_.nmcMode = (resolvedNmcSyncMode() == "output") ? "input" : "output";
        markProjectDirty();
        startNmcSyncBridge();
        triggerToast(project_.nmcMode == "output" ? "nmc: sending out" : "nmc: listening in");
      } else if (sb.action == kSettingsActionNmcPortPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("nmc_port", "NMC Port", "UDP port for transport sync",
          std::to_string(resolvedNmcSyncPort()),
          [this](const std::string& val) {
            project_.nmcPort = std::clamp(std::atoi(val.c_str()), 0, 65535);
            markProjectDirty();
            startNmcSyncBridge();
          });
      } else if (sb.action == kSettingsActionNmcTargetPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("nmc_target", "NMC Target",
          "Where to send transport (blank = broadcast)",
          resolvedNmcSyncTargetHost(),
          [this](const std::string& val) {
            project_.nmcTargetHost = val;
            markProjectDirty();
            startNmcSyncBridge();
          });
      } else if (sb.action == kSettingsActionNmcSourcePrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("nmc_source", "NMC Source",
          "Only accept transport from this sender (blank = anyone)",
          resolvedNmcSyncSourceFilter(),
          [this](const std::string& val) {
            project_.nmcSourceFilter = val;
            markProjectDirty();
            startNmcSyncBridge();
          });
      } else if (sb.action == kSettingsActionHyperDeckToggle) {
        project_.hyperDeckEnabled = !project_.hyperDeckEnabled;
        markProjectDirty();
        stopHyperDeckServer();
        startHyperDeckServer();
        triggerToast(project_.hyperDeckEnabled
                       ? ("hyperdeck emulation on at " + hyperDeckReachableAddress())
                       : "hyperdeck emulation off");
      } else if (sb.action == kSettingsActionAtemTallyTriggerToggle) {
        project_.atemTallyTriggerEnabled = !project_.atemTallyTriggerEnabled;
        markProjectDirty();
        // Restarted rather than flagged: the client is a live session with a
        // switcher, and turning it off should hang up, not stop listening.
        startAtemSwitcherClient();
        triggerToast(project_.atemTallyTriggerEnabled
                       ? (project_.atemSwitcherHost.empty()
                            ? "atem tally on -- set the switcher IP"
                            : (project_.atemTallyInput <= 0
                                 ? "atem tally on -- set which input Deckboy is"
                                 : "atem tally on -- watching input "
                                     + std::to_string(project_.atemTallyInput)))
                       : "atem tally off");
      } else if (sb.action == kSettingsActionAtemSwitcherHostPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("atem_switcher_host", "ATEM Switcher", "Switcher IP address",
          project_.atemSwitcherHost,
          [this](const std::string& val) {
            project_.atemSwitcherHost = val;
            markProjectDirty();
            startAtemSwitcherClient();
          });
      } else if (sb.action == kSettingsActionAtemTallyInputPrompt) {
        // THE SWITCHER'S OWN NAMES, when it has told us them. Typing an input
        // number means knowing that Deckboy is "3", which is the sort of thing
        // that is true right up until somebody repatches. A connected switcher
        // names its sources, so the picker can say what its panel says.
        const auto inputs = atemSwitcher_.inputList();
        if (inputs.empty()) {
          settingsOpen_ = false;
          openInlineTextEditor("atem_tally_input", "ATEM Input",
            "Which switcher input Deckboy is (0 = not set)",
            std::to_string(project_.atemTallyInput),
            [this](const std::string& val) {
              project_.atemTallyInput = std::max(0, std::atoi(val.c_str()));
              // The client thread reads the mirror, never project_.
              atemSwitcher_.setOurInput(project_.atemTallyInput);
              markProjectDirty();
            });
        } else {
          std::vector<std::pair<std::string, std::string>> choices;
          choices.emplace_back("0", "(not set)");
          for (const auto& [id, label] : inputs) {
            choices.emplace_back(std::to_string(id),
                                 std::to_string(id) + "  " + label);
          }
          openDropdown("settings.atem_input", sb.rect, choices,
                       std::to_string(project_.atemTallyInput),
                       [this](const std::string& picked) {
                         project_.atemTallyInput = std::max(0, std::atoi(picked.c_str()));
                         // The client thread reads the mirror, never project_.
                         atemSwitcher_.setOurInput(project_.atemTallyInput);
                         markProjectDirty();
                       });
        }
      } else if (sb.action == kSettingsActionIntegrationAllToggle) {
        bool allAdaptersEnabled = project_.atemTriggerEnabled && project_.ndiTriggerEnabled &&
                                  project_.nmcSyncEnabled && project_.mtcIngestEnabled &&
                                  project_.ltcIngestEnabled && project_.dmxArtNetEnabled;
        setAllIntegrationAdaptersEnabled(!allAdaptersEnabled);
      } else if (sb.action == kSettingsActionIntegrationTimecodeChaseToggle) {
        setTimecodeChaseEnabled(!focusedDeck().timecodeChaseEnabled);
      } else if (sb.action == kSettingsActionIntegrationTimecodeRunToggle) {
        setTimecodeRunEnabled(!focusedDeck().timecodeRunEnabled);
      } else if (sb.action == 230) {
        setOutputSizingModeDisplayNative();
      } else if (sb.action == 236) {
        toggleOutputFullscreen();
      } else if (sb.action == 237) {
        std::string initial = std::to_string(project_.outputRenderWidth) + "x" + std::to_string(project_.outputRenderHeight);
        openInlineTextEditor("settings.output_raster", "Custom Output Raster",
                             "WIDTHxHEIGHT (e.g. 2560x1080)", initial,
                             [this](const std::string& rawValue) {
                               std::string token = toUpper(trim(rawValue));
                               auto xPos = token.find('X');
                               if (xPos == std::string::npos || xPos == 0 || xPos + 1 >= token.size()) {
                                 triggerToast("raster: invalid");
                                 return;
                               }
                               try {
                                 int w = std::stoi(token.substr(0, xPos));
                                 int h = std::stoi(token.substr(xPos + 1));
                                 if (w > 0 && h > 0) {
                                   setOutputSizingModeFixed(w, h);
                                 } else {
                                   triggerToast("raster: invalid");
                                 }
                               } catch (...) {
                                 triggerToast("raster: invalid");
                               }
                             });
      } else if (sb.action == 238) {
        setOutputRefreshRate(0.0);
      } else if (sb.action == 239) {
        cycleOutputRefreshRate(-1);
      } else if (sb.action == 240) {
        cycleOutputRefreshRate(1);
      } else if (sb.action == 241) {
        openInlineTextEditor("settings.output_refresh", "Output Refresh",
                             "Hz or AUTO (e.g. 60 or 59.94)", outputRefreshRateLabel(),
                             [this](const std::string& rawValue) {
                               std::string token = toUpper(trim(rawValue));
                               // Prefix match: the field opens holding "auto (59.94 Hz)".
                               if (token.rfind("AUTO", 0) == 0) {
                                 setOutputRefreshRate(0.0);
                                 return;
                               }
                               try {
                                 setOutputRefreshRate(std::stod(rawValue));
                               } catch (...) {
                                 triggerToast("refresh: invalid");
                               }
                             });
      } else if (sb.action == 242) {
        setOutputBitDepthMode(0);
      } else if (sb.action == 243) {
        setOutputBitDepthMode(8);
      } else if (sb.action == 244) {
        setOutputBitDepthMode(10);
      } else if (sb.action == 245) {
        setOutputCanvasMode(false);
      } else if (sb.action == 246) {
        setOutputCanvasMode(true, project_.outputCanvasWidth, project_.outputCanvasHeight);
      } else if (sb.action == 247) {
        std::string initial = std::to_string(project_.outputCanvasWidth) + "x" + std::to_string(project_.outputCanvasHeight);
        openInlineTextEditor("settings.output_canvas", "Output Canvas",
                             "WIDTHxHEIGHT (e.g. 5760x2160)", initial,
                             [this](const std::string& rawValue) {
                               std::string token = toUpper(trim(rawValue));
                               auto xPos = token.find('X');
                               if (xPos == std::string::npos || xPos == 0 || xPos + 1 >= token.size()) {
                                 triggerToast("canvas: invalid");
                                 return;
                               }
                               try {
                                 int w = std::stoi(token.substr(0, xPos));
                                 int h = std::stoi(token.substr(xPos + 1));
                                 if (w > 0 && h > 0) {
                                   setOutputCanvasMode(true, w, h);
                                 } else {
                                   triggerToast("canvas: invalid");
                                 }
                               } catch (...) {
                                 triggerToast("canvas: invalid");
                               }
                             });
      } else if (sb.action == 248) {
        const Deck& deck = focusedDeck();
        std::string initial = std::to_string(deck.canvasViewX) + "," + std::to_string(deck.canvasViewY);
        openInlineTextEditor("settings.canvas_view", "Canvas View",
                             "X,Y offset in pixels", initial,
                             [this](const std::string& rawValue) {
                               std::string token = trim(rawValue);
                               size_t split = token.find(',');
                               if (split == std::string::npos) {
                                 split = token.find(' ');
                               }
                               if (split == std::string::npos || split == 0 || split + 1 >= token.size()) {
                                 triggerToast("view: invalid");
                                 return;
                               }
                               try {
                                 int x = std::stoi(token.substr(0, split));
                                 int y = std::stoi(token.substr(split + 1));
                                 setFocusedDeckCanvasView(x, y);
                               } catch (...) {
                                 triggerToast("view: invalid");
                               }
                             });
      } else if (sb.action == kSettingsActionOutputWarpModeCycle) {
        cycleFocusedDeckWarpMode(1);
      } else {
        handleSettingsClickPart2(sb);
      }
      return;
    }
    // Click outside modal = close
    SDL_Rect modal = settingsModalRect();
    if (!pointInRect(mx, my, modal)) settingsOpen_ = false;
  }

  // Second half of the settings-click handler, split off to keep the
  // if-else-if chain short enough for MSVC's block-nesting limit.
  void handleSettingsClickPart2(const SettingsButton& sb) {
    if (sb.action == 251) {
        std::vector<std::pair<std::string, std::string>> choices;
        for (int o = 0; o < static_cast<int>(project_.outputs.size()); ++o) {
          choices.emplace_back(std::to_string(o), outputLabel(o));
        }
        openDropdown("settings.focused_output", sb.rect, choices,
                     std::to_string(project_.focusedOutputIndex),
                     [this](const std::string& value) {
                       if (setFocusedOutputIndex(std::atoi(value.c_str()))) {
                         playUiSound(UiSoundEffect::Navigate);
                       }
                     });
      } else if (sb.action == kSettingsActionOutputRemove) {
        removeOutput(project_.focusedOutputIndex);
      } else if (sb.action == kSettingsActionStreamKeyPrompt) {
        settingsOpen_ = false;
        openInlineTextEditor("settings.stream_key", "Stream Key",
                             "paste your stream key here", focusedOutput().streamKey,
                             [this](const std::string& value) {
                               if (project_.focusedOutputIndex >= 0 &&
                                   project_.focusedOutputIndex < static_cast<int>(project_.outputs.size())) {
                                 project_.outputs[project_.focusedOutputIndex].streamKey = trim(value);
                                 markProjectDirty();
                               }
                             });
      } else if (sb.action == kSettingsActionOutputOverlayToggle) {
        toggleFocusedOutputTimeOverlayEnabled();
      } else if (sb.action == kSettingsActionOutputAlphaPrompt) {
        int initialPct = static_cast<int>(std::lround(std::clamp(focusedOutput().outputAlpha, 0.0f, 1.0f) * 100.0f));
        openInlineTextEditor("settings.output_alpha", "Output Alpha",
                             "Percent 0-100", std::to_string(initialPct),
                             [this](const std::string& value) {
                               try {
                                 setFocusedOutputAlpha(static_cast<float>(std::stod(trim(value)) / 100.0));
                               } catch (...) {
                                 triggerToast("alpha: invalid");
                               }
                             });
      } else if (sb.action == kSettingsActionOutputDelayPrompt) {
        openInlineTextEditor("settings.output_delay", "Output Delay",
                             "Milliseconds 0-5000", std::to_string(focusedOutput().outputDelayMs),
                             [this](const std::string& value) {
                               try {
                                 setFocusedOutputDelayMs(std::stoi(trim(value)));
                               } catch (...) {
                                 triggerToast("delay: invalid");
                               }
                             });
      } else if (sb.action == kSettingsActionOutputColorSpaceCycle) {
        cycleFocusedOutputColorSpace(1);
      } else if (sb.action == kSettingsActionOutputDelayInc) {
        setFocusedOutputDelayMs(focusedOutput().outputDelayMs + 100);
      } else if (sb.action == kSettingsActionOutputLayoutSpan) {
        setFocusedOutputLayoutMode("span");
      } else if (sb.action == kSettingsActionOutputLayoutDuplicate) {
        setFocusedOutputLayoutMode("duplicate");
      } else if (sb.action == kSettingsActionOutputOrientationCycle) {
        cycleFocusedOutputOrientation(1);
      } else if (sb.action == kSettingsActionOutputFlipCycle) {
        cycleFocusedOutputFlips();
      } else if (sb.action == kSettingsActionOutputTestCardToggle) {
        toggleFocusedOutputTestCardEnabled();
      } else if (sb.action == kSettingsActionOutputTestCardAllToggle) {
        setAllOutputsTestCardEnabled(allTestCardToggleTurnsOn());
      } else if (sb.action == kSettingsActionOutputTestCardExport) {
        if (!testCardExport_) {
          showFolderDialog([this](std::vector<std::string> chosen) {
            if (chosen.empty()) return;
            const std::string why = exportTestCard(30.0, 60, 0, 0, dbfs::u8path(chosen.front()));
            if (!why.empty()) triggerToast("test card export: " + why, ToastKind::Warning, kToastReadableMs);
          });
        }
      } else if (sb.action == kSettingsActionOutputBlendCurve) {
        handleRemoteCommand(std::string("VIDEO BLEND CURVE ") +
                            (focusedOutput().edgeBlendProjectorCurve ? "LINEAR" : "PROJECTOR"));
      } else if (sb.action == kSettingsActionOutputBlendGammaDec || sb.action == kSettingsActionOutputBlendGammaInc) {
        const float step = sb.action == kSettingsActionOutputBlendGammaInc ? 0.1f : -0.1f;
        char cmd[48];
        std::snprintf(cmd, sizeof(cmd), "VIDEO BLEND GAMMA %.1f",
                      std::clamp(focusedOutput().edgeBlendGamma + step, 1.0f, 3.0f));
        handleRemoteCommand(cmd);
      } else if (sb.action == kSettingsActionOutputBlendLiftDec || sb.action == kSettingsActionOutputBlendLiftInc) {
        const int now = static_cast<int>(std::lround(focusedOutput().edgeBlendBlackLift * 100.0f));
        const int next = std::clamp(now + (sb.action == kSettingsActionOutputBlendLiftInc ? 1 : -1), 0, 20);
        handleRemoteCommand("VIDEO BLEND LIFT " + std::to_string(next));
      } else if (sb.action == kSettingsActionOutputBlendPairDec || sb.action == kSettingsActionOutputBlendPairInc) {
        // 8 px a step; the first press on an unpaired output starts at 12%.
        const int at = project_.focusedOutputIndex;
        if (at + 1 >= static_cast<int>(project_.outputs.size())) {
          triggerToast("pair: add a second output first -- this one is the left projector, the next the right",
                       ToastKind::Warning, kToastReadableMs);
        } else {
          const int rasterW = std::max(16, outputRenderSizeForOutput(at).first);
          const int now = static_cast<int>(std::lround(focusedOutput().edgeBlendRight * rasterW));
          const int next = now <= 0 ? std::max(8, rasterW * 12 / 100)
                                    : std::max(8, now + (sb.action == kSettingsActionOutputBlendPairInc ? 8 : -8));
          handleRemoteCommand("VIDEO BLEND PAIR " + std::to_string(at + 2) + " " + std::to_string(next));
        }
      } else if (sb.action >= kSettingsActionOutputEdgeBlendLInc && sb.action <= kSettingsActionOutputEdgeBlendBDec) {
        // And the same for the handler: these eight buttons were adjusting
        // a number nothing renders, so the blend never moved.
        OutputTarget& bd = focusedOutputMutable();
        float step = 0.02f;
        switch (sb.action) {
          case kSettingsActionOutputEdgeBlendLInc: bd.edgeBlendLeft  = std::clamp(bd.edgeBlendLeft  + step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendLDec: bd.edgeBlendLeft  = std::clamp(bd.edgeBlendLeft  - step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendRInc: bd.edgeBlendRight = std::clamp(bd.edgeBlendRight + step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendRDec: bd.edgeBlendRight = std::clamp(bd.edgeBlendRight - step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendTInc: bd.edgeBlendTop   = std::clamp(bd.edgeBlendTop   + step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendTDec: bd.edgeBlendTop   = std::clamp(bd.edgeBlendTop   - step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendBInc: bd.edgeBlendBottom= std::clamp(bd.edgeBlendBottom+ step, 0.0f, 0.49f); break;
          case kSettingsActionOutputEdgeBlendBDec: bd.edgeBlendBottom= std::clamp(bd.edgeBlendBottom- step, 0.0f, 0.49f); break;
          default: break;
        }
        // normalizeProject clamps the output's own fields; the per-deck
        // normalise this used to call cannot take an OutputTarget and has
        // nothing to say about one. The clamps above are the whole of what
        // it did for these four values anyway.
        normalizeProject(project_);
        markProjectDirty();
      } else if (sb.action == kSettingsActionOutputAoiSizeDropdown) {
        AoiRectPx cur = focusedOutputAoiRectPx();
        bool isFull = cur.w >= cur.rasterW && cur.h >= cur.rasterH;
        openDropdown(
          "settings.aoi_size",
          sb.rect,
          aoiSizeChoices(),
          isFull ? std::string("full")
                 : std::to_string(cur.w) + "x" + std::to_string(cur.h),
          [this](const std::string& token) {
            applyFocusedOutputAoiSizeToken(token);
          });
      } else if (sb.action == kSettingsActionOutputAoiCentre) {
        centreFocusedOutputAoi();
      } else if (sb.action == kSettingsActionOutputAoiPixelMode) {
        OutputTarget& ot = focusedOutputMutable();
        ot.aoiPixelForPixel = !ot.aoiPixelForPixel;
        markProjectDirty();
        triggerToast(ot.aoiPixelForPixel ? "area of interest: pixel for pixel, top-left"
                                         : "area of interest: scaled to fill");
      } else if (sb.action >= kSettingsActionOutputAoiXInc && sb.action <= kSettingsActionOutputAoiReset) {
        AoiRectPx aoi = focusedOutputAoiRectPx();
        // Nudge step: 16px snaps to common raster grids; Shift is not
        // routed here, so keep one predictable increment.
        constexpr int kAoiStepPx = 16;
        switch (sb.action) {
          case kSettingsActionOutputAoiXInc: applyFocusedOutputAoiRectPx(aoi.x + kAoiStepPx, aoi.y, aoi.w, aoi.h); break;
          case kSettingsActionOutputAoiXDec: applyFocusedOutputAoiRectPx(aoi.x - kAoiStepPx, aoi.y, aoi.w, aoi.h); break;
          case kSettingsActionOutputAoiYInc: applyFocusedOutputAoiRectPx(aoi.x, aoi.y + kAoiStepPx, aoi.w, aoi.h); break;
          case kSettingsActionOutputAoiYDec: applyFocusedOutputAoiRectPx(aoi.x, aoi.y - kAoiStepPx, aoi.w, aoi.h); break;
          case kSettingsActionOutputAoiWInc: applyFocusedOutputAoiRectPx(aoi.x, aoi.y, aoi.w + kAoiStepPx, aoi.h); break;
          case kSettingsActionOutputAoiWDec: applyFocusedOutputAoiRectPx(aoi.x, aoi.y, aoi.w - kAoiStepPx, aoi.h); break;
          case kSettingsActionOutputAoiHInc: applyFocusedOutputAoiRectPx(aoi.x, aoi.y, aoi.w, aoi.h + kAoiStepPx); break;
          case kSettingsActionOutputAoiHDec: applyFocusedOutputAoiRectPx(aoi.x, aoi.y, aoi.w, aoi.h - kAoiStepPx); break;
          case kSettingsActionOutputAoiReset: {
            OutputTarget& ot = focusedOutputMutable();
            ot.aoiLeft = ot.aoiRight = ot.aoiTop = ot.aoiBottom = 0.0f;
            markProjectDirty();
            triggerToast("aoi: full raster");
            break;
          }
          default: break;
        }
      } else if (sb.action == kSettingsActionOutputAoiXEdit) {
        AoiRectPx aoi = focusedOutputAoiRectPx();
        openAoiValueEditor("settings.aoi_x", "AOI X Position", aoi.x,
                           [this, aoi](int px) { applyFocusedOutputAoiRectPx(px, aoi.y, aoi.w, aoi.h); });
      } else if (sb.action == kSettingsActionOutputAoiYEdit) {
        AoiRectPx aoi = focusedOutputAoiRectPx();
        openAoiValueEditor("settings.aoi_y", "AOI Y Position", aoi.y,
                           [this, aoi](int px) { applyFocusedOutputAoiRectPx(aoi.x, px, aoi.w, aoi.h); });
      } else if (sb.action == kSettingsActionOutputAoiWEdit) {
        AoiRectPx aoi = focusedOutputAoiRectPx();
        openAoiValueEditor("settings.aoi_w", "AOI Width", aoi.w,
                           [this, aoi](int px) { applyFocusedOutputAoiRectPx(aoi.x, aoi.y, px, aoi.h); });
      } else if (sb.action == kSettingsActionOutputAoiHEdit) {
        AoiRectPx aoi = focusedOutputAoiRectPx();
        openAoiValueEditor("settings.aoi_h", "AOI Height", aoi.h,
                           [this, aoi](int px) { applyFocusedOutputAoiRectPx(aoi.x, aoi.y, aoi.w, px); });
      } else if (sb.action == kSettingsActionCanvasToggle) {
        project_.outputCanvasEnabled = !project_.outputCanvasEnabled;
        markProjectDirty();
        triggerToast(project_.outputCanvasEnabled ? "canvas on" : "canvas off");
      } else if (sb.action == kSettingsActionCanvasWidthPrompt) {
        settingsOpen_ = false;
        openInlineCanvasWidthEditor();
      } else if (sb.action == kSettingsActionCanvasHeightPrompt) {
        settingsOpen_ = false;
        openInlineCanvasHeightEditor();
      } else if (sb.action == kSettingsActionOutputRename) {
        openRenameOutput(project_.focusedOutputIndex);
        return;
      } else if (sb.action == kSettingsActionLayoutDropdown) {
        openDropdown("settings.layout", sb.rect, deskLayoutChoices(),
          project_.deskLayout.empty() ? std::string("classic") : project_.deskLayout,
          [this](const std::string& value) {
            project_.deskLayout = value;
            operatorEditMode_ = false;
            markProjectDirty();
            for (const auto& c : deskLayoutChoices()) {
              if (c.first == value) triggerToast(deckboy::core::i18n::format("layout: {1}", {c.second}));
            }
          });
        return;
      } else if (sb.action == kSettingsActionThemeDropdown) {
        // Scan for available themes
        std::vector<std::pair<std::string, std::string>> choices;
        fs::path themesDir = Paths::dataDir() / "themes";
        if (fs::is_directory(themesDir)) {
          for (auto& entry : fs::directory_iterator(themesDir)) {
            if (entry.is_directory() && fs::exists(entry.path() / "theme.txt")) {
              std::string name = entry.path().filename().string();
              // The RENDERED skins (style_kit) are their own group, first.
              std::string label = name;
              if (name.rfind("rendered-", 0) == 0) label = "3D  " + name.substr(9);
              choices.push_back({name, label});
            }
          }
        }
        std::sort(choices.begin(), choices.end(), [](const auto& a, const auto& b) {
          const bool a3 = a.first.rfind("rendered-", 0) == 0, b3 = b.first.rfind("rendered-", 0) == 0;
          return a3 != b3 ? a3 : a.first < b.first;
        });
        std::string current = currentThemeName_.empty() ? "gameboy" : currentThemeName_;
        openDropdown("settings.theme", sb.rect, choices, current,
          [this](const std::string& value) {
            loadTheme(value);
            project_.theme = value;
            markProjectDirty();
            triggerToast("theme: " + value);
          });
        return;
      } else if (sb.action == kSettingsActionLanguageDropdown) {
        std::vector<std::pair<std::string, std::string>> choices;
        for (const auto& lang : deckboy::core::i18n::availableLanguages(Paths::dataDir())) {
          // ENGLISH FIRST, then the endonym. The endonym is the courteous
          // label and it is also the one that may be unreadable here -- the
          // face does not change until the language does -- so the half that
          // always draws goes first and the row stays scannable either way.
          const bool sameName = lang.english.empty() || lang.english == lang.name;
          std::string label = sameName ? lang.name
                                       : (lang.english + "  -  " + lang.name);
          // SAY WHICH ONES NOBODY HAS CHECKED. A catalogue reads as finished
          // work whether or not a speaker ever saw it, and the operator has no
          // way to tell. For a living language that matters: choosing it should
          // be an informed choice, not a surprise.
          if (lang.unverified) label += "  (unreviewed)";
          choices.push_back({lang.code, label});
        }
        openDropdown("settings.language", sb.rect, choices,
                     deckboy::core::i18n::activeCode(),
          [this](const std::string& value) {
            std::string error;
            if (!applyInterfaceLanguage(value, error)) {
              triggerToast("language: " + error, ToastKind::Warning,
                           kToastReadableMs);
            }
          });
        return;
      } else if (sb.action == kSettingsActionLanguagePanic) {
        std::string error;
        deckboy::core::i18n::setLanguage("en", Paths::dataDir(), error);
        project_.language.clear();
        applyUiScale();
        markProjectDirty();
        // In English on purpose: the operator who pressed this could not read
        // the last message they were shown.
        triggerToast("Language reset to English");
      } else if (sb.action == kSettingsActionOutputTransitionStyle) {
        // PLAYLIST'S first, then the playlist's own list of styles.
        const int fo = project_.focusedOutputIndex;
        if (fo < 0 || fo >= static_cast<int>(project_.outputs.size())) return;
        auto choices = transitionStyleChoices();
        choices.insert(choices.begin(), {std::string("playlist"), std::string("PLAYLIST'S")});
        const OutputTarget& ot = project_.outputs[static_cast<std::size_t>(fo)];
        const std::string current = outputFollowsPlaylist(ot)
          ? std::string("playlist") : transitionStyleToken(parseTransitionStyleToken(ot.transitionMode));
        openDropdown("settings.output_transition", sb.rect, choices, current,
          [this, fo](const std::string& token) {
            if (fo < 0 || fo >= static_cast<int>(project_.outputs.size())) return;
            if (token == "playlist") { setOutputTransition(fo, "playlist", -1.0); return; }
            // A timed style chosen from PLAYLIST'S starts at the playlist's
            // length (or 1 s), not at 0 s, which would look like a cut.
            const OutputTarget& o = project_.outputs[static_cast<std::size_t>(fo)];
            double secs = -1.0;
            if (outputFollowsPlaylist(o) || o.transitionSeconds <= 0.0) {
              const double deckSecs = focusedDeck().transitionSeconds;
              secs = deckSecs > 0.0 ? deckSecs : 1.0;
            }
            setOutputTransition(fo, token, secs);
          });
        return;
      } else if (sb.action == kSettingsActionOutputTransitionSecondsDec ||
                 sb.action == kSettingsActionOutputTransitionSecondsInc) {
        const int fo = project_.focusedOutputIndex;
        if (fo < 0 || fo >= static_cast<int>(project_.outputs.size())) return;
        const OutputTarget& o = project_.outputs[static_cast<std::size_t>(fo)];
        const double step = sb.action == kSettingsActionOutputTransitionSecondsInc ? 0.1 : -0.1;
        setOutputTransition(fo, o.transitionMode, std::clamp(o.transitionSeconds + step, 0.0, 10.0));
      } else if (sb.action == kSettingsActionTransitionSecondsDec) {
        setTransitionSeconds(std::max(0.0, focusedDeck().transitionSeconds - 0.1));
      } else if (sb.action == kSettingsActionTransitionSecondsInc) {
        setTransitionSeconds(focusedDeck().transitionSeconds + 0.1);
      } else if (sb.action == kSettingsActionTransitionStyleCycle) {
        // A LIST, not a cycle. Three styles could be cycled through; thirteen
        // cannot -- an operator looking for "wipe left" would be pressing a
        // button ten times and watching the output change under them. Same
        // dropdown the cue inspector uses, so both places behave alike.
        const Deck& td = focusedDeck();
        openDropdown("settings.transition_style", sb.rect,
                     transitionStyleChoices(),
                     transitionStyleToken(parseTransitionStyleToken(td.transitionStyle)),
          [this](const std::string& token) {
            setTransitionStyle(parseTransitionStyleToken(token));
          });
        return;
      } else if (sb.action == 260) {
        openDropdown(
          "settings.output_mirror",
          sb.rect,
          outputMirrorSourceDropdownChoices(),
          std::to_string(focusedOutput().mirrorSourceOutputIndex),
          [this](const std::string& value) {
            try {
              setFocusedOutputMirrorSource(std::stoi(trim(value)));
            } catch (...) {
              triggerToast("mirror: invalid");
            }
          });
        return;
      } else if (sb.action == 271) {
        // setFocusedOutputNdiEnabled gates on ndiRuntimeAvailable() and shows
        // the dependency prompt itself, so we can route through unconditionally.
        setFocusedOutputNdiEnabled(!focusedOutput().ndiEnabled);
      } else if (sb.action == 272) {
        const OutputTarget& output = focusedOutput();
        std::string initial = trim(output.ndiSourceName).empty()
          ? defaultOutputNdiSourceName(output, project_.focusedOutputIndex)
          : output.ndiSourceName;
        openInlineTextEditor("settings.ndi_name", "NDI Name",
                             "Sender source name", initial,
                             [this](const std::string& value) {
                               setFocusedOutputNdiName(value);
                             });
      } else if (sb.action == 273) {
        setFocusedOutputNdiKeyEnabled(!focusedOutput().ndiKeyEnabled);
      } else if (sb.action == 274) {
        const OutputTarget& output = focusedOutput();
        std::string initial = trim(output.ndiKeySourceName).empty()
          ? defaultOutputNdiKeySourceName(output, project_.focusedOutputIndex)
          : output.ndiKeySourceName;
        openInlineTextEditor("settings.ndi_key_name", "NDI Key Name",
                             "Key sender source name", initial,
                             [this](const std::string& value) {
                               setFocusedOutputNdiKeyName(value);
                             });
      } else {
        handleSettingsClickPart3(sb);
      }
  }

  // Third part of the settings-click handler, split off to keep the
  // if-else-if chain short enough for MSVC's block-nesting limit.
  void handleSettingsClickPart3(const SettingsButton& sb) {
    if (handleMotionSettingsAction(sb.action, sb.rect)) return;
    if (handleKeysSettingsAction(sb.action, sb.rect)) return;   // Control > KEYBOARD SHORTCUTS
    if (sb.action == kSettingsActionControllerRumble) {   // Control > CONTROLLERS
      project_.controllerRumble = !project_.controllerRumble;
      markProjectDirty();
      return;
    }
    if (sb.action >= kSettingsActionControllerMapBase &&
        sb.action < kSettingsActionControllerMapBase + kControllerMapSlots) {
      // The controller in that place of the list, by name.
      int index = sb.action - kSettingsActionControllerMapBase;
      std::string name;
      for (const auto& [id, slot] : controllers_) {
        (void) id;
        if (index-- == 0) {
          name = slot.name;
          break;
        }
      }
      if (name.empty()) return;
      const std::vector<std::pair<std::string, std::string>> choices = {
        {"ready", "ready-made"}, {"off", "off"}, {"own", "my own (copied into the map)"}};
      openDropdown("settings.controller_map", sb.rect, choices, controllerMapMode(name),
                   [this, name](const std::string& value) {
                     if (value == controllerMapMode(name)) return;
                     if (value == "own") makeControllerMapOwn(name);
                     else setControllerMapMode(name, value);
                   });
      return;
    }
    if (sb.action == kSettingsActionRowPicturesToggle) {   // System > APPEARANCE (app_thumbnails.ipp)
      project_.rowPicturesEnabled = !project_.rowPicturesEnabled;
      cueRowDisplayCache_.clear();
      markProjectDirty();
      triggerToast(project_.rowPicturesEnabled ? "row pictures on" : "row pictures off");
      return;
    }
    if (sb.action == kSettingsActionCrewPages) {        // Network > PHONE & TABLET
      setCrewPagesEnabled(!project_.crewPagesEnabled);
      return;
    }
    if (sb.action == kSettingsActionDeskNamePrompt) {   // Network > THIS DESK
      settingsOpen_ = false;
      openInlineTextEditor("settings.desk_name", "Desk name",
                           "the name other machines see; empty = Deckboy",
                           project_.deskName,
                           [this](const std::string& value) { setDeskName(value); });
      return;
    }
    if (sb.action == kSettingsActionOpenScreens) {
      setScreensVisible(true);
      return;
    }
    if (sb.action == kSettingsActionLessons) {
      openLessonsList();
      return;
    }
    if (sb.action == kSettingsActionBugSwat) {
      // From inside the game the card is how a round gets set up, so this
      // just goes back to the handheld; from anywhere else it starts it.
      if (bugSwat_.active) {
        settingsOpen_ = false;
      } else {
        beginBugSwat();
      }
      return;
    }
    // Out of the modal and onto the monitor, where the warp's handles are --
    // the same hand-off ARRANGE makes for the presenter screen.
    if (sb.action == kSettingsActionOutputWarpEdit) {
      if (!focusedOutput().warpEnabled) {
        setFocusedDeckWarpEnabled(true);
      }
      warpEditLayer_ = false;
      warpEditMode_ = true;
      presenterLayoutEditMode_ = false;
      settingsOpen_ = false;
      uiWatchdogPopupEvent("settings_modal", false);
      triggerToast("drag the corners on the programme monitor");
      playUiSound(UiSoundEffect::Toggle);
      return;
    }
    // ── OUTPUTS: WHICH DECK, AND HOW MANY ─────────────────────────────────
    if (sb.action == kSettingsActionOutputHostDeckCycle) {
      // ── A LIST, NOT A LAP OF THE LIST ────────────────────────────────
      //
      // This row is DRAWN as a dropdown -- drawUIDropdownValue, chevron and
      // all -- and stepped one deck per press. With sixteen playlists
      // allowed, choosing the one before the current one is fifteen clicks,
      // and the control had been telling the operator it was a menu the
      // whole time. James, counting: "clicking 7 times to select the right
      // deck sucks."
      //
      // So it opens the menu it draws. The cycle is kept for nothing: a
      // dropdown is strictly better at one deck per press too.
      if (project_.outputs.empty() || project_.decks.size() < 2) {
        return;
      }
      const int count = static_cast<int>(project_.decks.size());
      std::vector<std::pair<std::string, std::string>> choices;
      choices.reserve(static_cast<std::size_t>(count));
      for (int d = 0; d < count; ++d) {
        choices.emplace_back(std::to_string(d), deckLabel(d));
      }
      const int hostNow = std::clamp(focusedOutputMutable().hostDeckIndex,
                                     0, count - 1);
      openDropdown("settings.output_host_deck", sb.rect, choices,
                   std::to_string(hostNow),
                   [this](const std::string& id) {
                     if (project_.outputs.empty() || project_.decks.empty()) {
                       return;
                     }
                     const int count2 = static_cast<int>(project_.decks.size());
                     const int picked = std::clamp(std::atoi(id.c_str()), 0, count2 - 1);
                     focusedOutputMutable().hostDeckIndex = picked;
                     markProjectDirty();
                     triggerToast(outputLabel(project_.focusedOutputIndex) +
                                  " -> " + deckLabel(picked));
                     playUiSound(UiSoundEffect::Toggle);
                   });
      return;
    }
    if (sb.action == kSettingsActionDeckAdd) {
      // The same one call DECKADD and the routing chip make, so a playlist
      // created here is identical to one created anywhere else -- including
      // the evolution the second one triggers.
      addDeck();
      return;
    }
    if (sb.action == kSettingsActionOutputAdd) {
      // A SCREEN OUTPUT, or an NDI OUTPUT with no screen: a new output, NO
      // SCREEN, NDI on and the output on, in one press (James 2026-12-12).
      openDropdown(
        "settings.output_add",
        sb.rect,
        {{"screen", "SCREEN OUTPUT"}, {"ndi", "NDI OUTPUT (no screen)"}},
        "",
        [this](const std::string& value) {
          // Hosted by the first deck that has no output yet, because that is
          // always what somebody adding one means. Falling back to the last
          // deck keeps it useful on a show where every deck already has a
          // screen and the operator wants a second feed of one.
          int host = static_cast<int>(project_.decks.size()) - 1;
          for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
            if (outputIndexForHostDeck(d) < 0) {
              host = d;
              break;
            }
          }
          const int added = addOutput(std::max(0, host));
          if (added < 0 || added >= static_cast<int>(project_.outputs.size())) {
            triggerToast("could not add an output");
            return;
          }
          setFocusedOutputIndex(added);
          if (value == "ndi") {
            setFocusedOutputNoScreen(true);
            setFocusedOutputNdiEnabled(true);   // the runtime prompt if NDI is missing
            if (!focusedOutput().enabled) setFocusedOutputEnabled(true);
          }
          markProjectDirty();
          playUiSound(UiSoundEffect::Import);
        });
      return;
    }
    // ── PRESENTER VIEW ────────────────────────────────────────────────────
    //
    // All of these act on the FOCUSED output, which is the one the card above
    // them is showing. They mark the project dirty and nothing else: the
    // presenter view is drawn from these fields every frame, so there is no
    // runtime to rebuild and no window to reopen.
    if (sb.action == kSettingsActionPresenterLayout ||
        (sb.action >= kSettingsActionPresenterShowPrevious &&
         sb.action <= kSettingsActionPresenterArrange)) {
      if (project_.outputs.empty()) {
        return;
      }
      OutputTarget::PresenterOptions& pv = focusedOutputMutable().presenter;
      switch (sb.action) {
        case kSettingsActionPresenterLayout:
          // CUSTOM is in the cycle only once one exists -- cycling into an
          // empty custom layout would hand the operator a blank screen -- and
          // once it does exist, cycling must be able to come back to it or a
          // stray click throws the arrangement away.
          if (pv.layout == "wide") pv.layout = "filmstrip";
          else if (pv.layout == "filmstrip") pv.layout = "notes";
          else if (pv.layout == "notes")
            pv.layout = pv.customLayout.empty() ? "wide" : "custom";
          else pv.layout = "wide";
          triggerToast("presenter layout: " + pv.layout);
          break;
        case kSettingsActionPresenterArrange:
          // Out of the modal and into the monitor, where the arranger lives.
          presenterLayoutEditMode_ = true;
          warpEditMode_ = false;
          settingsOpen_ = false;
          // The same notice the close button gives, or the stuck-popup
          // watchdog goes on believing the modal is up.
          uiWatchdogPopupEvent("settings_modal", false);
          triggerToast("drag the panels to arrange the presenter screen");
          break;
        case kSettingsActionPresenterShowLive:
          pv.showLive = !pv.showLive;
          break;
        case kSettingsActionPresenterShowPrevious:
          pv.showPrevious = !pv.showPrevious;
          break;
        // In twentieths. The clamp stops at 1.0 because the share is a SCALE
        // on each layout's own proportion, not the proportion itself -- past
        // that the pictures would be squeezed to nothing by a control that
        // reads as "more", which is what the picture switches are for.
        case kSettingsActionPresenterShareDec:
          pv.notesShare = std::max(0.15, pv.notesShare - 0.05);
          break;
        case kSettingsActionPresenterShareInc:
          pv.notesShare = std::min(1.0, pv.notesShare + 0.05);
          break;
        case kSettingsActionPresenterShowNext:
          pv.showNext = !pv.showNext;
          break;
        case kSettingsActionPresenterShowNotes:
          pv.showNotes = !pv.showNotes;
          break;
        case kSettingsActionPresenterShowClock:
          pv.showClock = !pv.showClock;
          break;
        case kSettingsActionPresenterShowTimers:
          pv.showTimers = !pv.showTimers;
          break;
        case kSettingsActionPresenterBuilds:
          pv.buildsConsumeAdvance = !pv.buildsConsumeAdvance;
          triggerToast(pv.buildsConsumeAdvance
                         ? "the clicker now spends note builds before advancing"
                         : "the clicker advances the cue");
          break;
        // In tenths, which is fine enough to tune by eye from across a room
        // and coarse enough that holding the button gets somewhere.
        case kSettingsActionPresenterScaleDec:
          pv.notesScale = std::max(0.5, pv.notesScale - 0.1);
          break;
        case kSettingsActionPresenterScaleInc:
          pv.notesScale = std::min(4.0, pv.notesScale + 0.1);
          break;
        case kSettingsActionPresenterColourBg:
        case kSettingsActionPresenterColourInk:
        case kSettingsActionPresenterColourAccent: {
          const bool bg = sb.action == kSettingsActionPresenterColourBg;
          const bool ink = sb.action == kSettingsActionPresenterColourInk;
          std::string* field = bg ? &pv.background : (ink ? &pv.ink : &pv.accent);
          const char* title = bg ? "Presenter paper colour"
                                 : (ink ? "Presenter ink colour"
                                        : "Presenter accent colour");
          openInlineTextEditor("settings.presenter_colour", title,
                               "#rrggbb -- the colour of the presenter screen",
                               *field, [this, field](const std::string& v) {
            const std::string want = trim(v);
            if (!tryParseColor(want)) {
              // Refused rather than clamped: a presenter screen painted a
              // colour nobody asked for, four minutes before doors, is worse
              // than being told the value was not understood.
              triggerToast("colour: expected #rrggbb, got " + want);
              return;
            }
            *field = want;
            markProjectDirty();
          });
          return;   // the editor marks dirty when it commits
        }
        case kSettingsActionPresenterReset:
          focusedOutputMutable().presenter = OutputTarget::PresenterOptions {};
          triggerToast("presenter view reset");
          break;
        default:
          break;
      }
      markProjectDirty();
      playUiSound(UiSoundEffect::Toggle);
      return;
    }
    if (sb.action >= kSettingsActionPrompterRun &&
        sb.action <= kSettingsActionPrompterReadingLine) {
      if (project_.outputs.empty()) {
        return;
      }
      const int outIdx = std::clamp(project_.focusedOutputIndex, 0,
                                    static_cast<int>(project_.outputs.size()) - 1);
      OutputTarget::PrompterOptions& pr = focusedOutputMutable().prompter;
      switch (sb.action) {
        case kSettingsActionPrompterRun:
          pr.running = !pr.running;
          break;
        case kSettingsActionPrompterTop:
          prompterScroll_[outIdx] = 0.0;
          triggerToast("prompter: back to the top");
          break;
        // Ten lines a minute. A reader's pace gets adjusted in conversation
        // with them -- "a bit slower" -- not dialled to a number, so the step
        // is one noticeable nudge rather than a fine control.
        case kSettingsActionPrompterSpeedDec:
          pr.linesPerMinute = std::max(10.0, pr.linesPerMinute - 10.0);
          break;
        case kSettingsActionPrompterSpeedInc:
          pr.linesPerMinute = std::min(600.0, pr.linesPerMinute + 10.0);
          break;
        case kSettingsActionPrompterSizeDec:
          pr.fontScale = std::max(0.5, pr.fontScale - 0.1);
          break;
        case kSettingsActionPrompterSizeInc:
          pr.fontScale = std::min(8.0, pr.fontScale + 0.1);
          break;
        case kSettingsActionPrompterMirror:
          // off -> left to right -> top to bottom -> both -> off. The first
          // step is what almost every rig wants, so it is one click away.
          if (!pr.mirrorHorizontal && !pr.mirrorVertical) {
            pr.mirrorHorizontal = true;
          } else if (pr.mirrorHorizontal && !pr.mirrorVertical) {
            pr.mirrorHorizontal = false;
            pr.mirrorVertical = true;
          } else if (!pr.mirrorHorizontal && pr.mirrorVertical) {
            pr.mirrorHorizontal = true;
          } else {
            pr.mirrorHorizontal = false;
            pr.mirrorVertical = false;
          }
          break;
        case kSettingsActionPrompterReadingLine:
          // One button shows it and places it: off, a quarter down, a little
          // above the middle, below the middle, off again. Where a reader
          // wants it depends on the rig and on them, and four places covers it
          // without a slider nobody can hit from across a room.
          if (!pr.showReadingLine) {
            pr.showReadingLine = true;
            pr.readingLineFraction = 0.25;
          } else if (pr.readingLineFraction < 0.3) {
            pr.readingLineFraction = 0.42;
          } else if (pr.readingLineFraction < 0.5) {
            pr.readingLineFraction = 0.6;
          } else {
            pr.showReadingLine = false;
          }
          break;
        case kSettingsActionPrompterScript:
          openInlineTextEditor("settings.prompter_script", "Prompter script",
                               "Leave empty to follow the live cue notes",
                               pr.script, [this](const std::string& v) {
            focusedOutputMutable().prompter.script = v;
            markProjectDirty();
          });
          return;   // the editor marks dirty when it commits
        default:
          break;
      }
      markProjectDirty();
      playUiSound(UiSoundEffect::Toggle);
      return;
    }
    if (sb.action == kSettingsActionDisplayIdentify) {
        showDisplayIdentify();
        triggerToast("identifying displays");
        playUiSound(UiSoundEffect::Toggle);
      } else if (sb.action == kSettingsActionDeckLinkToggle) {
        // setFocusedOutputDeckLinkEnabled gates on deckLinkRuntimeAvailable()
        // and runs the toast / shutdown path internally.
        toggleFocusedOutputDeckLink();
      } else if (sb.action == kSettingsActionDeckLinkDeviceDropdown) {
        auto devices = deckboy::platform::video::DeckLinkOutput::listDevices();
        std::vector<std::pair<std::string, std::string>> choices;
        choices.push_back({"-1", "None"});
        for (const auto& d : devices) {
          std::string label = d.modelName;
          if (d.supportsSDI && d.supportsHDMI) label += " (SDI+HDMI)";
          else if (d.supportsSDI) label += " (SDI)";
          else if (d.supportsHDMI) label += " (HDMI)";
          if (d.supports4K) label += " 4K";
          choices.push_back({std::to_string(d.id), label});
        }
        openDropdown("settings.decklink_device", sb.rect, choices,
          std::to_string(focusedOutput().deckLinkDeviceId),
          [this](const std::string& value) {
            OutputTarget& output = focusedOutputMutable();
            int newId = -1;
            try { newId = std::stoi(trim(value)); } catch (...) {}
            if (output.deckLinkDeviceId != newId) {
              output.deckLinkDeviceId = newId;
              // Shutdown so it re-inits with the new device
              auto& rt = outputRuntimes_[project_.focusedOutputIndex];
              shutdownOutputDeckLink(rt);
              markProjectDirty();
            }
          });
        return;
      } else if (sb.action == kSettingsActionDeckLinkModeDropdown) {
        using DLM = deckboy::platform::video::DeckLinkMode;
        static constexpr DLM allModes[] = {
          DLM::HD720p50, DLM::HD720p5994, DLM::HD720p60,
          DLM::HD1080i50, DLM::HD1080i5994, DLM::HD1080i60,
          DLM::HD1080p2398, DLM::HD1080p24, DLM::HD1080p25,
          DLM::HD1080p2997, DLM::HD1080p30, DLM::HD1080p50,
          DLM::HD1080p5994, DLM::HD1080p60,
          DLM::UHD2160p2398, DLM::UHD2160p24, DLM::UHD2160p25,
          DLM::UHD2160p2997, DLM::UHD2160p30, DLM::UHD2160p50,
          DLM::UHD2160p5994, DLM::UHD2160p60,
        };
        std::vector<std::pair<std::string, std::string>> choices;
        for (auto m : allModes) {
          std::string token = deckboy::platform::video::deckLinkModeToken(m);
          std::string label = deckboy::platform::video::deckLinkModeLabel(m);
          choices.push_back({token, label});
        }
        openDropdown("settings.decklink_mode", sb.rect, choices,
          focusedOutput().deckLinkMode,
          [this](const std::string& value) {
            OutputTarget& output = focusedOutputMutable();
            if (output.deckLinkMode != value) {
              output.deckLinkMode = value;
              // Shutdown so it re-inits with the new mode
              auto& rt = outputRuntimes_[project_.focusedOutputIndex];
              shutdownOutputDeckLink(rt);
              markProjectDirty();
            }
          });
        return;
      } else if (sb.action == kSettingsActionDeckLink10BitToggle) {
        OutputTarget& output = focusedOutputMutable();
        output.deckLink10Bit = !output.deckLink10Bit;
        // Shutdown so it re-inits with the new bit depth
        auto& rt = outputRuntimes_[project_.focusedOutputIndex];
        shutdownOutputDeckLink(rt);
        triggerToast(std::string("decklink 10-bit: ") + (output.deckLink10Bit ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionDeckLinkKeyFillToggle) {
        OutputTarget& output = focusedOutputMutable();
        output.deckLinkKeyFill = !output.deckLinkKeyFill;
        // Both cards re-init: the mode changes what the composite contains,
        // not just where it goes.
        auto& rt = outputRuntimes_[project_.focusedOutputIndex];
        shutdownOutputDeckLink(rt);
        // SAY WHEN IT CANNOT WORK. On with no key device sends the fill and
        // nothing else -- a premultiplied picture on black, which looks
        // almost right and is not what the operator asked for.
        if (output.deckLinkKeyFill && output.deckLinkKeyDeviceId < 0) {
          triggerToast("key+fill on - now pick a Key out device",
                       ToastKind::Warning, kToastReadableMs);
        } else {
          triggerToast(std::string("key+fill: ") +
                       (output.deckLinkKeyFill ? "on" : "off"));
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionDeckLinkKeyDeviceDropdown) {
        auto devices = deckboy::platform::video::DeckLinkOutput::listDevices();
        std::vector<std::pair<std::string, std::string>> choices;
        choices.push_back({"-1", "None - fill only"});
        for (const auto& d : devices) {
          // The fill's own device is deliberately still offered rather than
          // filtered out: which card is which is the operator's decision, and
          // a picker that silently hides an entry is harder to reason about
          // than one that lets a wrong choice be made and corrected.
          std::string label = d.modelName;
          if (d.id == focusedOutput().deckLinkDeviceId) label += " (fill card)";
          choices.push_back({std::to_string(d.id), label});
        }
        openDropdown("settings.decklink_key_device", sb.rect, choices,
          std::to_string(focusedOutput().deckLinkKeyDeviceId),
          [this](const std::string& value) {
            OutputTarget& output = focusedOutputMutable();
            int newId = -1;
            try { newId = std::stoi(trim(value)); } catch (...) {}
            if (output.deckLinkKeyDeviceId != newId) {
              output.deckLinkKeyDeviceId = newId;
              auto& rt = outputRuntimes_[project_.focusedOutputIndex];
              shutdownOutputDeckLink(rt);
              markProjectDirty();
            }
          });
        return;
      } else if (sb.action == kSettingsActionSpoutToggle) {
        OutputTarget& output = focusedOutputMutable();
        output.spoutEnabled = !output.spoutEnabled;
        if (!output.spoutEnabled) {
          auto& rt = outputRuntimes_[project_.focusedOutputIndex];
          shutdownOutputSpout(rt);
        }
        triggerToast(std::string("spout: ") + (output.spoutEnabled ? "on" : "off"));
        markProjectDirty();
      } else if (sb.action == kSettingsActionSpoutNamePrompt) {
        const OutputTarget& output = focusedOutput();
        std::string initial = trim(output.spoutSenderName);
        if (initial.empty()) {
          initial = "Deckboy Output " + std::to_string(project_.focusedOutputIndex + 1);
        }
        openInlineTextEditor("settings.spout_name", "Spout Sender Name",
                             "Name visible to receivers", initial,
                             [this](const std::string& value) {
                               OutputTarget& target = focusedOutputMutable();
                               target.spoutSenderName = trim(value);
                               // Shutdown so it re-inits with the new name
                               auto& rt = outputRuntimes_[project_.focusedOutputIndex];
                               shutdownOutputSpout(rt);
                               markProjectDirty();
                             });
      } else if (sb.action >= kSettingsActionStreamDestBase &&
                 sb.action < kSettingsActionStreamDestBase + 2 * kSettingsActionStreamDestStride) {
        const int rel = sb.action - kSettingsActionStreamDestBase;
        const int dest = rel / kSettingsActionStreamDestStride;
        const int field = rel % kSettingsActionStreamDestStride;
        const std::string protoId = (dest == 0) ? "srt" : "rtmp";
        // Every field edit materialises the destination's output, so the
        // operator can fill a form in before arming anything.
        const int outIdx = ensureStreamOutputForProtocol(protoId);
        if (outIdx < 0 || outIdx >= static_cast<int>(project_.outputs.size())) {
          triggerToast("stream: could not create destination");
        } else {
          OutputTarget& st = project_.outputs[outIdx];
          switch (field) {
            case kStreamFieldToggle: {
              const bool goingLive = !(st.enabled && st.streamEnabled);
              // A stream output is useless unless the output itself is armed —
              // arming both from one button is the whole point of this page.
              st.enabled = goingLive;
              st.streamEnabled = goingLive;
              if (!goingLive) {
                stopOutputStream(outIdx);
              }
              triggerToast(toUpper(protoId) + (goingLive ? " stream: on" : " stream: off"));
              playUiSound(UiSoundEffect::Toggle);
              break;
            }
            case kStreamFieldUrl:
              openInlineTextEditor("settings.stream_url_" + protoId,
                                   toUpper(protoId) + " destination",
                                   dest == 0 ? "srt://host:port" : "rtmp://host/app",
                                   trim(st.streamUrl).empty()
                                     ? defaultOutputStreamUrl(protoId, outIdx)
                                     : st.streamUrl,
                                   [this, outIdx](const std::string& v) {
                                     project_.outputs[outIdx].streamUrl = trim(v);
                                     stopOutputStream(outIdx);
                                     markProjectDirty();
                                   });
              break;
            case kStreamFieldKey:
              openInlineTextEditor("settings.stream_key_" + protoId, "Stream key",
                                   "Paste the key from your platform", trim(st.streamKey),
                                   [this, outIdx](const std::string& v) {
                                     project_.outputs[outIdx].streamKey = trim(v);
                                     stopOutputStream(outIdx);
                                     markProjectDirty();
                                   });
              break;
            case kStreamFieldBitrate:
              openInlineTextEditor("settings.stream_bitrate_" + protoId, "Video bitrate",
                                   "kbps (500-50000)", std::to_string(st.streamBitrateKbps),
                                   [this, outIdx](const std::string& v) {
                                     try {
                                       project_.outputs[outIdx].streamBitrateKbps =
                                         std::clamp(std::stoi(trim(v)), 500, 50000);
                                       stopOutputStream(outIdx);
                                       markProjectDirty();
                                     } catch (...) { triggerToast("bitrate: invalid"); }
                                   });
              break;
            // ── Destination presets ────────────────────────────────────────
            //
            // These set the ingest URL, the keyframe interval and a starting
            // bitrate TOGETHER, because they are only correct together: a GOP
            // the service will not accept is refused with a message that
            // rarely mentions the GOP. Both of these want two seconds, and
            // YouTube will not take more than four.
            //
            // The stream KEY is never touched. It is the one thing that is
            // yours, it is a secret, and a preset that cleared it would be a
            // preset that silently unpublished your stream.
            case kStreamFieldPresetYouTube:
            case kStreamFieldPresetTwitch:
            case kStreamFieldPresetCustom: {
              OutputTarget& target = project_.outputs[outIdx];
              if (field == kStreamFieldPresetYouTube) {
                target.streamProtocol = "rtmps";
                target.streamUrl = "rtmps://a.rtmp.youtube.com/live2";
                target.streamKeyframeSeconds = 2;
                target.streamBitrateKbps = 6000;
                triggerToast("YouTube: paste your stream key next");
              } else if (field == kStreamFieldPresetTwitch) {
                target.streamProtocol = "rtmp";
                // The ingest hostname is regional; this is the one Twitch
                // hands out as the default, and it redirects.
                target.streamUrl = "rtmp://live.twitch.tv/app";
                target.streamKeyframeSeconds = 2;
                target.streamBitrateKbps = 6000;
                triggerToast("Twitch: paste your stream key next");
              } else {
                target.streamProtocol = "rtmp";
                target.streamUrl.clear();
                triggerToast("custom: set your own server and key");
              }
              // The whole lot is baked into the encoder command line, so a
              // live stream has to be re-dialled to pick any of it up.
              stopOutputStream(outIdx);
              markProjectDirty();
              break;
            }
            case kStreamFieldAudioBitrate:
              openInlineTextEditor("settings.stream_abr_" + protoId, "Audio bitrate",
                                   "kbps (32-512; 160 is a sane default)",
                                   std::to_string(st.streamAudioBitrateKbps),
                                   [this, outIdx](const std::string& v) {
                                     try {
                                       project_.outputs[outIdx].streamAudioBitrateKbps =
                                         std::clamp(std::stoi(trim(v)), 32, 512);
                                       // Restart: the bitrate is baked into the
                                       // encoder command line at spawn.
                                       stopOutputStream(outIdx);
                                       markProjectDirty();
                                     } catch (...) { triggerToast("audio bitrate: invalid"); }
                                   });
              break;
            case kStreamFieldKeyframe:
              openInlineTextEditor("settings.stream_gop_" + protoId, "Keyframe interval",
                                   "seconds (1-10; most platforms want 2)",
                                   std::to_string(st.streamKeyframeSeconds),
                                   [this, outIdx](const std::string& v) {
                                     try {
                                       project_.outputs[outIdx].streamKeyframeSeconds =
                                         std::clamp(std::stoi(trim(v)), 1, 10);
                                       stopOutputStream(outIdx);
                                       markProjectDirty();
                                     } catch (...) { triggerToast("keyframe: invalid"); }
                                   });
              break;
            case kStreamFieldSrtLatency:
              openInlineTextEditor("settings.srt_latency", "SRT latency",
                                   "milliseconds (20-8000; ~4x your RTT)",
                                   std::to_string(st.srtLatencyMs),
                                   [this, outIdx](const std::string& v) {
                                     try {
                                       project_.outputs[outIdx].srtLatencyMs =
                                         std::clamp(std::stoi(trim(v)), 20, 8000);
                                       stopOutputStream(outIdx);
                                       markProjectDirty();
                                     } catch (...) { triggerToast("latency: invalid"); }
                                   });
              break;
            case kStreamFieldSrtPassphrase:
              openInlineTextEditor("settings.srt_passphrase", "SRT passphrase",
                                   "10-79 characters, or empty for none",
                                   trim(st.srtPassphrase),
                                   [this, outIdx](const std::string& v) {
                                     std::string p = trim(v);
                                     project_.outputs[outIdx].srtPassphrase = p;
                                     if (!p.empty() && p.size() < 10) {
                                       triggerToast("srt: passphrase needs 10+ characters");
                                     }
                                     stopOutputStream(outIdx);
                                     markProjectDirty();
                                   });
              break;
            case kStreamFieldSrtStreamId:
              openInlineTextEditor("settings.srt_streamid", "SRT stream ID",
                                   "Routing hint for the receiver", trim(st.srtStreamId),
                                   [this, outIdx](const std::string& v) {
                                     project_.outputs[outIdx].srtStreamId = trim(v);
                                     stopOutputStream(outIdx);
                                     markProjectDirty();
                                   });
              break;
            case kStreamFieldSrtMode:
              st.srtMode = (st.srtMode == "listener") ? "caller" : "listener";
              stopOutputStream(outIdx);
              triggerToast("srt mode: " + st.srtMode);
              break;
            default:
              break;
          }
          markProjectDirty();
        }
      } else if (sb.action == kSettingsActionLtcOutToggle) {
        project_.ltcOutputEnabled = !project_.ltcOutputEnabled;
        if (!project_.ltcOutputEnabled) {
          stopLtcOutput();
          triggerToast("ltc out: off");
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionLtcOutFps) {
        // The four rates a rig actually runs at.
        static const std::vector<std::pair<std::string, std::string>> kRates {
          {"24", "24 fps (film)"}, {"25", "25 fps (PAL/EBU)"},
          {"29.97", "29.97 fps (NTSC)"}, {"30", "30 fps"}
        };
        openDropdown("settings.ltc_fps", sb.rect, kRates,
                     fmtFloat(project_.ltcOutputFps, 2),
                     [this](const std::string& value) {
                       try {
                         project_.ltcOutputFps = std::clamp(std::stod(value), 23.0, 60.0);
                         stopLtcOutput();  // re-open at the new rate
                         markProjectDirty();
                       } catch (...) { triggerToast("ltc fps: invalid"); }
                     });
      } else if (sb.action == kSettingsActionLtcOutDevice) {
        // Same device list the decks use, plus an explicit default entry.
        // outputAudioDeviceChoices() already yields "" first for the default.
        std::vector<std::pair<std::string, std::string>> choices;
        for (const auto& name : outputAudioDeviceChoices()) {
          choices.push_back({name, name.empty() ? std::string("(system default)") : name});
        }
        openDropdown("settings.ltc_device", sb.rect, choices,
                     project_.ltcOutputDeviceName,
                     [this](const std::string& value) {
                       project_.ltcOutputDeviceName = value;
                       stopLtcOutput();
                       markProjectDirty();
                     });
      } else if (sb.action == kSettingsActionLtcOutChannel) {
        std::vector<std::pair<std::string, std::string>> choices;
        const int count = std::clamp(project_.ltcOutputChannelCount, 1, 8);
        for (int i = 0; i < count; ++i) {
          choices.push_back({std::to_string(i),
                             "Channel " + std::to_string(i + 1) +
                             (i == 0 ? " (L)" : (i == 1 ? " (R)" : ""))});
        }
        openDropdown("settings.ltc_channel", sb.rect, choices,
                     std::to_string(project_.ltcOutputChannel),
                     [this](const std::string& value) {
                       try {
                         project_.ltcOutputChannel = std::clamp(std::stoi(value), 0, 7);
                         stopLtcOutput();
                         markProjectDirty();
                       } catch (...) {}
                     });
      } else if (sb.action == kSettingsActionLtcOutChannelCount) {
        std::vector<std::pair<std::string, std::string>> choices;
        for (int n : {1, 2, 4, 6, 8}) {
          choices.push_back({std::to_string(n), std::to_string(n) + " channels"});
        }
        openDropdown("settings.ltc_channel_count", sb.rect, choices,
                     std::to_string(project_.ltcOutputChannelCount),
                     [this](const std::string& value) {
                       try {
                         project_.ltcOutputChannelCount = std::clamp(std::stoi(value), 1, 8);
                         project_.ltcOutputChannel =
                           std::clamp(project_.ltcOutputChannel, 0,
                                      project_.ltcOutputChannelCount - 1);
                         stopLtcOutput();
                         markProjectDirty();
                       } catch (...) {}
                     });
      } else if (handleSpokenSettingsClick(sb.action, sb.rect)) {
        // the spoken countdown card (app_spoken_countdown.ipp)
      } else if (sb.action == kSettingsActionSt2110Toggle) {
        OutputTarget& output = focusedOutputMutable();
        output.st2110Enabled = !output.st2110Enabled;
        if (!output.st2110Enabled) {
          shutdownOutputSt2110(outputRuntimes_[project_.focusedOutputIndex]);
          triggerToast("st 2110: off");
        } else {
          // Say the caveat at the moment of arming, not only in the section
          // header — this is when it matters.
          triggerToast("st 2110: on (experimental, no PTP lock)", ToastKind::Help, 2600);
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionSt2110AddressPrompt) {
        std::string initial = trim(focusedOutput().st2110Address);
        if (initial.empty()) initial = "239.20.10.1";
        openInlineTextEditor("settings.st2110_address", "ST 2110 Destination",
                             "Multicast group (e.g. 239.20.10.1)", initial,
                             [this](const std::string& value) {
                               OutputTarget& output = focusedOutputMutable();
                               output.st2110Address = trim(value);
                               shutdownOutputSt2110(outputRuntimes_[project_.focusedOutputIndex]);
                               markProjectDirty();
                             });
      } else if (sb.action == kSettingsActionSt2110PortPrompt) {
        openInlineTextEditor("settings.st2110_port", "ST 2110 Port",
                             "Destination UDP port", std::to_string(focusedOutput().st2110Port),
                             [this](const std::string& value) {
                               try {
                                 int port = std::clamp(std::stoi(trim(value)), 1, 65535);
                                 OutputTarget& output = focusedOutputMutable();
                                 output.st2110Port = port;
                                 shutdownOutputSt2110(outputRuntimes_[project_.focusedOutputIndex]);
                                 markProjectDirty();
                               } catch (...) {
                                 triggerToast("st 2110: invalid port");
                               }
                             });
      } else if (sb.action == kSettingsActionSt2110DepthToggle) {
        OutputTarget& output = focusedOutputMutable();
        output.st2110TenBit = !output.st2110TenBit;
        shutdownOutputSt2110(outputRuntimes_[project_.focusedOutputIndex]);
        triggerToast(output.st2110TenBit ? "st 2110: 4:2:2 10-bit" : "st 2110: 4:2:2 8-bit");
        markProjectDirty();
      } else if (sb.action == kSettingsActionSt2110CopySdp) {
        // Until NMOS IS-05 exists the SDP is the ONLY way a receiver learns
        // about this stream, so it has to be reachable from the UI. Clipboard
        // beats a file dialog for something an operator pastes into a device.
        std::string sdp = focusedOutputSt2110Sdp();
        if (SDL_SetClipboardText(sdp.c_str())) {
          triggerToast("st 2110 SDP copied to clipboard", ToastKind::Help, 2600);
        } else {
          triggerToast("st 2110: clipboard unavailable");
        }
      } else if (sb.action == kSettingsActionNmosToggle) {
        project_.nmosEnabled = !project_.nmosEnabled;
        if (!project_.nmosEnabled) {
          shutdownNmosNode();
          triggerToast("nmos: off");
        } else if (!project_.allowRemoteNetwork && !trim(project_.nmosRegistryUrl).empty()) {
          // Say it here, not only in the status line: this is the moment the
          // operator expects the plant to see them.
          triggerToast("nmos: network is LOCAL ONLY - not registering", ToastKind::Help, 3200);
        } else if (!project_.allowRemoteNetwork) {
          // Say it here, not only in the status line: this is the moment the
          // operator expects the plant to see them.
          triggerToast("NMOS: discovery needs the remote network allowed", ToastKind::Help, 3200);
        } else if (trim(project_.nmosRegistryUrl).empty()) {
          triggerToast("nmos: on - searching for a registry (mDNS)", ToastKind::Help, 2800);
        } else {
          triggerToast("nmos: on", ToastKind::Help, 2200);
        }
        markProjectDirty();
        syncNmosNode();   // apply now rather than waiting for the next tick
      } else if (sb.action == kSettingsActionNmosRegistryPrompt) {
        openInlineTextEditor("settings.nmos_registry", "NMOS Registry",
                             "Registry URL (e.g. http://192.168.1.50:8010) - blank for mDNS",
                             trim(project_.nmosRegistryUrl),
                             [this](const std::string& value) {
                               const std::string url = trim(value);
                               // Reject what the client genuinely cannot talk
                               // to, at entry, instead of failing silently in a
                               // background thread the operator never sees.
                               if (!url.empty()) {
                                 std::string host, path;
                                 int port = 0;
                                 if (!deckboy::platform::video::nmosParseUrl(url, host, port, path)) {
                                   triggerToast("nmos: need http://host:port (https not supported)");
                                   return;
                                 }
                               }
                               project_.nmosRegistryUrl = url;
                               markProjectDirty();
                               syncNmosNode();
                             });
      } else if (sb.action == kSettingsActionNmosPortPrompt) {
        openInlineTextEditor("settings.nmos_port", "NMOS Node Port",
                             "Port the Node + Connection API serve on",
                             std::to_string(project_.nmosPort),
                             [this](const std::string& value) {
                               try {
                                 project_.nmosPort = std::clamp(std::stoi(trim(value)), 1, 65535);
                                 markProjectDirty();
                                 syncNmosNode();
                               } catch (...) {
                                 triggerToast("nmos: invalid port");
                               }
                             });
      } else if (sb.action == kSettingsActionNmosInterfacePrompt) {
        openInlineTextEditor("settings.nmos_interface", "NMOS Interface Name",
                             "NIC name reported in interface_bindings (e.g. eth0)",
                             trim(project_.nmosInterfaceName),
                             [this](const std::string& value) {
                               project_.nmosInterfaceName = trim(value);
                               markProjectDirty();
                               syncNmosNode();
                             });
      } else if (sb.action == kSettingsActionNmosShowUrl) {
        const std::string url = nmosNode_.nodeApiUrl();
        if (url.empty()) {
          triggerToast("nmos: node not running");
        } else if (SDL_SetClipboardText(url.c_str())) {
          triggerToast("nmos node URL copied: " + url, ToastKind::Help, 2800);
        } else {
          triggerToast("nmos: clipboard unavailable");
        }
      } else if (sb.action == kSettingsActionDefaultsSave) {
        saveShowDefaults();
      } else if (sb.action == kSettingsActionDefaultsReset) {
        resetShowDefaults();
      } else if (sb.action == kSettingsActionDeskSettingsReset) {
        resetDeskSettings();
      } else if (sb.action == kSettingsActionOutputLimiterToggle) {
        const std::string device = deckLimiterDeviceName(project_.focusedDeckIndex);
        const OutputLimiterSetting* current = outputLimiterSetting(device);
        const bool on = !(current && current->enabled);
        setOutputLimiter(device, on, std::nullopt);
        triggerToast(std::string(on ? "limiter on: " : "limiter off: ") +
                     (device.empty() ? std::string("the system output") : device));
      } else if (sb.action == kSettingsActionOutputLimiterCeilingDec ||
                 sb.action == kSettingsActionOutputLimiterCeilingInc) {
        const std::string device = deckLimiterDeviceName(project_.focusedDeckIndex);
        const OutputLimiterSetting* current = outputLimiterSetting(device);
        const double step = sb.action == kSettingsActionOutputLimiterCeilingDec ? -0.5 : 0.5;
        setOutputLimiter(device, std::nullopt, (current ? current->ceilingDb : -1.0) + step);
      } else if (sb.action >= kSettingsActionOutputFxRowBase &&
                 sb.action < kSettingsActionOutputFxRowBase + 4 * kSettingsActionOutputFxRowStride) {
        static_assert(kMaxOutputEffects == 4, "the OUTPUT EFFECTS row block is four rows wide");
        const int rel = sb.action - kSettingsActionOutputFxRowBase;
        const auto index = static_cast<std::size_t>(rel / kSettingsActionOutputFxRowStride);
        const int which = rel % kSettingsActionOutputFxRowStride;   // 0: -, 1: +, 2: remove
        editOutputBus(deckLimiterDeviceName(project_.focusedDeckIndex), [&](OutputLimiterSetting& setting) {
          if (index >= setting.effects.size()) return;
          if (which == 2) {
            setting.effects.erase(setting.effects.begin() + static_cast<std::ptrdiff_t>(index));
            return;
          }
          deckboy::audiofx::AudioEffect& fx = setting.effects[index];
          const float step = outputEffectStep(fx.kind);
          fx.paramA = std::clamp(fx.paramA + (which == 0 ? -step : step), 0.0f, 1.0f);
        });
      } else if (sb.action == kSettingsActionOutputFxAdd) {
        const std::string device = deckLimiterDeviceName(project_.focusedDeckIndex);
        const OutputLimiterSetting* current = outputLimiterSetting(device);
        if (current && current->effects.size() >= kMaxOutputEffects) {
          triggerToast("four effects at most on one device: remove one first");
          return;
        }
        std::vector<std::pair<std::string, std::string>> choices;
        for (const auto kind : kOutputEffectKinds) {
          choices.emplace_back(deckboy::audiofx::audioEffectToken(kind), deckboy::audiofx::audioEffectLabel(kind));
        }
        openDropdown("settings.output_fx_add", sb.rect, choices, std::string(),
                     [this, device](const std::string& token) {
                       const auto kind = deckboy::audiofx::audioEffectKindFromToken(token);
                       editOutputBus(device, [kind](OutputLimiterSetting& setting) {
                         if (setting.effects.size() < kMaxOutputEffects) {
                           setting.effects.push_back(deckboy::audiofx::audioEffectDefaults(kind));
                         }
                       });
                       triggerToast(std::string(deckboy::audiofx::audioEffectLabel(kind)) + " on " +
                                    (device.empty() ? std::string("the system output") : device));
                     });
        return;
      } else if (sb.action == kSettingsActionOutputFxBypass) {
        const std::string device = deckLimiterDeviceName(project_.focusedDeckIndex);
        bool nowBypassed = false;
        editOutputBus(device, [&](OutputLimiterSetting& setting) {
          setting.bypassAll = !setting.bypassAll;
          nowBypassed = setting.bypassAll;
        });
        triggerToast(nowBypassed ? "output effects bypassed: no effect and no limit on this device"
                                 : "output effects back in",
                     nowBypassed ? ToastKind::Warning : ToastKind::Help,
                     nowBypassed ? kToastReadableMs : 1200);
      } else if (sb.action >= kSettingsActionNamedOutputRowBase &&
                 sb.action < kSettingsActionNamedOutputRowBase + 16 * 6) {
        // A named output's row: name, interface, channel - and +, pair, remove.
        static_assert(kMaxNamedAudioOutputs == 16, "the OUTPUTS row block is sixteen rows of six");
        const int row = (sb.action - kSettingsActionNamedOutputRowBase) / 6;
        const int part = (sb.action - kSettingsActionNamedOutputRowBase) % 6;
        if (row >= static_cast<int>(project_.namedAudioOutputs.size())) return;
        const std::string name = project_.namedAudioOutputs[static_cast<std::size_t>(row)].name;
        if (part == 0) {
          openInlineTextEditor("settings.named_output_name", "Output name",
                               "what the patch and the cues call it (FOH, SUB, PRESS FEED)", name,
                               [this, name](const std::string& value) {
                                 const std::string why = renameNamedOutput(name, value);
                                 triggerToast(why.empty() ? name + " is now " + cleanAudioOutputName(value) : why);
                               });
          return;
        }
        if (part == 1) {
          auto choices = audioOutputDeviceDropdownChoices();
          for (auto& choice : choices) {
            if (choice.first.empty()) choice.second = "system output";
          }
#if defined(DECKBOY_HAS_ASIO)
          if (!project_.asioDriverName.empty()) {
            const std::string asio = std::string(kAsioDevicePrefix) + project_.asioDriverName;
            choices.emplace_back(asio, asio);
          }
#endif
          openDropdown("settings.named_output_device", sb.rect, choices,
                       project_.namedAudioOutputs[static_cast<std::size_t>(row)].deviceName,
                       [this, name](const std::string& value) {
                         for (NamedAudioOutput& named : project_.namedAudioOutputs) {
                           if (named.name == name) named.deviceName = value;
                         }
                         markProjectDirty();
                         triggerToast(name + " on " + (value.empty() ? std::string("the system output") : value));
                       });
          return;
        }
        NamedAudioOutput& named = project_.namedAudioOutputs[static_cast<std::size_t>(row)];
        if (part == 2 || part == 3) {
          // A pair steps a pair at a time: 1-2, 3-4, 5-6.
          const int step = part == 2 ? -named.width : named.width;
          named.firstChannel = std::clamp(named.firstChannel + step, 1, kMaxAudioOutputs - named.width + 1);
        } else if (part == 4) {
          named.width = named.width >= 2 ? 1 : 2;
        } else {
          removeNamedOutput(name);
          triggerToast(name + " removed, and its crosspoints with it");
          return;
        }
        markProjectDirty();
        triggerToast(named.name + ": " + namedOutputChannelsLabel(named));
      } else if (sb.action == kSettingsActionNamedOutputAdd) {
        // OUT n, on the interface the focused playlist plays to, on the next
        // pair after anything already named there.
        const std::string device = focusedDeck().audioOutputDeviceName;
        int next = 1;
        for (const NamedAudioOutput& named : project_.namedAudioOutputs) {
          if (named.deviceName == device) next = std::max(next, named.firstChannel + named.width);
        }
        int n = static_cast<int>(project_.namedAudioOutputs.size()) + 1;
        while (namedAudioOutput("OUT " + std::to_string(n))) ++n;
        const std::string why = addNamedOutput("OUT " + std::to_string(n), device, next, 2);
        triggerToast(why.empty() ? "OUT " + std::to_string(n) + " added: click its name to rename it" : why);
      } else if (sb.action >= kSettingsActionPatchCellBase &&
                 sb.action < kSettingsActionPatchCellBase + 16 * 16) {
        // A crosspoint, from a click that came some other way than the mouse
        // (the press itself is taken by beginPatchScrub, for the drag).
        static_assert(kMaxDecks * kMaxNamedAudioOutputs == 16 * 16, "the PATCH block is 16 playlists by 16 outputs");
        cyclePatchCell((sb.action - kSettingsActionPatchCellBase) / kMaxNamedAudioOutputs,
                       (sb.action - kSettingsActionPatchCellBase) % kMaxNamedAudioOutputs);
      } else if (sb.action == kSettingsActionUpdateCheckToggle) {
        project_.updateCheckEnabled = !project_.updateCheckEnabled;
        markProjectDirty();
        triggerToast(project_.updateCheckEnabled
                       ? "update: will check at startup"
                       : "update: checking off");
      } else if (sb.action == kSettingsActionUpdateCheckNow) {
        checkForUpdateAsync(/*quiet=*/false);
      } else if (sb.action == kSettingsActionUpdateDownload) {
        downloadAndInstallUpdate();
      } else if (sb.action == kSettingsActionUpdateInstall) {
        if (const std::string why = requestUpdateInstall(); !why.empty()) {
          triggerToast(why);
        }
      } else if (sb.action == kSettingsActionNdiTallyTriggerToggle) {
        project_.ndiTallyTriggerEnabled = !project_.ndiTallyTriggerEnabled;
        markProjectDirty();
        triggerToast(project_.ndiTallyTriggerEnabled
                       ? "ndi tally trigger on -- program tally takes the cue"
                       : "ndi tally trigger off");
      } else if (sb.action == kSettingsActionTallySwitchOffCycle) {
        cycleTallySwitchOffAction();
      } else if (sb.action == kSettingsActionVjModeToggle) {
        // setVjMode does the real work -- it rebuilds the deck layout -- so
        // this only flips the intent and lets that decide what has to happen.
        setVjMode(!project_.vjModeEnabled);
        triggerToast(project_.vjModeEnabled ? "vj mode on" : "vj mode off");
      } else if (sb.action == kSettingsActionOutputTypeCycle) {
        // NAMED, rather than a cycle that shows one at a time. The action id
        // keeps its old name so nothing that already fires it breaks.
        openDropdown(
          "settings.output_type",
          sb.rect,
          {{"window", "PROGRAMME"},
           {"multiview", "MULTIVIEW (every playlist)"},
           {"presenter", "PRESENTER VIEW"},
           {"prompter", "PROMPTER"},
           {"scopes", "SCOPES (picture scopes)"},
           {"stream", "STREAM"}},
          normalizeOutputType(focusedOutput().outputType),
          [this](const std::string& value) {
            if (!setFocusedOutputType(value)) {
              return;
            }
            triggerToast("output shows: " +
                         (value == "presenter" ? std::string("presenter view")
                          : value == "prompter" ? std::string("prompter (the talent's screen)")
                          : value == "multiview" ? std::string("multiview - every playlist")
                          : value == "scopes"   ? std::string("scopes - the picture scopes")
                          : value == "stream"   ? std::string("stream")
                                                : std::string("programme")));
          });
        return;
      } else if (sb.action == kSettingsActionClockCycle) {
        // off -> 24h -> 12h -> analog -> off
        const std::string was =
          project_.clockMode.empty() ? std::string("off") : project_.clockMode;
        if (was == "off") {
          project_.clockMode = "24h";
          triggerToast("clock: 24 hour");
        } else if (was == "24h") {
          project_.clockMode = "12h";
          triggerToast("clock: 12 hour");
        } else if (was == "12h") {
          project_.clockMode = "analog";
          triggerToast("clock: analog");
        } else {
          project_.clockMode = "off";
          triggerToast("clock off");
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionCreaturesToggle) {
        // off -> when idle -> always -> off
        if (!project_.creaturesEnabled) {
          project_.creaturesEnabled = true;
          project_.creaturesWhileLive = false;
          triggerToast("creatures: when idle");
        } else if (!project_.creaturesWhileLive) {
          project_.creaturesWhileLive = true;
          triggerToast("creatures: always, even during a show");
        } else {
          project_.creaturesEnabled = false;
          project_.creaturesWhileLive = false;
          triggerToast("creatures off");
        }
        markProjectDirty();
      } else if (sb.action == kSettingsActionSplashToggle) {
        const bool wasOn = project_.splashCharacter != "none";
        project_.splashCharacter = wasOn ? "none" : "deckbot";
        refreshSplashAsset();
        triggerToast(wasOn ? "splash off" : "splash on");
        markProjectDirty();
      } else if (sb.action == kSettingsActionBeastModeToggle) {
        project_.beastMode = !project_.beastMode;
        triggerToast(project_.beastMode ? "beast mode on" : "beast mode off");
        markProjectDirty();
      } else if (sb.action == kSettingsActionUiScaleDropdown) {
        // AUTO FIRST, because it is the right answer on a machine whose
        // desktop is already scaled -- which is most of them now. The explicit
        // sizes stay for a desk that wants to disagree with its own OS, which
        // is a legitimate thing to want on a stage.
        char autoLabel[64];
        snprintf(autoLabel, sizeof(autoLabel), "auto  (desktop is %.2fx)",
                 desktopUiScale());
        std::vector<std::pair<std::string, std::string>> choices = {
          {"0", autoLabel},
          {"1.00", "1.00x  (default 1080p)"},
          {"1.25", "1.25x  (large desktop)"},
          {"1.50", "1.50x  (4K desktop)"},
          {"2.00", "2.00x  (Pocket 3 / 4K small)"},
        };
        char current[16];
        if (project_.uiScale > 0.01) {
          snprintf(current, sizeof(current), "%.2f", project_.uiScale);
        } else {
          snprintf(current, sizeof(current), "0");
        }
        openDropdown("settings.ui_scale", sb.rect, choices, current,
          [this](const std::string& value) {
            double v = 1.0;
            try { v = std::stod(value); } catch (...) {}
            // 0 is the sentinel for "follow the desktop"; anything else is an
            // explicit choice and is clamped to something legible.
            project_.uiScale = (v < 0.01) ? 0.0 : std::clamp(v, 0.75, 3.0);
            applyUiScale();
            char msg[64];
            if (project_.uiScale < 0.01) {
              snprintf(msg, sizeof(msg), "ui scale: auto (%.2fx)", effectiveUiScale());
            } else {
              snprintf(msg, sizeof(msg), "ui scale: %.2fx", project_.uiScale);
            }
            triggerToast(msg);
            markProjectDirty();
          });
      } else if (sb.action == kSettingsActionPocket3Preset) {
        // Toggle the Pocket 3 preset on/off. Currently bundles:
        //   - uiScale flip between 1.0 and 2.0
        //   - interactionMode flip between "mouse" and "touch" (skips hover
        //     affordances that don't translate to a tap-only input model)
        // Any future tap-friendly layout tweaks should land in this block so
        // one click flips the whole ergonomic profile in lockstep.
        bool active = std::abs(project_.uiScale - 2.0) < 0.01 &&
                      project_.interactionMode == "touch";
        if (active) {
          project_.uiScale = 1.0;
          project_.interactionMode = "mouse";
        } else {
          project_.uiScale = 2.0;
          project_.interactionMode = "touch";
        }
        applyUiScale();
        triggerToast(active ? "pocket 3 preset: off" : "pocket 3 preset: on");
        markProjectDirty();
      } else if (sb.action == kSettingsActionOutputAdvancedToggle) {
        videoOutputsAdvanced_ = !videoOutputsAdvanced_;
      } else if (sb.action == kSettingsActionOutputToggle) {
        toggleFocusedOutputEnabled();
      } else if (sb.action == kSettingsActionOutputDisplayPrev) {
        cycleOutputDisplay(-1);
      } else if (sb.action == kSettingsActionOutputDisplayNext) {
        cycleOutputDisplay(1);
      } else if (sb.action == kSettingsActionOutputDisplayRescan) {
        // Manual RESCAN is the operator saying "put the outputs back where
        // they belong" — force the re-home even when the fingerprints match.
        refreshDisplayTopology(true, true);
      } else if (sb.action == kSettingsActionOutputDisplayDropdown) {
        openDropdown(
          "settings.output_display",
          sb.rect,
          outputDisplayDropdownChoices(),
          focusedOutput().noScreen ? std::string("none") : std::to_string(outputDisplayIndex(project_.focusedOutputIndex)),
          [this](const std::string& value) {
            if (value == "none") {
              setFocusedOutputNoScreen(true);
              return;
            }
            try {
              int displayIndex = std::stoi(trim(value));
              if (displayIndex >= 0) {
                setOutputDisplayIndex(displayIndex);
              }
            } catch (...) {
            }
          });
        return;
      } else if (sb.action >= kSettingsActionOutputDisplaySelectBase &&
                 sb.action < kSettingsActionOutputDisplaySelectBase + 32) {
        int selectedDisplay = sb.action - kSettingsActionOutputDisplaySelectBase;
        setOutputDisplayIndex(selectedDisplay);
      } else if (sb.action == kSettingsActionAudioInputGainDec) {
        project_.audioInputGainDb = std::clamp(project_.audioInputGainDb - 1.0, -40.0, 40.0);
        project_.audioInputClipLatch = false;  // CLIP says "at this gain"
        markProjectDirty();
        return;
      } else if (sb.action == kSettingsActionAudioInputGainInc) {
        project_.audioInputGainDb = std::clamp(project_.audioInputGainDb + 1.0, -40.0, 40.0);
        project_.audioInputClipLatch = false;  // CLIP says "at this gain"
        markProjectDirty();
        return;
      } else if (sb.action == kSettingsActionAudioInputClipClear) {
        project_.audioInputClipLatch = false;
        triggerToast("clip cleared");
        return;
      } else if (sb.action == kSettingsActionAudioInputMono) {
        project_.audioInputMono = !project_.audioInputMono;
        markProjectDirty();
        triggerToast(project_.audioInputMono ? "input: mono (summed)" : "input: stereo");
        return;
      } else if (sb.action == kSettingsActionAudioInputToProgram) {
        project_.audioInputToProgram = !project_.audioInputToProgram;
        markProjectDirty();
        triggerToast(project_.audioInputToProgram
          ? "mic mixed into recording"
          : "mic not recorded");
        return;
      } else if (sb.action == kSettingsActionAudioInputDropdown) {
        openDropdown(
          "settings.audio_input",
          sb.rect,
          audioInputDeviceDropdownChoices(),
          project_.audioInputEnabled ? project_.audioInputDeviceName
                                     : std::string("__off__"),
          [this](const std::string& value) {
            if (value == "__off__") {
              project_.audioInputEnabled = false;
              stopAudioInput();
              triggerToast("audio input off");
            } else {
              project_.audioInputDeviceName = value;
              project_.audioInputEnabled = true;
              if (!startAudioInput()) project_.audioInputEnabled = false;
            }
            markProjectDirty();
          });
        return;
      } else if (sb.action == kSettingsActionAsioDropdown) {
        openDropdown(
          "settings.asio",
          sb.rect,
          asioDriverDropdownChoices(),
          project_.asioDriverName,
          [this](const std::string& value) {
            project_.asioDriverName = value;
            markProjectDirty();
            if (value.empty()) {
              disarmAsioOutput("system audio");
            } else if (!armAsioOutput(value, project_.asioChannels)) {
              // Failed to open: fall back rather than leaving the operator
              // pointed at a device that is not playing anything.
              project_.asioDriverName.clear();
            }
          });
        return;
      } else if (sb.action == kSettingsActionOutputStreamProtocolDropdown) {
        openDropdown(
          "settings.stream_proto",
          sb.rect,
          outputStreamProtocolDropdownChoices(),
          normalizeOutputStreamProtocol(focusedOutput().streamProtocol),
          [this](const std::string& value) {
            setFocusedOutputStreamProtocol(value);
          });
        return;
      } else if (sb.action == kSettingsActionOutputMirrorDropdown) {
        openDropdown(
          "settings.output_mirror",
          sb.rect,
          outputMirrorSourceDropdownChoices(),
          std::to_string(focusedOutput().mirrorSourceOutputIndex),
          [this](const std::string& value) {
            try {
              setFocusedOutputMirrorSource(std::stoi(trim(value)));
            } catch (...) {
              triggerToast("mirror: invalid");
            }
          });
        return;
      } else if (sb.action >= kSettingsActionOutputDisplayFocusBase &&
                 sb.action < kSettingsActionOutputDisplayFocusBase + 64) {
        int displayIndex = sb.action - kSettingsActionOutputDisplayFocusBase;
        setOutputDisplayIndex(displayIndex);
      } else if (sb.action >= kSettingsActionRoutingTableOutputPrevBase &&
                 sb.action < kSettingsActionRoutingTableOutputPrevBase + static_cast<int>(project_.decks.size())) {
        if (project_.decks.empty() || project_.outputs.empty()) {
          return;
        }
        int deckIndex = sb.action - kSettingsActionRoutingTableOutputPrevBase;
        setFocusedDeckIndex(deckIndex);
        int outputCount = static_cast<int>(project_.outputs.size());
        auto primaryOut = primaryOutputIndexForDeck(deckIndex);
        int routeOutput = primaryOut
          ? *primaryOut
          : std::clamp(project_.focusedOutputIndex, 0, outputCount - 1);
        int nextOutput = (routeOutput - 1 + outputCount) % outputCount;
        moveDeckToOutput(deckIndex, nextOutput);
        setFocusedOutputIndex(nextOutput);
      } else if (sb.action >= kSettingsActionRoutingTableOutputNextBase &&
                 sb.action < kSettingsActionRoutingTableOutputNextBase + static_cast<int>(project_.decks.size())) {
        if (project_.decks.empty() || project_.outputs.empty()) {
          return;
        }
        int deckIndex = sb.action - kSettingsActionRoutingTableOutputNextBase;
        setFocusedDeckIndex(deckIndex);
        int outputCount = static_cast<int>(project_.outputs.size());
        auto primaryOut = primaryOutputIndexForDeck(deckIndex);
        int routeOutput = primaryOut
          ? *primaryOut
          : std::clamp(project_.focusedOutputIndex, 0, outputCount - 1);
        int nextOutput = (routeOutput + 1) % outputCount;
        moveDeckToOutput(deckIndex, nextOutput);
        setFocusedOutputIndex(nextOutput);
      } else if (sb.action >= kSettingsActionRoutingTableLayerDecBase &&
                 sb.action < kSettingsActionRoutingTableLayerDecBase + static_cast<int>(project_.decks.size())) {
        if (project_.decks.empty() || project_.outputs.empty()) {
          return;
        }
        int deckIndex = sb.action - kSettingsActionRoutingTableLayerDecBase;
        setFocusedDeckIndex(deckIndex);
        int outputCount = static_cast<int>(project_.outputs.size());
        auto primaryOut = primaryOutputIndexForDeck(deckIndex);
        int routeOutput = primaryOut
          ? *primaryOut
          : std::clamp(project_.focusedOutputIndex, 0, outputCount - 1);
        auto assignmentIndex = assignmentIndexForDeckOutput(deckIndex, routeOutput);
        if (!assignmentIndex) {
          assignDeckToOutput(deckIndex, routeOutput);
          assignmentIndex = assignmentIndexForDeckOutput(deckIndex, routeOutput);
        }
        if (!assignmentIndex) {
          return;
        }
        int currentLayer = 0; // Single-deck: always layer 0
        setDeckOutputAssignmentLayer(deckIndex, routeOutput, currentLayer - 1);
      } else if (sb.action >= kSettingsActionRoutingTableLayerIncBase &&
                 sb.action < kSettingsActionRoutingTableLayerIncBase + static_cast<int>(project_.decks.size())) {
        if (project_.decks.empty() || project_.outputs.empty()) {
          return;
        }
        int deckIndex = sb.action - kSettingsActionRoutingTableLayerIncBase;
        setFocusedDeckIndex(deckIndex);
        int outputCount = static_cast<int>(project_.outputs.size());
        auto primaryOut = primaryOutputIndexForDeck(deckIndex);
        int routeOutput = primaryOut
          ? *primaryOut
          : std::clamp(project_.focusedOutputIndex, 0, outputCount - 1);
        auto assignmentIndex = assignmentIndexForDeckOutput(deckIndex, routeOutput);
        if (!assignmentIndex) {
          assignDeckToOutput(deckIndex, routeOutput);
          assignmentIndex = assignmentIndexForDeckOutput(deckIndex, routeOutput);
        }
        if (!assignmentIndex) {
          return;
        }
        int currentLayer = 0; // Single-deck: always layer 0
        setDeckOutputAssignmentLayer(deckIndex, routeOutput, currentLayer + 1);
      } else if (sb.action >= kSettingsActionRoutingTableAssignToggleBase &&
                 sb.action < kSettingsActionRoutingTableAssignToggleBase + static_cast<int>(project_.decks.size())) {
        if (project_.decks.empty() || project_.outputs.empty()) {
          return;
        }
        int deckIndex = sb.action - kSettingsActionRoutingTableAssignToggleBase;
        setFocusedDeckIndex(deckIndex);
        int outputCount = static_cast<int>(project_.outputs.size());
        auto primaryOut = primaryOutputIndexForDeck(deckIndex);
        int routeOutput = primaryOut
          ? *primaryOut
          : std::clamp(project_.focusedOutputIndex, 0, outputCount - 1);
        auto assignmentIndex = assignmentIndexForDeckOutput(deckIndex, routeOutput);
        if (assignmentIndex) {
          unassignDeckFromOutput(deckIndex, routeOutput);
        } else {
          assignDeckToOutput(deckIndex, routeOutput);
        }
      } else if (sb.action == kSettingsActionRoutingLayerDec ||
                 sb.action == kSettingsActionRoutingLayerInc) {
        int deckIndex = std::clamp(project_.focusedDeckIndex, 0, std::max(0, static_cast<int>(project_.decks.size()) - 1));
        int outputIndex = std::clamp(project_.focusedOutputIndex, 0, std::max(0, static_cast<int>(project_.outputs.size()) - 1));
        auto assignmentIndex = assignmentIndexForDeckOutput(deckIndex, outputIndex);
        if (!assignmentIndex) {
          triggerToast("assign route first");
        } else {
          int currentLayer = 0; // Single-deck: always layer 0
          bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
          bool ctrlHeld = deckboyShortcutHeld(SDL_GetModState());
          int step = ctrlHeld ? 10 : 1;
          int delta = (sb.action == kSettingsActionRoutingLayerDec) ? -step : step;
          if (shiftHeld) {
            delta = -delta;
          }
          setDeckOutputAssignmentLayer(deckIndex, outputIndex, currentLayer + delta);
        }
      } else if (sb.action == kSettingsActionRoutingAssignToggle) {
        int deckIndex = std::clamp(project_.focusedDeckIndex, 0, std::max(0, static_cast<int>(project_.decks.size()) - 1));
        int outputIndex = std::clamp(project_.focusedOutputIndex, 0, std::max(0, static_cast<int>(project_.outputs.size()) - 1));
        auto assignmentIndex = assignmentIndexForDeckOutput(deckIndex, outputIndex);
        if (assignmentIndex) {
          unassignDeckFromOutput(deckIndex, outputIndex);
        } else {
          assignDeckToOutput(deckIndex, outputIndex);
        }
      } else if (sb.action == kSettingsActionRoutingModeToggle) {
        routingMoveMode_ = !routingMoveMode_;
        triggerToast(std::string("routing mode: ") + (routingMoveMode_ ? "Move" : "Add"));
        playUiSound(UiSoundEffect::Toggle);
      } else if (sb.action >= kSettingsActionRoutingDeckFocusBase &&
                 sb.action < kSettingsActionRoutingDeckFocusBase + static_cast<int>(project_.decks.size())) {
        int deckIndex = sb.action - kSettingsActionRoutingDeckFocusBase;
        setFocusedDeckIndex(deckIndex);
      } else if (sb.action >= kSettingsActionRoutingOutputFocusBase &&
                 sb.action < kSettingsActionRoutingOutputFocusBase + static_cast<int>(project_.outputs.size())) {
        int outputIndex = sb.action - kSettingsActionRoutingOutputFocusBase;
        setFocusedOutputIndex(outputIndex);
      } else if (sb.action >= kSettingsActionRoutingCellBase) {
        int packed = sb.action - kSettingsActionRoutingCellBase;
        int deckIndex = packed / kSettingsActionRoutingCellStride;
        int outputIndex = packed % kSettingsActionRoutingCellStride;
        if (deckIndex >= 0 && deckIndex < static_cast<int>(project_.decks.size()) &&
            outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size())) {
          setFocusedDeckIndex(deckIndex);
          setFocusedOutputIndex(outputIndex);
          auto assignmentIndex = assignmentIndexForDeckOutput(deckIndex, outputIndex);
          bool shiftHeld = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
          bool ctrlHeld = deckboyShortcutHeld(SDL_GetModState());
          if (routingMoveMode_) {
            if (assignmentIndex) {
              int currentLayer = 0; // Single-deck: always layer 0
              int step = ctrlHeld ? 10 : 1;
              int delta = shiftHeld ? -step : step;
              setDeckOutputAssignmentLayer(deckIndex, outputIndex, currentLayer + delta);
            } else {
              moveDeckToOutput(deckIndex, outputIndex);
            }
          } else {
            if (assignmentIndex) {
              if (shiftHeld || ctrlHeld) {
                int currentLayer = 0; // Single-deck: always layer 0
                int step = ctrlHeld ? 10 : 1;
                int delta = shiftHeld ? -step : step;
                setDeckOutputAssignmentLayer(deckIndex, outputIndex, currentLayer + delta);
              } else {
                unassignDeckFromOutput(deckIndex, outputIndex);
              }
            } else {
              assignDeckToOutput(deckIndex, outputIndex);
            }
          }
        }
      } else if (sb.action >= kSettingsActionVideoSubTabBase &&
                 sb.action < kSettingsActionVideoSubTabBase + 5) {
        settingsVideoSubTab_ = sb.action - kSettingsActionVideoSubTabBase;
        // Each sub-tab is a different height, so a scroll carried over from
        // the last one lands somewhere arbitrary in this one.
        settingsVideoScroll_ = 0;
        settingsVideoScrollMax_ = 0;
      } else if (sb.action == kSettingsActionAboutVersion) {
        const Uint64 now = SDL_GetTicks();
        if (now - aboutVersionLastClickMs_ > 1500) aboutVersionClicks_ = 0;
        aboutVersionLastClickMs_ = now;
        if (++aboutVersionClicks_ >= 3) {
          aboutVersionClicks_ = 0;
          aboutSwingStartMs_ = now == 0 ? 1 : now;
        }
      } else if (sb.action == kSettingsActionReportProblem) {
        // GitHub's own "new issue" page IS the consent screen: this only
        // ever opens a browser tab. Nothing leaves the machine until the
        // operator reviews the pre-filled report -- free to edit or delete
        // any of it -- and presses Submit there themselves.
        const auto urlEncode = [](const std::string& s) {
          static const char* hex = "0123456789ABCDEF";
          std::string out;
          out.reserve(s.size() * 3);
          for (unsigned char c : s) {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
              out += static_cast<char>(c);
            } else {
              out += '%';
              out += hex[(c >> 4) & 0xF];
              out += hex[c & 0xF];
            }
          }
          return out;
        };
        const std::string platformName =
#if defined(_WIN32)
            "Windows x64";
#elif defined(__APPLE__)
            "macOS";
#else
            "Linux";
#endif
        std::error_code ec;
        // ONE FILE, MADE FOR THEM (James 12-16: "the process should be
        // automated and idiot proof"). Asking someone to find a hidden folder,
        // pick two logs and zip them lost the first person who needed it.
        // The report is plain text, so they can open it and see exactly what
        // they would share; it goes on the Desktop and is shown selected, and
        // the browser form says to drag it in. Nothing is sent from here.
        const std::string diagnostics =
            "- Deckboy: " + std::string(kAppVersionTag) + " (" + std::string(__DATE__) + " build)\n"
            "- Platform: " + platformName + "\n"
            "- Renderer: " + deckboyLastRendererDriver() + "\n"
            "- Log folder: " + Paths::stateDir().string() + "\n";
        std::string reportName;
        {
          const std::time_t now = std::time(nullptr);
          std::tm local {};
#if defined(_WIN32)
          localtime_s(&local, &now);
#else
          localtime_r(&now, &local);
#endif
          char stamp[32];
          std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H%M", &local);
          reportName = std::string("Deckboy report ") + stamp + ".txt";
        }
        std::string reportPath;
        std::string keyLines;
        {
          // The end of a log is this session, which is what matters; 3 MB of
          // each keeps the file well inside GitHub's 25 MB attachment limit.
          auto tail = [&](const fs::path& file, std::uintmax_t keep) {
            std::error_code sizeEc;
            const std::uintmax_t size = fs::file_size(file, sizeEc);
            if (sizeEc) return std::string("(not there)\n");
            std::ifstream in(file, std::ios::binary);
            if (size > keep) in.seekg(static_cast<std::streamoff>(size - keep));
            std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (size > keep) {
              const std::size_t line = text.find('\n');
              if (line != std::string::npos) text.erase(0, line + 1);   // start on a whole line
            }
            return text;
          };
          std::ostringstream report;
          report << "Deckboy problem report\n"
                 << "Open this file to see everything in it. Remove anything private before you share it.\n\n"
                 << diagnostics << "\n";
          const fs::path state = Paths::stateDir();
          const std::string crashLog = tail(state / "deckboy-crash.log", 1u << 20);
          const std::string showLog = tail(state / "deckboy-show.log", 3u << 20);
          const std::string renderLog = tail(state / "deckboy-render.log", 3u << 20);
          report << "==== deckboy-crash.log ====\n" << crashLog << "\n";
          report << "==== deckboy-show.log (the end) ====\n" << showLog << "\n";
          report << "==== deckboy-render.log (the end) ====\n" << renderLog << "\n";
          // THE LINES THAT USUALLY SAY WHAT WENT WRONG, for the form itself,
          // so that pressing Submit already sends something useful and the
          // file is only needed when more is asked for. The newest first
          // fill a budget a browser address can carry (GitHub's form is
          // opened from a link).
          {
            static const char* kTell[] = {"error", "fail", "warn", "could not", "can't", "cannot", "not found",
                                          "stall", "timeout", "timed out", "capture", "crash", "refused"};
            std::vector<std::string> picked;
            std::size_t budget = 2200;
            for (const std::string* logText : {&renderLog, &showLog, &crashLog}) {
              std::size_t end = logText->size();
              int fromThis = 0;
              while (end > 0 && budget > 0 && fromThis < 25) {
                const std::size_t start = logText->rfind('\n', end - 1);
                const std::size_t from = start == std::string::npos ? 0 : start + 1;
                std::string line = logText->substr(from, end - from);
                end = start == std::string::npos ? 0 : start;
                std::string lower = line;
                for (char& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                bool tells = false;
                for (const char* word : kTell) {
                  if (lower.find(word) != std::string::npos) { tells = true; break; }
                }
                if (!tells || line.empty()) continue;
                if (line.size() > 200) line = line.substr(0, 200) + "...";
                if (line.size() + 1 > budget) break;
                budget -= line.size() + 1;
                picked.push_back(line);
                ++fromThis;
              }
            }
            std::reverse(picked.begin(), picked.end());
            for (const std::string& line : picked) keyLines += line + "\n";
          }
          const std::string text = report.str();
          for (const fs::path& folder : {fs::u8path(deckboy::platform::desktopFolder()), state}) {
            if (folder.empty()) continue;
            const fs::path at = folder / fs::u8path(reportName);
            std::ofstream out(at, std::ios::binary);
            if (!out) continue;
            out.write(text.data(), static_cast<std::streamsize>(text.size()));
            if (out.good()) {
              reportPath = utf8OfPath(at);
              break;
            }
          }
        }
        const std::string body =
            "### What happened\n\n\n"
            "### Steps to reproduce\n\n\n"
            "### Expected behaviour\n\n\n"
            "---\n" +
            (reportPath.empty()
               ? std::string("Please attach deckboy-render.log and deckboy-show.log from the log folder below.\n")
               : "**Drag \"" + reportName + "\" into this box.** Deckboy saved it on your Desktop and showed it "
                 "in a window. It holds the information below and the end of Deckboy's logs; open it first "
                 "if you want to see what you are sharing.\n") +
            "\nDiagnostics (filled in automatically -- edit or remove anything you don't want to share):\n" +
            diagnostics +
            (keyLines.empty() ? std::string()
                              : "\nWhat Deckboy's logs say most recently (errors, warnings, captures):\n```\n" +
                                    keyLines + "```\n");
        const std::string url =
            "https://github.com/Utopian-Academy/Deckboy/issues/new?body=" + urlEncode(body);
        if (!reportPath.empty()) deckboy::platform::revealFileInFileManager(reportPath);
        if (deckboy::platform::openExternalUrl(url)) {
          triggerToast(reportPath.empty()
                         ? std::string("opened github.com in your browser -- nothing is sent "
                                       "until you submit the report there")
                         : deckboy::core::i18n::format("saved {1}: drag it into the report in your browser. "
                                                       "Nothing is sent until you submit it there",
                                                       {reportName}),
                       ToastKind::Help, kToastReadableMs);
        } else {
          triggerToast("couldn't open a browser -- please report at "
                       "github.com/Utopian-Academy/Deckboy/issues");
        }
      }
  }
