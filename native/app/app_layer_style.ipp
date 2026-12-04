  // ── LAYER STYLES (core/layer_style.hpp; James 2026-12-04) ──────────────────
  //
  // Drawn where every picture of a cue is drawn (renderTextureWithCueGeometry),
  // so the outputs and the preview wear the same styles.
  //
  //   OUTSIDE the picture, first: the drop shadow, the outer glow and the
  //   border, as soft rounded shapes turned with the picture.
  //   THE PICTURE AND WHAT IS IN IT: when it has any inner style, the picture
  //   is put together off screen at its drawn size -- the overlays, the inner
  //   glow and shadow, the bevel -- then its corners are cut (its alpha
  //   multiplied by a rounded shape), then it is drawn in place, turned.
  //
  // THE SOFT SHAPES ARE NINE-SLICED. A rounded rectangle, blurred, is the same
  // all along a straight edge, so a small texture -- the corners and one
  // pixel between them -- draws a shape of any size. Made once per radius,
  // blur and margin (rounded to whole pixels) and kept on the renderer itself
  // (SDL renderer properties), so it goes when the renderer does.

  struct LayerStyleCache {
    std::map<std::uint64_t, SDL_Texture*> soft;   // freed by the renderer with it
    std::vector<std::uint64_t> order;             // oldest first, for a small cap
    SDL_Texture* work = nullptr;
    int workW = 0, workH = 0;
  };
  static void SDLCALL layerStyleCacheGone(void* /*userdata*/, void* value) { delete static_cast<LayerStyleCache*>(value); }

  LayerStyleCache& layerStyleCacheFor(SDL_Renderer* renderer) {
    const SDL_PropertiesID props = SDL_GetRendererProperties(renderer);
    void* p = SDL_GetPointerProperty(props, "deckboy.layer_style", nullptr);
    if (!p) {
      p = new LayerStyleCache;
      SDL_SetPointerPropertyWithCleanup(props, "deckboy.layer_style", p, layerStyleCacheGone, nullptr);
    }
    return *static_cast<LayerStyleCache*>(p);
  }

  // A rounded rectangle of radius `r`, softened by `blur`, with `margin`
  // pixels of room round it; `inverse` is everything outside it instead.
  // White, its shape in the alpha: colour comes from the texture's colour mod.
  // `interior` is how far inside the shape the corner piece reaches past
  // the curve: the one stretched pixel must lie where the softening has
  // finished, or the middle of the shape is half strength.
  SDL_Texture* layerStyleSoftShape(SDL_Renderer* renderer, int r, int blur, int margin, bool inverse, int interior) {
    r = std::clamp(r, 0, 1024);
    blur = std::clamp(blur, 0, 512);
    margin = std::clamp(margin, 1, 1600);
    interior = std::clamp(interior, 0, 1024);
    LayerStyleCache& cache = layerStyleCacheFor(renderer);
    const std::uint64_t key = (static_cast<std::uint64_t>(r) << 50) | (static_cast<std::uint64_t>(interior) << 39) |
                              (static_cast<std::uint64_t>(blur) << 24) |
                              (static_cast<std::uint64_t>(margin) << 1) | (inverse ? 1u : 0u);
    if (const auto it = cache.soft.find(key); it != cache.soft.end()) return it->second;
    const int k = margin + r + interior;   // a corner piece, square
    const int T = 2 * k + 1;               // the corners and one pixel between
    SDL_Surface* surface = SDL_CreateSurface(T, T, SDL_PIXELFORMAT_RGBA32);
    if (!surface) return nullptr;
    const double c = (T - 1) / 2.0;        // the centre pixel
    const double half = r + interior + 0.5;
    const double soft = std::max(0.5, static_cast<double>(blur) * 0.5);
    for (int y = 0; y < T; ++y) {
      auto* row = static_cast<std::uint8_t*>(surface->pixels) + static_cast<std::size_t>(y) * surface->pitch;
      for (int x = 0; x < T; ++x) {
        const double qx = std::fabs(x - c) - (half - r), qy = std::fabs(y - c) - (half - r);
        const double outside = std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0) - r;
        double a = blur <= 0 ? std::clamp(0.5 - outside, 0.0, 1.0) : 0.5 * std::erfc(outside / soft);
        if (inverse) a = 1.0 - a;
        row[x * 4] = row[x * 4 + 1] = row[x * 4 + 2] = 255;
        row[x * 4 + 3] = static_cast<std::uint8_t>(std::lround(std::clamp(a, 0.0, 1.0) * 255.0));
      }
    }
    SDL_Texture* texture = deckboyCreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    if (!texture) return nullptr;
    // A few shapes per cue at most; a slider dragged through softness makes
    // many, so the oldest go.
    if (cache.order.size() >= 48) {
      const std::uint64_t oldest = cache.order.front();
      cache.order.erase(cache.order.begin());
      if (const auto it = cache.soft.find(oldest); it != cache.soft.end()) {
        SDL_DestroyTexture(it->second);
        cache.soft.erase(it);
      }
    }
    cache.soft[key] = texture;
    cache.order.push_back(key);
    return texture;
  }

  // Draw a soft shape: `shape` is the rounded rectangle itself; the texture's
  // margin is laid round it. Turned by `degrees` about `pivot`.
  void drawLayerStyleShape(SDL_Renderer* renderer, const SDL_FRect& shape, int r, int blur, int margin,
                           bool inverse, std::uint32_t rgb, double alpha, SDL_BlendMode blend,
                           double degrees, SDL_FPoint pivot) {
    if (alpha <= 0.0 || shape.w <= 0.0f || shape.h <= 0.0f) return;
    r = std::clamp(r, 0, static_cast<int>(std::min(shape.w, shape.h) / 2.0f));
    const int interior = std::clamp(2 * blur + 1, 0, std::max(0, static_cast<int>(std::min(shape.w, shape.h) / 2.0f) - r - 1));
    SDL_Texture* tex = layerStyleSoftShape(renderer, r, blur, margin, inverse, interior);
    if (!tex) return;
    SDL_SetTextureColorMod(tex, static_cast<Uint8>((rgb >> 16) & 255), static_cast<Uint8>((rgb >> 8) & 255),
                           static_cast<Uint8>(rgb & 255));
    SDL_SetTextureAlphaMod(tex, static_cast<Uint8>(std::lround(std::clamp(alpha, 0.0, 1.0) * 255.0)));
    SDL_SetTextureBlendMode(tex, blend);
    const float k = static_cast<float>(std::clamp(margin, 1, 1600) + r + interior);
    const float T = 2.0f * k + 1.0f;
    const SDL_FRect R {shape.x - static_cast<float>(margin), shape.y - static_cast<float>(margin),
                       shape.w + 2.0f * static_cast<float>(margin), shape.h + 2.0f * static_cast<float>(margin)};
    const float sx[3] = {0.0f, k, k + 1.0f}, sw[3] = {k, 1.0f, T - k - 1.0f};
    const float dx[3] = {R.x, R.x + k, R.x + R.w - (T - k - 1.0f)};
    const float dw[3] = {k, std::max(0.0f, R.w - k - (T - k - 1.0f)), T - k - 1.0f};
    const float dy[3] = {R.y, R.y + k, R.y + R.h - (T - k - 1.0f)};
    const float dh[3] = {k, std::max(0.0f, R.h - k - (T - k - 1.0f)), T - k - 1.0f};
    for (int j = 0; j < 3; ++j) {
      for (int i = 0; i < 3; ++i) {
        if (dw[i] <= 0.0f || dh[j] <= 0.0f) continue;
        const SDL_FRect src {sx[i], sx[j], sw[i], sw[j]};
        const SDL_FRect dst {dx[i], dy[j], dw[i], dh[j]};
        const SDL_FPoint centre {pivot.x - dst.x, pivot.y - dst.y};
        SDL_RenderTextureRotated(renderer, tex, &src, &dst, degrees, &centre, SDL_FLIP_NONE);
      }
    }
    SDL_SetTextureAlphaMod(tex, 255);
    SDL_SetTextureColorMod(tex, 255, 255, 255);
  }

  // The off-screen picture an inner style is put together on, at least w x h.
  SDL_Texture* layerStyleWork(SDL_Renderer* renderer, int w, int h) {
    LayerStyleCache& cache = layerStyleCacheFor(renderer);
    if (cache.work && cache.workW >= w && cache.workH >= h) return cache.work;
    if (cache.work) SDL_DestroyTexture(cache.work);
    cache.workW = std::max(cache.workW, (w + 255) / 256 * 256);
    cache.workH = std::max(cache.workH, (h + 255) / 256 * 256);
    cache.work = deckboyCreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET,
                                      cache.workW, cache.workH);
    if (!cache.work) cache.workW = cache.workH = 0;
    return cache.work;
  }

  // The picture with its styles, in place. False when it could not be done
  // (the caller then draws the plain picture).
  bool drawStyledLayer(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_FRect& src, const SDL_FRect& dst,
                       double degrees, SDL_FlipMode flip, SDL_BlendMode blendMode,
                       const deckboy::style::LayerStyle& st) {
    const double S = std::max(1.0, static_cast<double>(std::min(dst.w, dst.h)));
    const int radius = st.rounded ? static_cast<int>(std::lround(std::clamp(st.radius, 0.0, 0.5) * S)) : 0;
    const SDL_FPoint pivot {dst.x + dst.w / 2.0f, dst.y + dst.h / 2.0f};
    const double light = st.shadowAngle * 3.14159265358979 / 180.0;   // the one light: shadows fall this way

    // ---- outside, first --------------------------------------------------
    if (st.glow) {
      const int g = static_cast<int>(std::lround(st.glowSize * S));
      drawLayerStyleShape(renderer, dst, radius, g, 2 * g + 2, false, st.glowColour, st.glowOpacity,
                          SDL_BLENDMODE_BLEND, degrees, pivot);
    }
    if (st.shadow) {
      const float d = static_cast<float>(st.shadowDistance * S);
      const SDL_FRect at {dst.x + d * static_cast<float>(std::cos(light)), dst.y + d * static_cast<float>(std::sin(light)),
                          dst.w, dst.h};
      const int b = static_cast<int>(std::lround(st.shadowSoftness * S));
      drawLayerStyleShape(renderer, at, radius, b, 2 * b + 2, false, st.shadowColour, st.shadowOpacity,
                          SDL_BLENDMODE_BLEND, degrees, SDL_FPoint {pivot.x + (at.x - dst.x), pivot.y + (at.y - dst.y)});
    }
    if (st.border) {
      const float w = static_cast<float>(st.borderSize * S);
      const SDL_FRect around {dst.x - w, dst.y - w, dst.w + 2.0f * w, dst.h + 2.0f * w};
      drawLayerStyleShape(renderer, around, radius > 0 ? radius + static_cast<int>(std::lround(w)) : 0, 0, 1, false,
                          st.borderColour, 1.0, SDL_BLENDMODE_BLEND, degrees, pivot);
    }

    // ---- the picture ------------------------------------------------------
    if (!st.anyInner()) {
      SDL_SetTextureBlendMode(texture, blendMode);
      SDL_RenderTextureRotated(renderer, texture, &src, &dst, degrees, &pivotRel(dst, pivot), flip);
      return true;
    }
    const int W = std::max(1, static_cast<int>(std::lround(dst.w)));
    const int H = std::max(1, static_cast<int>(std::lround(dst.h)));
    SDL_Texture* work = layerStyleWork(renderer, W, H);
    if (!work) return false;
    SDL_Texture* before = SDL_GetRenderTarget(renderer);
    if (!SDL_SetRenderTarget(renderer, work)) return false;
    SDL_SetRenderViewport(renderer, nullptr);
    SDL_SetRenderClipRect(renderer, nullptr);
    Uint8 cr = 0, cg = 0, cb = 0, ca = 0;
    SDL_GetRenderDrawColor(renderer, &cr, &cg, &cb, &ca);
    SDL_BlendMode drawBlend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(renderer, &drawBlend);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
    SDL_RenderClear(renderer);
    const SDL_FRect whole {0.0f, 0.0f, static_cast<float>(W), static_cast<float>(H)};
    const SDL_FPoint mid {W / 2.0f, H / 2.0f};
    // The picture, copied in alpha and all.
    SDL_BlendMode texBlend = SDL_BLENDMODE_BLEND;
    SDL_GetTextureBlendMode(texture, &texBlend);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
    SDL_RenderTextureRotated(renderer, texture, &src, &whole, 0.0, nullptr, flip);
    SDL_SetTextureBlendMode(texture, texBlend);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    if (st.overlay) {
      const std::uint32_t c = st.overlayColour;
      SDL_SetRenderDrawColor(renderer, static_cast<Uint8>((c >> 16) & 255), static_cast<Uint8>((c >> 8) & 255),
                             static_cast<Uint8>(c & 255), static_cast<Uint8>(std::lround(st.overlayOpacity * 255.0)));
      SDL_RenderFillRect(renderer, &whole);
    }
    if (st.gradient) {
      // A linear gradient is affine, so its four corners' colours, shaded
      // across two triangles, draw it exactly.
      const double a = st.gradientAngle * 3.14159265358979 / 180.0;
      const double ux = std::cos(a), uy = std::sin(a);
      const double half = (std::fabs(W * ux) + std::fabs(H * uy)) / 2.0;
      auto colourAt = [&](float x, float y) {
        const double t = std::clamp(0.5 + ((x - mid.x) * ux + (y - mid.y) * uy) / (2.0 * std::max(1.0, half)), 0.0, 1.0);
        auto ch = [&](int shift) {
          const double f = static_cast<double>((st.gradientFrom >> shift) & 255), g = static_cast<double>((st.gradientTo >> shift) & 255);
          return static_cast<float>((f + (g - f) * t) / 255.0);
        };
        return SDL_FColor {ch(16), ch(8), ch(0), static_cast<float>(st.gradientOpacity)};
      };
      const SDL_FPoint p[4] = {{0, 0}, {static_cast<float>(W), 0}, {static_cast<float>(W), static_cast<float>(H)},
                               {0, static_cast<float>(H)}};
      SDL_Vertex v[4];
      for (int i = 0; i < 4; ++i) v[i] = SDL_Vertex {p[i], colourAt(p[i].x, p[i].y), SDL_FPoint {0, 0}};
      const int idx[6] = {0, 1, 2, 0, 2, 3};
      SDL_RenderGeometry(renderer, nullptr, v, 4, idx, 6);
    }
    if (st.innerGlow) {
      const int g = static_cast<int>(std::lround(st.innerGlowSize * S));
      drawLayerStyleShape(renderer, whole, radius, g, 2 * g + 2, true, st.innerGlowColour, st.innerGlowOpacity,
                          SDL_BLENDMODE_ADD, 0.0, mid);
    }
    if (st.innerShadow) {
      const float d = static_cast<float>(st.innerDistance * S);
      const float ox = d * static_cast<float>(std::cos(light)), oy = d * static_cast<float>(std::sin(light));
      const int b = static_cast<int>(std::lround(st.innerSoftness * S));
      const SDL_FRect at {ox, oy, whole.w, whole.h};
      drawLayerStyleShape(renderer, at, radius, b, 2 * b + static_cast<int>(std::ceil(std::max(std::fabs(ox), std::fabs(oy)))) + 2,
                          true, 0x000000, st.innerOpacity, SDL_BLENDMODE_BLEND, 0.0, mid);
    }
    if (st.bevel) {
      // Lit from where the shadows come from: the edge facing the light
      // brightens, the far edge darkens.
      const float s = static_cast<float>(std::max(1.0, st.bevelSize * S));
      const float lx = -s * static_cast<float>(std::cos(light)), ly = -s * static_cast<float>(std::sin(light));
      const int b = static_cast<int>(std::lround(s));
      const int m = 3 * b + 2;
      drawLayerStyleShape(renderer, SDL_FRect {-lx, -ly, whole.w, whole.h}, radius, b, m, true, 0xFFFFFF,
                          st.bevelStrength * 0.8, SDL_BLENDMODE_ADD, 0.0, mid);
      drawLayerStyleShape(renderer, SDL_FRect {lx, ly, whole.w, whole.h}, radius, b, m, true, 0x000000,
                          st.bevelStrength * 0.8, SDL_BLENDMODE_BLEND, 0.0, mid);
    }
    if (radius > 0) {
      // The corners: the picture's alpha times the rounded shape's, its colour
      // left alone. A renderer that cannot blend this way keeps square corners.
      static const SDL_BlendMode kCut = SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
      const int inner = std::clamp(1, 0, std::max(0, std::min(W, H) / 2 - radius - 1));
      if (SDL_Texture* mask = layerStyleSoftShape(renderer, std::min(radius, std::min(W, H) / 2), 0, 1, false, inner);
          mask && SDL_SetTextureBlendMode(mask, kCut)) {
        drawLayerStyleShape(renderer, whole, radius, 0, 1, false, 0xFFFFFF, 1.0, kCut, 0.0, mid);
      }
    }
    SDL_SetRenderDrawColor(renderer, cr, cg, cb, ca);
    SDL_SetRenderDrawBlendMode(renderer, drawBlend);
    SDL_SetRenderTarget(renderer, before);
    SDL_SetTextureBlendMode(work, blendMode);
    SDL_RenderTextureRotated(renderer, work, &whole, &dst, degrees, &pivotRel(dst, pivot), SDL_FLIP_NONE);
    return true;
  }

  static const SDL_FPoint& pivotRel(const SDL_FRect& dst, SDL_FPoint pivot) {
    thread_local SDL_FPoint rel;
    rel = SDL_FPoint {pivot.x - dst.x, pivot.y - dst.y};
    return rel;
  }

  bool cueSectionStyleOpen_ = false;

  // ── THE STYLE SECTION'S ROWS ────────────────────────────────────────────
  // One switch per style; its settings under it while it is on.
  int drawLayerStyleRows(const InspectorCtx& ix, int y, const Cue& cue) {
    using deckboy::style::StyleKind;
    using deckboy::style::StyleColour;
    const deckboy::style::LayerStyle& st = cue.layerStyle;
    auto number = [&](const char* label, NumericParam id, const char* tip) {
      double v = 0.0;
      deckboy::params::readNumericParam(cue, id, v);
      const NumericParamSpec* spec = numericParamSpec(id);
      const bool degrees = spec && spec->hi == 360.0;
      std::ostringstream text;
      text << std::fixed << std::setprecision(degrees || v >= 10.0 ? 0 : 1) << v << (degrees ? " deg" : "%");
      y += inspDrawQuickRow(ix, y, label, QuickAction::NumericParamDec, text.str(), QuickAction::NumericParamInc,
                            QuickAction::ToggleLoop, false, false, tip, true, QuickAction::EditNumericParam,
                            static_cast<int>(id));
      y += ix.rowStep;
    };
    auto colour = [&](const char* label, StyleColour which) {
      const std::uint32_t rgb = *deckboy::style::styleColourField(const_cast<deckboy::style::LayerStyle&>(st), which);
      const int gap = 4;
      const int contentW = ix.ctrlW - ix.inset * 2;
      const int labelW = inspLabelColumnWidth(ix, contentW, gap + uiScaled(34));
      const int rx = ix.ctrl.x + ix.inset;
      drawTextSafe(controlRenderer_, ix.labelFont, SDL_Rect {rx, y, labelW, ix.rowH}, label, pal.fg);
      const SDL_Rect chip {rx + labelW + gap, y, contentW - labelW - gap, ix.rowH};
      const bool picking = colourPicker_.open && colourPicker_.styleColour == static_cast<int>(which);
      drawUIPanel(chip, sdlColourOf(rgb), picking ? pal.light : pal.deep, pal.mid);
      quickButtons_.push_back({chip, QuickAction::StyleColourPick,
                               "Any colour: from the palette, the screen, a hex or a name", static_cast<int>(which)});
      y += ix.rowStep;
    };
    for (int k = 0; k < static_cast<int>(StyleKind::Count); ++k) {
      const auto kind = static_cast<StyleKind>(k);
      const bool on = deckboy::style::styleOn(st, kind);
      static const char* const kTips[] = {
        "A solid edge round the picture",
        "A soft shadow behind it. Its angle is also where the inner shadow and the bevel take their light from",
        "A soft halo of colour round it",
        "Round the picture's corners; the border and the shadows follow the curve",
        "A shadow inside the edge, as if the picture were set into the screen",
        "A soft colour glowing in from the edge",
        "Light and shade on the edge, so the picture looks raised",
        "Tint the whole picture with one colour",
        "Lay a gradient of two colours over the picture",
      };
      y += inspDrawQuickRow(ix, y, deckboy::style::styleLabel(kind), QuickAction::StyleToggle, on ? "on" : "off",
                            QuickAction::StyleToggle, QuickAction::StyleToggle, true, on, kTips[k], false,
                            QuickAction::ToggleLoop, k);
      y += ix.rowStep;
      if (!on) continue;
      switch (kind) {
        case StyleKind::Border:
          number("width", NumericParam::StyleBorderSize, "How wide, as a share of the picture's short side");
          colour("colour", StyleColour::Border);
          break;
        case StyleKind::Shadow:
          number("distance", NumericParam::StyleShadowDistance, "How far it falls, as a share of the picture's short side");
          number("angle", NumericParam::StyleShadowAngle, "Which way it falls: 0 right, 90 down, 180 left, 270 up");
          number("softness", NumericParam::StyleShadowSoftness, "How blurred its edge is");
          number("darkness", NumericParam::StyleShadowOpacity, "How strong it is");
          colour("colour", StyleColour::Shadow);
          break;
        case StyleKind::Glow:
          number("size", NumericParam::StyleGlowSize, "How far it spreads, as a share of the picture's short side");
          number("strength", NumericParam::StyleGlowOpacity, "How bright it is");
          colour("colour", StyleColour::Glow);
          break;
        case StyleKind::Rounded:
          number("radius", NumericParam::StyleRadius, "How round, as a share of the picture's short side: 50 makes a pill or a circle");
          break;
        case StyleKind::InnerShadow:
          number("distance", NumericParam::StyleInnerDistance, "How far in it reaches; it falls the way the drop shadow's angle says");
          number("softness", NumericParam::StyleInnerSoftness, "How blurred its edge is");
          number("darkness", NumericParam::StyleInnerOpacity, "How strong it is");
          break;
        case StyleKind::InnerGlow:
          number("size", NumericParam::StyleInnerGlowSize, "How far in it glows");
          number("strength", NumericParam::StyleInnerGlowOpacity, "How bright it is");
          colour("colour", StyleColour::InnerGlow);
          break;
        case StyleKind::Bevel:
          number("size", NumericParam::StyleBevelSize, "How wide the lit and shaded edges are");
          number("strength", NumericParam::StyleBevelStrength, "How strong the light and shade are");
          break;
        case StyleKind::Overlay:
          number("strength", NumericParam::StyleOverlayOpacity, "How much of the colour covers the picture");
          colour("colour", StyleColour::Overlay);
          break;
        case StyleKind::Gradient:
          number("angle", NumericParam::StyleGradientAngle, "Which way it runs: 0 left to right, 90 top to bottom");
          number("strength", NumericParam::StyleGradientOpacity, "How much of the gradient covers the picture");
          colour("from", StyleColour::GradientFrom);
          colour("to", StyleColour::GradientTo);
          break;
        default:
          break;
      }
    }
    return y;
  }

  // A style's colour, in the colour picker.
  void openStyleColourPicker(int which) {
    Cue* cue = selectedCueMutable();
    if (!cue || which < 0 || which >= static_cast<int>(deckboy::style::StyleColour::Count)) return;
    const bool same = colourPicker_.open && colourPicker_.styleColour == which && colourPicker_.cue == cue;
    closeColourPicker();
    if (same) return;
    colourPicker_.open = true;
    colourPicker_.cue = cue;
    colourPicker_.styleColour = which;
    colourPicker_.whole = true;
    colourPicker_.anchor = lastInlineEditorAnchorRect_;
    lastInlineEditorAnchorRect_ = SDL_Rect {};
    std::error_code madeEc;
    dbfs::create_directories(colourLibraryFolder(), madeEc);
    colourLibraries_ = deckboy::colours::loadColourLibraries(colourLibraryFolder());
  }
