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

  // The drawing itself is shared with the engine (render/layer_style_draw.hpp).
  bool drawStyledLayer(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_FRect& src, const SDL_FRect& dst,
                       double degrees, SDL_FlipMode flip, SDL_BlendMode blendMode,
                       const deckboy::style::LayerStyle& st) {
    // The layer's fade is in the texture's alpha (a cue fading, a group's cell
    // going off air): it goes in as the style's opacity, so the border, glow
    // and shadow fade WITH the picture. Without it a fading cell left its
    // border's filled shape standing at full strength -- the group's cells
    // turned solid pink, cyan and yellow on their way out (2026-12-06).
    float fade = 1.0f;
    SDL_GetTextureAlphaModFloat(texture, &fade);
    SDL_SetTextureAlphaModFloat(texture, 1.0f);
    const bool drawn = deckboy::render::drawStyledLayer(renderer, texture, src, dst, degrees, flip, blendMode, st, fade);
    SDL_SetTextureAlphaModFloat(texture, fade);
    return drawn;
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
