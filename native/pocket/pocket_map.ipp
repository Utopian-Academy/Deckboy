// ============================================================================
// pocket_map.ipp -- MAP: the output's area and corner pin.
//
// The output's area of interest (its edges, typed or by remote), the corner
// pin the desk calls output warp, and drawing a picture pinned to it.
//
// Part of class Pocket -- included inside the class body by pocket_main.cpp,
// at the place this code used to stand. Do NOT compile it separately.
// ============================================================================

  // ── MAP: the output's corner pin (the desk's output warp) ──
  //
  // Stored where the desk keeps it, on the show's first output
  // (OutputTarget warpEnabled + four corner offsets IN OUTPUT PIXELS), so a
  // show maps the same on the desk and the phone. The output is drawn
  // through a perspective-correct mesh: the flat picture into one texture,
  // then through the pin into the output.

  OutputTarget& mapOutput() {
    if (show_.outputs.empty()) show_.outputs.resize(1);
    return show_.outputs[0];
  }
  const OutputTarget* mapOutputC() const { return show_.outputs.empty() ? nullptr : &show_.outputs[0]; }

  float& areaEdge(int edge) {
    OutputTarget& output = mapOutput();
    if (edge == 0) return output.aoiLeft;
    if (edge == 1) return output.aoiTop;
    if (edge == 2) return output.aoiRight;
    return output.aoiBottom;
  }

  std::string areaStatus() const {
    const OutputTarget defaults;
    const auto& output = mapOutputC() ? *mapOutputC() : defaults;
    const auto [width, height] = mapOutputSize();
    std::ostringstream result;
    result << std::setprecision(9) << "AREA left=" << output.aoiLeft * width << " top=" << output.aoiTop * height
      << " right=" << output.aoiRight * width << " bottom=" << output.aoiBottom * height
      << " width=" << width << " height=" << height
      << " mirror_h=" << (output.outputFlipHorizontal ? "on" : "off") << " mirror_v=" << (output.outputFlipVertical ? "on" : "off")
      << " turn=" << output.outputOrientationDegrees << " matte=" << output.matteAspect << " opacity=" << output.matteOpacity
      << " delay_ms=" << output.outputDelayMs << " delay_frames=" << areaFrames_.size()
      << " delay_error=" << (areaDelayFailed_ ? "on" : "off");
    return result.str();
  }

  std::string remoteArea(const std::string& arguments) {
    std::istringstream input(arguments);
    std::string command;
    if (!(input >> command)) return "OK " + areaStatus() + "\n";
    command = upper(command);
    auto end = [&] { input >> std::ws; return input.eof(); };
    auto error = [](const std::string& reason) { return "ERR AREA: " + reason + "\n"; };
    // Validate a copy. A bad command cannot change part of the output.
    OutputTarget next = mapOutputC() ? *mapOutputC() : OutputTarget{};
    if (command == "RESET") {
      if (!end()) return error("RESET takes no arguments");
      resetArea();
      return "OK AREA\n";
    }
    if (command == "MIRROR") {
      std::string axis, value;
      if (!(input >> axis >> value) || !end()) return error("MIRROR H|V ON|OFF");
      axis = upper(axis); value = upper(value);
      if ((axis != "H" && axis != "V") || (value != "ON" && value != "OFF")) return error("MIRROR H|V ON|OFF");
      (axis == "H" ? next.outputFlipHorizontal : next.outputFlipVertical) = value == "ON";
    } else if (command == "TURN" || command == "DELAY") {
      int value = 0;
      if (!(input >> value) || !end()) return error("expected one integer");
      if (command == "TURN") {
        if (value != 0 && value != 90 && value != 180 && value != 270) return error("TURN 0|90|180|270");
        next.outputOrientationDegrees = value;
      } else {
        if (value < 0 || value > 5000) return error("DELAY 0-5000 ms");
        next.outputDelayMs = value;
      }
    } else if (command == "MATTE") {
      std::string aspect;
      if (!(input >> aspect)) return error("MATTE needs an aspect or OFF");
      bool found = false;
      for (const char* value : areaMattes()) if (upper(value) == upper(aspect)) { next.matteAspect = value; found = true; }
      if (!found) return error("MATTE OFF|16:9|4:3|2.39:1|1.85:1|1:1|9:16 [opacity 0-1]");
      next.matteOpacity = 1;
      if (!end()) {
        double opacity = 0;
        if (!(input >> opacity) || !end() || !std::isfinite(opacity) || opacity < 0 || opacity > 1) return error("opacity must be 0-1");
        next.matteOpacity = opacity;
      }
    } else {
      std::istringstream edges(arguments);
      double left = 0, top = 0, right = 0, bottom = 0;
      if (!(edges >> left >> top >> right >> bottom)) return error("expected L T R B in output pixels");
      edges >> std::ws;
      if (!edges.eof()) return error("expected exactly four edges");
      const auto [width, height] = mapOutputSize();
      if (!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(right) || !std::isfinite(bottom) ||
          left < 0 || top < 0 || right < 0 || bottom < 0 || left > kAoiMaxEdge * width || right > kAoiMaxEdge * width ||
          top > kAoiMaxEdge * height || bottom > kAoiMaxEdge * height || left + right > width - 1 || top + bottom > height - 1)
        return error("edges must leave at least one pixel and each crop must be at most 99.5 percent");
      next.aoiLeft = static_cast<float>(left / width); next.aoiTop = static_cast<float>(top / height);
      next.aoiRight = static_cast<float>(right / width); next.aoiBottom = static_cast<float>(bottom / height);
    }
    mapOutput() = std::move(next);
    return "OK AREA\n";
  }

  void setAreaEdge(int edge, float value) {
    const auto [width, height] = mapOutputSize();
    const float extent = edge % 2 == 0 ? width : height;
    const float limit = std::max(0.0f, std::min(kAoiMaxEdge, 1.0f - areaEdge((edge + 2) % 4) - 1.0f / std::max(1.0f, extent)));
    areaEdge(edge) = std::clamp(value, 0.0f, limit);
  }

  void resetArea() {
    OutputTarget& output = mapOutput();
    output.aoiLeft = output.aoiTop = output.aoiRight = output.aoiBottom = 0;
    output.outputFlipHorizontal = output.outputFlipVertical = false;
    output.outputOrientationDegrees = 0;
    output.matteAspect = "off";
    output.matteOpacity = 1;
    output.outputDelayMs = 0;
    clearAreaDelay();
  }

  static const std::array<const char*, 7>& areaMattes() {
    static const std::array<const char*, 7> values {"off", "16:9", "4:3", "2.39:1", "1.85:1", "1:1", "9:16"};
    return values;
  }

  void drawAreaPage(float lx, float lw, float& y) {
    const float u = unit_;
    OutputTarget& output = mapOutput();
    const auto [width, height] = mapOutputSize();
    areaBox_ = {lx + 3 * u, y + 2 * u, lw - 6 * u, (lw - 6 * u) * height / std::max(1.0f, width)};
    fillRect(renderer_, kBlack, areaBox_);
    // Show the source here so each handle stays on the edge it crops.
    if (programTex_) SDL_RenderTexture(renderer_, programTex_, nullptr, &areaBox_);
    const SDL_FRect crop {areaBox_.x + output.aoiLeft * areaBox_.w, areaBox_.y + output.aoiTop * areaBox_.h,
      std::max(0.0f, 1 - output.aoiLeft - output.aoiRight) * areaBox_.w,
      std::max(0.0f, 1 - output.aoiTop - output.aoiBottom) * areaBox_.h};
    const float stroke = 0.4f * u;
    fillRect(renderer_, kLight, {crop.x, crop.y, crop.w, stroke});
    fillRect(renderer_, kLight, {crop.x, crop.y + crop.h - stroke, crop.w, stroke});
    fillRect(renderer_, kLight, {crop.x, crop.y, stroke, crop.h});
    fillRect(renderer_, kLight, {crop.x + crop.w - stroke, crop.y, stroke, crop.h});
    y = areaBox_.y + areaBox_.h + 3 * u;
    static const char* labels[] = {"LEFT", "TOP", "RIGHT", "BOTTOM"};
    for (int edge = 0; edge < 4; ++edge) {
      const float extent = edge % 2 == 0 ? width : height;
      NumSpec number;
      number.label = labels[edge]; number.unit = "px"; number.step = 1;
      number.max = std::floor(std::max(0.0f, std::min(kAoiMaxEdge * extent, extent * (1 - areaEdge((edge + 2) % 4)) - 1)));
      number.percentOf = extent;
      number.get = [this, edge, extent] { return static_cast<double>(areaEdge(edge) * extent); };
      number.set = [this, edge, extent](double value) { setAreaEdge(edge, static_cast<float>(value) / std::max(1.0f, extent)); };
      numberRow({lx, y, lw, 8 * u}, number);
      y += 9 * u;
    }
    const float half = (lw - u) / 2;
    button({lx, y, half, 6 * u}, output.outputFlipHorizontal ? "MIRROR H: ON" : "MIRROR H: OFF",
      [this] { mapOutput().outputFlipHorizontal = !mapOutput().outputFlipHorizontal; }, true, output.outputFlipHorizontal);
    button({lx + half + u, y, half, 6 * u}, output.outputFlipVertical ? "MIRROR V: ON" : "MIRROR V: OFF",
      [this] { mapOutput().outputFlipVertical = !mapOutput().outputFlipVertical; }, true, output.outputFlipVertical);
    y += 7 * u;
    button({lx, y, lw, 6 * u}, "TURN: " + std::to_string(output.outputOrientationDegrees),
      [this] { auto& target = mapOutput(); target.outputOrientationDegrees = (target.outputOrientationDegrees + 90) % 360; });
    y += 7 * u;
    button({lx, y, lw, 6 * u}, "MATTE: " + upper(output.matteAspect), [this] {
      const auto& values = areaMattes();
      auto& target = mapOutput();
      std::size_t next = 0;
      for (std::size_t i = 0; i < values.size(); ++i) if (target.matteAspect == values[i]) next = (i + 1) % values.size();
      target.matteAspect = values[next]; target.matteOpacity = 1;
    });
    y += 7 * u;
    NumSpec delay;
    delay.label = "DELAY"; delay.unit = "ms"; delay.max = 5000; delay.step = 1;
    delay.get = [this] { return static_cast<double>(mapOutput().outputDelayMs); };
    delay.set = [this](double value) { mapOutput().outputDelayMs = static_cast<int>(value); };
    numberRow({lx, y, lw, 8 * u}, delay);
    y += 9 * u;
    button({lx, y, lw, 6 * u}, "RESET", [this] { resetArea(); });
    y += 7 * u;
  }

  bool areaDown(float x, float y) {
    if (!menuOpen_ || calcOpen_ || menuTab_ != 11 || areaBox_.w <= 0 || areaBox_.h <= 0 || !inside(menuView_, x, y)) return false;
    const auto& output = mapOutput();
    const float left = areaBox_.x + output.aoiLeft * areaBox_.w;
    const float right = std::max(left, areaBox_.x + (1 - output.aoiRight) * areaBox_.w);
    const float top = areaBox_.y + output.aoiTop * areaBox_.h;
    const float bottom = std::max(top, areaBox_.y + (1 - output.aoiBottom) * areaBox_.h);
    const float reach = 3 * unit_;
    const float distances[] = {
      std::hypot(x - left, y - std::clamp(y, top, bottom)),
      std::hypot(x - std::clamp(x, left, right), y - top),
      std::hypot(x - right, y - std::clamp(y, top, bottom)),
      std::hypot(x - std::clamp(x, left, right), y - bottom)};
    const auto best = std::min_element(std::begin(distances), std::end(distances));
    if (*best > reach) return false;
    areaEdge_ = static_cast<int>(best - distances);
    drag_ = Drag::AreaEdge;
    return true;
  }

  bool warpOn() const {
    const OutputTarget* o = mapOutputC();
    return o && o->warpEnabled &&
           (o->warpTopLeftX != 0 || o->warpTopLeftY != 0 || o->warpTopRightX != 0 || o->warpTopRightY != 0 ||
            o->warpBottomRightX != 0 || o->warpBottomRightY != 0 || o->warpBottomLeftX != 0 || o->warpBottomLeftY != 0);
  }

  // The output's own size in pixels (what the offsets are in): the screen
  // when one is connected, else the program raster.
  std::pair<float, float> mapOutputSize() const {
#if defined(SDL_PLATFORM_ANDROID)
    OutputScreen& out = outputScreen();
    std::lock_guard<std::mutex> hold(out.lock);
    if (out.window && out.width > 0 && out.height > 0) return {static_cast<float>(out.width), static_cast<float>(out.height)};
#endif
    return {static_cast<float>(programW_), static_cast<float>(programH_)};
  }

  float* mapCorner(int k, bool y) {
    OutputTarget& o = mapOutput();
    switch (k) {
      case 0: return y ? &o.warpTopLeftY : &o.warpTopLeftX;
      case 1: return y ? &o.warpTopRightY : &o.warpTopRightX;
      case 2: return y ? &o.warpBottomRightY : &o.warpBottomRightX;
      default: return y ? &o.warpBottomLeftY : &o.warpBottomLeftX;
    }
  }

  // Move one corner by (dx, dy) output pixels -- unless that would fold the
  // picture over itself. A corner pulled past its neighbours (James's phone,
  // 11-20: TR at -1101, +678) makes the four corners cross; the perspective
  // then has no answer and the picture was drawn across the whole phone.
  // The corners must keep a convex shape, at least a little wide.
  bool moveMapCorner(int k, float dx, float dy) {
    float* cx = mapCorner(k, false);
    float* cy = mapCorner(k, true);
    const float ox = *cx, oy = *cy;
    const bool was = mapConvex();   // a show saved folded may still be dragged back
    *cx += dx;
    *cy += dy;
    if (was && !mapConvex()) {
      *cx = ox;
      *cy = oy;
      return false;
    }
    return true;
  }

  bool mapConvex() {
    const auto [ow, oh] = mapOutputSize();
    const auto q = pinnedCorners({0, 0, ow, oh}, 1.0f);
    float sign = 0;
    for (int i = 0; i < 4; ++i) {
      const SDL_FPoint a = q[static_cast<std::size_t>(i)], b = q[static_cast<std::size_t>((i + 1) % 4)], c = q[static_cast<std::size_t>((i + 2) % 4)];
      const float cross = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
      // each turn the same way, and not nearly straight (a sliver is unusable)
      const float len = std::hypot(b.x - a.x, b.y - a.y) * std::hypot(c.x - b.x, c.y - b.y);
      if (len <= 0 || std::fabs(cross) / len < 0.05f) return false;
      if (sign == 0) sign = cross;
      else if ((cross > 0) != (sign > 0)) return false;
    }
    return true;
  }

  // The four corners of `r` with the pin applied, `k` output pixels to one of r's.
  std::array<SDL_FPoint, 4> pinnedCorners(const SDL_FRect& r, float k) {
    std::array<SDL_FPoint, 4> c {SDL_FPoint {r.x, r.y}, SDL_FPoint {r.x + r.w, r.y}, SDL_FPoint {r.x + r.w, r.y + r.h}, SDL_FPoint {r.x, r.y + r.h}};
    if (!mapOutputC() || !mapOutputC()->warpEnabled) return c;
    for (int i = 0; i < 4; ++i) {
      c[static_cast<std::size_t>(i)].x += *mapCorner(i, false) * k;
      c[static_cast<std::size_t>(i)].y += *mapCorner(i, true) * k;
    }
    return c;
  }

  // `tex` (its whole picture) drawn into the quad `q` (TL, TR, BR, BL) through
  // the homography of the unit square onto it: a 16 x 16 mesh, so straight
  // lines stay straight and the picture keeps its perspective.
  void drawPinned(SDL_Texture* tex, const std::array<SDL_FPoint, 4>& q, bool area = false) {
    // unit square -> quad (Heckbert)
    const double x0 = q[0].x, y0 = q[0].y, x1 = q[1].x, y1 = q[1].y, x2 = q[2].x, y2 = q[2].y, x3 = q[3].x, y3 = q[3].y;
    const double sx = x0 - x1 + x2 - x3, sy = y0 - y1 + y2 - y3;
    double a, b, c, d, e, f, g, h;
    if (std::fabs(sx) < 1e-9 && std::fabs(sy) < 1e-9) {
      a = x1 - x0; b = x2 - x1; c = x0; d = y1 - y0; e = y2 - y1; f = y0; g = 0; h = 0;
    } else {
      const double dx1 = x1 - x2, dx2 = x3 - x2, dy1 = y1 - y2, dy2 = y3 - y2;
      const double den = dx1 * dy2 - dx2 * dy1;
      if (std::fabs(den) < 1e-12) return;
      g = (sx * dy2 - dx2 * sy) / den;
      h = (dx1 * sy - sx * dy1) / den;
      a = x1 - x0 + g * x1; b = x3 - x0 + h * x3; c = x0;
      d = y1 - y0 + g * y1; e = y3 - y0 + h * y3; f = y0;
    }
    auto at = [&](double u, double v) {
      const double w = g * u + h * v + 1.0;
      return SDL_FPoint {static_cast<float>((a * u + b * v + c) / w), static_cast<float>((d * u + e * v + f) / w)};
    };
    constexpr int N = 16;
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    v.reserve((N + 1) * (N + 1));
    const SDL_FColor white {1, 1, 1, 1};
    for (int j = 0; j <= N; ++j) {
      for (int i = 0; i <= N; ++i) {
        const double u = static_cast<double>(i) / N, vv = static_cast<double>(j) / N;
        float sampleU = static_cast<float>(u), sampleV = static_cast<float>(vv);
        if (area && mapOutputC()) {
          const auto& output = *mapOutputC();
          if (output.outputOrientationDegrees == 90) { sampleU = static_cast<float>(vv); sampleV = 1 - static_cast<float>(u); }
          else if (output.outputOrientationDegrees == 180) { sampleU = 1 - static_cast<float>(u); sampleV = 1 - static_cast<float>(vv); }
          else if (output.outputOrientationDegrees == 270) { sampleU = 1 - static_cast<float>(vv); sampleV = static_cast<float>(u); }
          if (output.outputFlipHorizontal) sampleU = 1 - sampleU;
          if (output.outputFlipVertical) sampleV = 1 - sampleV;
          sampleU = output.aoiLeft + sampleU * std::max(0.0f, 1 - output.aoiLeft - output.aoiRight);
          sampleV = output.aoiTop + sampleV * std::max(0.0f, 1 - output.aoiTop - output.aoiBottom);
        }
        v.push_back({at(u, vv), white, {sampleU, sampleV}});
      }
    }
    for (int j = 0; j < N; ++j) {
      for (int i = 0; i < N; ++i) {
        const int k = j * (N + 1) + i;
        idx.insert(idx.end(), {k, k + 1, k + N + 1, k + 1, k + N + 2, k + N + 1});
      }
    }
    SDL_RenderGeometry(renderer_, tex, v.data(), static_cast<int>(v.size()), idx.data(), static_cast<int>(idx.size()));
  }

  void drawMapPage(float lx, float lw, float& y) {
    const float u = unit_;
    OutputTarget& o = mapOutput();
    const auto [ow, oh] = mapOutputSize();
    {
      const float bw = (lw - u) / 2;
      button({lx, y, bw, 6 * u}, o.warpEnabled ? "CORNER PIN: ON" : "CORNER PIN: OFF",
             [this] { mapOutput().warpEnabled = !mapOutput().warpEnabled; mapOutput().warpMode = "perspective"; }, true, o.warpEnabled);
      button({lx + bw + u, y, bw, 6 * u}, "RESET", [this] {
        for (int k = 0; k < 4; ++k) { *mapCorner(k, false) = 0; *mapCorner(k, true) = 0; }
      });
      y += 7.5f * u;
    }
    // The output, small, through its pin: drag a corner to move it.
    const float boxW = lw - 8 * u;
    const float boxH = boxW * oh / std::max(1.0f, ow);
    mapBox_ = {lx + 4 * u, y + 2 * u, boxW, boxH};
    fillRect(renderer_, kBlack, {mapBox_.x - 2 * u, mapBox_.y - 2 * u, mapBox_.w + 4 * u, mapBox_.h + 4 * u});
    mapScale_ = boxW / std::max(1.0f, ow);   // box pixels per output pixel
    const auto q = pinnedCorners(mapBox_, mapScale_);
    if (areaPicture() && !mapConvex()) SDL_RenderTexture(renderer_, areaPicture(), nullptr, &mapBox_);   // folded: flat, drag a corner back
    if (areaPicture() && mapConvex()) {
      // inside the scrolling page's own clip, and that clip put back after:
      // this turned clipping off for the rest of the page (Codex review 11-26)
      SDL_Rect had {};
      const bool clipped = SDL_RenderClipEnabled(renderer_);
      if (clipped) SDL_GetRenderClipRect(renderer_, &had);
      SDL_Rect clip {static_cast<int>(mapBox_.x - 2 * u), static_cast<int>(mapBox_.y - 2 * u), static_cast<int>(mapBox_.w + 4 * u), static_cast<int>(mapBox_.h + 4 * u)};
      SDL_Rect inPage {};
      if (clipped && SDL_GetRectIntersection(&clip, &had, &inPage)) clip = inPage;
      else if (clipped) clip = {0, 0, 0, 0};
      SDL_SetRenderClipRect(renderer_, &clip);
      drawPinned(areaPicture(), q);
      SDL_SetRenderClipRect(renderer_, clipped ? &had : nullptr);
    }
    static const char* kNames[4] = {"TL", "TR", "BR", "BL"};
    for (int k = 0; k < 4; ++k) {
      const SDL_FPoint p = q[static_cast<std::size_t>(k)];
      const bool sel = k == mapCorner_;
      fillRoundAlpha(renderer_, sel ? Ink {255, 210, 60} : Ink {240, 240, 240}, 0.9f, {p.x - 1.6f * u, p.y - 1.6f * u, 3.2f * u, 3.2f * u}, 1.6f * u);
      (void)kNames;
    }
    y = mapBox_.y + mapBox_.h + 3.5f * u;
    // which corner, and nudges in output pixels
    {
      const float cw = (lw - 3 * u) / 4;
      for (int k = 0; k < 4; ++k) {
        button({lx + static_cast<float>(k) * (cw + u), y, cw, 5.5f * u}, kNames[k], [this, k] { mapCorner_ = k; }, true, mapCorner_ == k);
      }
      y += 7 * u;
      char where[64];
      std::snprintf(where, sizeof where, "%s  %+.0f, %+.0f px", kNames[mapCorner_], *mapCorner(mapCorner_, false), *mapCorner(mapCorner_, true));
      text_.draw(mono_, where, kDeep, {lx, y, lw, 4.5f * u});
      y += 5.5f * u;
      const float nw = (lw - 4 * u) / 5;
      auto nudge = [this](float dx, float dy) {
        return [this, dx, dy] {
          const float k = mapFine_ ? 1.0f : 10.0f;
          moveMapCorner(mapCorner_, dx * k, dy * k);
          mapOutput().warpEnabled = true;
          mapOutput().warpMode = "perspective";
        };
      };
      button({lx, y, nw, 6 * u}, "<", nudge(-1, 0));
      button({lx + nw + u, y, nw, 6 * u}, ">", nudge(1, 0));
      button({lx + 2 * (nw + u), y, nw, 6 * u}, "UP", nudge(0, -1));
      button({lx + 3 * (nw + u), y, nw, 6 * u}, "DOWN", nudge(0, 1));
      button({lx + 4 * (nw + u), y, nw, 6 * u}, mapFine_ ? "1 PX" : "10 PX", [this] { mapFine_ = !mapFine_; }, true, mapFine_);
      y += 7.5f * u;
    }
  }

  // A finger on the MAP page's picture: the nearest corner follows it.
  bool mapDown(float x, float y) {
    if (!menuOpen_ || menuTab_ != 9 || mapBox_.w <= 0) return false;
    if (menuView_.w > 0 && !inside(menuView_, x, y)) return false;   // a corner scrolled out of sight is not grabbed
    const auto q = pinnedCorners(mapBox_, mapScale_);
    int best = -1;
    float bestD = 1e9f;
    for (int k = 0; k < 4; ++k) {
      const float dx = x - q[static_cast<std::size_t>(k)].x, dy = y - q[static_cast<std::size_t>(k)].y;
      const float d = dx * dx + dy * dy;
      if (d < bestD) { bestD = d; best = k; }
    }
    const float reach = 9 * unit_;
    if (best < 0 || bestD > reach * reach) return false;
    mapCorner_ = best;
    drag_ = Drag::MapCorner;
    mapLastX_ = x;
    mapLastY_ = y;
    mapOutput().warpEnabled = true;
    mapOutput().warpMode = "perspective";
    return true;
  }

