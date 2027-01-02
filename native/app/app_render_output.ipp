// ============================================================================
// app_render_output.ipp — Output window compositor and egress rendering.
//
// Renders the composited deck output to output windows and external sinks:
//
//   presentOutputCompositorToWindow() — blit compositor texture to SDL window
//     Handles Area of Interest (AOI) cropping, perspective warp (corner-pin),
//     edge blending (soft overlap zones), and scan line overlay.
//
//   renderOutputWindow()    — full output rendering pipeline:
//     1. Ensure compositor texture is sized to output resolution
//     2. Clear to black, render all deck layers
//     3. Render audio visualization for audio-only cues
//     4. Render lower-third overlays
//     5. Render timecode overlay
//     6. Apply master dimmer
//     7. Capture frame for streaming/NDI/DeckLink sinks
//     8. Present to SDL window
//
//   captureCompositorPixels() — read back compositor pixels for stream/NDI
//   renderMonitorTile()       — render a scaled preview in the monitors window
//
// Three parts stand in files of their own, included here where they used to
// be: app_presenter_view.ipp (presenter screen and prompter),
// app_render_titles.ipp (lower thirds and text cues) and app_test_card.ipp
// (the test card and its export).
//
// Part of class App — included inside the class body in main.cpp.
// Do NOT compile this file separately.
// ============================================================================

  // Present the compositor texture to an output window, applying AOI crop,
  // perspective warp, edge blending, and scan line overlay as configured.
  // HDR outputs: the float compositor holds linear light with 1.0 = SDR white
  // = the 203-nit HDR reference white (measured: SDL decodes HDR10 that way, and
  // SDR content lands at 1.0). The window is scRGB, where 1.0 is 80 nits, and
  // SDL passes a float texture through unscaled (measured: the back buffer is
  // the compositor times the colour scale, whatever Windows' SDR brightness
  // slider says). So the scale is Project::hdrSdrWhiteNits / 80 -- 203 by
  // default, the BT.2408 level the design asked for -- with HDR highlights
  // above it in step, absolute, the same on every machine.
  void presentOutputCompositorToWindow(int outputIndex, int windowW, int windowH) {
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->hdr || !runtime->outputRenderer) {
      presentOutputCompositorToWindowLevels(outputIndex, windowW, windowH);
      return;
    }
    const float scRgbWhite = static_cast<float>(std::clamp(project_.hdrSdrWhiteNits, 80, 500)) / 80.0f;
    float previous = 1.0f;
    SDL_GetRenderColorScale(runtime->outputRenderer, &previous);
    SDL_SetRenderColorScale(runtime->outputRenderer, scRgbWhite);
    presentOutputCompositorToWindowLevels(outputIndex, windowW, windowH);
    SDL_SetRenderColorScale(runtime->outputRenderer, previous);
  }

  void presentOutputCompositorToWindowLevels(int outputIndex, int windowW, int windowH) {
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputRenderer || !runtime->compositorTexture) {
      return;
    }
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return;
    }
    const OutputTarget& output = project_.outputs[outputIndex];
    int hostDeckIndex = std::clamp(output.hostDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1);
    const Deck& deck = project_.decks[hostDeckIndex];
    int texW = runtime->compositorWidth;
    int texH = runtime->compositorHeight;
    if (texW <= 0 || texH <= 0 || windowW <= 0 || windowH <= 0) {
      return;
    }

    // SLICES: pieces of the programme placed on this output (app_slices.ipp).
    // An output that has them draws them instead of its one picture.
    if (!output.slices.empty()) {
      presentOutputSlices(outputIndex, *runtime, output, windowW, windowH);
      return;
    }

    // Area of Interest: if any AOI crop is set, use that region of the compositor
    // (scaled to fill the full output window). Otherwise use canvas/span offset.
    float aoiL = std::clamp(output.aoiLeft,   0.0f, kAoiMaxEdge);
    float aoiR = std::clamp(output.aoiRight,  0.0f, kAoiMaxEdge);
    float aoiT = std::clamp(output.aoiTop,    0.0f, kAoiMaxEdge);
    float aoiB = std::clamp(output.aoiBottom, 0.0f, kAoiMaxEdge);
    bool hasAoi = aoiL > 0.001f || aoiR > 0.001f || aoiT > 0.001f || aoiB > 0.001f;

    SDL_Rect src;
    if (hasAoi) {
      int aoiX = static_cast<int>(aoiL * texW);
      int aoiY = static_cast<int>(aoiT * texH);
      int aoiW = std::max(1, static_cast<int>((1.0f - aoiL - aoiR) * texW));
      int aoiH = std::max(1, static_cast<int>((1.0f - aoiT - aoiB) * texH));
      src = {aoiX, aoiY, aoiW, aoiH};
    } else {
      src = {0, 0, std::min(windowW, texW), std::min(windowH, texH)};
      std::string layoutMode = normalizeOutputLayoutMode(output.outputLayoutMode);
      if (project_.outputCanvasEnabled && layoutMode == "span") {
        src.x = std::clamp(deck.canvasViewX, 0, std::max(0, texW - src.w));
        src.y = std::clamp(deck.canvasViewY, 0, std::max(0, texH - src.h));
      }
    }

    // PIXEL FOR PIXEL: the region goes out at its own size at the window's
    // top-left, one raster pixel to one output pixel, instead of being scaled
    // to fill. Warp and orientation still apply, to that smaller quad.
    const bool pixelForPixel = hasAoi && output.aoiPixelForPixel;
    const float destW = pixelForPixel ? static_cast<float>(std::min(src.w, windowW))
                                      : static_cast<float>(windowW);
    const float destH = pixelForPixel ? static_cast<float>(std::min(src.h, windowH))
                                      : static_cast<float>(windowH);
    // FROM THE OUTPUT, not from its host deck. Warp and edge blend correct
    // for the screen this destination lands on, so one deck feeding a warped
    // projector and a clean stream no longer warps both.
    bool hasBlend = output.edgeBlendLeft > 0.0001f || output.edgeBlendRight > 0.0001f
      || output.edgeBlendTop > 0.0001f || output.edgeBlendBottom > 0.0001f;
    // An HDR output's compositor is linear light, so its blend is not
    // gamma-encoded; an SDR one's is, at the projector's gamma.
    const EdgeBlendShape blendShape = edgeBlendShapeFor(output, runtime->hdr);
    bool hasWarp = output.warpEnabled;
    std::string warpMode = normalizeWarpMode(output.warpMode);
    bool usePerspectiveWarp = hasWarp && warpMode == "perspective";
    int orientationDegrees = normalizeOutputOrientationDegrees(output.outputOrientationDegrees);
    bool hasOrientation = orientationDegrees != 0;

#if SDL_VERSION_ATLEAST(2, 0, 18)
    if (hasWarp || hasBlend || hasOrientation || output.outputFlipHorizontal || output.outputFlipVertical) {
      // A WARPED PICTURE IS SAMPLED SMOOTHLY. Nearest-neighbour is Deckboy's
      // pixel look on a flat screen, but pinned at an angle it stair-steps
      // every thin line and makes moving ones crawl -- the opposite of a clean
      // projection map. Restored on every way out of here, so unwarped
      // outputs (and everything else that reads the compositor) stay sharp.
      struct ScaleRestore {
        SDL_Texture* texture = nullptr;
        SDL_ScaleMode mode = SDL_SCALEMODE_NEAREST;
        ~ScaleRestore() { if (texture) SDL_SetTextureScaleMode(texture, mode); }
      } scaleRestore;
      if (hasWarp && runtime->compositorTexture &&
          SDL_GetTextureScaleMode(runtime->compositorTexture, &scaleRestore.mode)) {
        scaleRestore.texture = runtime->compositorTexture;
        SDL_SetTextureScaleMode(runtime->compositorTexture, SDL_SCALEMODE_LINEAR);
      }
      float u0 = static_cast<float>(src.x) / static_cast<float>(texW);
      float v0 = static_cast<float>(src.y) / static_cast<float>(texH);
      float u1 = static_cast<float>(src.x + src.w) / static_cast<float>(texW);
      float v1 = static_cast<float>(src.y + src.h) / static_cast<float>(texH);
      if (output.outputFlipHorizontal) std::swap(u0, u1);
      if (output.outputFlipVertical) std::swap(v0, v1);

      SDL_FPoint uvTL {u0, v0};
      SDL_FPoint uvTR {u1, v0};
      SDL_FPoint uvBR {u1, v1};
      SDL_FPoint uvBL {u0, v1};
      if (orientationDegrees == 90) {
        uvTL = SDL_FPoint {u0, v1};
        uvTR = SDL_FPoint {u0, v0};
        uvBR = SDL_FPoint {u1, v0};
        uvBL = SDL_FPoint {u1, v1};
      } else if (orientationDegrees == 180) {
        uvTL = SDL_FPoint {u1, v1};
        uvTR = SDL_FPoint {u0, v1};
        uvBR = SDL_FPoint {u0, v0};
        uvBL = SDL_FPoint {u1, v0};
      } else if (orientationDegrees == 270) {
        uvTL = SDL_FPoint {u1, v0};
        uvTR = SDL_FPoint {u1, v1};
        uvBR = SDL_FPoint {u0, v1};
        uvBL = SDL_FPoint {u0, v0};
      }

      SDL_FPoint p0 {0.0f, 0.0f};
      SDL_FPoint p1 {destW, 0.0f};
      SDL_FPoint p2 {destW, destH};
      SDL_FPoint p3 {0.0f, destH};
      if (hasWarp) {
        p0.x += output.warpTopLeftX;      p0.y += output.warpTopLeftY;
        p1.x += output.warpTopRightX;     p1.y += output.warpTopRightY;
        p2.x += output.warpBottomRightX;  p2.y += output.warpBottomRightY;
        p3.x += output.warpBottomLeftX;   p3.y += output.warpBottomLeftY;
      }

      if (hasWarp && warpGridActive(output) &&
          renderGridWarp(runtime->outputRenderer, runtime->compositorTexture, blendShape, output,
                         usePerspectiveWarp, uvTL, uvTR, uvBR, uvBL, p0, p1, p2, p3, hasBlend)) {
        return;
      }
      if (usePerspectiveWarp) {
        if (renderPerspectiveWarp(runtime->outputRenderer, runtime->compositorTexture, blendShape,
                                  uvTL, uvTR, uvBR, uvBL, p0, p1, p2, p3, hasBlend)) {
          return;
        }
      }

      // Feathering must be evaluated ACROSS the quad, not at its corners: four
      // vertices let SDL stretch a narrow edge ramp into a full-image fade.
      if (hasBlend && renderFeatheredQuad(runtime->outputRenderer, runtime->compositorTexture,
                                          blendShape, uvTL, uvTR, uvBR, uvBL, p0, p1, p2, p3)) {
        return;
      }
      // No feather (warp and/or orientation only): a plain opaque quad is exact.
      // SDL3: SDL_Vertex carries a float SDL_FColor.
      const SDL_FColor kOpaque {1.0f, 1.0f, 1.0f, 1.0f};
      SDL_Vertex verts[4] {
        {p0, kOpaque, uvTL},
        {p1, kOpaque, uvTR},
        {p2, kOpaque, uvBR},
        {p3, kOpaque, uvBL},
      };
      const int indices[6] {0, 1, 2, 0, 2, 3};
      SDL_SetTextureBlendMode(runtime->compositorTexture, SDL_BLENDMODE_BLEND);
      if (SDL_RenderGeometry(runtime->outputRenderer, runtime->compositorTexture, verts, 4, indices, 6)) {
        return;
      }
    }
#endif

    const SDL_FRect destRect {0.0f, 0.0f, destW, destH};
    const SDL_FRect* dest = pixelForPixel ? &destRect : nullptr;
    const SDL_FRect srcF {static_cast<float>(src.x), static_cast<float>(src.y),
                          static_cast<float>(src.w), static_cast<float>(src.h)};
    if (hasOrientation) {
      SDL_RenderTextureRotated(runtime->outputRenderer, runtime->compositorTexture, &srcF, dest,
                       static_cast<double>(orientationDegrees), nullptr, SDL_FLIP_NONE);
    } else {
      SDL_RenderTexture(runtime->outputRenderer, runtime->compositorTexture, &srcF, dest);
    }
  }

  // Get-or-create the per-deck bridge texture at this output. Recreates the
  // texture when width, height, OR SDL pixel format changes — needed because
  // a cue switch can flip the source frame between RGBA32 and NV12, and an
  // NV12 sampler cannot be fed RGBA bytes (or vice versa).
  SDL_Texture* ensureLayerBridgeTexture(OutputRuntime& outputRuntime,
                                        int sourceDeckIndex,
                                        int width,
                                        int height,
                                        Uint32 format, SDL_Colorspace colorspace = SDL_COLORSPACE_SRGB) {
    if (width <= 0 || height <= 0) {
      return nullptr;
    }
    auto texIt = outputRuntime.layerBridgeTextures.find(sourceDeckIndex);
    bool needsRecreate = texIt == outputRuntime.layerBridgeTextures.end();
    if (!needsRecreate) {
      int prevW = outputRuntime.layerBridgeTextureWidths[sourceDeckIndex];
      int prevH = outputRuntime.layerBridgeTextureHeights[sourceDeckIndex];
      Uint32 prevFmt = outputRuntime.layerBridgeTextureFormats[sourceDeckIndex];
      needsRecreate = prevW != width || prevH != height || prevFmt != format ||
                      deckboyTextureColorspace(texIt->second) != colorspace;
    }
    if (needsRecreate) {
      if (texIt != outputRuntime.layerBridgeTextures.end() && texIt->second) {
        SDL_DestroyTexture(texIt->second);
      }
      SDL_Texture* texture = deckboyCreateTexture(
        outputRuntime.outputRenderer,
        format,
        SDL_TEXTUREACCESS_STREAMING,
        width,
        height, colorspace
      );
      if (!texture) {
        outputRuntime.layerBridgeTextures.erase(sourceDeckIndex);
        outputRuntime.layerBridgeTextureWidths.erase(sourceDeckIndex);
        outputRuntime.layerBridgeTextureHeights.erase(sourceDeckIndex);
        outputRuntime.layerBridgeTextureFormats.erase(sourceDeckIndex);
        outputRuntime.layerBridgeFrameIndices.erase(sourceDeckIndex);
        outputRuntime.layerBridgeCueKeys.erase(sourceDeckIndex);
        return nullptr;
      }
      SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
      outputRuntime.layerBridgeTextures[sourceDeckIndex] = texture;
      outputRuntime.layerBridgeTextureWidths[sourceDeckIndex] = width;
      outputRuntime.layerBridgeTextureHeights[sourceDeckIndex] = height;
      outputRuntime.layerBridgeTextureFormats[sourceDeckIndex] = format;
      outputRuntime.layerBridgeFrameIndices.erase(sourceDeckIndex);
      outputRuntime.layerBridgePixelPointers.erase(sourceDeckIndex);
      outputRuntime.layerBridgeCueKeys.erase(sourceDeckIndex);
      return texture;
    }
    return texIt->second;
  }

#if DECKBOY_INPROC_DECODE
  // Get-or-create the per-deck zero-copy bridge: a persistent NV12 or P010
  // ID3D11Texture2D on this output renderer's device, wrapped once as an
  // SDL_Texture. Decoded d3d11va texture-array slices are GPU-copied into it
  // each frame advance — no CPU download, no re-upload. `format` is the
  // decoded surface's layout and must be carried through: taking a 10-bit cue
  // after an 8-bit one has to rebuild the wrap, exactly as a size change does.
  SDL_Texture* ensureLayerGpuTexture(OutputRuntime& outputRuntime,
                                     int sourceDeckIndex,
                                     int width,
                                     int height,
                                     FramePixelFormat format, SDL_Colorspace colorspace) {
    width &= ~1;
    height &= ~1;
    if (width <= 0 || height <= 0) {
      return nullptr;
    }
    auto texIt = outputRuntime.layerGpuTextures.find(sourceDeckIndex);
    if (texIt != outputRuntime.layerGpuTextures.end()) {
      auto sizeIt = outputRuntime.layerGpuTextureSizes.find(sourceDeckIndex);
      auto fmtIt = outputRuntime.layerGpuTextureFormats.find(sourceDeckIndex);
      if (sizeIt != outputRuntime.layerGpuTextureSizes.end() &&
          sizeIt->second == std::make_pair(width, height) &&
          fmtIt != outputRuntime.layerGpuTextureFormats.end() &&
          fmtIt->second == format && deckboyTextureColorspace(texIt->second) == colorspace) {
        return texIt->second;
      }
      if (texIt->second) {
        SDL_DestroyTexture(texIt->second);
      }
      auto d3dIt = outputRuntime.layerGpuTexture2Ds.find(sourceDeckIndex);
      if (d3dIt != outputRuntime.layerGpuTexture2Ds.end()) {
        deckboy::libav::releaseD3D11Texture(d3dIt->second);
        outputRuntime.layerGpuTexture2Ds.erase(d3dIt);
      }
      outputRuntime.layerGpuTextures.erase(texIt);
      outputRuntime.layerGpuTextureSizes.erase(sourceDeckIndex);
      outputRuntime.layerGpuTextureFormats.erase(sourceDeckIndex);
      outputRuntime.layerGpuFrameIndices.erase(sourceDeckIndex);
    }
    void* texture2D = nullptr;
    SDL_Texture* wrapped = deckboy::libav::createWrappedVideoTexture(
      outputRuntime.outputRenderer, width, height, format, &texture2D, colorspace);
    if (!wrapped) {
      return nullptr;
    }
    outputRuntime.layerGpuTextures[sourceDeckIndex] = wrapped;
    outputRuntime.layerGpuTexture2Ds[sourceDeckIndex] = texture2D;
    outputRuntime.layerGpuTextureSizes[sourceDeckIndex] = {width, height};
    outputRuntime.layerGpuTextureFormats[sourceDeckIndex] = format;
    outputRuntime.layerGpuFrameIndices.erase(sourceDeckIndex);
    return wrapped;
  }
#endif

  // Get-or-create the per-overlay bridge texture. Same format-aware rebuild
  // rule as ensureLayerBridgeTexture, keyed by overlay identity instead of
  // deck index.
  // A RENDER TARGET of the given size, cached per key on the runtime. The
  // bridge texture beside this is STATIC-access and is uploaded into; this one
  // is drawn into, which needs TARGET access and so cannot share it.
  SDL_Texture* ensureOverlayBridgeTargetTexture(OutputRuntime& outputRuntime,
                                                const std::string& key,
                                                int width, int height) {
    if (!outputRuntime.outputRenderer || width <= 0 || height <= 0) {
      return nullptr;
    }
    auto& slot = outputRuntime.overlayBridgeTargets[key];
    if (slot.texture && (slot.width != width || slot.height != height)) {
      SDL_DestroyTexture(slot.texture);
      slot.texture = nullptr;
    }
    if (!slot.texture) {
      slot.texture = deckboyCreateTexture(outputRuntime.outputRenderer,
                                          SDL_PIXELFORMAT_RGBA32,
                                          SDL_TEXTUREACCESS_TARGET, width, height);
      slot.width = width;
      slot.height = height;
    }
    return slot.texture;
  }

  SDL_Texture* ensureOverlayBridgeTexture(OutputRuntime& outputRuntime,
                                          const std::string& overlayKey,
                                          int width,
                                          int height,
                                          Uint32 format, SDL_Colorspace colorspace = SDL_COLORSPACE_SRGB) {
    if (width <= 0 || height <= 0) {
      return nullptr;
    }
    auto texIt = outputRuntime.overlayBridgeTextures.find(overlayKey);
    bool needsRecreate = texIt == outputRuntime.overlayBridgeTextures.end();
    if (!needsRecreate) {
      int prevW = outputRuntime.overlayBridgeTextureWidths[overlayKey];
      int prevH = outputRuntime.overlayBridgeTextureHeights[overlayKey];
      Uint32 prevFmt = outputRuntime.overlayBridgeTextureFormats[overlayKey];
      needsRecreate = prevW != width || prevH != height || prevFmt != format ||
                      deckboyTextureColorspace(texIt->second) != colorspace;
    }
    if (needsRecreate) {
      if (texIt != outputRuntime.overlayBridgeTextures.end() && texIt->second) {
        SDL_DestroyTexture(texIt->second);
      }
      SDL_Texture* texture = deckboyCreateTexture(
        outputRuntime.outputRenderer,
        format,
        SDL_TEXTUREACCESS_STREAMING,
        width,
        height, colorspace
      );
      if (!texture) {
        outputRuntime.overlayBridgeTextures.erase(overlayKey);
        outputRuntime.overlayBridgeTextureWidths.erase(overlayKey);
        outputRuntime.overlayBridgeTextureHeights.erase(overlayKey);
        outputRuntime.overlayBridgeTextureFormats.erase(overlayKey);
        outputRuntime.overlayBridgeFrameIndices.erase(overlayKey);
        outputRuntime.overlayBridgeCueKeys.erase(overlayKey);
        return nullptr;
      }
      SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
      outputRuntime.overlayBridgeTextures[overlayKey] = texture;
      outputRuntime.overlayBridgeTextureWidths[overlayKey] = width;
      outputRuntime.overlayBridgeTextureHeights[overlayKey] = height;
      outputRuntime.overlayBridgeTextureFormats[overlayKey] = format;
      outputRuntime.overlayBridgeFrameIndices.erase(overlayKey);
      outputRuntime.overlayBridgeCueKeys.erase(overlayKey);
      outputRuntime.transitionUploadStamps.erase(overlayKey);
      return texture;
    }
    return texIt->second;
  }

  // A geometry oscillator's swing this frame, as a fraction of its range:
  // -depth/2..+depth/2, or 0..depth for the one-sided Audio shape (silence
  // leaves the picture where the operator put it). 0 when it is off.
  double geoLfoSwing(const deckboy::effects::ParamLfo& lfo) const {
    if (!lfo.on) {
      return 0.0;
    }
    const double unit = deckboy::effects::lfoUnitValue(lfo, lfoSeconds_, lfoBeats_,
                                                       reactiveAudioLevel_);
    return deckboy::effects::lfoShapeIsOneSided(lfo.shape)
      ? unit * static_cast<double>(lfo.depth)
      : (unit - 0.5) * static_cast<double>(lfo.depth);
  }

  // For the 0-1 geometry (the crops): the effect parameters' own rule.
  float lfoApplyGeo(const deckboy::effects::ParamLfo& lfo, float base) const {
    return deckboy::effects::lfoApply(lfo, base, lfoSeconds_, lfoBeats_, reactiveAudioLevel_);
  }

  // WHERE A CUE'S PICTURE LANDS inside a target: the crop, the scale mode, the
  // cue's size, offset and rotation, and the geometry oscillators. One function,
  // because the compositor draws with it and the corner-pin editor puts its
  // handles with it -- two copies would put the handles where the picture is not.
  // ── SUBTITLES (CAPTIONS > LOOK, James 2026-12-02) ──────────────────────
  //
  // One look, drawn by the output and by the monitor alike, on the cue's
  // PICTURE: `pic` is where the picture lands, so the words move and scale
  // with it, and `fade` is the picture's own fade. Every size is a share of
  // the picture's height (Cue::subtitleSize, subtitleEdge), each with an
  // oscillator through Cue::paramLfo, on the frame's one LFO clock. A line
  // wider than the picture is drawn smaller rather than spilling past it.
  // `clip` is the raster: a picture moved half off the screen keeps its
  // words with it, cut where the screen ends.
  double subtitleLookNow(const Cue& cue, deckboy::params::NumericParam id) const {
    double value = 0.0;
    readNumericParam(cue, id, value);
    const auto it = cue.paramLfo.find(static_cast<int>(id));
    const deckboy::params::NumericParamSpec* spec = deckboy::params::numericParamSpec(id, &cue);
    if (it != cue.paramLfo.end() && it->second.on && spec) {
      const auto& lfo = it->second;
      const double unit = deckboy::effects::lfoUnitValue(lfo, lfoSeconds_, lfoBeats_, std::clamp(reactiveAudioLevel_, 0.0, 1.0));
      const double swing = deckboy::effects::lfoShapeIsPhone(lfo.shape) && deckboy::effects::lfoShapeIsOneSided(lfo.shape)
                             ? unit : unit - 0.5;
      value = std::clamp(value + swing * static_cast<double>(lfo.depth) * (spec->hi - spec->lo), spec->lo, spec->hi);
    }
    return value / 100.0;
  }

  void drawCueSubtitles(SDL_Renderer* renderer, const Cue& cue, const SDL_Rect& pic, const SDL_Rect& clip,
                        double seconds, float fade) {
    if (!renderer || pic.w <= 0 || pic.h <= 0 || fade <= 0.003f) return;
    const std::string key = cue.subtitlePath.empty() ? (cue.path + "::" + cue.subtitleStreamId) : cue.subtitlePath;
    const auto cacheIt = subtitleCache_.find(key);
    if (cacheIt == subtitleCache_.end()) return;
    const auto* entry = cacheIt->second.entryAtTime(seconds);
    if (!entry) return;
    const auto lines = splitLines(deckboy::core::stripSubtitleTags(entry->text));
    const SDL_Color ink {static_cast<Uint8>((cue.subtitleColour >> 16) & 0xFF),
                        static_cast<Uint8>((cue.subtitleColour >> 8) & 0xFF),
                        static_cast<Uint8>(cue.subtitleColour & 0xFF), 255};
    std::vector<std::pair<const TextTextureEntry*, const TextTextureEntry*>> rows;
    for (const std::string& line : lines) {
      if (line.empty()) continue;
      const TextTextureEntry* words = cachedTextTexture(renderer, fontBase_, line, ink);
      const TextTextureEntry* shade = cachedTextTexture(renderer, fontBase_, line, SDL_Color {0, 0, 0, 255});
      if (!words || !words->texture || words->h <= 0) continue;
      rows.emplace_back(words, shade);
    }
    if (rows.empty()) return;
    float lineH = std::max(6.0f, static_cast<float>(pic.h * subtitleLookNow(cue, deckboy::params::NumericParam::SubtitleSize)));
    float widest = 0.0f;
    for (const auto& row : rows) widest = std::max(widest, static_cast<float>(scaledLabelWidth(*row.first, lineH)));
    const int style = std::clamp(cue.subtitleStyle, 0, 2);
    const float padX = style == 0 ? lineH * 0.45f : lineH * 0.15f;
    const float room = static_cast<float>(pic.w) * 0.96f - padX * 2.0f;
    if (widest > room && widest > 0.0f) {   // too wide for the picture: smaller, not past its edge
      lineH *= room / widest;
      widest = room;
    }
    const float padY = lineH * 0.2f;
    const float boxW = widest + padX * 2.0f;
    const float boxH = static_cast<float>(rows.size()) * lineH + padY * 2.0f;
    const float edge = static_cast<float>(pic.h * subtitleLookNow(cue, deckboy::params::NumericParam::SubtitleEdge));
    const float boxX = pic.x + (pic.w - boxW) / 2.0f;
    const float boxY = cue.subtitlePlace == 1 ? pic.y + edge : pic.y + pic.h - edge - boxH;
    const Uint8 alpha = static_cast<Uint8>(std::lround(std::clamp(fade, 0.0f, 1.0f) * 255.0f));

    SDL_Rect previousClip {};
    const bool hadClip = SDL_RenderClipEnabled(renderer);
    if (hadClip) SDL_GetRenderClipRect(renderer, &previousClip);
    SDL_Rect cut = clip;
    if (hadClip) SDL_GetRectIntersection(&cut, &previousClip, &cut);
    SDL_SetRenderClipRect(renderer, &cut);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    if (style == 0) {   // BOX: the look every cue had before
      SDL_SetRenderDrawColor(renderer, 0, 0, 0, static_cast<Uint8>(std::lround(160.0f * alpha / 255.0f)));
      const SDL_FRect box {boxX, boxY, boxW, boxH};
      SDL_RenderFillRect(renderer, &box);
    }
    const float unit = std::max(1.0f, lineH * 0.05f);
    for (std::size_t li = 0; li < rows.size(); ++li) {
      const auto* words = rows[li].first;
      const auto* shade = rows[li].second;
      const SDL_FRect at = scaledLabelRect(*words, 0.0, boxY + padY + li * lineH, lineH);
      const SDL_FRect dst {pic.x + (pic.w - at.w) / 2.0f, at.y, at.w, at.h};
      auto stamp = [&](float dx, float dy, Uint8 a) {
        if (!shade || !shade->texture) return;
        SDL_SetTextureAlphaMod(shade->texture, a);
        const SDL_FRect r {dst.x + dx, dst.y + dy, dst.w, dst.h};
        SDL_RenderTexture(renderer, shade->texture, nullptr, &r);
        SDL_SetTextureAlphaMod(shade->texture, 255);
      };
      if (style == 0) {
        stamp(unit, unit, alpha);
      } else if (style == 1) {   // OUTLINE: a black edge all round each letter
        const float r = std::max(1.0f, lineH * 0.06f);
        for (int k = 0; k < 16; ++k) {
          const double a = k * 3.14159265358979 / 8.0;
          stamp(static_cast<float>(std::cos(a) * r), static_cast<float>(std::sin(a) * r), alpha);
        }
      } else {   // SHADOW: soft, below and to the right
        stamp(unit * 2.4f, unit * 2.4f, static_cast<Uint8>(alpha * 0.35f));
        stamp(unit * 1.6f, unit * 1.6f, static_cast<Uint8>(alpha * 0.5f));
        stamp(unit * 1.0f, unit * 1.0f, static_cast<Uint8>(alpha * 0.6f));
      }
      SDL_SetTextureAlphaMod(words->texture, alpha);
      SDL_RenderTexture(renderer, words->texture, nullptr, &dst);
      SDL_SetTextureAlphaMod(words->texture, 255);
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderClipRect(renderer, hadClip ? &previousClip : nullptr);
  }

  struct CuePlacement {
    SDL_Rect source {};
    SDL_Rect destination {};
    float rotationDegrees = 0.0f;
    SDL_FlipMode flip = SDL_FLIP_NONE;   // Cue::flipHorizontal / flipVertical
  };
  // `raster` is the output the target stands for, when the target is a
  // PREVIEW of it (the desk's monitors): the cue's offsets are output pixels
  // and 1:1 is one source pixel per output pixel, so both are scaled down to
  // the preview. Zero means the target is the output itself. Without it the
  // monitor moved a cue four times as far as the screen did, and drew a 1:1
  // cue at full size inside a preview a quarter as wide.
  CuePlacement cuePlacementFor(const Cue* cue, int textureWidth, int textureHeight,
                               const SDL_Rect& target, int rasterW = 0) const {
    const double previewScale = rasterW > 0
      ? static_cast<double>(target.w) / static_cast<double>(rasterW)
      : 1.0;
    float cropLeft = cue ? cue->cropLeft : 0.0f;
    float cropRight = cue ? cue->cropRight : 0.0f;
    float cropTop = cue ? cue->cropTop : 0.0f;
    float cropBottom = cue ? cue->cropBottom : 0.0f;
    // THE GEOMETRY OSCILLATORS, evaluated here because every picture of a cue
    // -- the output, a second screen, the preview -- is placed by this one
    // function. Same clock the effect LFOs read, so a size pulse and an
    // effect parameter on one cue stay in step.
    const bool geoLfo = cue && cueHasGeometryLfo(*cue);
    if (geoLfo) {
      const deckboy::effects::LfoTakeScope onceFrom(cue->id);
      const auto& L = cue->geometryLfo;
      cropLeft = lfoApplyGeo(L[kGeoLfoCropLeft], cropLeft);
      cropRight = lfoApplyGeo(L[kGeoLfoCropRight], cropRight);
      cropTop = lfoApplyGeo(L[kGeoLfoCropTop], cropTop);
      cropBottom = lfoApplyGeo(L[kGeoLfoCropBottom], cropBottom);
    }
    int cropL = std::clamp(static_cast<int>(std::lround(static_cast<double>(textureWidth) * cropLeft)), 0, textureWidth - 1);
    int cropR = std::clamp(static_cast<int>(std::lround(static_cast<double>(textureWidth) * cropRight)), 0, textureWidth - 1);
    int cropT = std::clamp(static_cast<int>(std::lround(static_cast<double>(textureHeight) * cropTop)), 0, textureHeight - 1);
    int cropB = std::clamp(static_cast<int>(std::lround(static_cast<double>(textureHeight) * cropBottom)), 0, textureHeight - 1);
    int srcW = std::max(1, textureWidth - cropL - cropR);
    int srcH = std::max(1, textureHeight - cropT - cropB);
    const SDL_Rect source {cropL, cropT, srcW, srcH};
    ScaleMode scaleMode = cue ? cue->scaleMode : ScaleMode::Fit;
    double baseScaleX = 1.0;
    double baseScaleY = 1.0;
    if (scaleMode == ScaleMode::Fit) {
      double fit = std::min(
        static_cast<double>(target.w) / static_cast<double>(srcW),
        static_cast<double>(target.h) / static_cast<double>(srcH)
      );
      baseScaleX = fit;
      baseScaleY = fit;
    } else if (scaleMode == ScaleMode::Fill) {
      double fill = std::max(
        static_cast<double>(target.w) / static_cast<double>(srcW),
        static_cast<double>(target.h) / static_cast<double>(srcH)
      );
      baseScaleX = fill;
      baseScaleY = fill;
    } else if (scaleMode == ScaleMode::Stretch) {
      baseScaleX = static_cast<double>(target.w) / static_cast<double>(srcW);
      baseScaleY = static_cast<double>(target.h) / static_cast<double>(srcH);
    } else if (rasterW > 0) {
      // 1:1 is in SOURCE pixels, and a preview's texture can be a smaller
      // copy of the source than the one the output draws.
      const double sourcePerTexel = cue && cue->width > 0
        ? static_cast<double>(cue->width) / static_cast<double>(textureWidth)
        : 1.0;
      baseScaleX = baseScaleY = previewScale * sourcePerTexel;
    }
    float outputScaleX = cue ? cue->outputScaleX : 1.0f;
    float outputScaleY = cue ? cue->outputScaleY : 1.0f;
    // Output pixels, so scaled to a preview. The oscillators' swing, added
    // below, is already a share of the target.
    float offsetX = cue ? static_cast<float>(cue->outputOffsetX * previewScale) : 0.0f;
    float offsetY = cue ? static_cast<float>(cue->outputOffsetY * previewScale) : 0.0f;
    float rotationDegrees = cue ? cue->outputRotationDegrees : 0.0f;
    if (geoLfo) {
      const deckboy::effects::LfoTakeScope onceFrom(cue->id);
      const auto& L = cue->geometryLfo;
      // Position: depth 1 is half the frame either way.
      offsetX += static_cast<float>(geoLfoSwing(L[kGeoLfoOffsetX]) * target.w);
      offsetY += static_cast<float>(geoLfoSwing(L[kGeoLfoOffsetY]) * target.h);
      // Size, in OCTAVES: depth 1 is half size to double size. A linear swing
      // would shrink further than it grows and read as lopsided.
      const auto& sx = L[kGeoLfoScaleX];
      const auto& sy = L[kGeoLfoScaleY];
      const float fx = sx.on ? static_cast<float>(std::pow(2.0, geoLfoSwing(sx) * 2.0)) : 1.0f;
      const float fy = sy.on ? static_cast<float>(std::pow(2.0, geoLfoSwing(sy) * 2.0)) : fx;
      outputScaleX *= fx;
      outputScaleY *= fy;
      // Rotation: depth 1 is half a turn either way, so a saw spins it round.
      rotationDegrees += static_cast<float>(geoLfoSwing(L[kGeoLfoRotation]) * 360.0);
    }
    // WIGGLE: the Lower Third's bob and tilt, on any picture.
    if (cue && cue->geometryWiggle) {
      const auto wig = deckboy::effects::geometryWiggleAt(cue->id, lfoSeconds_);
      rotationDegrees += wig.degrees;
      offsetY -= wig.lift * static_cast<float>(target.h) * 0.02f;
    }
    int drawW = std::max(1, static_cast<int>(std::round(srcW * baseScaleX * static_cast<double>(outputScaleX))));
    int drawH = std::max(1, static_cast<int>(std::round(srcH * baseScaleY * static_cast<double>(outputScaleY))));
    SDL_Rect destination {
      target.x + (target.w - drawW) / 2 + static_cast<int>(offsetX),
      target.y + (target.h - drawH) / 2 + static_cast<int>(offsetY),
      drawW,
      drawH
    };
    const SDL_FlipMode flip = static_cast<SDL_FlipMode>((cue && cue->flipHorizontal ? SDL_FLIP_HORIZONTAL : 0) |
                                                        (cue && cue->flipVertical ? SDL_FLIP_VERTICAL : 0));
    return CuePlacement {source, destination, rotationDegrees, flip};
  }

  void renderTextureWithCueGeometry(SDL_Renderer* renderer,
                                    SDL_Texture* texture,
                                    int textureWidth,
                                    int textureHeight,
                                    const Cue* cue,
                                    const SDL_Rect& target,
                                    // The caller's blend mode. Defaulted, so
                                    // every existing call site is unchanged --
                                    // but no longer forced, because this
                                    // function used to overwrite whatever the
                                    // caller had just set and that silently
                                    // discarded the VJ mixer's add and
                                    // multiply while dissolve appeared to work.
                                    SDL_BlendMode blendMode = SDL_BLENDMODE_BLEND,
                                    // The LAYER's own corner pin, when it has
                                    // one. Null for every caller that is not
                                    // compositing a mapped layer, which is
                                    // all of them but one.
                                    const OutputLayer* layerWarp = nullptr,
                                    // The output raster `target` previews, if
                                    // it is a preview; see cuePlacementFor.
                                    int rasterW = 0,
                                    // The size the texture STANDS IN FOR, when
                                    // it is a reduced copy (DecodedFrame::
                                    // logicalWidth). 0 = the texture's own.
                                    int placedWidth = 0,
                                    int placedHeight = 0) {
    if (!renderer || !texture || textureWidth <= 0 || textureHeight <= 0) {
      return;
    }
    if (placedWidth <= 0 || placedHeight <= 0) {
      placedWidth = textureWidth;
      placedHeight = textureHeight;
    }
    const bool reduced = placedWidth != textureWidth || placedHeight != textureHeight;
    const CuePlacement placed = cuePlacementFor(cue, placedWidth, placedHeight, target, rasterW);
    const SDL_Rect& source = placed.source;   // in PLACED pixels
    const SDL_Rect& destination = placed.destination;
    const float rotationDegrees = placed.rotationDegrees;
    const SDL_FlipMode flip = placed.flip;
    SDL_SetTextureBlendMode(texture, blendMode);
    // Clip to target so Fill/Unscaled modes don't overflow into other UI elements
    SDL_Rect prevClip;
    bool hadClip = SDL_RenderClipEnabled(renderer);
    if (hadClip) SDL_GetRenderClipRect(renderer, &prevClip);
    // Keep the caller's reveal mask. Replacing it with target made wipes and
    // iris draw the whole outgoing picture until the last frame, then snap.
    SDL_Rect drawClip = target;
    if (hadClip && !SDL_GetRectIntersection(&prevClip, &target, &drawClip)) return;
    SDL_SetRenderClipRect(renderer, &drawClip);
    // THE ONE PLACE THIS IS NOT A FLAT QUAD.
    //
    // A cue with the mesh armed is drawn as a displaced grid instead of a
    // rectangle: same texture, same destination, more vertices, and a height
    // taken from the picture. Falls back to the ordinary blit whenever the
    // brightness field is not available, so a mesh cue on a source that
    // cannot be sampled still shows its picture rather than nothing.
    // NOT filtered linearly. Setting SDL_SCALEMODE_LINEAR on this texture
    // for the mesh draw -- an obvious-looking fix for the stipple that
    // point sampling gives a warped surface -- made the whole layer render
    // BLACK. Measured: mesh off 16, mesh on 0. Left nearest until that is
    // understood; a stippled surface beats no surface.
    if (cue && cue->meshEnabled && cue->meshHeight > 0.001f &&
        renderDisplacementMesh(renderer, texture, destination,
                               meshLumaField_, meshLumaW_, meshLumaH_,
                               cue->meshHeight, cue->meshTiltX,
                               static_cast<float>(meshDriftYaw(*cue)),
                               cue->meshGrid, 1.0f)) {
      SDL_SetRenderClipRect(renderer, hadClip ? &prevClip : nullptr);
      return;
    }
    // SMOOTH UNLESS THE CUE ASKS FOR HARD PIXELS (Cue::hardPixels). Every
    // texture here is made with SDL's nearest scale mode (deckboyCreateTexture,
    // right for the desk's own drawing), so a 640x360 clip on a 1080p output
    // was drawn in 3x3 blocks and a 4K one shrunk onto 1080p shimmered.
    // Video and photos are now scaled linearly, as every player does; a cue
    // for pixel art keeps square pixels. Only with a cue: callers without
    // one keep the texture's own mode. Put back on the way out, because a
    // texture can be shared with another output or the desk.
    struct ScaleFor {
      SDL_Texture* texture = nullptr;
      SDL_ScaleMode was = SDL_SCALEMODE_NEAREST;
      ~ScaleFor() { if (texture) SDL_SetTextureScaleMode(texture, was); }
    } scaleFor;
    if (cue && SDL_GetTextureScaleMode(texture, &scaleFor.was)) {
      const SDL_ScaleMode want = cue->hardPixels ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR;
      if (want != scaleFor.was && SDL_SetTextureScaleMode(texture, want)) scaleFor.texture = texture;
    }
    // -- THE LAYER'S CORNER PIN ------------------------------------------
    //
    // Four vertices instead of a rect, so a layer can be pinned onto a
    // surface that is not square-on to the projector. The OUTPUT's warp is
    // applied later over the finished raster; this one is about where the
    // content sits inside it, and the two compose.
    //
    // The offsets are fractions of the DESTINATION, so a pin survives the
    // layer being moved or resized -- which is the whole reason they are not
    // stored in pixels the way the output's are.
    //
    // Rotation is not applied here. A cue rotation and a corner pin are two
    // ways of saying the same thing and composing them silently produces a
    // quad nobody asked for; the pin wins, because it is the more specific
    // instruction. A rotated cue on a pinned layer is warned about below.
    if (layerWarp && layerWarp->warpEnabled) {
      const float dx = static_cast<float>(destination.x);
      const float dy = static_cast<float>(destination.y);
      const float dw = static_cast<float>(destination.w);
      const float dh = static_cast<float>(destination.h);
      SDL_FPoint p0 {dx + layerWarp->warpTopLeftX * dw,
                     dy + layerWarp->warpTopLeftY * dh};
      SDL_FPoint p1 {dx + dw + layerWarp->warpTopRightX * dw,
                     dy + layerWarp->warpTopRightY * dh};
      SDL_FPoint p2 {dx + dw + layerWarp->warpBottomRightX * dw,
                     dy + dh + layerWarp->warpBottomRightY * dh};
      SDL_FPoint p3 {dx + layerWarp->warpBottomLeftX * dw,
                     dy + dh + layerWarp->warpBottomLeftY * dh};
      float u0 = static_cast<float>(source.x) / static_cast<float>(placedWidth);
      float v0 = static_cast<float>(source.y) / static_cast<float>(placedHeight);
      float u1 = static_cast<float>(source.x + source.w) /
                 static_cast<float>(placedWidth);
      float v1 = static_cast<float>(source.y + source.h) /
                 static_cast<float>(placedHeight);
      if (flip & SDL_FLIP_HORIZONTAL) std::swap(u0, u1);   // a flipped cue, pinned
      if (flip & SDL_FLIP_VERTICAL) std::swap(v0, v1);
      const SDL_FColor kOpaque {1.0f, 1.0f, 1.0f, 1.0f};
      SDL_Vertex verts[4] {
        {p0, kOpaque, SDL_FPoint {u0, v0}},
        {p1, kOpaque, SDL_FPoint {u1, v0}},
        {p2, kOpaque, SDL_FPoint {u1, v1}},
        {p3, kOpaque, SDL_FPoint {u0, v1}},
      };
      // PERSPECTIVE: the output warp's projective mesh, fed this layer's quad.
      // No edge blend on a layer, so the deck it would read blends from is
      // never looked at.
      if (layerWarp->warpPerspective) {
        static const Deck kNoBlend {};
        if (renderPerspectiveWarp(renderer, texture, kNoBlend,
                                  SDL_FPoint {u0, v0}, SDL_FPoint {u1, v0},
                                  SDL_FPoint {u1, v1}, SDL_FPoint {u0, v1},
                                  p0, p1, p2, p3, false)) {
          SDL_SetRenderClipRect(renderer, hadClip ? &prevClip : nullptr);
          return;
        }
      }
      const int indices[6] {0, 1, 2, 0, 2, 3};
      if (SDL_RenderGeometry(renderer, texture, verts, 4, indices, 6)) {
        SDL_SetRenderClipRect(renderer, hadClip ? &prevClip : nullptr);
        return;
      }
      // Geometry can fail on a renderer that cannot do it. Falling through
      // to the flat blit shows the picture unmapped, which is wrong but
      // visible -- and visible beats a black layer nobody can diagnose.
    }
    // LAYER STYLES (app_layer_style.ipp): border, shadow, glow, corners and
    // the rest, on the flat draw. A corner-pinned or meshed layer is drawn
    // above without them.
    if (cue && cue->layerStyle.any()) {
      const float sx = static_cast<float>(textureWidth) / static_cast<float>(placedWidth);
      const float sy = static_cast<float>(textureHeight) / static_cast<float>(placedHeight);
      const SDL_FRect srcF {source.x * sx, source.y * sy, source.w * sx, source.h * sy};
      const SDL_FRect dstF {static_cast<float>(destination.x), static_cast<float>(destination.y),
                            static_cast<float>(destination.w), static_cast<float>(destination.h)};
      const deckboy::effects::LfoTakeScope onceFrom(cue->id);
      const deckboy::style::LayerStyle styleNow = deckboy::params::layerStyleNow(*cue, lfoSeconds_, lfoBeats_, 0.0);
      if (drawStyledLayer(renderer, texture, srcF, dstF, rotationDegrees, flip, blendMode, styleNow)) {
        SDL_SetRenderClipRect(renderer, hadClip ? &prevClip : nullptr);
        return;
      }
    }
    SDL_Point center {destination.w / 2, destination.h / 2};
    if (reduced) {
      // The same source rectangle, in the reduced texture's own pixels.
      const float sx = static_cast<float>(textureWidth) / static_cast<float>(placedWidth);
      const float sy = static_cast<float>(textureHeight) / static_cast<float>(placedHeight);
      const SDL_FRect srcF {source.x * sx, source.y * sy, source.w * sx, source.h * sy};
      const SDL_FRect dstF {static_cast<float>(destination.x), static_cast<float>(destination.y),
                            static_cast<float>(destination.w), static_cast<float>(destination.h)};
      const SDL_FPoint centerF {destination.w / 2.0f, destination.h / 2.0f};
      ::SDL_RenderTextureRotated(renderer, texture, &srcF, &dstF, rotationDegrees, &centerF, flip);
    } else {
      SDL_RenderTextureRotated(renderer, texture, &source, &destination, rotationDegrees, &center, flip);
    }
    SDL_SetRenderClipRect(renderer, hadClip ? &prevClip : nullptr);
  }

  SDL_Rect compositeSlotRectForTarget(const CompositeSlot& slot, const SDL_Rect& target) const {
    int x = target.x + static_cast<int>(std::lround(slot.normX * static_cast<float>(target.w)));
    int y = target.y + static_cast<int>(std::lround(slot.normY * static_cast<float>(target.h)));
    int w = static_cast<int>(std::lround(slot.normW * static_cast<float>(target.w)));
    int h = static_cast<int>(std::lround(slot.normH * static_cast<float>(target.h)));
    w = std::max(24, std::min(w, target.w));
    h = std::max(24, std::min(h, target.h));
    if (x + w > target.x + target.w) {
      x = target.x + target.w - w;
    }
    if (y + h > target.y + target.h) {
      y = target.y + target.h - h;
    }
    x = std::max(target.x, x);
    y = std::max(target.y, y);
    return SDL_Rect {x, y, w, h};
  }

  void renderCompositeCuePlaceholder(SDL_Renderer* renderer,
                                     const SDL_Rect& target,
                                     const Cue& cue,
                                     bool liveContext) {
    if (!renderer || target.w <= 0 || target.h <= 0) {
      return;
    }
    SDL_Color background = cue.compositeBackgroundColor.a == 0
      ? SDL_Color {18, 24, 18, 255}
      : cue.compositeBackgroundColor;
    Primitives::fillRect(renderer, target, background);
    Primitives::strokeRect(renderer, target, pal.dark);

    static constexpr std::array<SDL_Color, 4> kSlotFills {{
      SDL_Color {139, 172, 15, 220},
      SDL_Color {104, 136, 15, 220},
      SDL_Color {72, 96, 16, 220},
      SDL_Color {48, 80, 24, 220},
    }};

    int drawnSlots = 0;
    for (size_t i = 0; i < cue.compositeSlots.size(); ++i) {
      const CompositeSlot& slot = cue.compositeSlots[i];
      if (!slot.visible) {
        continue;
      }
      SDL_Rect slotRect = compositeSlotRectForTarget(slot, target);
      SDL_Color fill = kSlotFills[i % kSlotFills.size()];
      SDL_Color stroke = pal.deep;
      Primitives::fillRect(renderer, slotRect, fill);
      Primitives::strokeRect(renderer, slotRect, stroke);
      if (slotRect.w > 2 && slotRect.h > 2) {
        Primitives::strokeRect(renderer, insetRect(slotRect, 1), pal.light);
      }

      SDL_Rect titleRect {slotRect.x + 6, slotRect.y + 6, slotRect.w - 12, 14};
      SDL_Rect typeRect {slotRect.x + 6, slotRect.y + 22, slotRect.w - 12, 12};
      SDL_Rect sourceRect {slotRect.x + 6, slotRect.y + 38, slotRect.w - 12, std::max(12, slotRect.h - 52)};
      drawTextSafe(renderer, fontSmall_, titleRect,
                   slot.name.empty() ? compositeSlotDefaultName(static_cast<int>(i)) : slot.name,
                   pal.deep);
      drawTextSafe(renderer, fontSmall_, typeRect,
                   compositeSourceTypeLabel(slot.sourceType),
                   pal.dark);
      drawTextSafe(renderer, fontSmall_, sourceRect,
                   compositeSourceDisplayLabel(slot),
                   pal.deep);
      ++drawnSlots;
    }

    if (drawnSlots == 0) {
      drawCenteredTextSafe(renderer, fontBase_, target,
                           "COMPOSITE CUE", pal.light);
      SDL_Rect hintRect {target.x + 18, target.y + target.h / 2 + 10, target.w - 36, 18};
      drawCenteredTextSafe(renderer, fontSmall_, hintRect,
                           "Add slot sources in the cue inspector", pal.mid);
    } else {
      SDL_Rect footerRect {target.x + 8, target.y + target.h - 22, target.w - 16, 14};
      std::string footer = std::string(liveContext ? "LIVE " : "PREVIEW ")
        + "COMPOSITE · " + compositeLayoutPresetLabel(cue.compositeLayoutPreset);
      drawTextSafe(renderer, fontSmall_, footerRect, footer, pal.light);
    }
  }

  // How much of this deck the crossfader is letting through, and how it
  // combines with what is under it.
  //
  // Both decks fade rather than only the incoming one, because they are drawn
  // over black: holding A at full until B covered it would be a wipe, not a
  // dissolve. Add and multiply are ways of COMBINING two pictures, so there
  // the base stays at full and only the incoming deck rides the fader.
  // THE CROSSFADER, as the compositor sees it: what to multiply a stack
  // entry's opacity by, and what to blend it with.
  //
  // Takes the STACK POSITION rather than a deck, because an output's
  // crossfader is about its own layers -- the same playlist can sit on two
  // outputs and be faded on one of them only. vjLayerGain could not express
  // that: it knew about decks and about one output.
  double outputCrossfadeGain(int outputIndex, int stackIndex,
                             SDL_BlendMode& blendOut) const {
    blendOut = SDL_BLENDMODE_BLEND;
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return 1.0;
    }
    const OutputTarget& output = project_.outputs[outputIndex];
    // EVERY LAYER HAS ITS OWN BLEND, and it applies all the time, not only
    // while the crossfader moves. Index 0 is the base: it has no OutputLayer
    // record and is drawn plain. Before 0.99.426 a layer's blend was read only
    // by the crossfader, and nothing could set it, so add and multiply never
    // reached an output.
    std::string mode = "dissolve";
    if (stackIndex > 0 && stackIndex - 1 < static_cast<int>(output.layerDecks.size())) {
      const std::string& layerMode = output.layerDecks[stackIndex - 1].blendMode;
      if (!layerMode.empty()) {
        mode = layerMode;
      }
    }
    auto useMode = [&]() {
      // A MASKED layer is drawn onto clear first and blended once, when it
      // is laid on the compositor (app_masks.ipp): record the mode for then.
      if (maskBlendCapture_) {
        maskCapturedMode_ = mode;
      } else {
        blendOut = vjBlendModeFor(mode);
      }
    };
    useMode();
    if (!output.crossfadeEnabled) {
      return 1.0;
    }
    const int stackSize = static_cast<int>(output.layerDecks.size()) + 1;
    const int from = std::clamp(output.crossfadeFrom, 0, stackSize - 1);
    const int to = std::clamp(output.crossfadeTo, 0, stackSize - 1);
    if (from == to) {
      return 1.0;   // a crossfader with one end is not a crossfader
    }
    const double mix = std::clamp(output.crossfadeMix, 0.0, 1.0);
    if (stackIndex == to) {
      return mix;
    }
    if (stackIndex == from) {
      // ONLY DISSOLVE FADES THE OUTGOING SIDE. Every other mode leaves it at
      // full and brings the incoming one in over it, which is what makes add
      // and multiply look like themselves rather than like a crossfade
      // wearing a costume. The mode that decides is the INCOMING layer's.
      std::string incoming = "dissolve";
      if (to > 0 && to - 1 < static_cast<int>(output.layerDecks.size()) &&
          !output.layerDecks[to - 1].blendMode.empty()) {
        incoming = output.layerDecks[to - 1].blendMode;
      }
      return incoming == "dissolve" ? (1.0 - mix) : 1.0;
    }
    return 1.0;
  }

  double vjLayerGain(int deckIndex, SDL_BlendMode& blendOut) const {
    blendOut = SDL_BLENDMODE_BLEND;
    if (!project_.vjModeEnabled || project_.decks.size() < 2) {
      return 1.0;
    }
    const int deckCount = static_cast<int>(project_.decks.size());
    const int deckA = std::clamp(project_.vjDeckA, 0, deckCount - 1);
    const int deckB = std::clamp(project_.vjDeckB, 0, deckCount - 1);
    if (deckA == deckB) {
      return 1.0;
    }
    const double mix = std::clamp(project_.vjMixPosition, 0.0, 1.0);
    const std::string& mode = project_.vjBlendMode;
    // Only DISSOLVE fades A out as B comes in. Every other mode leaves A at
    // full and brings B in over it, which is what makes them look like
    // themselves rather than like a crossfade wearing a costume.
    const bool dissolve = mode == "dissolve";
    if (deckIndex == deckB) {
      blendOut = vjBlendModeFor(mode);
      return mix;
    }
    if (deckIndex == deckA) {
      return dissolve ? (1.0 - mix) : 1.0;
    }
    return 1.0;
  }

  // The blend the B deck is drawn with.
  //
  // There were three modes: dissolve, add, and a "multiply" that used
  // SDL_BLENDMODE_MOD -- which ignores the source alpha entirely, so it
  // snapped to full the moment the fader left zero instead of mixing in. The
  // rest are composed from SDL's blend factors and operations, which is enough
  // for the classic set and for several that a video mixer rarely offers:
  // MINIMUM and MAXIMUM blending are in every paint program and almost no VJ
  // desk.
  //
  // Composed once each and cached: SDL_ComposeCustomBlendMode is cheap but
  // this runs per deck per output per frame.
  static SDL_BlendMode vjBlendModeFor(const std::string& mode) {
    auto compose = [](SDL_BlendFactor srcF, SDL_BlendFactor dstF,
                      SDL_BlendOperation op) {
      // Alpha is left alone -- these are colour operations, and letting the
      // operation loose on alpha is what turns "darken" into "vanish".
      return SDL_ComposeCustomBlendMode(srcF, dstF, op,
                                        SDL_BLENDFACTOR_ONE,
                                        SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                                        SDL_BLENDOPERATION_ADD);
    };
    // src is scaled by its own alpha throughout, so every mode still RESPONDS
    // TO THE FADER instead of snapping on at the first touch.
    static const SDL_BlendMode kScreen = compose(
      SDL_BLENDFACTOR_ONE_MINUS_DST_COLOR, SDL_BLENDFACTOR_ONE,
      SDL_BLENDOPERATION_ADD);
    static const SDL_BlendMode kMultiply = compose(
      SDL_BLENDFACTOR_DST_COLOR, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
      SDL_BLENDOPERATION_ADD);
    static const SDL_BlendMode kLighten = compose(
      SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDFACTOR_ONE,
      SDL_BLENDOPERATION_MAXIMUM);
    static const SDL_BlendMode kDarken = compose(
      SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDFACTOR_ONE,
      SDL_BLENDOPERATION_MINIMUM);
    static const SDL_BlendMode kSubtract = compose(
      SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDFACTOR_ONE,
      SDL_BLENDOPERATION_SUBTRACT);
    static const SDL_BlendMode kUndercut = compose(
      SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDFACTOR_ONE,
      SDL_BLENDOPERATION_REV_SUBTRACT);
    // B is admitted only where A is already dark, so the incoming picture
    // grows out of the shadows of the outgoing one.
    static const SDL_BlendMode kInfiltrate = compose(
      SDL_BLENDFACTOR_ONE_MINUS_DST_COLOR, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
      SDL_BLENDOPERATION_ADD);
    // The opposite: B is admitted only where A is already bright, so it burns
    // in through the highlights.
    static const SDL_BlendMode kEmberIn = compose(
      SDL_BLENDFACTOR_DST_COLOR, SDL_BLENDFACTOR_ONE,
      SDL_BLENDOPERATION_ADD);

    if (mode == "screen")     return kScreen;
    if (mode == "multiply")   return kMultiply;
    if (mode == "lighten")    return kLighten;
    if (mode == "darken")     return kDarken;
    if (mode == "subtract")   return kSubtract;
    if (mode == "undercut")   return kUndercut;
    if (mode == "infiltrate") return kInfiltrate;
    if (mode == "ember")      return kEmberIn;
    if (mode == "add")        return SDL_BLENDMODE_ADD;
    return SDL_BLENDMODE_BLEND;   // dissolve
  }

#include "app_presenter_view.ipp"

#include "app_render_titles.ipp"

  // ── A MULTIVIEW ON A SCREEN ───────────────────────────────────────────
  //
  // One tile per playlist, each drawn by the same function that draws a layer
  // -- so every cue kind works in a tile because every cue kind works in a
  // layer, and nothing is downloaded from the GPU to get here.
  //
  // NO PROGRAMME TILE. A multiview output showing "the programme" while being
  // an output itself is a question with no good answer (which programme? this
  // one?), and a switcher's wall shows SOURCES. The programme has its own
  // screen.
  // THE SAME WALL AS THE DESK'S. The tiles are the operator's multiview
  // plan -- the windows arranged in the preview's MULTI view, programme tile,
  // labels and meters included -- not a second, fixed grid of its own. A
  // multiview sent to a screen or down the Web Monitor shows what was
  // arranged, which is the only reason to send it anywhere.
  void renderMultiviewIntoOutput(int outputIndex, const SDL_Rect& bounds) {
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputRenderer) {
      return;
    }
    const std::vector<MultiviewTile> plan = multiviewTilePlan();
    const int tileCount = static_cast<int>(plan.size());
    if (tileCount <= 0 || bounds.w <= 0 || bounds.h <= 0) {
      return;
    }
    // The same layout as the desk's monitor (core/multiview_layout.hpp).
    const int gap = std::max(2, bounds.w / 240);
    const auto placedTiles = deckboy::multiview::layoutWindows(
      project_.multiviewLayout, tileCount, {bounds.x, bounds.y, bounds.w, bounds.h}, gap,
      static_cast<double>(bounds.w) / std::max(1, bounds.h));
    // One output's stack drawn into a window: its base playlist, then each
    // layer where that output places it.
    auto drawStack = [&](int source, const SDL_Rect& tile) {
      if (source < 0 || source >= static_cast<int>(project_.outputs.size()) || project_.decks.empty()) return;
      const OutputTarget& prog = project_.outputs[static_cast<std::size_t>(source)];
      const int host = std::clamp(prog.hostDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1);
      if (!deckIsHeldOffOutput(host)) {
        renderDeckLayerIntoOutput(outputIndex, host, tile);
      }
      for (const OutputLayer& layer : prog.layerDecks) {
        if (layer.deckIndex >= 0 && layer.deckIndex < static_cast<int>(project_.decks.size()) &&
            !deckIsHeldOffOutput(layer.deckIndex)) {
          const SDL_Rect placed {
            tile.x + static_cast<int>(std::lround(layer.x * tile.w)),
            tile.y + static_cast<int>(std::lround(layer.y * tile.h)),
            std::max(1, static_cast<int>(std::lround(layer.w * tile.w))),
            std::max(1, static_cast<int>(std::lround(layer.h * tile.h)))};
          renderDeckLayerIntoOutput(outputIndex, layer.deckIndex, placed);
        }
      }
    };
    // The programme tile is the programme output's own stack, base first.
    // When this output is the only one, that is its OWN stack: the playlists
    // it would carry, not this wall, so it cannot draw itself.
    const int otherProgramme = primaryProgrammeOutputIndex(outputIndex);
    const int programmeOutput = otherProgramme >= 0 ? otherProgramme : outputIndex;
    for (int i = 0; i < tileCount; ++i) {
      const MultiviewTile& spec = plan[static_cast<std::size_t>(i)];
      const auto& at = placedTiles[static_cast<std::size_t>(i)];
      const SDL_Rect tile {at.x, at.y, at.w, at.h};
      const int tileW = tile.w;
      const int tileH = tile.h;
      if (tileW <= 8 || tileH <= 8) {
        continue;
      }
      const int d = multiviewTileDeck(spec);   // -1 programme, -2 not a playlist
      const MultiviewFeed feed = multiviewTileFeed(spec);
      // AUDITION AND PRELOAD STILL HOLD A DECK OFF, the same rule the
      // compositor follows -- a deck being looked at privately must not
      // appear on a wall in the room.
      if (multiviewTileIsScopes(spec)) {
        renderScopesIntoOutput(outputIndex, tile);
      } else if (d >= 0) {
        if (!deckIsHeldOffOutput(d)) {
          renderDeckLayerIntoOutput(outputIndex, d, tile);
        }
      } else if (feed == MultiviewFeed::Programme) {
        drawStack(programmeOutput, tile);
      } else if (feed == MultiviewFeed::Output) {
        // An output showing itself would draw this wall inside itself, and
        // its own stack is not what it is carrying: draw nothing there.
        const int source = multiviewTileOutput(spec);
        if (source != outputIndex) drawStack(source, tile);
      } else if (feed == MultiviewFeed::Clock || feed == MultiviewFeed::Next) {
        int nextDeck = -1, nextCue = -1;
        const Cue* next = feed == MultiviewFeed::Next ? multiviewNextCue(&nextDeck, &nextCue) : nullptr;
        // NEXT shows the cue's still when it has one (a clip or a picture);
        // its number and name are on the window's label either way.
        const bool still = next && (next->kind == CueKind::Video || next->kind == CueKind::Image) &&
                           drawCueStillOnOutput(*runtime, *next, nextDeck, nextCue, tile, "multiview-next");
        TTF_Font* big = fontLarge_ ? fontLarge_ : fontBase_;
        if (big && !still) {
          const std::string text = feed == MultiviewFeed::Clock ? multiviewClockText()
                                   : next ? std::to_string(nextCue + 1) + "  " + next->name
                                          : std::string("nothing follows");
          drawCenteredTextSafe(runtime->outputRenderer, big, tile, text, pal.light);
        }
      }
      // A border, and the name, so the wall says which is which.
      SDL_SetRenderDrawColor(runtime->outputRenderer, 40, 40, 48, 255);
      SDL_Rect edges[] = {
        {tile.x, tile.y, tile.w, 1},
        {tile.x, tile.y + tile.h - 1, tile.w, 1},
        {tile.x, tile.y, 1, tile.h},
        {tile.x + tile.w - 1, tile.y, 1, tile.h},
      };
      for (const SDL_Rect& edge : edges) {
        SDL_FRect r {static_cast<float>(edge.x), static_cast<float>(edge.y),
                     static_cast<float>(edge.w), static_cast<float>(edge.h)};
        SDL_RenderFillRect(runtime->outputRenderer, &r);
      }
      // SIZED FROM THE TILE, not from uiScaled().
      //
      // This is drawn into an OUTPUT -- a projector, a card, a stream -- and
      // the operator's desktop scale has nothing to do with that raster. A
      // label that is 18 UI pixels tall is a different fraction of a 720p
      // tile than of a 2160p one. Proportional to the tile is the only
      // measure that means the same thing on every screen.
      const int stripH = std::clamp(tileH / 8, 12, 40);
      if (spec.label && fontSmall_ && tileH > stripH + 10) {
        SDL_Rect strip {tile.x, tile.y + tile.h - stripH, tile.w, stripH};
        SDL_SetRenderDrawBlendMode(runtime->outputRenderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(runtime->outputRenderer, 0, 0, 0, 170);
        SDL_FRect sr {static_cast<float>(strip.x), static_cast<float>(strip.y),
                      static_cast<float>(strip.w), static_cast<float>(strip.h)};
        SDL_RenderFillRect(runtime->outputRenderer, &sr);
        SDL_SetRenderDrawBlendMode(runtime->outputRenderer, SDL_BLENDMODE_NONE);
        drawTextSafe(runtime->outputRenderer, fontSmall_,
                     SDL_Rect {strip.x + 4, strip.y + 1, strip.w - 8, strip.h - 2},
                     d >= 0 ? deckLabel(d) : multiviewTileSourceLabel(spec), pal.light);
      }
      // TALLY, as on the desk: red on air, green round the next cue.
      const bool onAir = multiviewTileOnAir(spec);
      if (onAir || feed == MultiviewFeed::Next) {
        const SDL_Color ink = onAir ? SDL_Color {220, 50, 45, 255} : SDL_Color {60, 200, 90, 255};
        const int t = std::max(2, tileW / 160);
        Primitives::fillRect(runtime->outputRenderer, SDL_Rect {tile.x, tile.y, tile.w, t}, ink);
        Primitives::fillRect(runtime->outputRenderer, SDL_Rect {tile.x, tile.y + tile.h - t, tile.w, t}, ink);
        Primitives::fillRect(runtime->outputRenderer, SDL_Rect {tile.x, tile.y, t, tile.h}, ink);
        Primitives::fillRect(runtime->outputRenderer, SDL_Rect {tile.x + tile.w - t, tile.y, t, tile.h}, ink);
      }
      // THE METER, where the desk's tile has one: a bar up the right edge,
      // proportional to the tile like the label, in the desk's colours.
      if (spec.vuMeter && tileW > 20 && tileH > 20) {
        const int meterW = std::max(3, tileW / 60);
        const SDL_Rect meter {tile.x + tile.w - meterW - 2, tile.y + 2, meterW, tile.h - 4};
        Primitives::fillRect(runtime->outputRenderer, meter, SDL_Color {0, 0, 0, 200});
        const double level = std::clamp(multiviewTileLevel01(spec), 0.0, 1.0);
        const int litH = static_cast<int>(std::lround(meter.h * level));
        if (litH > 0) {
          Primitives::fillRect(runtime->outputRenderer,
            SDL_Rect {meter.x, meter.y + meter.h - litH, meter.w, litH},
            level > 0.92 ? SDL_Color {220, 60, 50, 255}
            : level > 0.75 ? SDL_Color {230, 180, 60, 255} : SDL_Color {70, 200, 110, 255});
        }
      }
    }
  }

  // The layer record for a deck on an output, or null when this deck is the
  // output's HOST rather than one of its layers. The host has no OutputLayer,
  // so it has no corner pin of its own -- the output's own warp is its
  // mapping, which is exactly the right split.
  // 0 is the base, 1..N are the layers over it -- the same numbering the
  // crossfader and the routing menu use. -1 when this deck is not on that
  // output at all, which a crossfader must treat as neither of its ends.
  int stackPositionFor(int outputIndex, int deckIndex) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return -1;
    }
    const OutputTarget& output = project_.outputs[outputIndex];
    if (output.hostDeckIndex == deckIndex) {
      return 0;
    }
    for (std::size_t i = 0; i < output.layerDecks.size(); ++i) {
      if (output.layerDecks[i].deckIndex == deckIndex) {
        return static_cast<int>(i) + 1;
      }
    }
    return -1;
  }

  const OutputLayer* layerRecordFor(int outputIndex, int deckIndex) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return nullptr;
    }
    for (const OutputLayer& layer : project_.outputs[outputIndex].layerDecks) {
      if (layer.deckIndex == deckIndex) {
        return &layer;
      }
    }
    return nullptr;
  }

  // DIAGNOSTIC ONLY, added chasing a live report that SEEK/TAKE on one layer
  // deck blanks the OTHER decks sharing its output. Logs once on a
  // TRANSITION to or from "this layer drew nothing this frame" rather than
  // every frame it stays that way, so it stays quiet in normal operation and
  // only speaks when a layer actually drops. See
  // OutputRuntime::layerWasVisibleForDiagnostics.
  void noteLayerVisibility(OutputRuntime& rt, int outputIndex, int deckIndex,
                           bool visible, const char* reason) {
    auto it = rt.layerWasVisibleForDiagnostics.find(deckIndex);
    const bool was = it == rt.layerWasVisibleForDiagnostics.end() ? true : it->second;
    if (was != visible) {
      renderDiagnosticLog("output " + std::to_string(outputIndex + 1) + " deck " +
                          std::to_string(deckIndex + 1) +
                          (visible ? " resumed drawing"
                                   : (std::string(" stopped drawing: ") + reason)));
    }
    rt.layerWasVisibleForDiagnostics[deckIndex] = visible;
  }

  // `layerSourceOutputIndex` is the output whose LAYER LIST this draw belongs
  // to, which is not always the output being drawn. A mirroring destination --
  // a recording, a stream, an NDI sender, a second screen showing the
  // programme -- composites the SOURCE output's stack onto its own raster. Its
  // own layerDecks is empty, so looking the layer record up by the rendering
  // index found nothing and silently dropped the layer's corner pin: the
  // programme window was mapped and everything downstream of it was not.
  // -1 means 'the same output', which is every non-mirroring case.
  // THE BACKDROP behind a cue (Cue::backdrop, board H856G24w): the layer's
  // rect filled before the cue is drawn over it, at the layer's own opacity,
  // crossfade and fade, so it comes and goes with the cue it sits behind.
  void fillCueBackdrop(SDL_Renderer* renderer, const Cue& cue, int deckIndex, int stackOutputIndex,
                       int stackIndex, const SDL_Rect& target) {
    if (cue.kind == CueKind::Timer || cue.backdrop < 0) return;
    const DeckRuntime* runtime = runtimeForDeck(deckIndex);
    SDL_BlendMode blend = SDL_BLENDMODE_BLEND;
    double opacity = static_cast<double>(layerOpacity(deckIndex)) *
                     outputCrossfadeGain(stackOutputIndex, stackIndex, blend);
    if (runtime && runtime->mediaEngine) opacity *= runtime->mediaEngine->currentVisualFadeGain();
    const Uint8 alpha = static_cast<Uint8>(std::lround(std::clamp(opacity, 0.0, 1.0) * 255.0));
    if (alpha == 0) return;
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, static_cast<Uint8>((cue.backdrop >> 16) & 0xFF),
                           static_cast<Uint8>((cue.backdrop >> 8) & 0xFF), static_cast<Uint8>(cue.backdrop & 0xFF),
                           alpha);
    const SDL_FRect area {static_cast<float>(target.x), static_cast<float>(target.y), static_cast<float>(target.w),
                          static_cast<float>(target.h)};
    SDL_RenderFillRect(renderer, &area);
  }

  // EFFECTS RUN AT THE SIZE THE AUDIENCE SEES.
  //
  // A layer's colour controls and effect stack run on the CPU, and they ran on
  // the decoded frame: a 4K clip scaled to a quarter of a 1080p output put
  // sixteen times the pixels through every effect that the output could
  // show. Measured 2026-11-11 (tools/check_mixed_stress.py): fifteen decks
  // with two effects each cost ~185 ms a frame -- one deck alone, HEVC 4K
  // drawn at 480x270, 52 ms -- and the whole app ran at 4 fps.
  //
  // So the frame is first reduced by a power of two, the largest that still
  // leaves at least one source pixel per output pixel, and placed as the full
  // frame would be (DecodedFrame::logicalWidth). The effects size themselves
  // from the frame they are given (blur, glow and mosaic from its short side),
  // so they look the same; pitch-in-pixels effects (scanlines, grain) now land
  // on the output's pixels instead of being shrunk to mush.
  //
  // Chosen once per deck per frame by the FIRST output to draw it, and reused
  // by the others: the effect memory (feedback, time cube) is the deck's, and
  // two outputs at two sizes would reset it every frame. Steps only with a
  // margin, so a layer whose size is being moved by an LFO does not flip
  // between two sizes (and reset that memory) at the boundary.
  // The GPU effects for this output's renderer, made the first time a layer
  // wants them. False where they do not run (the CPU path then).
  // Whether the HDR versions of `stack` (empty: of the transitions) are still
  // being made for this output: nothing of it is drawn in SDR for them.
  bool hdrShadersPending(OutputRuntime& runtime, const std::vector<deckboy::effects::CueEffect>& stack) {
    if (deckboy::gpu::gpuEffectsHdrPending(stack)) return true;
#ifndef _WIN32
    // On SDL's GPU renderer they come with the output's effects, in one piece.
    return !ensureGpuEffects(runtime) && !runtime.gpuEffectsTried;
#else
    (void) runtime;
    return false;
#endif
  }
  bool ensureGpuEffects(OutputRuntime& runtime) {
    if (!runtime.gpuEffectsTried) {
      if (!deckboy::gpu::gpuEffectsShadersReady(runtime.outputRenderer)) {
        return false;  // Keep the CPU path; retry after background compilation.
      }
      if (!runtime.gpuEffectsBuild) {
        runtime.gpuEffectsBuild = deckboy::gpu::startGpuEffects(runtime.outputRenderer);
        if (!runtime.gpuEffectsBuild) {   // quick to make here
          runtime.gpuEffectsTried = true;
          runtime.gpuEffects = deckboy::gpu::createGpuEffects(runtime.outputRenderer);
          return runtime.gpuEffects != nullptr;
        }
      }
      if (!deckboy::gpu::finishGpuEffects(runtime.gpuEffectsBuild, runtime.gpuEffects)) {
        return false;  // The CPU path until they are ready.
      }
      runtime.gpuEffectsTried = true;
    }
    return runtime.gpuEffects != nullptr;
  }

  // Whether this playlist's effects CAN run on the GPU straight from its
  // decoded NV12 picture: EVERY live output runs GPU effects from NV12. The
  // engine decides per cue, at its TAKE, whether that cue's stack does
  // (MediaEngine::setEffectsOnGpu); a grade, a key or a sound that reads the
  // picture keeps a cue on RGBA there as before. Asked every tick.
  bool deckEffectsCanStayOnGpu(int deckIndex) {
    // Only for a playlist that HAS a cue with effects: asking the outputs
    // makes their GPU effects, and making them on a show with none -- the
    // shaders compiled on this thread if the launch warm-up had not finished
    // -- held the picture at the start of playback (a loop seam check caught
    // it). The whole playlist, not just the live cue, so a cue with effects
    // is opened NV12 at its own TAKE.
    if (laneParentDeck(deckIndex) < 0 || laneParentDeck(deckIndex) >= static_cast<int>(project_.decks.size())) return false;
    const auto& cues = deckData(deckIndex).cues;   // a lane: its playlist's cues
    if (std::none_of(cues.begin(), cues.end(), [](const Cue& c) {
#ifdef _WIN32
          // Or a grade or a key, which the card gives an HDR clip (HdrLook).
          if (c.kind == CueKind::Video && cueHasPixelEffects(c)) return true;
#endif
          return deckboy::effects::cueEffectStackActive(c.effects);
        })) {
      return false;
    }
    bool any = false;
    for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
      OutputRuntime* runtime = runtimeForOutput(i);
      if (!project_.outputs[static_cast<std::size_t>(i)].enabled || !runtime || !runtime->outputRenderer) continue;
      if (!ensureGpuEffects(*runtime) || !deckboy::gpu::gpuEffectsTakeNv12(runtime->gpuEffects)) return false;
      any = true;
    }
    return any;
  }

  // Whether this playlist's generated sources can be MADE ON THE CARD
  // (MediaEngine::setSourcesOnGpu): it has a cue whose source has a GPU
  // version, and every live output runs GPU effects. The engine then hands
  // the outputs a plan and the desk a small picture; DECKBOY_CPU_SOURCES=1
  // keeps every source on the CPU. Asked every tick.
  static bool& gpuSourceFxFailed() {
    static bool failed = false;
    return failed;
  }
  bool deckSourcesCanStayOnGpu(int deckIndex) {
    static const bool cpuOnly = [] {
      const char* v = std::getenv("DECKBOY_CPU_SOURCES");
      return v && *v && *v != '0';
    }();
    if (cpuOnly || laneParentDeck(deckIndex) < 0 ||
        laneParentDeck(deckIndex) >= static_cast<int>(project_.decks.size())) return false;
    const auto& cues = deckData(deckIndex).cues;   // a lane: its playlist's cues
    if (std::none_of(cues.begin(), cues.end(), [](const Cue& c) {
          return c.kind == CueKind::Pattern && MediaEngine::cueMadeOnGpu(c);
        })) {
      return false;
    }
    const bool hasShader = std::any_of(cues.begin(), cues.end(), [](const Cue& c) { return isShaderCue(c); });
    // Only the active optical cue needs its built-in shader backend. Unlike
    // editable ISF, it also carries precompiled Direct3D 12 code.
    const MediaEngine* engine = mediaEngineForDeck(deckIndex);
    const Cue* active = engine ? engine->activeCue() : nullptr;
    const bool opticalActive = active && active->kind == CueKind::Pattern &&
        normalizePatternTypeId(active->path) == "optical-lab";
    const auto opticalShader = opticalActive ? deckboy::optical::readyGpuShader() : nullptr;
    bool any = false;
    for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
      OutputRuntime* runtime = runtimeForOutput(i);
      if (!project_.outputs[static_cast<std::size_t>(i)].enabled || !runtime || !runtime->outputRenderer) continue;
      if (!ensureGpuEffects(*runtime)) return false;
      // A shader needs a device that takes SPIR-V, MSL or HLSL (not Direct3D 12).
      if (hasShader && !opticalActive && !deckboy::gpu::gpuEffectsRunIsf(runtime->gpuEffects, nullptr)) return false;
      if (opticalActive && (!opticalShader ||
          !deckboy::gpu::gpuEffectsRunPrecompiledShader(runtime->gpuEffects, *opticalShader, nullptr) ||
          !deckboy::gpu::gpuIsfProblem(runtime->gpuEffects, *opticalShader).empty())) return false;
      any = true;
    }
    return any;
  }

  // Separately admit the generated-source/effects handoff only when every
  // live output can execute it on its own SDR D3D11 device. Other backends,
  // HDR, unsupported stacks and a failed device retain the established path.
  bool deckSourceFxCanStayOnGpu(int deckIndex) {
#ifdef _WIN32
    static const bool disabled = [] {
      const char* v = std::getenv("DECKBOY_GPU_SOURCE_FX");
      return v && *v == '0';
    }();
    if (disabled || gpuSourceFxFailed() || laneParentDeck(deckIndex) < 0 ||
        laneParentDeck(deckIndex) >= static_cast<int>(project_.decks.size())) return false;
    const auto& cues = deckData(deckIndex).cues;
    if (std::none_of(cues.begin(), cues.end(), MediaEngine::cueGpuSourceFxEligible)) return false;
    bool any = false;
    for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
      OutputRuntime* rt = runtimeForOutput(i);
      if (!project_.outputs[static_cast<std::size_t>(i)].enabled || !rt || !rt->outputRenderer) continue;
      if (rt->hdr || !ensureGpuEffects(*rt) ||
          deckboy::gpu::gpuEffectsBackend(rt->gpuEffects) != "direct3d11") return false;
      for (const auto& c : cues) {
        if (MediaEngine::cueGpuSourceFxEligible(c) &&
            !deckboy::gpu::gpuEffectsSupportStackFor(rt->gpuEffects, c.effects)) return false;
      }
      any = true;
    }
    return any;
#else
    (void)deckIndex;
    return false;
#endif
  }

  // The words for an effect that only the graphics card draws at a live size,
  // on a cue whose effects run on the processor: another effect in the stack
  // has no GPU version, or this card can't take it. The picture then goes out
  // without it, and nobody should have to find that out from the wall. Empty
  // when every effect on the cue is drawn.
  std::string gpuOnlyEffectLeftOut(const Cue& cue) const {
    using deckboy::effects::CueEffectKind;
    const auto [width, height] = fixedOutputRenderSize();
    const bool past1080 = static_cast<std::int64_t>(width) * height > 1920LL * 1080LL;
    const deckboy::effects::CueEffect* found = nullptr;
    for (const auto& fx : cue.effects) {
      if (fx.bypassed || fx.amount <= 0.0005f) continue;
      if ((fx.kind == CueEffectKind::FlowMosh &&
           fx.flowMoshOperator.mode != deckboy::effects::FlowMoshOperatorMode::Rack) ||
          fx.kind == CueEffectKind::PickupTube ||
          fx.kind == CueEffectKind::Kuwahara || fx.kind == CueEffectKind::Droste ||
          (fx.kind == CueEffectKind::TapePhysical && past1080)) {
        found = &fx;
        break;
      }
    }
    if (!found) return {};
    bool drawn = deckboy::gpu::gpuEffectsSupportStack(cue.effects);
    for (const OutputRuntime& runtime : outputRuntimes_) {
      if (drawn && runtime.gpuEffects) {
        drawn = deckboy::gpu::gpuEffectsSupportStackFor(runtime.gpuEffects, cue.effects);
      }
    }
    if (drawn || deckboy::gpu::gpuEffectsCodePending(cue.effects)) return {};   // still compiling is not refused
    return deckboy::core::i18n::format("{1} needs the graphics card: here the picture goes out without it",
                                       {deckboy::core::i18n::translate(deckboy::effects::cueEffectLabel(found->kind))});
  }

  // A layer's effects from its NV12 picture on the GPU (`nv12`: the zero-copy
  // wrap or the NV12 upload). The result texture, or null when they cannot
  // run here -- the caller then takes the CPU path rather than show the
  // picture without its look.
  // nv12 null: from the decoder's own surface (frame.gpuTexture), which also
  // takes 10-bit SDR P010 -- the frames SDL cannot wrap.
  // nv12 null and the frame in memory with its linear light: from that, on the
  // card, or straight from memory when the processor's effects come first.
  SDL_Texture* runLayerEffectsFromNv12(OutputRuntime& runtime, int deckIndex, const Cue& cue,
                                       const DecodedFrame& frame, SDL_Texture* nv12, const SDL_Rect& target,
                                       const OutputLayer* layerWarp) {
    const bool fromLight = !nv12 && !frame.isGpu() && frame.hdrLinear;
    const bool fromDecoder = !nv12 && frame.isGpu() && frame.gpuKind == DecodedFrame::GpuKind::D3D11Texture;
    const SDL_TransferCharacteristics transfer = SDL_COLORSPACETRANSFER(frameColorspace(frame));
    const bool sdr = transfer != SDL_TRANSFER_CHARACTERISTICS_PQ && transfer != SDL_TRANSFER_CHARACTERISTICS_HLG;
    // An HDR10 clip straight off the decoder: SDL's own HDR10 to SDR, the one
    // it plays with when it has no effects, drawn into a picture for them.
    // Until 2026-12-31 every frame of it came back to the processor for this,
    // on the main loop: 33 frames a second at 4K60 on an RTX 3060.
    // So is a picture the card made whole (a phone's HLG clip, one on its side).
    // Or a clip decoded in memory whose linear light came along
    // (DecodedFrame::hdrLinear, `nv12` its texture): ProRes, a card that won't share.
    const bool hdr = (nv12 || fromLight) && (frame.isGpu() ? transfer == SDL_TRANSFER_CHARACTERISTICS_PQ &&
                                                (frame.format == FramePixelFormat::P010 || frame.format == FramePixelFormat::RGB10)
                                            : frame.hdrLinear != nullptr);
    const bool drawnFirst = hdr || (nv12 && frame.isGpu() && frame.format == FramePixelFormat::RGBA32);
    if ((!nv12 && !fromDecoder && !fromLight) ||
        !(frame.format == FramePixelFormat::NV12 || drawnFirst ||
          (fromDecoder && frame.format == FramePixelFormat::P010 && sdr)) ||
        (cueHasPixelEffects(cue) && !hdr) || (cueAudioChainNeedsPicture(cue) && !(hdr && runtime.hdr))) {
      return nullptr;
    }
    const DeckRuntime* deckRuntime = runtimeForDeck(deckIndex);
    std::vector<deckboy::effects::CueEffect> modulated;
    const deckboy::effects::LfoTakeScope onceFrom(cue.id);
    const bool moving = deckboy::effects::modulateCueEffectStack(
      cue.effects, lfoSeconds_, lfoBeats_, modulated,
      deckRuntime && deckRuntime->mediaEngine ? deckRuntime->mediaEngine->programAudioLevel01() : 0.0, true, cue.id);
    const auto& stack = moving ? modulated : cue.effects;
    const bool stackHere = deckboy::effects::cueEffectStackActive(stack);
    // On an HDR output every effect there is keeps it HDR, the processor's too.
    // An SDR output has those drawn in 8 bits, as any picture's.
    const auto drawnHere = [&] {
      return hdr && runtime.hdr ? deckboy::gpu::gpuEffectsHdrSupportStackFor(runtime.gpuEffects, stack)
                                : deckboy::gpu::gpuEffectsSupportStack(stack) &&
                                    deckboy::gpu::gpuEffectsSupportStackFor(runtime.gpuEffects, stack);
    };
    // SDL's GPU renderer (Metal, Vulkan) has an HDR picture from memory alone,
    // for an HDR output, and always whole.
    const bool ready = ensureGpuEffects(runtime);
    const bool lightHere = ready && fromLight && runtime.hdr && deckboy::gpu::gpuEffectsTakeLight(runtime.gpuEffects);
    if (!ready || !(lightHere || deckboy::gpu::gpuEffectsTakeNv12(runtime.gpuEffects)) ||
        (stackHere && !drawnHere()) || (!stackHere && !cueHasPixelEffects(cue))) {
      if (hdr) {
        const char* const noLight = ready && !lightHere && fromLight ? deckboy::gpu::gpuEffectsNoLight(runtime.gpuEffects) : "";
        noteHdrEffects(runtime, deckIndex, cue, frame, "",
                       !ready && !runtime.gpuEffectsTried ? "this output's effects are still being made"
                       : stackHere && !runtime.hdr && !deckboy::gpu::gpuEffectsSupportStack(stack)
                         ? "one of them, or two of them together, only the processor draws"
                       : *noLight ? noLight : "this card's effects are not ready, or can't take them");
      }
      return nullptr;
    }
    // Never reuse an SDR result for a half-float pass (or vice versa)
    // when the output mode changes while the source frame is paused.
    const std::string key = (hdr ? (runtime.hdr ? "hdr:" : "tonemap:") : "sdr:") + cuePreviewCacheKey(cue);
    const bool animates = deckboy::effects::cueEffectStackAnimates(cue.effects) || moving;
    auto& ran = runtime.layerGpuFxRan[deckIndex];
    if (auto cached = runtime.layerGpuFxTextures.find(deckIndex);
        !animates && cached != runtime.layerGpuFxTextures.end() && cached->second &&
        ran.first == frame.index && ran.second == key) {
      return cached->second;
    }
    const int shrink = lightHere ? 1 : layerFxShrinkFor(deckIndex, frame, cue, target, layerWarp, true);
    deckboy::effects::CueEffectContext ctx;
    // (a still's own number never moves; its animated look goes by the app's)
    ctx.frameIndex = animates && isDefaultStillDurationCueKind(cue.kind) ? motionDriverFrameCounter_ : frame.index;
    ctx.seconds = lfoSeconds_;
    ctx.pickupLive=true;ctx.pickupOwner=std::hash<std::string>{}(cue.id);
    if(cue.kind==CueKind::Video&&deckRuntime&&deckRuntime->mediaEngine)ctx.pickupSourceSeconds=deckRuntime->mediaEngine->position();
    ctx.pixelScale = 1.0 / shrink;
    // An effect that remembers (Mega Ripple's water) reads the deck's own
    // slots and advances them once a frame, exactly as the CPU path does.
    const bool onProcessor = hdr && runtime.hdr && deckboy::gpu::gpuEffectsHdrOnProcessor(stack);
    ctx.effectState = effectStateForDeck(deckIndex, stack.size(), onProcessor);
    ctx.stateHold = !claimDeckFeedbackAdvance(deckIndex, onProcessor);
    if (onProcessor) {
      giveEffectsTheirInputs(ctx, deckIndex, cue);
      ctx.textModeDeep = textModeDeepFor(deckIndex, cue);
    }
    const auto began = std::chrono::steady_clock::now();
    const int fxW = lightHere ? frame.width : std::max(2, (frame.width & ~1) / shrink);
    const int fxH = lightHere ? frame.height : std::max(2, (frame.height & ~1) / shrink);
    SDL_Texture* done = nullptr;
    bool heldForShaders = false, inHdr = false;
    if (hdr) {
      // AN HDR CLIP'S EFFECTS KEEP IT HDR (gpu_effects_deep.hpp): its picture in
      // linear light and half floats, never in 8 bits. What can't, says so.
      std::string why = "no half-float picture on this card";
      const deckboy::gpu::HdrLook look = hdrLookOf(cue);
      static const std::vector<deckboy::effects::CueEffect> none;
      // From memory as it is when the processor has it first and at full size.
      const bool straight = fromLight && fxW == frame.width && fxH == frame.height &&
                            frame.hdrLinear->size() >= static_cast<std::size_t>(fxW) * fxH * 4 &&
                            (lightHere || (onProcessor && deckboy::gpu::gpuEffectsHdrBeginOnProcessor(stack, look)));
      SDL_Texture* const from = straight || lightHere ? nullptr : fromLight ? hdrLinearTexture(runtime, deckIndex, cue, frame) : nv12;
      SDL_Texture* const light = from ? pictureForEffects(runtime, deckIndex, from, fxW, fxH, true) : nullptr;
      if (light || straight) {
        done = deckboy::gpu::runGpuEffectsHdr(runtime.gpuEffects, deckIndex, light, fxW, fxH, !runtime.hdr,
                                              stackHere ? stack : none, ctx, look, &why,
                                              straight ? frame.hdrLinear->data() : nullptr);
      }
      // For the sound that reads its picture (Ouroboros): a small SDR copy.
      if (done && stackHere && !ctx.stateHold && cueAudioChainNeedsPicture(cue)) publishHdrLook(runtime, deckIndex, done);
      inHdr = done != nullptr;
      noteHdrEffects(runtime, deckIndex, cue, frame, done ? "half floats" : "", why);
      // While their shaders are still being made nothing is drawn in their
      // place and nothing is kept, so the next draw tries again (Diver,
      // 2026-12-31: a still clip kept its 8-bit picture for good). Where they
      // can't be had at all, the look goes on in SDR and it is said.
      heldForShaders = !done && runtime.hdr && hdrShadersPending(runtime, stackHere ? stack : none);
      // Nor for what comes from memory, whose SDR pixels are there for it.
      if (!done && (heldForShaders || cueHasPixelEffects(cue) || fromLight || onProcessor)) {
        noteEffectChainCost(deckIndex, 0.0);
        runtime.layerGpuFxTextures.erase(deckIndex);
        return nullptr;
      }
    }
    if (!done && drawnFirst) {
      SDL_Texture* drawn = pictureForEffects(runtime, deckIndex, nv12, fxW, fxH, false);
      done = drawn ? deckboy::gpu::runGpuEffectsDrawn(runtime.gpuEffects, deckIndex, drawn, fxW, fxH, stack, ctx) : nullptr;
    } else if (!done) {
      done = fromDecoder ? deckboy::gpu::runGpuEffectsDecoded(runtime.gpuEffects, deckIndex, pictureOn(runtime, frame),
                                                       frame.gpuSubresource, frame.width, frame.height, shrink,
                                                       static_cast<unsigned>(frameColorspace(frame)), stack, ctx)
                  : deckboy::gpu::runGpuEffectsNv12(runtime.gpuEffects, deckIndex, nv12, frame.width,
                                                    frame.height, shrink,
                                                    static_cast<unsigned>(frameColorspace(frame)), stack, ctx);
    }
    noteEffectChainCost(deckIndex, std::chrono::duration<double, std::milli>(
                                     std::chrono::steady_clock::now() - began).count());
    if (!done) {
      runtime.layerGpuFxTextures.erase(deckIndex);
      return nullptr;
    }
    runtime.layerGpuFxTextures[deckIndex] = done;
    // An SDR picture standing in for an HDR one is never the frame's last word.
    ran = {frame.index, hdr && !inHdr ? "stand-in:" + key : key};
    runtime.layerLookFrames.erase(deckIndex);
    auto& look = runtime.layerGpuLooks[deckIndex];
    look.key = key;
    look.index = frame.index;
    look.logicalWidth = frame.width;
    look.logicalHeight = frame.height;
    return done;
  }

  // What the effects that ask for more than the picture are given: a driver
  // clip's motion, a way to draw letters, the deck's own played sound.
  void giveEffectsTheirInputs(deckboy::effects::CueEffectContext& ctx, int deckIndex, const Cue& cue) {
    // Only advance a driver when something will actually read it --
    // decoding a clip nobody is puppeteering would be a cost with no
    // picture to show for it.
    if (!cue.motionDriverPath.empty()) ctx.motion = advanceMotionDriver(deckIndex, cue);
    ctx.textMode = textModeRendererFor(deckIndex, cue);
    // The sound is copied per frame only when the chain actually contains an
    // effect that DRAWS with it: it is a few thousand floats, and every other
    // cue would pay for it otherwise.
    const DeckRuntime* runtime = runtimeForDeck(deckIndex);
    std::vector<float>& trace = deckAudioTraceScratch(deckIndex);
    if (runtime && runtime->mediaEngine && deckboy::effects::cueEffectStackDrawsWithAudio(cue.effects)) {
      runtime->mediaEngine->copyRecentProgramAudio(trace);
      ctx.audioSamples = trace.empty() ? nullptr : trace.data();
      ctx.audioSampleCount = trace.size();
    }
  }

  // An HDR look, small and in SDR, back to the deck's sound (publishPostEffectStats).
  void publishHdrLook(OutputRuntime& runtime, int deckIndex, SDL_Texture* look) {
    DeckRuntime* deck = runtimeForDeck(deckIndex);
    if (!deck || !deck->mediaEngine) return;
    constexpr int kW = 64, kH = 36;
    SDL_Texture* const small = pictureForEffects(runtime, kSoundLookSlotBase + deckIndex, look, kW, kH, false);
    SDL_Renderer* const renderer = runtime.outputRenderer;
    SDL_Texture* const targetWas = SDL_GetRenderTarget(renderer);
    if (!small || !SDL_SetRenderTarget(renderer, small)) return;
    SDL_Surface* const got = SDL_RenderReadPixels(renderer, nullptr);
    SDL_SetRenderTarget(renderer, targetWas);
    SDL_Surface* const rgba = got ? SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGBA32) : nullptr;
    SDL_DestroySurface(got);
    if (!rgba) return;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(kW) * kH * 4);
    for (int y = 0; y < std::min(kH, rgba->h); ++y) {
      std::memcpy(bytes.data() + static_cast<std::size_t>(y) * kW * 4,
                  static_cast<const std::uint8_t*>(rgba->pixels) + static_cast<std::size_t>(y) * rgba->pitch,
                  static_cast<std::size_t>(std::min(kW, rgba->w)) * 4);
    }
    SDL_DestroySurface(rgba);
    deck->mediaEngine->publishPostEffectStats(bytes.data(), kW, kH);
  }
  static constexpr int kSoundLookSlotBase = 1 << 24;   // clear of kKeptLookSlotBase

  static deckboy::gpu::HdrLook hdrLookOf(const Cue& cue) {
    deckboy::gpu::HdrLook look;
    look.brightness = cue.brightness;
    look.contrast = cue.contrast;
    look.saturation = cue.saturation;
    look.hueShift = cue.hueShift;
    look.key = cue.chromaKeyEnabled;
    look.keyColour[0] = cue.chromaKeyColor.r;
    look.keyColour[1] = cue.chromaKeyColor.g;
    look.keyColour[2] = cue.chromaKeyColor.b;
    look.keyTolerance = cue.chromaKeyTolerance;
    look.keySoftness = cue.chromaKeySoftness;
    return look;
  }

  // On the desk, in words: HDR that had to become SDR.
  void sayItIsSdr(const std::string& what) {
    triggerToast(deckboy::core::i18n::format("{1} plays in SDR: this computer can't keep HDR with that effect or transition.",
                                             {what}), ToastKind::Warning, kToastReadableMs);
  }
  // What an HDR clip's effects really work in, said once a clip and again when
  // it changes: `kept` empty is the 8-bit way, which must never pass in silence.
  void noteHdrEffects(OutputRuntime& runtime, int deckIndex, const Cue& cue, const DecodedFrame& frame,
                      const std::string& kept, const std::string& why) {
    const bool waiting = kept.empty() && runtime.hdr && why.find("still being made") != std::string::npos;
    const char* from = !frame.isGpu() ? "linear light from memory"
                       : frame.format == FramePixelFormat::RGB10 ? "HDR10 made on the card, 10 bits"
                                                                 : "HDR10 from the decoder, 10 bits";
    std::string line = std::string(from) + " -> " +
                       (!kept.empty() ? kept + " -> " + (runtime.hdr ? "the HDR output" : "SDR for this output, once")
                                      : (waiting ? "waits, because " : "SDR, 8 BITS, because ") + why);
    std::string& told = runtime.hdrEffectsTold[deckIndex];
    if (told == cue.id + line) return;
    told = cue.id + line;
    const int output = static_cast<int>(&runtime - outputRuntimes_.data()) + 1;
    std::cerr << "effects on HDR: output " << output << ", " << cue.name << ": " << line << std::endl;
    // Shaders still being made put it right by themselves a moment later.
    if (kept.empty() && runtime.hdr && !waiting) {
      showLog("HDR EFFECTS", cue.name + ": in SDR, because " + why);
      sayItIsSdr(cue.name);
    }
  }

  // A picture still on the card, as a texture of this output's (SDL can draw
  // it), copied there when the frame is a new one. Null where it can't be.
  SDL_Texture* cardTextureOf([[maybe_unused]] OutputRuntime& runtime, [[maybe_unused]] int slot,
                             [[maybe_unused]] const DecodedFrame& frame) {
#if DECKBOY_INPROC_DECODE
    if (!pictureOn(runtime, frame)) return nullptr;
    SDL_Texture* texture = ensureLayerGpuTexture(runtime, slot, frame.width, frame.height, frame.format, frameColorspace(frame));
    if (!texture) return nullptr;
    if (auto it = runtime.layerGpuFrameIndices.find(slot); it != runtime.layerGpuFrameIndices.end() && it->second == frame.index) {
      return texture;
    }
    SDL_FlushRenderer(runtime.outputRenderer);
    if (!deckboy::libav::copyGpuFrameToTexture(frame, runtime.layerGpuTexture2Ds[slot], runtime.rendererD3DDevice)) return nullptr;
    runtime.layerGpuFrameIndices[slot] = frame.index;
    return texture;
#else
    return nullptr;
#endif
  }
  // What an outgoing cue's HDR look kept on this output's card, let go with it.
  void dropCardTexturesOf(OutputRuntime& runtime, int slot) {
    const auto drop = [slot](std::map<int, SDL_Texture*>& kept) {
      if (auto it = kept.find(slot); it != kept.end()) {
        if (it->second) SDL_DestroyTexture(it->second);
        kept.erase(it);
      }
    };
    drop(runtime.layerSdrTextures);
    drop(runtime.layerHdrTextures);
    runtime.layerHdrBuffers.erase(slot);
#if DECKBOY_INPROC_DECODE
    drop(runtime.layerGpuTextures);
    if (auto it = runtime.layerGpuTexture2Ds.find(slot); it != runtime.layerGpuTexture2Ds.end()) {
      deckboy::libav::releaseD3D11Texture(it->second);
      runtime.layerGpuTexture2Ds.erase(it);
    }
    runtime.layerGpuTextureSizes.erase(slot);
    runtime.layerGpuTextureFormats.erase(slot);
    runtime.layerGpuFrameIndices.erase(slot);
#endif
  }

  // A picture to draw into: linear light in half floats, or SDR bytes.
  static SDL_Texture* drawnPicture(SDL_Renderer* renderer, int w, int h, bool light) {
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, light ? SDL_PIXELFORMAT_RGBA64_FLOAT : SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_TARGET);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, light ? SDL_COLORSPACE_SRGB_LINEAR : SDL_COLORSPACE_SRGB);
    if (light) {   // as an HDR output's compositor (ensureOutputCompositor)
      SDL_SetFloatProperty(props, SDL_PROP_TEXTURE_CREATE_SDR_WHITE_POINT_FLOAT, 1.0f);
      SDL_SetFloatProperty(props, SDL_PROP_TEXTURE_CREATE_HDR_HEADROOM_FLOAT, 1.0f);
    }
    SDL_Texture* const made = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    return made;
  }

  // `hdr` drawn at w x h into a picture of this output's renderer for its
  // effects: linear light in half floats (`light`), nothing cut and nothing
  // tone mapped, or plain SDR bytes.
  SDL_Texture* pictureForEffects(OutputRuntime& runtime, int deckIndex, SDL_Texture* hdr, int w, int h, bool light) {
    SDL_Texture*& picture = runtime.layerSdrTextures[deckIndex];
    float haveW = 0.0f, haveH = 0.0f;
    const Uint32 format = light ? SDL_PIXELFORMAT_RGBA64_FLOAT : SDL_PIXELFORMAT_RGBA32;
    if (picture) SDL_GetTextureSize(picture, &haveW, &haveH);
    if (!picture || static_cast<int>(haveW) != w || static_cast<int>(haveH) != h ||
        SDL_GetNumberProperty(SDL_GetTextureProperties(picture), SDL_PROP_TEXTURE_FORMAT_NUMBER, 0) != format) {
      if (picture) SDL_DestroyTexture(picture);
      picture = drawnPicture(runtime.outputRenderer, w, h, light);
      if (!picture) return nullptr;
      SDL_SetTextureBlendMode(picture, SDL_BLENDMODE_NONE);
    }
    SDL_Renderer* const renderer = runtime.outputRenderer;
    SDL_Texture* const targetWas = SDL_GetRenderTarget(renderer);
    if (!SDL_SetRenderTarget(renderer, picture)) return nullptr;
    // The clip and the viewport belong to a target, and this one's are its whole.
    SDL_BlendMode blendWas = SDL_BLENDMODE_BLEND;
    Uint8 alphaWas = 255;
    SDL_GetTextureBlendMode(hdr, &blendWas);
    SDL_GetTextureAlphaMod(hdr, &alphaWas);
    SDL_SetTextureBlendMode(hdr, SDL_BLENDMODE_NONE);
    SDL_SetTextureAlphaMod(hdr, 255);
    const bool ok = SDL_RenderTexture(renderer, hdr, static_cast<const SDL_FRect*>(nullptr), static_cast<const SDL_FRect*>(nullptr));
    SDL_SetTextureBlendMode(hdr, blendWas);
    SDL_SetTextureAlphaMod(hdr, alphaWas);
    SDL_FlushRenderer(renderer);
    SDL_SetRenderTarget(renderer, targetWas);
    return ok ? picture : nullptr;
  }

  void releaseHeldGpuLook(OutputRuntime& runtime, int deckIndex) {
    if (auto it = runtime.heldGpuLookTextures.find(deckIndex); it != runtime.heldGpuLookTextures.end()) {
      if (it->second) SDL_DestroyTexture(it->second);
      runtime.heldGpuLookTextures.erase(it);
    }
  }

  // The held look's texture when `frame` is the descriptor of one (no pixels,
  // and a GPU copy is kept for this deck); null otherwise.
  SDL_Texture* heldGpuLookFor(OutputRuntime& runtime, int deckIndex, const DecodedFrame& frame) {
    if (!frame.pixels.empty()) return nullptr;
    auto it = runtime.heldGpuLookTextures.find(deckIndex);
    return it == runtime.heldGpuLookTextures.end() ? nullptr : it->second;
  }

  // A kept look as SDR bytes on the card, for a style whose shader takes only
  // those (portal, shatter, clouds, ghastly): an HDR clip's is in half floats.
  // The look leaves in SDR for the length of that transition; a dissolve, a
  // dip and the wipes draw the half floats themselves.
  SDL_Texture* keptLookAsBytes(OutputRuntime& runtime, int deckIndex, SDL_Texture* kept) {
    if (!kept || SDL_GetNumberProperty(SDL_GetTextureProperties(kept), SDL_PROP_TEXTURE_FORMAT_NUMBER, 0) !=
                   SDL_PIXELFORMAT_RGBA64_FLOAT) {
      return kept;
    }
    float w = 0.0f, h = 0.0f;
    if (!SDL_GetTextureSize(kept, &w, &h)) return nullptr;
    return pictureForEffects(runtime, kKeptLookSlotBase + deckIndex, kept, static_cast<int>(w), static_cast<int>(h), false);
  }
  static constexpr int kKeptLookSlotBase = 1 << 23;   // clear of every deck's and transition's slot

  // For a style that needs the outgoing look's pixels: read the kept copy
  // back into its descriptor, once. False when there is nothing to read.
  bool heldGpuLookPixels(OutputRuntime& runtime, int deckIndex) {
    auto look = runtime.heldLookFrames.find(deckIndex);
    if (look == runtime.heldLookFrames.end()) return false;
    if (!look->second.second.pixels.empty()) return true;
    SDL_Texture* kept = heldGpuLookFor(runtime, deckIndex, look->second.second);
    int rw = 0, rh = 0;
    if (!kept || !deckboy::gpu::readGpuEffectsTexture(runtime.gpuEffects, kept, look->second.second.pixels, rw, rh)) {
      return false;
    }
    return true;
  }

  // True when some output drew this deck's effects on the GPU last time.
  bool deckEffectsOnGpu(int deckIndex) const {
    for (const auto& runtime : outputRuntimes_) {
      if (runtime.layerGpuFxTextures.count(deckIndex) != 0) return true;
    }
    return false;
  }

  struct LayerProfile {
    double prep = 0, fx = 0, upload = 0;
    int gpu = 0, frames = 0;
  };
  std::unordered_map<int, LayerProfile> layerProfile_;
  std::unordered_map<int, int> layerFxShrink_;
  std::unordered_map<int, std::uint64_t> layerFxShrinkFrame_;
  int layerFxShrinkFor(int deckIndex, const DecodedFrame& frame, const Cue& cue,
                       const SDL_Rect& target, const OutputLayer* layerWarp, bool nv12 = false) {
    // DECKBOY_FX_FULL_SIZE=1 turns this off, so a check can compare the two.
    static const bool fullSize = [] {
      const char* e = std::getenv("DECKBOY_FX_FULL_SIZE");
      return e && *e && *e != '0';
    }();
    if (fullSize || (frame.format != FramePixelFormat::RGBA32 && !nv12) || frame.width < 16 || frame.height < 16 ||
        (!nv12 && !(cueHasPixelEffects(cue) || deckboy::effects::cueEffectStackActive(cue.effects)))) {
      return 1;
    }
    auto seen = layerFxShrinkFrame_.find(deckIndex);
    if (seen != layerFxShrinkFrame_.end() && seen->second == motionDriverFrameCounter_) {
      return layerFxShrink_[deckIndex];
    }
    layerFxShrinkFrame_[deckIndex] = motionDriverFrameCounter_;
    int& held = layerFxShrink_[deckIndex];
    // A pinned or meshed layer can be stretched past its rectangle: full size.
    if ((layerWarp && layerWarp->warpEnabled) || (cue.meshEnabled && cue.meshHeight > 0.001f)) {
      held = 1;
      return held;
    }
    const CuePlacement placed = cuePlacementFor(&cue, frame.width, frame.height, target, 0);
    if (placed.destination.w <= 0 || placed.destination.h <= 0 || placed.source.w <= 0 ||
        placed.source.h <= 0) {
      held = 1;
      return held;
    }
    // Source pixels per output pixel, on the tighter axis.
    const double ratio = std::min(
      static_cast<double>(placed.source.w) / static_cast<double>(placed.destination.w),
      static_cast<double>(placed.source.h) / static_cast<double>(placed.destination.h));
    int ideal = 1;
    while (ideal < 8 && ratio >= ideal * 2.0) ideal *= 2;
    if (held < 1) {
      held = ideal;
    } else if (ideal > held && ratio >= ideal * 1.1) {
      held = ideal;                       // clearly smaller now
    } else if (ideal < held && ratio < held * 0.9) {
      held = ideal;                       // clearly bigger now
    }
    return held;
  }

#if DECKBOY_INPROC_DECODE
  // LIVE UPSCALE (Cue::liveUpscale): the decoder's slice scaled by the card's
  // own upscaler to the size this output draws it, then placed like the
  // frame. False, with the reason noted for the inspector row, whenever it
  // does not apply: the caller then draws the frame as it always has.
  bool drawLiveUpscaled(OutputRuntime& rt, int deckIndex, const Cue& cue, const DecodedFrame& frame,
                        const SDL_Rect& target, const OutputLayer* layerWarp, int stackOutputIndex, int stackIndex,
                        float fadeGain, std::chrono::steady_clock::time_point takenAt) {
    if (deckboy::effects::cueEffectStackActive(cue.effects) || cueHasPixelEffects(cue) ||
        cueAudioChainNeedsPicture(cue)) {
      noteLiveUpscale(deckIndex, cue, LiveUpscaleSeen::Effects);
      return false;
    }
    const SDL_TransferCharacteristics transfer = SDL_COLORSPACETRANSFER(frameColorspace(frame));
    if (frame.format != FramePixelFormat::NV12 || transfer == SDL_TRANSFER_CHARACTERISTICS_PQ ||
        transfer == SDL_TRANSFER_CHARACTERISTICS_HLG) {
      noteLiveUpscale(deckIndex, cue, LiveUpscaleSeen::NotEightBit);
      return false;
    }
    // How much bigger it is drawn: the tighter axis of the placed picture, or
    // for a pinned or meshed layer (which can be stretched anywhere) the
    // output's own size.
    double scale = 1.0;
    if ((layerWarp && layerWarp->warpEnabled) || (cue.meshEnabled && cue.meshHeight > 0.001f)) {
      scale = std::min(static_cast<double>(target.w) / frame.width, static_cast<double>(target.h) / frame.height);
    } else {
      const CuePlacement placed = cuePlacementFor(&cue, frame.width, frame.height, target, 0);
      if (placed.source.w > 0 && placed.source.h > 0) {
        scale = std::min(static_cast<double>(placed.destination.w) / placed.source.w,
                         static_cast<double>(placed.destination.h) / placed.source.h);
      }
    }
    scale = std::min({scale, 3840.0 / frame.width, 2160.0 / frame.height});
    if (scale < 1.1) {
      noteLiveUpscale(deckIndex, cue, LiveUpscaleSeen::NotNeeded, scale);
      return false;
    }
    if (!ensureGpuEffects(rt)) {
      noteLiveUpscale(deckIndex, cue, LiveUpscaleSeen::NoUpscaler);
      return false;
    }
    const deckboy::gpu::LiveUpscaleReport report = deckboy::gpu::liveUpscaleProbe(rt.gpuEffects);
    if (!report.works) {
      noteLiveUpscale(deckIndex, cue, LiveUpscaleSeen::NoUpscaler, 1.0, report.engine);
      return false;
    }
    // TOO SLOW HERE: the upscaler took more than half of this output's frame
    // on the card, so the output draws the clip without it until the next
    // take. An enhancement must never cost the show a frame, and one that came
    // back by itself would change the picture on air again and again.
    const double frameMs = 1000.0 / (rt.presentTargetHz > 1.0 ? rt.presentTargetHz : 60.0);
    if (auto off = rt.liveUpscaleOff.find(deckIndex); off != rt.liveUpscaleOff.end()) {
      if (off->second.take == takenAt) {
        noteLiveUpscale(deckIndex, cue, LiveUpscaleSeen::TooSlow, 1.0, report.engine, off->second.gpuMs, frameMs);
        return false;
      }
      rt.liveUpscaleOff.erase(off);   // another take: measured afresh
      deckboy::gpu::resetLiveUpscaleGpuTime(rt.gpuEffects, deckIndex);
    }
    const int w = static_cast<int>(std::lround(frame.width * scale)) & ~1;
    const int h = static_cast<int>(std::lround(frame.height * scale)) & ~1;
    auto& ran = rt.layerGpuFxRan[deckIndex];
    const std::string key =
      "upscale:" + std::to_string(w) + "x" + std::to_string(h) + ":" + cuePreviewCacheKey(cue);
    SDL_Texture* done = nullptr;
    auto cached = rt.layerGpuFxTextures.find(deckIndex);
    if (cached != rt.layerGpuFxTextures.end() && cached->second && ran.first == frame.index && ran.second == key) {
      done = cached->second;
    } else {
      done = deckboy::gpu::runGpuUpscaleDecoded(rt.gpuEffects, deckIndex, pictureOn(rt, frame), frame.gpuSubresource,
                                                frame.width, frame.height, w, h,
                                                static_cast<unsigned>(frameColorspace(frame)));
      if (done) {
        rt.layerGpuFxTextures[deckIndex] = done;
        ran = {frame.index, key};
      }
    }
    if (!done) {
      noteLiveUpscale(deckIndex, cue, LiveUpscaleSeen::Failed, 1.0, report.engine);
      return false;
    }
    const double gpuMs = deckboy::gpu::liveUpscaleGpuMs(rt.gpuEffects, deckIndex);
    if (gpuMs > frameMs * 0.5) {
      rt.liveUpscaleOff[deckIndex] = {takenAt, gpuMs};
      triggerToastTranslated(deckboy::core::i18n::format(
                               "{1} plays without live upscale until its next take: too slow for this graphics card",
                               {cue.name}),
                             ToastKind::Warning, kToastReadableMs);
      std::cerr << "[live-upscale] " << cue.name << ": " << gpuMs << " ms a frame against " << frameMs
                << " ms: off on this output until the next take" << std::endl;
    }
    float opacity = layerOpacity(deckIndex);
    SDL_BlendMode blend = SDL_BLENDMODE_BLEND;
    opacity *= static_cast<float>(outputCrossfadeGain(stackOutputIndex, stackIndex, blend));
    float doneW = 0.0f, doneH = 0.0f;
    SDL_GetTextureSize(done, &doneW, &doneH);
    SDL_SetTextureBlendMode(done, blend);
    SDL_SetTextureAlphaMod(done, static_cast<Uint8>(std::lround(opacity * fadeGain * 255.0f)));
    renderTextureWithCueGeometry(rt.outputRenderer, done, static_cast<int>(doneW), static_cast<int>(doneH), &cue,
                                 target, blend, layerWarp, 0, frame.width, frame.height);
    SDL_SetTextureBlendMode(done, SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaMod(done, 255);
    noteLiveUpscale(deckIndex, cue, LiveUpscaleSeen::Upscaling, doneW / frame.width, report.engine, gpuMs, frameMs);
    return true;
  }
#endif

  // An HDR clip's linear-light frame (half floats, BT.709, 1.0 = the 203-nit
  // reference white) on an HDR output's float compositor, which holds the same
  // units. False when it cannot (the caller then draws the SDR pixels as
  // before).
  bool drawLayerHdrLinear(OutputRuntime& rt, int deckIndex, const Cue& cue, const DecodedFrame& frame,
                          const SDL_Rect& target, const OutputLayer* layerWarp, int stackOutputIndex,
                          int stackIndex, float fadeGain) {
    SDL_Texture* texture = hdrLinearTexture(rt, deckIndex, cue, frame);
    if (!texture) return false;
    drawLayerPicture(rt, deckIndex, cue, texture, frame, target, layerWarp, stackOutputIndex, stackIndex, fadeGain);
    return true;
  }

  // A layer's finished picture (`texture`, at whatever size it was made) where
  // `frame` goes, at the deck's opacity and the crossfader's.
  void drawLayerPicture(OutputRuntime& rt, int deckIndex, const Cue& cue, SDL_Texture* texture,
                        const DecodedFrame& frame, const SDL_Rect& target, const OutputLayer* layerWarp,
                        int stackOutputIndex, int stackIndex, float fadeGain) {
    float opacity = layerOpacity(deckIndex);
    SDL_BlendMode blend = SDL_BLENDMODE_BLEND;
    opacity *= static_cast<float>(outputCrossfadeGain(stackOutputIndex, stackIndex, blend));
    float w = 0.0f, h = 0.0f;
    SDL_GetTextureSize(texture, &w, &h);
    SDL_SetTextureBlendMode(texture, blend);
    SDL_SetTextureAlphaMod(texture, static_cast<Uint8>(std::lround(opacity * fadeGain * 255.0f)));
    renderTextureWithCueGeometry(rt.outputRenderer, texture, static_cast<int>(w), static_cast<int>(h), &cue, target,
                                 blend, layerWarp, 0, frame.width, frame.height);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaMod(texture, 255);
  }

  // The frame's linear light on this output's card. Null when it won't make one.
  SDL_Texture* hdrLinearTexture(OutputRuntime& rt, int deckIndex, const Cue& cue, const DecodedFrame& frame) {
    const auto& linear = *frame.hdrLinear;
    if (frame.width <= 0 || frame.height <= 0 ||
        linear.size() < static_cast<std::size_t>(frame.width) * frame.height * 4) {
      return nullptr;
    }
    SDL_Texture*& texture = rt.layerHdrTextures[deckIndex];
    float tw = 0.0f, th = 0.0f;
    if (texture) SDL_GetTextureSize(texture, &tw, &th);
    if (!texture || static_cast<int>(tw) != frame.width || static_cast<int>(th) != frame.height) {
      if (texture) SDL_DestroyTexture(texture);
      const SDL_PropertiesID props = SDL_CreateProperties();
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA64_FLOAT);
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STREAMING);
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, frame.width);
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, frame.height);
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB_LINEAR);
      // Headroom 1, as the compositor's: SDL then never tonemaps it and the
      // values above 1 go through as they are. With PQ's headroom (49) SDL
      // squeezed them into the compositor's 1 (measured: 4000 nits sent at
      // 191, 203 at 100).
      SDL_SetFloatProperty(props, SDL_PROP_TEXTURE_CREATE_SDR_WHITE_POINT_FLOAT, 1.0f);
      SDL_SetFloatProperty(props, SDL_PROP_TEXTURE_CREATE_HDR_HEADROOM_FLOAT, 1.0f);
      texture = SDL_CreateTextureWithProperties(rt.outputRenderer, props);
      SDL_DestroyProperties(props);
      rt.layerHdrBuffers.erase(deckIndex);
      if (!texture) {
        static bool told = false;
        if (!told) {
          told = true;
          std::cerr << "hdr: this renderer will not make a half-float texture (" << SDL_GetError()
                    << "): HDR clips decoded on the CPU are shown in SDR" << std::endl;
        }
        return nullptr;
      }
      SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    }
    auto held = rt.layerHdrBuffers.find(deckIndex);
    OutputRuntime::HdrPicture now {linear.data(), static_cast<std::uint64_t>(frame.index), cuePreviewCacheKey(cue)};
    if (held == rt.layerHdrBuffers.end() || !(held->second == now)) {
      if (!SDL_UpdateTexture(texture, nullptr, linear.data(), frame.width * 8)) return nullptr;
      rt.layerHdrBuffers[deckIndex] = std::move(now);
    }
    return texture;
  }

  void renderDeckLayerIntoOutput(int outputIndex, int sourceDeckIndex, const SDL_Rect& target,
                                 int layerSourceOutputIndex = -1) {
    OutputRuntime* outputRuntime = runtimeForOutput(outputIndex);
    if (!outputRuntime || !outputRuntime->outputRenderer) {
      return;
    }
    // A lane index (per-cue output) is its playlist's, for the bounds.
    if (laneParentDeck(sourceDeckIndex) < 0 ||
        laneParentDeck(sourceDeckIndex) >= static_cast<int>(project_.decks.size())) {
      return;
    }
    const Cue* sourceCue = activeCuePtr(sourceDeckIndex);
#if defined(DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU)
    deckboy::gpu::pruneGpuPickupHistory(outputRuntime->gpuEffects,sourceDeckIndex,sourceCue?&sourceCue->effects:nullptr);
#endif
    if (!sourceCue) {
      noteLayerVisibility(*outputRuntime, outputIndex, sourceDeckIndex, false, "no active cue");
      return;
    }
    // Resolved once and passed to whichever of the three draw paths this
    // frame takes -- CPU, GPU bridge or wrapped pixel buffer. Looking it up
    // in only one of them is how a feature comes to work on one machine and
    // not another.
    const int stackOutputIndex =
      layerSourceOutputIndex >= 0 ? layerSourceOutputIndex : outputIndex;
    const OutputLayer* layerWarp = layerRecordFor(stackOutputIndex, sourceDeckIndex);
    if (auto old = outputRuntime->layerLookFrames.find(sourceDeckIndex);
        old != outputRuntime->layerLookFrames.end() && old->second.first != cuePreviewCacheKey(*sourceCue)) {
      releaseHeldGpuLook(*outputRuntime, sourceDeckIndex);   // the look held now has its pixels
      outputRuntime->heldLookFrames[sourceDeckIndex] = std::move(old->second);
      outputRuntime->layerLookFrames.erase(old);
    }
    // The same for a look made on the GPU: its pixels are on the card, so they
    // are read back now, once, for the transition out of it.
    if (auto old = outputRuntime->layerGpuLooks.find(sourceDeckIndex);
        old != outputRuntime->layerGpuLooks.end() && old->second.key != cuePreviewCacheKey(*sourceCue)) {
      // Kept ON THE CARD: a copy the transition draws as it is. Reading 4K
      // back here held the frame the cue changed in (~40 ms, measured). The
      // descriptor below has no pixels; heldGpuLookPixels fills them for the
      // styles that need them.
      DecodedFrame look;
      int rw = 0, rh = 0;
      releaseHeldGpuLook(*outputRuntime, sourceDeckIndex);
      SDL_Texture* kept = deckboy::gpu::copyGpuEffectsResult(outputRuntime->gpuEffects, sourceDeckIndex);
      float keptW = 0.0f, keptH = 0.0f;
      if (kept && SDL_GetTextureSize(kept, &keptW, &keptH)) {
        outputRuntime->heldGpuLookTextures[sourceDeckIndex] = kept;
        rw = static_cast<int>(keptW);
        rh = static_cast<int>(keptH);
      } else if (kept) {
        SDL_DestroyTexture(kept);
        kept = nullptr;
      }
      if (kept || deckboy::gpu::readGpuEffectsResult(outputRuntime->gpuEffects, sourceDeckIndex, look.pixels, rw, rh)) {
        look.width = rw;
        look.height = rh;
        look.index = old->second.index;
        look.format = FramePixelFormat::RGBA32;
        look.colorspace = SDL_COLORSPACE_SRGB;
        if (old->second.logicalWidth != rw || old->second.logicalHeight != rh) {
          look.logicalWidth = old->second.logicalWidth;
          look.logicalHeight = old->second.logicalHeight;
        }
        outputRuntime->heldLookFrames[sourceDeckIndex] = {old->second.key, std::move(look)};
      }
      outputRuntime->layerGpuLooks.erase(old);
    }
    // WHERE THIS DECK SITS IN THAT OUTPUT'S STACK, which is what the
    // crossfader works on. Taken from the COMPOSITION output for the same
    // reason the corner pin is: a mirroring destination draws the source
    // output's stack, so it must fade by the source output's crossfader.
    const int stackIndex = stackPositionFor(stackOutputIndex, sourceDeckIndex);
    DeckRuntime* sourceRuntime = runtimeForDeck(sourceDeckIndex);
    if (!sourceRuntime || !sourceRuntime->mediaEngine) {
      noteLayerVisibility(*outputRuntime, outputIndex, sourceDeckIndex, false,
                          "no deck runtime or engine");
      return;
    }
    // A TEXT CUE HAS NO DECODED FRAME, so it must be drawn before the frame
    // check below returns. It is the deck's picture, not an overlay on one.
    if (sourceCue->kind == CueKind::Text) {
      if (outputRuntime->gpuEffects) deckboy::gpu::releaseGpuSourceImports(outputRuntime->gpuEffects, sourceDeckIndex);
      // A STOPPED text cue is off. Its deck keeps the cue as its active one
      // after STOP, and nothing here asked whether it was still playing --
      // which went unnoticed only because a text cue's engine never left
      // Stopped at all until it was given a clock (see loadCue).
      if (sourceRuntime->mediaEngine->state() == TransportState::Stopped) {
        noteLayerVisibility(*outputRuntime, outputIndex, sourceDeckIndex, false,
                            "text cue stopped");
        return;
      }
      noteLayerVisibility(*outputRuntime, outputIndex, sourceDeckIndex, true, "");
      fillCueBackdrop(outputRuntime->outputRenderer, *sourceCue, sourceDeckIndex, stackOutputIndex, stackIndex,
                      target);
      renderTextCueIntoOutput(outputRuntime->outputRenderer, *sourceCue, target,
                              sourceRuntime->mediaEngine->position(),
                              lowerThirdOutAtFor(sourceDeckIndex));
      return;
    }
    const DecodedFrame* sourceFrame = sourceRuntime->mediaEngine->currentFrame();
    // Until the incoming cue has a frame, currentFrame returns the outgoing
    // hold. The transition draws that hold once; blending it as both pictures
    // raises the opacity and briefly restores the wrong cue's look/geometry.
    if (sourceFrame && sourceFrame == sourceRuntime->mediaEngine->outgoingFrame()) {
      const MediaEngine& engine = *sourceRuntime->mediaEngine;
      if (outputTransitionView(outputIndex, sourceDeckIndex, engine).active) return;
      // After a cut it stays up as it was, in its own look and geometry. Until
      // 2026-12-31 it went through the next cue's: a red picture waiting for a
      // camera with an invert on it turned blue, and an effect with a memory
      // (Slit Scan) began with the clip before it.
      if (!engine.holdsItsOwnPicture() &&
          cuePreviewCacheKey(engine.outgoingGeometryCue()) != cuePreviewCacheKey(*sourceCue)) {
        if (const DecodedFrame* out = cpuFrameForTransition(*outputRuntime, sourceFrame, sourceDeckIndex, "out", true);
            out && out->width > 0 && out->height > 0) {
          SDL_BlendMode blend = SDL_BLENDMODE_BLEND;
          const float gain = layerOpacity(sourceDeckIndex) * engine.outgoingSourceGain() *
                             static_cast<float>(outputCrossfadeGain(stackOutputIndex, stackIndex, blend));
          noteLayerVisibility(*outputRuntime, outputIndex, sourceDeckIndex, true, "");
          outputRuntime->gpuTransitionSlots[sourceDeckIndex];   // what it takes on the card is swept with a transition's
          renderTransitionFrame(*outputRuntime, *out, sourceDeckIndex, target,
                                static_cast<Uint8>(std::lround(255.0f * std::clamp(gain, 0.0f, 1.0f))), "transition", layerWarp, blend);
        }
        return;
      }
    }
    if (outputRuntime->gpuEffects && (!sourceFrame || !sourceFrame->gpuSource ||
        sourceFrame->gpuSource->kind != deckboy::gpu::SourcePlan::Isf)) {
      deckboy::gpu::releaseGpuSourceImports(outputRuntime->gpuEffects, sourceDeckIndex);
    }
    if (outputRuntime->gpuEffects && (!sourceFrame || !sourceFrame->gpuSource ||
        sourceFrame->gpuSource->kind != deckboy::gpu::SourcePlan::LiquidSources))
      deckboy::gpu::releaseGpuLiquidSource(outputRuntime->gpuEffects,sourceDeckIndex);
    DecodedFrame cachedGpuDescriptor;
    if (!sourceFrame || sourceFrame->width <= 0 || sourceFrame->height <= 0 ||
        (sourceFrame->pixels.empty() && !sourceFrame->isGpu())) {
      noteLayerVisibility(*outputRuntime, outputIndex, sourceDeckIndex, false,
                          !sourceFrame ? "currentFrame() null"
                                       : "currentFrame() has no pixels");
      return;
    }
    noteLayerVisibility(*outputRuntime, outputIndex, sourceDeckIndex, true, "");
    fillCueBackdrop(outputRuntime->outputRenderer, *sourceCue, sourceDeckIndex, stackOutputIndex, stackIndex, target);
#if DECKBOY_INPROC_DECODE
    if (sourceFrame->isGpu()) {
      // ── macOS: THE FRAME IS THE TEXTURE ─────────────────────────────
      //
      // No device to match and nothing to copy: an IOSurface-backed
      // CVPixelBuffer can be wrapped by any Metal device, so this output wraps
      // the decoder's own buffer. One wrap per frame advance -- cheap, because
      // no pixel memory is allocated, only a Metal view of a surface that
      // already exists.
      if (sourceFrame->gpuKind == DecodedFrame::GpuKind::CVPixelBuffer) {
        auto frameIt = outputRuntime->layerPixelBufferFrameIndices.find(sourceDeckIndex);
        SDL_Texture* wrapped = nullptr;
        auto texIt = outputRuntime->layerPixelBufferTextures.find(sourceDeckIndex);
        if (texIt != outputRuntime->layerPixelBufferTextures.end() &&
            frameIt != outputRuntime->layerPixelBufferFrameIndices.end() &&
            frameIt->second == sourceFrame->index) {
          wrapped = texIt->second;      // same frame again: reuse the wrap
        } else {
          if (texIt != outputRuntime->layerPixelBufferTextures.end() && texIt->second) {
            SDL_DestroyTexture(texIt->second);
          }
          wrapped = deckboy::libav::wrapPixelBufferTexture(
            outputRuntime->outputRenderer, *sourceFrame);
          outputRuntime->layerPixelBufferTextures[sourceDeckIndex] = wrapped;
          outputRuntime->layerPixelBufferFrameIndices[sourceDeckIndex] =
            sourceFrame->index;
        }
        // The wrap is the picture with no look: a cue with one takes the way
        // below, which gives it its look (Diver).
        if (wrapped && !(deckboy::effects::cueEffectStackActive(sourceCue->effects) || cueHasPixelEffects(*sourceCue))) {
          float pbOpacity = layerOpacity(sourceDeckIndex);
          const float pbFade = static_cast<float>(sourceRuntime->mediaEngine->currentVisualFadeGain());
          SDL_BlendMode pbBlend = SDL_BLENDMODE_BLEND;
          pbOpacity *= static_cast<float>(
            outputCrossfadeGain(stackOutputIndex, stackIndex, pbBlend));
          const Uint8 pbAlpha = static_cast<Uint8>(std::lround(pbOpacity * pbFade * 255.0f));
          SDL_SetTextureBlendMode(wrapped, pbBlend);
          SDL_SetTextureAlphaMod(wrapped, pbAlpha);
          renderTextureWithCueGeometry(outputRuntime->outputRenderer, wrapped,
                                       sourceFrame->width, sourceFrame->height,
                                       sourceCue, target, pbBlend, layerWarp);
          SDL_SetTextureBlendMode(wrapped, SDL_BLENDMODE_BLEND);
          SDL_SetTextureAlphaMod(wrapped, 255);
          return;
        }
        // The wrap failed (not the Metal backend, or an unexpected buffer
        // type): fall through to the download below, which works for
        // everything.
      }
      // LIVE UPSCALE: drawn bigger than its own size, through the card's own
      // upscaler, straight from the decoder's slice (Cue::liveUpscale).
      if (sourceCue->liveUpscale &&
          !(outputRuntime->hdr &&
            (deckboy::effects::cueEffectStackActive(sourceCue->effects) || cueHasPixelEffects(*sourceCue))) &&
          pictureOn(*outputRuntime, *sourceFrame) &&
          drawLiveUpscaled(*outputRuntime, sourceDeckIndex, *sourceCue, *sourceFrame, target, layerWarp,
                           stackOutputIndex, stackIndex,
                           static_cast<float>(sourceRuntime->mediaEngine->currentVisualFadeGain()),
                           sourceRuntime->mediaEngine->cueTakenAt())) {
        return;
      }
      if (pictureOn(*outputRuntime, *sourceFrame)) {
        // Zero-copy: GPU-copy the decoded slice into this output's wrapped
        // NV12 texture on frame advance, then composite it like any texture.
        SDL_Texture* gpuTexture = ensureLayerGpuTexture(
          *outputRuntime, sourceDeckIndex, sourceFrame->width, sourceFrame->height,
          sourceFrame->format, frameColorspace(*sourceFrame));
        if (gpuTexture) {
          auto gpuFrameIt = outputRuntime->layerGpuFrameIndices.find(sourceDeckIndex);
          const Uint64 zeroCopyT0 = uiProfileEnabled_ ? SDL_GetTicksNS() : 0;
          if (gpuFrameIt == outputRuntime->layerGpuFrameIndices.end() ||
              gpuFrameIt->second != sourceFrame->index) {
            // External D3D writes must retire SDL's queued reads of this texture.
            SDL_FlushRenderer(outputRuntime->outputRenderer);
            if (deckboy::libav::copyGpuFrameToTexture(
                  *sourceFrame, outputRuntime->layerGpuTexture2Ds[sourceDeckIndex],
                  outputRuntime->rendererD3DDevice)) {
              outputRuntime->layerGpuFrameIndices[sourceDeckIndex] = sourceFrame->index;
            }
          }
          // WITH ITS EFFECTS, run on the GPU from this very texture: the
          // decode stayed NV12 for it (MediaEngine::setEffectsOnGpu). If they
          // cannot run here, the frame goes down the CPU bridge below instead
          // -- it is never drawn without its look.
          SDL_Texture* zeroCopyDraw = gpuTexture;
          const Uint64 zeroCopyT1 = uiProfileEnabled_ ? SDL_GetTicksNS() : 0;
          if (deckboy::effects::cueEffectStackActive(sourceCue->effects) ||
              (cueHasPixelEffects(*sourceCue) &&
               SDL_COLORSPACETRANSFER(frameColorspace(*sourceFrame)) == SDL_TRANSFER_CHARACTERISTICS_PQ)) {
            zeroCopyDraw = runLayerEffectsFromNv12(*outputRuntime, sourceDeckIndex, *sourceCue, *sourceFrame,
                                                   gpuTexture, target, layerWarp);
          }
          if (!zeroCopyDraw && outputRuntime->hdr &&
              SDL_COLORSPACETRANSFER(frameColorspace(*sourceFrame)) == SDL_TRANSFER_CHARACTERISTICS_PQ &&
              deckboy::gpu::gpuEffectsHdrPending(sourceCue->effects)) {
            // Its shaders are still being made. Nothing was kept for this
            // frame; the next draw tries again (Diver).
            return;
          }
          if (uiProfileEnabled_) {
            // The zero-copy layer's share: the GPU copy of the decoded slice,
            // then its effects (submitting them; the card runs them later).
            auto& acc = layerProfile_[sourceDeckIndex];
            acc.prep += static_cast<double>(zeroCopyT1 - zeroCopyT0) / 1e6;
            acc.fx += static_cast<double>(SDL_GetTicksNS() - zeroCopyT1) / 1e6;
            acc.gpu += zeroCopyDraw && zeroCopyDraw != gpuTexture ? 1 : 0;
            if (++acc.frames == 120) {
              std::ostringstream line;
              line << std::fixed << std::setprecision(2) << "layer " << (sourceDeckIndex + 1) << " "
                   << sourceFrame->width << "x" << sourceFrame->height << " zero-copy copy=" << acc.prep / 120
                   << "ms fx=" << acc.fx / 120 << "ms (" << acc.gpu << "/120 on gpu)";
              uiProfileLog(line.str());
              acc = {};
            }
          }
          if (zeroCopyDraw) {
          float gpuDeckOpacity = layerOpacity(sourceDeckIndex);
          float gpuFadeGain = static_cast<float>(sourceRuntime->mediaEngine->currentVisualFadeGain());
          // THE CROSSFADER, on the zero-copy path as well.
          //
          // This is the branch an ordinary H.264 clip actually takes, and
          // patching only the CPU bridge below left the mixer half-built: the
          // dissolve appeared to work because both decks happened to inherit
          // the same wrong alpha, and add and multiply did nothing at all.
          SDL_BlendMode gpuBlend = SDL_BLENDMODE_BLEND;
          gpuDeckOpacity *= static_cast<float>(
            outputCrossfadeGain(stackOutputIndex, stackIndex, gpuBlend));
          Uint8 gpuAlpha = static_cast<Uint8>(std::lround(gpuDeckOpacity * gpuFadeGain * 255.0f));
          SDL_SetTextureBlendMode(zeroCopyDraw, gpuBlend);
          SDL_SetTextureAlphaMod(zeroCopyDraw, gpuAlpha);
          if (zeroCopyDraw == gpuTexture) {
            renderTextureWithCueGeometry(outputRuntime->outputRenderer, gpuTexture,
                                         sourceFrame->width, sourceFrame->height, sourceCue,
                                         target, gpuBlend, layerWarp);
          } else {
            // The effects' result, at the size they ran at, placed as the frame.
            float resultW = 0.0f, resultH = 0.0f;
            SDL_GetTextureSize(zeroCopyDraw, &resultW, &resultH);
            renderTextureWithCueGeometry(outputRuntime->outputRenderer, zeroCopyDraw,
                                         static_cast<int>(resultW), static_cast<int>(resultH), sourceCue,
                                         target, gpuBlend, layerWarp, 0, sourceFrame->width, sourceFrame->height);
          }
          SDL_SetTextureBlendMode(zeroCopyDraw, SDL_BLENDMODE_BLEND);
          SDL_SetTextureAlphaMod(zeroCopyDraw, 255);
          return;
          }
        }
      }
      // NO WRAP (10-bit SDR P010, which SDL cannot draw): through the video
      // processor on the decoder's own surface -- with the effects, or with
      // none, as a plain picture -- so the frame never comes back to the CPU.
      // It used to download every frame (~12 ms at 4K).
      if (pictureOn(*outputRuntime, *sourceFrame)) {
        SDL_Texture* done = nullptr;
        if (deckboy::effects::cueEffectStackActive(sourceCue->effects)) {
          done = runLayerEffectsFromNv12(*outputRuntime, sourceDeckIndex, *sourceCue, *sourceFrame, nullptr,
                                         target, layerWarp);
        } else if (!cueHasPixelEffects(*sourceCue) && !cueAudioChainNeedsPicture(*sourceCue) &&
                   ensureGpuEffects(*outputRuntime)) {
          const SDL_TransferCharacteristics transfer = SDL_COLORSPACETRANSFER(frameColorspace(*sourceFrame));
          if (transfer != SDL_TRANSFER_CHARACTERISTICS_PQ && transfer != SDL_TRANSFER_CHARACTERISTICS_HLG) {
            auto& ran = outputRuntime->layerGpuFxRan[sourceDeckIndex];
            const std::string plainKey = "plain:" + cuePreviewCacheKey(*sourceCue);
            auto cached = outputRuntime->layerGpuFxTextures.find(sourceDeckIndex);
            if (cached != outputRuntime->layerGpuFxTextures.end() && cached->second &&
                ran.first == sourceFrame->index && ran.second == plainKey) {
              done = cached->second;
            } else {
              deckboy::effects::CueEffectContext plainCtx;
              plainCtx.frameIndex = sourceFrame->index;
              done = deckboy::gpu::runGpuEffectsDecoded(
                outputRuntime->gpuEffects, sourceDeckIndex, pictureOn(*outputRuntime, *sourceFrame), sourceFrame->gpuSubresource,
                sourceFrame->width, sourceFrame->height,
                layerFxShrinkFor(sourceDeckIndex, *sourceFrame, *sourceCue, target, layerWarp, true),
                static_cast<unsigned>(frameColorspace(*sourceFrame)), {}, plainCtx);
              if (done) {
                outputRuntime->layerGpuFxTextures[sourceDeckIndex] = done;
                ran = {sourceFrame->index, plainKey};
              }
            }
          }
        }
        if (done) {
          float doneOpacity = layerOpacity(sourceDeckIndex);
          const float doneFade = static_cast<float>(sourceRuntime->mediaEngine->currentVisualFadeGain());
          SDL_BlendMode doneBlend = SDL_BLENDMODE_BLEND;
          doneOpacity *= static_cast<float>(outputCrossfadeGain(stackOutputIndex, stackIndex, doneBlend));
          float doneW = 0.0f, doneH = 0.0f;
          SDL_GetTextureSize(done, &doneW, &doneH);
          SDL_SetTextureBlendMode(done, doneBlend);
          SDL_SetTextureAlphaMod(done, static_cast<Uint8>(std::lround(doneOpacity * doneFade * 255.0f)));
          renderTextureWithCueGeometry(outputRuntime->outputRenderer, done, static_cast<int>(doneW),
                                       static_cast<int>(doneH), sourceCue, target, doneBlend, layerWarp, 0,
                                       sourceFrame->width, sourceFrame->height);
          SDL_SetTextureBlendMode(done, SDL_BLENDMODE_BLEND);
          SDL_SetTextureAlphaMod(done, 255);
          return;
        }
      }
      // Different device (secondary output) or wrap failure: download the
      // frame once per advance and continue down the classic CPU bridge.
      // Download only when the bridge below will actually re-upload —
      // repeated ticks on an unchanged frame render the existing bridge
      // texture without touching the scratch (which other decks share).
      std::string gpuCueKey = cuePreviewCacheKey(*sourceCue);
      auto gpuUpIt = outputRuntime->layerBridgeFrameIndices.find(sourceDeckIndex);
      auto gpuKeyIt = outputRuntime->layerBridgeCueKeys.find(sourceDeckIndex);
      bool gpuWillUpload =
        gpuUpIt == outputRuntime->layerBridgeFrameIndices.end() ||
        gpuKeyIt == outputRuntime->layerBridgeCueKeys.end() ||
        gpuUpIt->second != sourceFrame->index ||
        gpuKeyIt->second != gpuCueKey ||
        outputRuntime->layerBridgeTextureWidths[sourceDeckIndex] != sourceFrame->width ||
        outputRuntime->layerBridgeTextureHeights[sourceDeckIndex] != sourceFrame->height ||
        deckboyTextureColorspace(outputRuntime->layerBridgeTextures[sourceDeckIndex]) != frameColorspace(*sourceFrame);
      if (gpuWillUpload) {
        bool scratchCurrent =
          outputRuntime->gpuDownloadScratchDeck == sourceDeckIndex &&
          !outputRuntime->gpuDownloadScratch.pixels.empty() &&
          outputRuntime->gpuDownloadScratch.index == sourceFrame->index;
        if (!scratchCurrent) {
          if (!deckboy::libav::downloadGpuFrameNV12(*sourceFrame, outputRuntime->gpuDownloadScratch)) {
            return;
          }
          outputRuntime->gpuDownloadScratchDeck = sourceDeckIndex;
        }
        sourceFrame = &outputRuntime->gpuDownloadScratch;
      } else {
        // The cached CPU bridge is NV12 even when its GPU source is P010.
        // Keep that layout on repeated draws; there are no GPU CPU bytes to
        // upload and recreating a P010 bridge would discard the valid picture.
        cachedGpuDescriptor.width = sourceFrame->width;
        cachedGpuDescriptor.height = sourceFrame->height;
        cachedGpuDescriptor.index = sourceFrame->index;
        const bool rgb = sourceFrame->format == FramePixelFormat::RGB10 || sourceFrame->format == FramePixelFormat::RGBA32;
        cachedGpuDescriptor.format = rgb ? FramePixelFormat::RGBA32 : FramePixelFormat::NV12;
        cachedGpuDescriptor.colorspace = rgb ? SDL_COLORSPACE_SRGB : frameColorspace(*sourceFrame);
        sourceFrame = &cachedGpuDescriptor;
      }
    }
#endif
    if (sourceCue->liveUpscale) noteLiveUpscale(sourceDeckIndex, *sourceCue, LiveUpscaleSeen::NotOnCard);
    // AN HDR CLIP ON AN HDR OUTPUT keeps its highlights: its linear-light copy
    // (DecodedFrame::hdrLinear) is drawn instead of its SDR pixels, with its
    // grade, its key and its effects where the card can give it those
    // (runGpuEffectsHdr). Where it can't they work on the SDR pixels below, and
    // it is said (noteHdrEffects): a cue is never drawn without its look.
    if (outputRuntime->hdr && sourceFrame->hdrLinear &&
        (cueHasPixelEffects(*sourceCue) || deckboy::effects::cueEffectStackActive(sourceCue->effects))) {
      if (SDL_Texture* done = runLayerEffectsFromNv12(*outputRuntime, sourceDeckIndex, *sourceCue, *sourceFrame, nullptr,
                                                      target, layerWarp)) {
        drawLayerPicture(*outputRuntime, sourceDeckIndex, *sourceCue, done, *sourceFrame, target, layerWarp,
                         stackOutputIndex, stackIndex,
                         static_cast<float>(sourceRuntime->mediaEngine->currentVisualFadeGain()));
        return;
      }
      // Still being made: the next draw tries again (Diver). Falling through
      // would keep the SDR copy in its place.
      if (hdrShadersPending(*outputRuntime, sourceCue->effects)) return;
    }
    if (outputRuntime->hdr && sourceFrame->hdrLinear && !cueHasPixelEffects(*sourceCue) &&
        !deckboy::effects::cueEffectStackActive(sourceCue->effects)) {
      if (drawLayerHdrLinear(*outputRuntime, sourceDeckIndex, *sourceCue, *sourceFrame, target, layerWarp,
                             stackOutputIndex, stackIndex,
                             static_cast<float>(sourceRuntime->mediaEngine->currentVisualFadeGain()))) {
        return;
      }
      noteHdrEffects(*outputRuntime, sourceDeckIndex, *sourceCue, *sourceFrame, "", "there is no half-float picture on this card");
    }
    // An HDR picture that came without its linear light: said, never silent.
    if (outputRuntime->hdr && !sourceFrame->hdrLinear &&
        (SDL_COLORSPACETRANSFER(frameColorspace(*sourceFrame)) == SDL_TRANSFER_CHARACTERISTICS_PQ ||
         SDL_COLORSPACETRANSFER(frameColorspace(*sourceFrame)) == SDL_TRANSFER_CHARACTERISTICS_HLG) &&
        (deckboy::effects::cueEffectStackActive(sourceCue->effects) || cueHasPixelEffects(*sourceCue))) {
      noteHdrEffects(*outputRuntime, sourceDeckIndex, *sourceCue, *sourceFrame, "", "its frames came without their linear light");
    }
    // AN NV12 PICTURE WITH EFFECTS. The decode stays NV12 when the effects can
    // run on the GPU (MediaEngine::setEffectsOnGpu); when they cannot run on
    // THIS output after all, it is converted here, so the CPU path below runs
    // them -- the NV12 branch would otherwise upload it without its look.
    DecodedFrame nv12AsRgba;
    if (!sourceFrame->isGpu() && sourceFrame->format == FramePixelFormat::NV12 && !sourceFrame->pixels.empty() &&
        (deckboy::effects::cueEffectStackActive(sourceCue->effects) || cueHasPixelEffects(*sourceCue)) &&
        (cueHasPixelEffects(*sourceCue) || cueAudioChainNeedsPicture(*sourceCue) ||
         !deckboy::gpu::gpuEffectsSupportStack(sourceCue->effects) || !ensureGpuEffects(*outputRuntime) ||
         !deckboy::gpu::gpuEffectsSupportStackFor(outputRuntime->gpuEffects,sourceCue->effects) ||
         !deckboy::gpu::gpuEffectsTakeNv12(outputRuntime->gpuEffects))) {
      nv12AsRgba.width = sourceFrame->width;
      nv12AsRgba.height = sourceFrame->height;
      nv12AsRgba.index = sourceFrame->index;
      nv12AsRgba.format = FramePixelFormat::RGBA32;
      nv12AsRgba.colorspace = SDL_COLORSPACE_SRGB;
      nv12AsRgba.pixels.resize(static_cast<std::size_t>(sourceFrame->width) * sourceFrame->height * 4);
      if (SDL_ConvertPixelsAndColorspace(sourceFrame->width, sourceFrame->height, SDL_PIXELFORMAT_NV12,
                                         frameColorspace(*sourceFrame), 0, sourceFrame->pixels.data(),
                                         sourceFrame->width, SDL_PIXELFORMAT_RGBA32, SDL_COLORSPACE_SRGB, 0,
                                         nv12AsRgba.pixels.data(), sourceFrame->width * 4)) {
        sourceFrame = &nv12AsRgba;
      }
    }
    const Uint32 sourceFormat = sdlPixelFormat(sourceFrame->format);
    const int fxShrink = layerFxShrinkFor(sourceDeckIndex, *sourceFrame, *sourceCue, target, layerWarp);
    const int texW = fxShrink > 1 ? std::max(1, sourceFrame->width / fxShrink) : sourceFrame->width;
    const int texH = fxShrink > 1 ? std::max(1, sourceFrame->height / fxShrink) : sourceFrame->height;
    SDL_Texture* bridgeTexture = ensureLayerBridgeTexture(
      *outputRuntime, sourceDeckIndex,
      texW, texH, sourceFormat, frameColorspace(*sourceFrame));
    if (!bridgeTexture) {
      return;
    }
    int& shrinkUsed = outputRuntime->layerFxShrinkUsed[sourceDeckIndex];
    const bool shrinkChanged = shrinkUsed != fxShrink;
    shrinkUsed = fxShrink;
    std::string cueKey = cuePreviewCacheKey(*sourceCue);
    auto frameIt = outputRuntime->layerBridgeFrameIndices.find(sourceDeckIndex);
    auto cueIt = outputRuntime->layerBridgeCueKeys.find(sourceDeckIndex);
    const auto pixelsAddress = reinterpret_cast<std::uintptr_t>(sourceFrame->pixels.data());
    const auto pixelsIt = outputRuntime->layerBridgePixelPointers.find(sourceDeckIndex);
    // A held outgoing still and the newly decoded incoming still can both
    // have index zero under the incoming cue's key. Arrival must refresh it.
    const bool newPixels = !sourceFrame->pixels.empty() &&
      (pixelsIt == outputRuntime->layerBridgePixelPointers.end() || pixelsIt->second != pixelsAddress);
    // A STILL CUE DECODES ONE FRAME, and this gate then never fires again --
    // so an effect that advances with time ran exactly once and froze. Grain
    // that does not move, a ripple standing still, and caustics and feedback,
    // whose whole subject is motion, reduced to one arbitrary frame. The gate
    // is right for what it was written for; it cannot know about these.
    // An LFO counts as animation for this purpose: a parameter moving on its
    // own needs the stack re-run each frame exactly as much as an effect that
    // advances with the frame index does, and on a still nothing else will
    // trigger it.
    const bool stackAnimates =
      deckboy::effects::cueEffectStackAnimates(sourceCue->effects) ||
      deckboy::effects::cueEffectStackHasLfo(sourceCue->effects, true, sourceCue->id);
    bool needsUpload =
      frameIt == outputRuntime->layerBridgeFrameIndices.end() ||
      cueIt == outputRuntime->layerBridgeCueKeys.end() ||
      frameIt->second != sourceFrame->index ||
      cueIt->second != cueKey ||
      newPixels ||
      stackAnimates ||
      shrinkChanged ||
      (sourceFrame->gpuSource && outputRuntime->gpuEffects &&
       deckboy::gpu::gpuOpticalSourceCanRetry(outputRuntime->gpuEffects, sourceDeckIndex, *sourceFrame->gpuSource));
    bool drewOnGpu = false;
    // WHERE A LAYER'S TIME GOES, under DECKBOY_UI_PROFILE: preparing the
    // picture (reduce, grade), the effects, the upload. Logged per playlist
    // every 120 frames, so a slow layer names its own cost.
    const Uint64 layerT0 = uiProfileEnabled_ ? SDL_GetTicksNS() : 0;
    Uint64 layerTPrep = layerT0, layerTFx = layerT0;
    if (needsUpload) {
      outputRuntime->layerGpuFxTextures.erase(sourceDeckIndex);
      if (sourceFrame->format == FramePixelFormat::NV12 || sourceFrame->format == FramePixelFormat::P010) {
        // NV12 cues never carry CPU effects — MediaEngine only chooses NV12
        // when the cue has no chroma key or color controls. Upload directly.
        // P010 (an HDR stream) is the same two planes at two bytes a sample.
        const int bytesPerSample = sourceFrame->format == FramePixelFormat::P010 ? 2 : 1;
        const std::uint8_t* y = sourceFrame->pixels.data();
        const std::uint8_t* uv = y + static_cast<std::size_t>(sourceFrame->width) *
                                     static_cast<std::size_t>(sourceFrame->height) * bytesPerSample;
        updateVideoTextureNV(bridgeTexture, y, sourceFrame->width * bytesPerSample,
                             uv, sourceFrame->width * bytesPerSample,
                             sourceFrame->width, sourceFrame->height, bytesPerSample);
        // With effects: run from the upload on the GPU (an NV12 picture with
        // effects reaches here only when they can -- see nv12AsRgba above).
        if (sourceFrame->format == FramePixelFormat::NV12 &&
            deckboy::effects::cueEffectStackActive(sourceCue->effects)) {
          drewOnGpu = runLayerEffectsFromNv12(*outputRuntime, sourceDeckIndex, *sourceCue, *sourceFrame,
                                              bridgeTexture, target, layerWarp) != nullptr;
        }
      } else if (SDL_Texture* made =
                   sourceFrame->gpuSource && ensureGpuEffects(*outputRuntime)
                     ? deckboy::gpu::runGpuSource(outputRuntime->gpuEffects, sourceDeckIndex, *sourceFrame->gpuSource)
                     : nullptr;
                 made) {
        // A source drawn on this device. Lumia's supported stateless
        // effects stay on that same device instead of uploading a full
        // raster every frame. HDR, keys, grades, audio-picture readers and
        // LFOs retain the established path.
        const bool hasSourceFx = deckboy::effects::cueEffectStackActive(sourceCue->effects);
        const bool eligibleSourceFx = MediaEngine::cueGpuSourceFxEligible(*sourceCue);
        // A cue or output can change between the engine's plan and this draw.
        // Never send an unprocessed source while the full CPU frame catches up.
        if (hasSourceFx && (!eligibleSourceFx || outputRuntime->hdr || gpuSourceFxFailed() ||
            deckboy::gpu::gpuEffectsBackend(outputRuntime->gpuEffects) != "direct3d11")) return;
        if (eligibleSourceFx) {
          deckboy::effects::CueEffectContext ctx;
          ctx.width = sourceFrame->gpuSource->width;
          ctx.height = sourceFrame->gpuSource->height;
          ctx.frameIndex = sourceFrame->index;
          ctx.seconds = lfoSeconds_;
          ctx.pixelScale = 1.0;
          SDL_Texture* effected = deckboy::gpu::runGpuEffectsDrawn(
              outputRuntime->gpuEffects, sourceDeckIndex, made, ctx.width, ctx.height,
              sourceCue->effects, ctx);
          if (!effected) {
            // Never put an unprocessed source on air. Next update forces the
            // established full CPU source/effects path for this process.
            gpuSourceFxFailed() = true;
            std::cerr << "gpu source/effects handoff declined; using CPU source next frame\n";
            return;
          }
          made = effected;
        }
        outputRuntime->layerGpuFxTextures[sourceDeckIndex] = made;
        drewOnGpu = true;
        // Its desk copy, when one has come back: the desk's picture, with no
        // trace on the CPU.
        int deskW = 0, deskH = 0;
        std::uint64_t deskMoment = 0;
        const bool opticalReadback = sourceFrame->gpuSource->shader &&
            sourceFrame->gpuSource->shader->id == deckboy::optical::gpuShaderId;
        if (!opticalReadback && sourceFrame->gpuSource->deskW > 0 && sourceRuntime && sourceRuntime->mediaEngine &&
            deckboy::gpu::readGpuSourceDesk(outputRuntime->gpuEffects, sourceDeckIndex, outputRuntime->gpuSourceDesk,
                                            deskW, deskH, deskMoment)) {
          if (MediaEngine::cueGpuSourceFxEligible(*sourceCue)) {
            deckboy::effects::CueEffectContext deskCtx;
            deskCtx.width = deskW;
            deskCtx.height = deskH;
            deskCtx.frameIndex = sourceFrame->index;
            deskCtx.seconds = lfoSeconds_;
            deskCtx.pixelScale = static_cast<double>(deskW) / sourceFrame->gpuSource->width;
            deckboy::effects::applyCueEffectStack(outputRuntime->gpuSourceDesk, sourceCue->effects, deskCtx);
          }
          sourceRuntime->mediaEngine->offerGpuSourceDesk(outputRuntime->gpuSourceDesk, deskW, deskH, deskMoment);
        }
        outputRuntime->layerLookFrames.erase(sourceDeckIndex);
        auto& gpuLook = outputRuntime->layerGpuLooks[sourceDeckIndex];
        gpuLook.key = cuePreviewCacheKey(*sourceCue);
        gpuLook.index = sourceFrame->index;
        gpuLook.logicalWidth = sourceFrame->placedWidth();
        gpuLook.logicalHeight = sourceFrame->placedHeight();
      } else {
        const std::uint8_t* uploadPixels = sourceFrame->pixels.data();
        const bool wantsStack = deckboy::effects::cueEffectStackActive(sourceCue->effects);
        int fxW = sourceFrame->width;
        int fxH = sourceFrame->height;
        if (cueHasPixelEffects(*sourceCue) || wantsStack) {
          if (fxShrink > 1) {
            deckboy::effects::shrinkRgbaBox(sourceFrame->pixels.data(), sourceFrame->width,
                                            sourceFrame->height, fxShrink,
                                            outputRuntime->layerBridgeScratchPixels, fxW, fxH);
          } else {
            outputRuntime->layerBridgeScratchPixels = sourceFrame->pixels;
          }
          applyCueVisualEffectsToPixels(outputRuntime->layerBridgeScratchPixels, *sourceCue);
          if (uiProfileEnabled_) layerTPrep = SDL_GetTicksNS();
          if (wantsStack) {
            // Effects run AFTER the colour controls, on the graded picture --
            // grading a posterised image would quantise first and then push the
            // few remaining levels around, which is not what either control is
            // for. The frame index drives anything that advances per frame.
            deckboy::effects::CueEffectContext fxCtx;
            fxCtx.width = fxW;
            fxCtx.height = fxH;
            fxCtx.pixelScale = 1.0 / fxShrink;
            // The SOURCE frame drives the look, so a given frame of a clip
            // always grades the same way and a recording is reproducible. A
            // still has no frame progression to offer, so an animating stack on
            // one is driven by the app's own frame counter instead -- the only
            // clock available when the picture itself never moves.
            fxCtx.frameIndex =
              (stackAnimates && isDefaultStillDurationCueKind(sourceCue->kind))
                ? motionDriverFrameCounter_
                : sourceFrame->index;
            fxCtx.seconds = lfoSeconds_;   // the LFOs' clock, so a strobe and the monitor agree
            fxCtx.pickupLive=true;fxCtx.pickupOwner=std::hash<std::string>{}(sourceCue->id);
            if(sourceCue->kind==CueKind::Video && sourceRuntime && sourceRuntime->mediaEngine)fxCtx.pickupSourceSeconds=sourceRuntime->mediaEngine->position();
            giveEffectsTheirInputs(fxCtx, sourceDeckIndex, *sourceCue);
            fxCtx.effectState =
              effectStateForDeck(sourceDeckIndex, sourceCue->effects.size());
            fxCtx.stateHold = !claimDeckFeedbackAdvance(sourceDeckIndex);
            // Any armed LFO, evaluated for this frame. Returns false and costs
            // nothing when the cue has none, which is almost every cue.
            std::vector<deckboy::effects::CueEffect> modulated;
            const deckboy::effects::LfoTakeScope onceFrom(sourceCue->id);
            // The deck's own sound feeds any LFO set to Audio -- the picture
            // half of the loop the Ouroboros audio effect closes.
            const bool moving = deckboy::effects::modulateCueEffectStack(
              sourceCue->effects, lfoSeconds_, lfoBeats_, modulated,
              sourceRuntime->mediaEngine->programAudioLevel01(), true, sourceCue->id);
            // Timed, because "why is it stuttering" is a question an operator
            // should not have to answer by deleting effects one at a time. This
            // is the REAL cost on this machine at this raster, not an estimate.
            const auto fxBegan = std::chrono::steady_clock::now();
            const auto& stackToRun = moving ? modulated : sourceCue->effects;
            // ON THE GPU when every effect in the chain has a GPU version and
            // this output's renderer runs them (engine/gpu_effects); the CPU
            // otherwise, and on any GPU failure, exactly as before. Not when
            // the deck's sound reads the finished picture (Ouroboros): that
            // needs the pixels here every frame.
            const bool soundReadsPicture = std::any_of(
              sourceCue->audioEffects.begin(), sourceCue->audioEffects.end(), [](const auto& a) {
                return a.kind == deckboy::audiofx::AudioEffectKind::Ouroboros && !a.bypassed;
              });
            if (!soundReadsPicture && deckboy::gpu::gpuEffectsSupportStack(stackToRun) &&
                ensureGpuEffects(*outputRuntime) && deckboy::gpu::gpuEffectsSupportStackFor(outputRuntime->gpuEffects,stackToRun)) {
              if (SDL_Texture* done = deckboy::gpu::runGpuEffects(
                    outputRuntime->gpuEffects, sourceDeckIndex, outputRuntime->layerBridgeScratchPixels.data(),
                    fxW, fxH, stackToRun, fxCtx)) {
                outputRuntime->layerGpuFxTextures[sourceDeckIndex] = done;
                drewOnGpu = true;
              }
            }
            if (!drewOnGpu) {
              deckboy::effects::applyCueEffectStack(outputRuntime->layerBridgeScratchPixels, stackToRun, fxCtx);
            }
            noteEffectChainCost(
              sourceDeckIndex,
              std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - fxBegan).count());
            // And read the finished picture back to the deck's audio, for
            // Ouroboros. Only by the FIRST consumer this frame -- the same rule
            // stateHold keeps for the effects -- or two outputs showing one
            // deck would each publish, and the second would read as no motion.
            if (!fxCtx.stateHold && !drewOnGpu) {
              sourceRuntime->mediaEngine->publishPostEffectStats(
                outputRuntime->layerBridgeScratchPixels.data(), fxW, fxH);
            }
          }
          uploadPixels = outputRuntime->layerBridgeScratchPixels.data();
        }
        if (uiProfileEnabled_) layerTFx = SDL_GetTicksNS();
        if (!drewOnGpu) {
          updateVideoTextureRGBA(bridgeTexture, uploadPixels, fxW * 4, fxW, fxH);
        }
        if (drewOnGpu) {
          outputRuntime->layerLookFrames.erase(sourceDeckIndex);
          auto& gpuLook = outputRuntime->layerGpuLooks[sourceDeckIndex];
          gpuLook.key = cuePreviewCacheKey(*sourceCue);
          gpuLook.index = sourceFrame->index;
          gpuLook.logicalWidth = sourceFrame->width;
          gpuLook.logicalHeight = sourceFrame->height;
        } else if (cueHasPixelEffects(*sourceCue) || wantsStack) {
          outputRuntime->layerGpuLooks.erase(sourceDeckIndex);
          auto& saved = outputRuntime->layerLookFrames[sourceDeckIndex];
          saved.first = cuePreviewCacheKey(*sourceCue);
          saved.second.width = fxW;
          saved.second.height = fxH;
          saved.second.logicalWidth = fxShrink > 1 ? sourceFrame->width : 0;
          saved.second.logicalHeight = fxShrink > 1 ? sourceFrame->height : 0;
          saved.second.index = sourceFrame->index;
          saved.second.colorspace = SDL_COLORSPACE_SRGB;
          saved.second.format = FramePixelFormat::RGBA32;
          saved.second.pixels.swap(outputRuntime->layerBridgeScratchPixels);
        } else {
          outputRuntime->layerLookFrames.erase(sourceDeckIndex);
          outputRuntime->layerGpuLooks.erase(sourceDeckIndex);
        }
      }
      outputRuntime->layerBridgeFrameIndices[sourceDeckIndex] = sourceFrame->index;
      outputRuntime->layerBridgePixelPointers[sourceDeckIndex] = pixelsAddress;
      outputRuntime->layerBridgeCueKeys[sourceDeckIndex] = std::move(cueKey);
    }
    // Poll a small optical copy even when PAUSE means the full program
    // texture needs no new dispatch. Never wait for a fence or staging map.
    if (sourceFrame->gpuSource && sourceFrame->gpuSource->shader &&
        sourceFrame->gpuSource->shader->id == deckboy::optical::gpuShaderId &&
        outputRuntime->gpuEffects && sourceRuntime && sourceRuntime->mediaEngine) {
      int deskW = 0, deskH = 0;
      std::uint64_t deskMoment = 0;
      if (deckboy::gpu::readGpuSourceDesk(outputRuntime->gpuEffects, sourceDeckIndex, outputRuntime->gpuSourceDesk,
                                         deskW, deskH, deskMoment))
        sourceRuntime->mediaEngine->offerGpuSourceDesk(outputRuntime->gpuSourceDesk, deskW, deskH, deskMoment);
    }
    float deckOpacity = layerOpacity(sourceDeckIndex);
    float fadeGain = static_cast<float>(sourceRuntime->mediaEngine->currentVisualFadeGain());
    // THE CROSSFADER, folded into the opacity this deck already had rather than
    // replacing it -- a deck faded down or mid cue-fade must stay faded down.
    // Outside VJ mode the multiplier is 1 and every existing show renders
    // exactly as before, through the same call.
    SDL_BlendMode layerBlend = SDL_BLENDMODE_BLEND;
    deckOpacity *= static_cast<float>(
      outputCrossfadeGain(stackOutputIndex, stackIndex, layerBlend));
    Uint8 alpha = static_cast<Uint8>(std::lround(deckOpacity * fadeGain * 255.0f));
    if (uiProfileEnabled_ && needsUpload) {
      const Uint64 now = SDL_GetTicksNS();
      auto& acc = layerProfile_[sourceDeckIndex];
      acc.prep += static_cast<double>(std::max(layerTPrep, layerT0) - layerT0) / 1e6;
      acc.fx += static_cast<double>(std::max(layerTFx, layerTPrep) - std::max(layerTPrep, layerT0)) / 1e6;
      acc.upload += static_cast<double>(now - std::max(layerTFx, layerT0)) / 1e6;
      acc.gpu += drewOnGpu ? 1 : 0;
      if (++acc.frames == 120) {
        std::ostringstream line;
        line << std::fixed << std::setprecision(2) << "layer " << (sourceDeckIndex + 1) << " "
             << sourceFrame->width << "x" << sourceFrame->height << " /" << fxShrink
             << " prep=" << acc.prep / 120 << "ms fx=" << acc.fx / 120 << "ms (" << acc.gpu << "/120 on gpu)"
             << " upload+=" << acc.upload / 120 << "ms";
        uiProfileLog(line.str());
        acc = {};
      }
    }
    SDL_Texture* drawTexture = bridgeTexture;
    if (auto onGpu = outputRuntime->layerGpuFxTextures.find(sourceDeckIndex);
        onGpu != outputRuntime->layerGpuFxTextures.end() && onGpu->second) {
      drawTexture = onGpu->second;
    }
    int drawW = texW;
    int drawH = texH;
    if (drawTexture != bridgeTexture) {
      // A GPU result: at the size the effects ran at, whichever path made it.
      float resultW = 0.0f, resultH = 0.0f;
      if (SDL_GetTextureSize(drawTexture, &resultW, &resultH)) {
        drawW = static_cast<int>(resultW);
        drawH = static_cast<int>(resultH);
      }
    }
    SDL_SetTextureBlendMode(drawTexture, layerBlend);
    SDL_SetTextureAlphaMod(drawTexture, alpha);
    // Placed by the picture it stands for: a source made on the card carries a
    // small desk picture whose logical size is the full one.
    const int placeW = sourceFrame->gpuSource ? sourceFrame->placedWidth() : sourceFrame->width;
    const int placeH = sourceFrame->gpuSource ? sourceFrame->placedHeight() : sourceFrame->height;
    renderTextureWithCueGeometry(outputRuntime->outputRenderer, drawTexture, drawW, drawH, sourceCue,
                                 target, layerBlend, layerWarp, 0, placeW, placeH);
    // Left as found: this texture is reused, and a mix must not leak into
    // whatever draws with it next.
    SDL_SetTextureBlendMode(drawTexture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaMod(drawTexture, 255);
  }

  // Draw the OUTGOING picture over the incoming one, at whatever the chosen
  // transition says this instant should look like.
  //
  // Kind-agnostic on purpose: it takes the frame the engine held when the cue
  // changed and blends it, so a pattern crossfades into a camera into a slide
  // without any of them being special-cased.
  // One output's transition at this instant (outputTransitionView).
  struct OutputTransitionView {
    TransitionStyle style = TransitionStyle::Cut;
    double seconds = 0.0;
    double progress = 1.0;
    bool active = false;   // the outgoing picture is still part of this screen
  };

  void renderDeckTransitionIntoOutput(int outputIndex, int sourceDeckIndex,
                                      const SDL_Rect& target, int layerSourceOutputIndex = -1) {
    OutputRuntime* outputRuntime = runtimeForOutput(outputIndex);
    if (!outputRuntime || !outputRuntime->outputRenderer) return;
    // A lane index (per-cue output) is its playlist's, for the bounds.
    if (laneParentDeck(sourceDeckIndex) < 0 ||
        laneParentDeck(sourceDeckIndex) >= static_cast<int>(project_.decks.size())) {
      return;
    }
    DeckRuntime* deckRuntime = runtimeForDeck(sourceDeckIndex);
    if (!deckRuntime || !deckRuntime->mediaEngine) return;
    const int compositionIndex = layerSourceOutputIndex >= 0 ? layerSourceOutputIndex : outputIndex;
    SDL_BlendMode transitionBlend = SDL_BLENDMODE_BLEND;
    const float deckGain = layerOpacity(sourceDeckIndex) *
      static_cast<float>(outputCrossfadeGain(compositionIndex,
        stackPositionFor(compositionIndex, sourceDeckIndex), transitionBlend));
    if (deckGain <= 0.0f) return;
    const OutputLayer* layerWarp = layerRecordFor(
      layerSourceOutputIndex >= 0 ? layerSourceOutputIndex : outputIndex, sourceDeckIndex);
    // ITS BARS FADE WITH IT, on the deck that owns the output only: a
    // layer's bars are transparent.
    const bool ownsBars = outputIndex >= 0 &&
      outputIndex < static_cast<int>(project_.outputs.size()) &&
      project_.outputs[static_cast<std::size_t>(outputIndex)].hostDeckIndex == sourceDeckIndex;
    renderDeckTransition(*outputRuntime, sourceDeckIndex, target, deckGain, transitionBlend,
                         layerWarp, ownsBars,
                         outputTransitionView(outputIndex, sourceDeckIndex, *deckRuntime->mediaEngine));
  }

  // THE TRANSITION ITSELF, drawn with whichever renderer `rt` holds. The
  // output calls it through renderDeckTransitionIntoOutput; the control
  // preview calls it with its own runtime when no output is armed, so the
  // monitor shows the transition instead of a cut (James, 2026-11-08: the
  // Transitions lesson runs with the output off, and every take looked like
  // a cut). The caller has already clipped to `target`: the dips fill the
  // whole clip. `rasterW` is the output raster a preview stands for (see
  // cuePlacementFor); 0 on an output.
  void renderDeckTransition(OutputRuntime& rt, int sourceDeckIndex, const SDL_Rect& target,
                            float deckGain, SDL_BlendMode transitionBlend,
                            const OutputLayer* layerWarp, bool ownsBars,
                            const OutputTransitionView& view, int rasterW = 0) {
    if (!rt.outputRenderer) return;
    DeckRuntime* deckRuntime = runtimeForDeck(sourceDeckIndex);
    if (!deckRuntime || !deckRuntime->mediaEngine) return;
    MediaEngine& engine = *deckRuntime->mediaEngine;
    const float heldGain = deckGain * engine.outgoingSourceGain();
    auto drawHeld = [&](const DecodedFrame& frame, const SDL_Rect& rect, Uint8 alpha,
                        const char* key = "transition") {
      alpha = static_cast<Uint8>(std::lround(alpha * heldGain));
      renderTransitionFrame(rt, frame, sourceDeckIndex, rect, alpha, key, layerWarp,
                            transitionBlend, rasterW);
    };

    const double seconds = view.seconds;
    if (seconds <= 0.0001 || view.style == TransitionStyle::Cut) return;   // a cut has nothing to draw
    const DecodedFrame* out = cpuFrameForTransition(rt, engine.outgoingFrame(),
                                                    sourceDeckIndex, "out", true, view.style==TransitionStyle::Matte);
    if (!out || out->width <= 0 || out->height <= 0) {
      if(view.style==TransitionStyle::Matte && view.active && engine.outgoingFrame() && !rasterW) {
        auto& state=rt.matteSlots[sourceDeckIndex];
        const auto gen=engine.matteTakeGeneration();
        if(state.generation!=gen || !state.fallback) {
          deckboy::gpu::releaseGpuMatteSlot(rt.gpuEffects,kGpuMatteSlotBase+sourceDeckIndex);
          deckboy::gpu::releaseGpuMatteSlot(rt.gpuEffects,kGpuMatteFieldSlotBase+sourceDeckIndex);
          state={};state.generation=gen;state.fallback=true;
          SDL_Log("matte-fallback deck=%d: incompatible held source (cut, no download)",sourceDeckIndex);
        }
      }
      return;
    }
    if (out->pixels.empty() && !out->isGpu() && !heldGpuLookFor(rt, sourceDeckIndex, *out)) return;

    const double progress = view.progress;
    if (progress >= 1.0) {
      engine.releaseHeldFrameIfTransitionDone();
      return;
    }

    const TransitionStyle style = view.style;
    if(style==TransitionStyle::Matte) {
      if(drawGpuMatteLayer(rt,sourceDeckIndex,engine,*out,seconds,heldGain,target,transitionBlend,layerWarp,ownsBars,rasterW)) return;
      // An unsupported decoder surface cannot be downloaded for this style.
      if(out->isGpu() && !canDrawGpuFrame(rt,*out) && !heldGpuLookFor(rt,sourceDeckIndex,*out)) return;
    }

    // ── PUSH ────────────────────────────────────────────────────────────
    //
    // The outgoing picture slides off and the incoming one follows it in. The
    // incoming layer has already been drawn translated by the composition
    // wrapper. Only the outgoing hold remains to draw here.
    if (isPushStyle(style)) {
      const SDL_Point shift = pushTransitionOffset(style, progress, target);
      SDL_Rect outRect = target;
      outRect.x += shift.x;
      outRect.y += shift.y;
      SDL_Rect previousClip {};
      const bool hadClip = SDL_RenderClipEnabled(rt.outputRenderer);
      if (hadClip) SDL_GetRenderClipRect(rt.outputRenderer, &previousClip);
      SDL_Rect clip = target;
      if (hadClip && !SDL_GetRectIntersection(&previousClip, &target, &clip)) return;
      SDL_SetRenderClipRect(rt.outputRenderer, &clip);
      drawHeld(*out, outRect, 255);
      SDL_SetRenderClipRect(rt.outputRenderer, hadClip ? &previousClip : nullptr);
      return;
    }

    // ── WIPE ────────────────────────────────────────────────────────────
    //
    // A hard edge travels across a still frame: neither picture moves, the
    // outgoing one is simply revealed less and less. Done by clipping the
    // outgoing draw to the part it still owns.
    if (isWipeStyle(style)) {
      SDL_Rect keep = target;
      const int travelled = static_cast<int>(progress * target.w);
      const int travelledY = static_cast<int>(progress * target.h);
      switch (style) {
        case TransitionStyle::WipeLeft:
          keep.x += travelled; keep.w = std::max(0, target.w - travelled); break;
        case TransitionStyle::WipeRight:
          keep.w = std::max(0, target.w - travelled); break;
        case TransitionStyle::WipeUp:
          keep.y += travelledY; keep.h = std::max(0, target.h - travelledY); break;
        default:
          keep.h = std::max(0, target.h - travelledY); break;
      }
      if (keep.w <= 0 || keep.h <= 0) return;
      SDL_Rect previousClip {};
      const bool hadClip = SDL_RenderClipEnabled(rt.outputRenderer);
      if (hadClip) SDL_GetRenderClipRect(rt.outputRenderer, &previousClip);
      SDL_SetRenderClipRect(rt.outputRenderer, &keep);
      drawHeld(*out, target, 255);
      SDL_SetRenderClipRect(rt.outputRenderer,
                            hadClip ? &previousClip : nullptr);
      return;
    }

    // ── IRIS ────────────────────────────────────────────────────────────
    //
    // A circle opens from the centre. SDL has no circular clip, so the
    // outgoing frame is drawn as a ring of horizontal bands with a growing
    // hole punched through the middle -- which is the same picture and needs
    // no shader.
    if (style == TransitionStyle::Iris) {
      const double radius = progress *
        std::sqrt(static_cast<double>(target.w * target.w + target.h * target.h)) * 0.5;
      const int cx = target.x + target.w / 2;
      const int cy = target.y + target.h / 2;
      SDL_Rect previousClip {};
      const bool hadClip = SDL_RenderClipEnabled(rt.outputRenderer);
      if (hadClip) SDL_GetRenderClipRect(rt.outputRenderer, &previousClip);
      // BANDS SIZED TO THE RASTER, not to a constant. Four pixels at 4K is
      // five hundred and forty clipped draws a frame, which measured 54fps on
      // a 60fps output -- an effect that costs frames during a transition is
      // an effect that shows as a stutter at the worst moment.
      //
      // Sixty bands is enough that the edge reads as a curve at any size, and
      // sixty draws is nothing.
      // THIRTY-TWO BANDS, and the number was measured rather than guessed.
      //
      // Each band is a clip change and a draw the GPU pays for in full, so the
      // count is the cost. Against an idle baseline of 46-54fps on this
      // machine, thirty-two costs about six frames a second while a transition
      // is running, and reads as a curve at any raster.
      //
      // The expensive mistake was not the count: renderTransitionFrame used to
      // re-upload the whole picture on every one of these draws, which took a
      // 4K iris to 1.3fps. It uploads once a frame now.
      const int kBand = std::max(6, target.h / 32);
      for (int y = target.y; y < target.y + target.h; y += kBand) {
        const double dy = (y + kBand * 0.5) - cy;
        const double inside = radius * radius - dy * dy;
        const int half = inside > 0.0 ? static_cast<int>(std::sqrt(inside)) : -1;
        if (half >= target.w / 2) continue;          // fully inside the hole
        if (half < 0) {
          SDL_Rect band {target.x, y, target.w, kBand};
          SDL_SetRenderClipRect(rt.outputRenderer, &band);
          drawHeld(*out, target, 255);
          continue;
        }
        const SDL_Rect left {target.x, y, std::max(0, cx - half - target.x), kBand};
        const SDL_Rect right {cx + half, y,
                              std::max(0, target.x + target.w - (cx + half)), kBand};
        for (const SDL_Rect& part : {left, right}) {
          if (part.w <= 0) continue;
          SDL_SetRenderClipRect(rt.outputRenderer, &part);
          drawHeld(*out, target, 255);
        }
      }
      SDL_SetRenderClipRect(rt.outputRenderer,
                            hadClip ? &previousClip : nullptr);
      return;
    }

    // ── PORTAL ──────────────────────────────────────────────────────────
    //
    // The Portal source's blobs, melting open through the outgoing picture
    // until nothing of it is left. Built on the CPU as one RGBA picture with
    // the holes already in it -- SDL has no shaped clip, and the iris's band
    // trick cannot draw a rim -- then drawn over the incoming cue like any
    // other held frame. A held frame that is not CPU RGBA dissolves instead,
    // rather than drawing nothing.
    // FOUR STYLES, ONE PATH. Portal, Shatter, Clouds and Ghastly all build the
    // outgoing layer on the CPU as RGBA with alpha in it, and all four are
    // drawn the same way: upload once, blend over the incoming cue that is
    // already on the output. Only the builder differs, so only the builder is
    // chosen here -- and an empty result falls through to the dissolve below
    // rather than drawing nothing, which is what a held frame that is neither
    // RGBA nor NV12 gets.
    {
      using Builder = void (*)(const DecodedFrame&, std::vector<std::uint8_t>&,
                               double, double, std::uint64_t);
      Builder build = nullptr;
      const char* cacheKey = nullptr;
      switch (style) {
        case TransitionStyle::Portal:
          build = &MediaEngine::buildPortalTransition;  cacheKey = "portal"; break;
        case TransitionStyle::Shatter:
          build = &MediaEngine::buildShatterTransition; cacheKey = "shatter"; break;
        case TransitionStyle::Clouds:
          build = &MediaEngine::buildCloudsTransition;  cacheKey = "clouds"; break;
        case TransitionStyle::Ghastly:
          build = &MediaEngine::buildGhastlyTransition; cacheKey = "ghastly"; break;
        default: break;
      }
      // On the card when the output can (drawGpuTransitionLayer); not for a
      // preview, which has no GPU effects of its own.
      if (build && rasterW == 0 &&
          drawGpuTransitionLayer(rt, sourceDeckIndex, engine, *out, style, progress, seconds, heldGain,
                                 target, transitionBlend, layerWarp)) {
        return;
      }
      // Otherwise built on the CPU from the outgoing look: a decoded frame on
      // the card is downloaded for them, and a look kept on the card is read
      // back, once (heldGpuLookPixels).
      if (build && out->isGpu()) {
        out = cpuFrameForTransition(rt, engine.outgoingFrame(), sourceDeckIndex, "out");
        if (!out) return;
      }
      if (build && out->pixels.empty() && !heldGpuLookPixels(rt, sourceDeckIndex)) {
        build = nullptr;
      }
      if (build && out->pixels.empty()) {
        build = nullptr;
      }
      if (build) {
        std::vector<std::uint8_t>& pixels = rt.portalTransitionPixels;
        build(*out, pixels, progress, progress * seconds,
              static_cast<std::uint64_t>(out->index));
        if (!pixels.empty()) {
          // The style is in the cache key: two styles on two decks must not
          // share one bridge texture, and a style change mid-show must not
          // reuse the other one's.
          const std::string key =
            std::string(cacheKey) + ":" + std::to_string(sourceDeckIndex);
          SDL_Texture* tex = ensureOverlayBridgeTexture(
            rt, key, out->width, out->height, SDL_PIXELFORMAT_RGBA32);
          if (tex) {
            SDL_UpdateTexture(tex, nullptr, pixels.data(), out->width * 4);
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureAlphaMod(tex, static_cast<Uint8>(std::lround(255 * heldGain)));
            const Cue outgoingGeometry = engine.outgoingGeometryCue();
            const Cue* geometry = &outgoingGeometry;
            renderTextureWithCueGeometry(rt.outputRenderer, tex,
                                         out->width, out->height, geometry,
                                         target, transitionBlend, layerWarp, rasterW,
                                         out->placedWidth(), out->placedHeight());
            return;
          }
        }
      }
    }

    if (style == TransitionStyle::DipWhite) {
      // The same shape as dip-to-black, through white: a flash rather than a
      // blink, and the one an operator reaches for on a camera cut.
      SDL_SetRenderDrawBlendMode(rt.outputRenderer, SDL_BLENDMODE_BLEND);
      if (progress < 0.5) {
        drawHeld(*out, target, 255);
        SDL_SetRenderDrawColor(rt.outputRenderer, 255, 255, 255,
          static_cast<Uint8>(std::clamp(progress * 2.0, 0.0, 1.0) * 255.0));
      } else {
        SDL_SetRenderDrawColor(rt.outputRenderer, 255, 255, 255,
          static_cast<Uint8>(std::clamp(1.0 - (progress - 0.5) * 2.0, 0.0, 1.0) * 255.0));
      }
      SDL_RenderFillRect(rt.outputRenderer, nullptr);
      SDL_SetRenderDrawBlendMode(rt.outputRenderer, SDL_BLENDMODE_NONE);
      return;
    }

    if (style == TransitionStyle::DipBlack) {
      // Two halves: the outgoing picture falls into black, then black lifts off
      // the incoming one. Nothing of the outgoing frame is drawn in the second
      // half -- it has already gone.
      SDL_SetRenderDrawBlendMode(rt.outputRenderer, SDL_BLENDMODE_BLEND);
      if (progress < 0.5) {
        drawHeld(*out, target, 255);
        const Uint8 black = static_cast<Uint8>(
          std::clamp(progress * 2.0, 0.0, 1.0) * 255.0);
        SDL_SetRenderDrawColor(rt.outputRenderer, 0, 0, 0, black);
      } else {
        const Uint8 black = static_cast<Uint8>(
          std::clamp(1.0 - (progress - 0.5) * 2.0, 0.0, 1.0) * 255.0);
        SDL_SetRenderDrawColor(rt.outputRenderer, 0, 0, 0, black);
      }
      SDL_RenderFillRect(rt.outputRenderer, nullptr);
      SDL_SetRenderDrawBlendMode(rt.outputRenderer, SDL_BLENDMODE_NONE);
      return;
    }

    // Crossfade: the outgoing picture thins out over the incoming one.
    const Uint8 alpha = static_cast<Uint8>(
      std::clamp(1.0 - progress, 0.0, 1.0) * 255.0);
    if (alpha == 0) return;
    // ITS BARS FADE WITH IT. On the deck that owns the output, a letterboxed
    // picture's bars are black, and they are part of what is fading out --
    // without this the incoming cue appeared in them at once. A layer's bars
    // are transparent, so only the base gets them.
    if (ownsBars) {
      // Only WHERE THE BARS ARE: the target outside the outgoing picture's
      // placed rectangle. Filling under the picture too darkened the middle
      // of every dissolve.
      const Cue geometry = engine.outgoingGeometryCue();
      const SDL_Rect pic = cuePlacementFor(&geometry, out->placedWidth(), out->placedHeight(), target, rasterW).destination;
      if (std::abs(geometry.outputRotationDegrees) < 0.01f) {
        SDL_SetRenderDrawBlendMode(rt.outputRenderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(rt.outputRenderer, 0, 0, 0,
          static_cast<Uint8>(std::lround(alpha * heldGain)));
        const int picL = std::clamp(pic.x, target.x, target.x + target.w);
        const int picR = std::clamp(pic.x + pic.w, target.x, target.x + target.w);
        const int picT = std::clamp(pic.y, target.y, target.y + target.h);
        const int picB = std::clamp(pic.y + pic.h, target.y, target.y + target.h);
        const SDL_Rect bars[4] = {
          {target.x, target.y, target.w, picT - target.y},                  // above
          {target.x, picB, target.w, target.y + target.h - picB},           // below
          {target.x, picT, picL - target.x, picB - picT},                   // left
          {picR, picT, target.x + target.w - picR, picB - picT},            // right
        };
        for (const SDL_Rect& bar : bars) {
          if (bar.w > 0 && bar.h > 0) SDL_RenderFillRect(rt.outputRenderer, &bar);
        }
        SDL_SetRenderDrawBlendMode(rt.outputRenderer, SDL_BLENDMODE_NONE);
      }
    }
    drawHeld(*out, target, alpha);
  }

  // The frame a transition draws, as CPU pixels. A zero-copy decode hands out
  // GPU surfaces with no pixels, and a transition from one drew NOTHING -- so
  // every transition was silently a cut wherever GPU decode was on. Downloaded
  // once per frame and kept: a held outgoing frame does not change.
  // allowGpu: a zero-copy frame on this output's own device comes back as it
  // is, for renderTransitionFrame to draw from the card (canDrawGpuFrame).
  const DecodedFrame* cpuFrameForTransition(OutputRuntime& runtime, const DecodedFrame* frame,
                                            int deckIndex, const char* role, bool allowGpu = false, bool noDownload=false) {
    if (frame) {
      const bool outgoing = std::string(role) == "out";
      const Cue* look = activeCuePtr(deckIndex);
      Cue held;
      if (outgoing) {
        if (DeckRuntime* rt = runtimeForDeck(deckIndex); rt && rt->mediaEngine) {
          held = rt->mediaEngine->outgoingGeometryCue();
          look = &held;
        }
      }
      auto matchingLook = [&](const auto& frames) -> const DecodedFrame* {
        const auto saved = frames.find(deckIndex);
        if (look && saved != frames.end() && saved->second.first == cuePreviewCacheKey(*look) &&
            saved->second.second.index == frame->index &&
            saved->second.second.placedWidth() == frame->width &&
            saved->second.second.placedHeight() == frame->height)
          return &saved->second.second;
        return nullptr;
      };
      if (outgoing) {
        if (const auto* saved = matchingLook(runtime.heldLookFrames)) return saved;
      }
      if (const auto* saved = matchingLook(runtime.layerLookFrames)) return saved;
    }
    if (!frame || !frame->isGpu()) {
      return frame;
    }
    if (allowGpu && canDrawGpuFrame(runtime, *frame)) {
      return frame;
    }
    if(noDownload) return decoderFrameOnCard(runtime,*frame)?frame:nullptr;
#if DECKBOY_INPROC_DECODE
    const std::string key = std::string(role) + ":" + std::to_string(deckIndex);
    auto& cached = runtime.transitionCpuFrames[key];
    const std::uintptr_t stamp = reinterpret_cast<std::uintptr_t>(frame->gpuTexture) ^
                                 (static_cast<std::uintptr_t>(frame->index) << 1) ^
                                 (static_cast<std::uintptr_t>(frame->gpuSubresource) << 20);
    if (cached.first != stamp) {
      DecodedFrame cpu;
      if (deckboy::libav::downloadGpuFrameNV12(*frame, cpu)) {
        cpu.index = frame->index;
        cached = {stamp, std::move(cpu)};
      } else {
        cached = {stamp, DecodedFrame{}};
      }
    }
    return cached.second.pixels.empty() ? nullptr : &cached.second;
#else
    (void)runtime; (void)deckIndex; (void)role;
    return nullptr;
#endif
  }

  // Whether a GPU frame can be drawn straight from this output's device: a
  // Direct3D 11 NV12 surface on the same device (the zero-copy case).
  static void* pictureOn(const OutputRuntime& runtime, const DecodedFrame& frame) {
#if DECKBOY_INPROC_DECODE
    return deckboy::libav::gpuPictureOn(frame, runtime.rendererD3DDevice);
#else
    (void) runtime; (void) frame;
    return nullptr;
#endif
  }

  bool canDrawGpuFrame(const OutputRuntime& runtime, const DecodedFrame& frame) const {
#if DECKBOY_INPROC_DECODE && defined(_WIN32)
    // HDR10 too: it came back to the processor for every picture of a
    // transition out of it, 25 MB at 4K, while the next clip was starting.
    return frame.isGpu() && frame.gpuKind == DecodedFrame::GpuKind::D3D11Texture &&
           (frame.format != FramePixelFormat::P010 ||
            SDL_COLORSPACETRANSFER(frameColorspace(frame)) == SDL_TRANSFER_CHARACTERISTICS_PQ) &&
           pictureOn(runtime, frame) != nullptr;
#else
    (void) runtime; (void) frame;
    return false;
#endif
  }

  // ── PORTAL, SHATTER, CLOUDS AND GHASTLY ON THE CARD ─────────────────
  //
  // Their per-pixel pass as a compute shader (runGpuTransition); each frame's
  // small inputs come from the code the CPU builders run
  // (MediaEngine::planGpuTransition). The outgoing picture goes to the card
  // once, not every frame: a look kept on the card is copied there, a decoded
  // frame on this device goes through the video processor, and pixels in
  // memory are uploaded only when they change. At 4K the CPU path cost a
  // download (~8.5 ms), a build on every core (~7-10 ms) and a 33 MB upload
  // a frame (check_hotspots.py, 2026-11-12). False when it cannot run here:
  // the caller builds the layer on the CPU as before.
  static constexpr int kGpuMatteSlotBase = 1 << 21;
  static constexpr int kGpuMatteFieldSlotBase = 1 << 22;
  static constexpr int kGpuTransitionSlotBase = 1 << 20;   // clear of the playlists' own slots
  static constexpr int kGpuLightSlotBase = 3 << 20;        // what one of those begins with (outgoingLight)

  // A decoded frame still on this output's device that the video processor
  // can convert: NV12, or 10-bit SDR (an HDR frame's tone mapping is SDL's).
  bool decoderFrameOnCard(const OutputRuntime& runtime, const DecodedFrame& frame) const {
#if DECKBOY_INPROC_DECODE && defined(_WIN32)
    if (!frame.isGpu() || frame.gpuKind != DecodedFrame::GpuKind::D3D11Texture || !frame.gpuTexture ||
        !pictureOn(runtime, frame)) {
      return false;
    }
    if (frame.format == FramePixelFormat::NV12) return true;
    const SDL_TransferCharacteristics transfer = SDL_COLORSPACETRANSFER(frameColorspace(frame));
    return frame.format == FramePixelFormat::P010 && transfer != SDL_TRANSFER_CHARACTERISTICS_PQ &&
           transfer != SDL_TRANSFER_CHARACTERISTICS_HLG;
#else
    (void) runtime; (void) frame;
    return false;
#endif
  }

  // What an HDR picture leaves in through a transition the card draws itself:
  // said once a style, and never silent when it is SDR.
  void noteHdrTransition(OutputRuntime& rt, int deckIndex, TransitionStyle style, bool kept, const std::string& why) {
    const std::string line = std::string(transitionStyleToken(style)) + ": " + (kept ? "half floats" : "SDR, 8 BITS, because " + why);
    std::string& told = rt.hdrEffectsTold[kGpuTransitionSlotBase + deckIndex];
    if (told == line) return;
    told = line;
    std::cerr << "transition on HDR: output " << static_cast<int>(&rt - outputRuntimes_.data()) + 1 << ", " << line << std::endl;
    if (kept) return;
    showLog("HDR TRANSITION", std::string(transitionStyleToken(style)) + ": in SDR, because " + why);
    if (const MediaEngine* engine = mediaEngineForDeck(deckIndex)) sayItIsSdr(engine->outgoingGeometryCue().name);
  }

  bool drawGpuTransitionLayer(OutputRuntime& rt, int deckIndex, MediaEngine& engine, const DecodedFrame& out,
                              TransitionStyle style, double progress, double seconds, float heldGain,
                              const SDL_Rect& target, SDL_BlendMode transitionBlend, const OutputLayer* layerWarp) {
    // DECKBOY_CPU_TRANSITIONS=1: the CPU builders only (DECKBOY_CPU_EFFECTS=1
    // turns these off with the rest of the GPU effects).
    static const bool cpuOnly = [] {
      const char* v = std::getenv("DECKBOY_CPU_TRANSITIONS");
      return v && *v && *v != '0';
    }();
    // Diver, 2026-12-31: every way out of here into 8 bits says so.
    const DecodedFrame* const leaves = engine.outgoingFrame();
    const bool hdrLeaves = rt.hdr && (frameIsHdr(out) || (leaves && frameIsHdr(*leaves)));
    if (cpuOnly || !ensureGpuEffects(rt)) {
      if (hdrLeaves) {
        noteHdrTransition(rt, deckIndex, style, false,
                          cpuOnly ? "transitions are drawn on the processor here"
                          : rt.gpuEffectsTried ? "this card draws none of these transitions"
                                               : "this output's effects are still being made");
      }
      return false;
    }
    // `out` is a look kept for the transition (with its effects in it), or
    // the held frame itself.
    auto isSavedLook = [&](const DecodedFrame* f) {
      for (const auto* frames : {&rt.heldLookFrames, &rt.layerLookFrames}) {
        auto it = frames->find(deckIndex);
        if (it != frames->end() && &it->second.second == f) return true;
      }
      return false;
    };
    // AN HDR PICTURE LEAVES IN HDR through these four as well (Diver's shaders,
    // 2026-12-31). Where this card can't, it is said before the SDR one is drawn.
    if (rt.hdr) {
      const Cue geometry = engine.outgoingGeometryCue();
      int lw = 0, lh = 0;
      if (SDL_Texture* light = outgoingLight(rt, deckIndex, geometry, out, false, lw, lh)) {
        std::string why = "it could not be planned at its size";
        deckboy::gpu::TransitionPlan plan;
        SDL_Texture* const tex =
          MediaEngine::planGpuTransition(style, lw, lh, progress, progress * seconds, static_cast<std::uint64_t>(out.index), plan)
            ? deckboy::gpu::runGpuTransitionHdr(rt.gpuEffects, kGpuTransitionSlotBase + deckIndex, light, plan, &why)
            : nullptr;
        noteHdrTransition(rt, deckIndex, style, tex != nullptr, why);
        if (tex) {
          SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
          SDL_SetTextureAlphaMod(tex, static_cast<Uint8>(std::lround(255 * heldGain)));
          renderTextureWithCueGeometry(rt.outputRenderer, tex, lw, lh, &geometry, target, transitionBlend,
                                       layerWarp, 0, out.placedWidth(), out.placedHeight());
          return true;
        }
      } else if (hdrLeaves) {
        noteHdrTransition(rt, deckIndex, style, false, "the picture that leaves has no half floats here");
      }
    }
    deckboy::gpu::TransitionSource source;
    std::shared_ptr<const std::vector<std::uint8_t>> converted;   // alive until the upload
    const DecodedFrame* picture = &out;
    const DecodedFrame* held = engine.outgoingFrame();
    int w = 0, h = 0;
    std::uint64_t stamp = 0;
    SDL_Texture* const keptLook = heldGpuLookFor(rt, deckIndex, out);
    SDL_Texture* const kept = keptLookAsBytes(rt, deckIndex, keptLook);
    if (!isSavedLook(&out) && held && decoderFrameOnCard(rt, *held)) {
      picture = held;
      source.decoderTexture2D = pictureOn(rt, *held);
      source.decoderSubresource = held->gpuSubresource;
      source.colorspace = static_cast<unsigned>(frameColorspace(*held));
      w = held->width & ~1;
      h = held->height & ~1;
      stamp = reinterpret_cast<std::uintptr_t>(held->gpuTexture) ^ (static_cast<std::uint64_t>(held->index) << 1) ^
              (static_cast<std::uint64_t>(held->gpuSubresource) << 40);
    } else if (kept) {
      float kw = 0.0f, kh = 0.0f;
      if (!SDL_GetTextureSize(kept, &kw, &kh)) return false;
      source.texture = kept;
      w = static_cast<int>(kw);
      h = static_cast<int>(kh);
      stamp = reinterpret_cast<std::uintptr_t>(keptLook) ^ (static_cast<std::uint64_t>(out.index) << 1);
    } else if (!out.isGpu() && !out.pixels.empty()) {
      w = out.width;
      h = out.height;
      if (out.format == FramePixelFormat::RGBA32 &&
          out.pixels.size() >= static_cast<std::size_t>(std::max(0, w)) * std::max(0, h) * 4u) {
        source.rgba = out.pixels.data();
      } else {
        converted = MediaEngine::outgoingRgbaPixels(out);
        if (!converted) return false;
        source.rgba = converted->data();
      }
      stamp = reinterpret_cast<std::uintptr_t>(out.pixels.data()) ^ (static_cast<std::uint64_t>(out.index) << 1);
    } else {
      return false;
    }
    if (w < 2 || h < 2) return false;
    auto& slot = rt.gpuTransitionSlots[deckIndex];
    if (progress < slot.lastProgress) ++slot.generation;   // a new transition
    slot.lastProgress = progress;
    source.stamp = (stamp ^ (slot.generation * 0x9E3779B97F4A7C15ull)) | 1u;
    deckboy::gpu::TransitionPlan plan;
    // The seed is the frame's index, as the CPU path's is.
    if (!MediaEngine::planGpuTransition(style, w, h, progress, progress * seconds,
                                        static_cast<std::uint64_t>(picture->index), plan)) {
      return false;
    }
    SDL_Texture* tex =
      deckboy::gpu::runGpuTransition(rt.gpuEffects, kGpuTransitionSlotBase + deckIndex, source, plan);
    if (!tex) return false;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaMod(tex, static_cast<Uint8>(std::lround(255 * heldGain)));
    const Cue outgoingGeometry = engine.outgoingGeometryCue();
    renderTextureWithCueGeometry(rt.outputRenderer, tex, w, h, &outgoingGeometry, target, transitionBlend,
                                 layerWarp, 0, picture->placedWidth(), picture->placedHeight());
    return true;
  }

  // Direct GPU projection: never draw to an SDL target and hope Flush
  // submits it, and never download a held look to manufacture a matte.
  bool drawGpuMatteLayer(OutputRuntime& rt,int deck,MediaEngine& engine,const DecodedFrame& out,
      double seconds,float gain,const SDL_Rect& target,SDL_BlendMode blend,const OutputLayer* warp,bool bars,int rasterW) {
    namespace mw=deckboy::matte_wipe;namespace gpu=deckboy::gpu;
    if(rasterW) return false;
    auto& state=rt.matteSlots[deck];
    const auto generation=engine.matteTakeGeneration();
    if(state.generation!=generation) {
      gpu::releaseGpuMatteSlot(rt.gpuEffects,kGpuMatteSlotBase+deck);
      gpu::releaseGpuMatteSlot(rt.gpuEffects,kGpuMatteFieldSlotBase+deck);
      state={};state.generation=generation;
    }
    auto fail=[&](const char* why){
      if(!state.fallback) SDL_Log("matte-fallback deck=%d: %s",deck,why);
      state.fallback=true;state.pixels=0;state.field.reset();
      gpu::releaseGpuMatteSlot(rt.gpuEffects,kGpuMatteSlotBase+deck);
      gpu::releaseGpuMatteSlot(rt.gpuEffects,kGpuMatteFieldSlotBase+deck);
      return false;
    };
    if(state.fallback)return false;
    static const bool cpuOnly=[](){const char* p=std::getenv("DECKBOY_CPU_TRANSITIONS");return p&&*p&&*p!='0';}();
    const auto geometry=engine.outgoingGeometryCue();
    if(!generation || cpuOnly || (warp&&warp->warpEnabled) || geometry.meshEnabled ||
       geometry.layerStyle.any() || !ensureGpuEffects(rt)) return fail("unsupported GPU or layer geometry");
    constexpr std::size_t cap=4096u*2160u;
    auto sizeOk=[&](int w,int h){return w>0&&h>0&&w<=4096&&h<=4096&&std::size_t(w)*h<=cap;};
    if(!sizeOk(target.w,target.h))return fail("output raster exceeds matte budget");
    std::size_t used=std::size_t(target.w)*target.h;
    for(const auto& [d,s]:rt.matteSlots) if(d!=deck) used+=s.pixels;
    if(used>2*cap)return fail("active matte raster budget exceeded");
    state.pixels=std::size_t(target.w)*target.h;
    auto draw=[&](SDL_Texture* tex){
      if(!tex)return false;
      SDL_SetTextureBlendMode(tex,blend);SDL_SetTextureAlphaMod(tex,static_cast<Uint8>(std::lround(255*std::clamp(gain,0.f,1.f))));
      SDL_FRect rect{float(target.x),float(target.y),float(target.w),float(target.h)};
      const bool ok=SDL_RenderTexture(rt.outputRenderer,tex,nullptr,&rect);
      SDL_SetTextureAlphaMod(tex,255);
      if(ok&&!state.announced){state.announced=true;SDL_Log("matte-gpu deck=%d",deck);}
      return ok;
    };
    const int id=kGpuMatteSlotBase+deck;
    if(!gpu::gpuMatteCanSubmit(rt.gpuEffects)) {
      if(draw(gpu::lastGpuMatte(rt.gpuEffects,id,generation,target.w,target.h)))return true;
      return fail("GPU matte queue busy");
    }
    gpu::TransitionSource source;std::shared_ptr<const std::vector<std::uint8_t>> converted;
    int sw=out.width,sh=out.height;std::uint64_t stamp=0;
    // Kept SDL render-target looks need compositor ordering that SDL GPU
    // cannot expose without a present/readback. Preserve them via dissolve.
    // An HDR output takes any of them in linear light, SDR pictures too: its
    // compositor is linear (outgoingLight sees to the order on each renderer).
    if(rt.hdr) {
      source.texture=outgoingLight(rt,deck,geometry,out,true,sw,sh);
      if(!source.texture)return fail("the outgoing picture has no linear light here");
      stamp=reinterpret_cast<std::uintptr_t>(source.texture);
    } else if(heldGpuLookFor(rt,deck,out)) {
      return fail("held compositor look");
    } else if(decoderFrameOnCard(rt,out)) {
      sw&=~1;sh&=~1;source.decoderTexture2D=pictureOn(rt,out);source.decoderSubresource=out.gpuSubresource;
      source.colorspace=static_cast<unsigned>(frameColorspace(out));stamp=reinterpret_cast<std::uintptr_t>(out.gpuTexture)^(std::uint64_t(out.gpuSubresource)<<40);
    } else if(!out.isGpu() && sizeOk(sw,sh) && !out.pixels.empty()) {
      if(out.format==FramePixelFormat::RGBA32 && out.pixels.size()>=std::size_t(sw)*sh*4)source.rgba=out.pixels.data();
      else {converted=MediaEngine::outgoingRgbaPixels(out);if(!converted||converted->size()<std::size_t(sw)*sh*4)return fail("unavailable outgoing pixels");source.rgba=converted->data();}
      stamp=reinterpret_cast<std::uintptr_t>(out.pixels.data());
    } else return fail("incompatible outgoing source");
    if(!sizeOk(sw,sh)||out.placedWidth()<1||out.placedHeight()<1)return fail("source raster exceeds matte budget");
    source.stamp=(stamp^(std::uint64_t(out.index)<<1)^(generation*0x9e3779b97f4a7c15ull))|1;
    source.matteGeneration=generation;
    const auto& cfg=engine.matteTakeSettings();const auto asset=engine.matteTakeAsset();
    int mwid=target.w,mhei=target.h;int flags=cfg.invert?1:0;
    flags|=static_cast<int>(cfg.layout)<<1;
    const double elapsed=engine.matteElapsed(motionDriverFrameCounter_);
    const auto tick=static_cast<std::uint32_t>(elapsed*60);
    const double progress=std::clamp(elapsed/seconds,0.0,1.0);
    if(cfg.path.empty()) flags|=8;
    else if(!asset||!asset->ok())return fail("matte asset unavailable");
    else if(asset->shader) {
      const double scale=std::min(1.0,1024.0/std::max(target.w,target.h));
      // runGpuSource requires a valid source raster even for procedural ISF.
      mwid=std::max(2,int(std::lround(scale*target.w)));mhei=std::max(2,int(std::lround(scale*target.h)));
      if(!state.field) {
        state.field=std::make_shared<gpu::SourcePlan>();state.field->kind=gpu::SourcePlan::Isf;
        state.field->shader=asset->shader;deckboy::isf::defaultsFor(*state.field->shader,state.field->isfValues);
      }
      auto& field=*state.field;field.width=field.srcW=mwid;field.height=field.srcH=mhei;field.moment=tick;
      field.isfTime=tick/60.0;field.isfDelta=engine.matteDelta();field.isfFrame=tick;field.isfGeneration=generation;field.isfDate=engine.matteDate();
      source.matteTexture=gpu::runGpuSource(rt.gpuEffects,kGpuMatteFieldSlotBase+deck,field);
      if(!source.matteTexture)return fail("matte field dispatch failed");
    } else {
      mwid=asset->width;mhei=asset->height;source.matteRgba=asset->rgba.data();
      source.matteStamp=reinterpret_cast<std::uintptr_t>(asset.get())|1;
    }
    const auto key=mw::makePlan(target.w,target.h,mwid,mhei,progress,cfg.feather,cfg.invert,cfg.layout);
    if(!key)return fail("matte plan invalid");
    const auto place=cuePlacementFor(&geometry,out.placedWidth(),out.placedHeight(),SDL_Rect{0,0,target.w,target.h});
    if(bars&&std::abs(place.rotationDegrees)<0.01f)flags|=16;
    if(geometry.flipHorizontal)flags|=32;if(geometry.flipVertical)flags|=64;if(geometry.hardPixels)flags|=128;
    gpu::TransitionPlan plan;plan.style=gpu::TransitionPlan::Matte;plan.width=target.w;plan.height=target.h;
    plan.i[0]=key->cutoff;plan.i[1]=key->halfFeather;plan.i[2]=static_cast<int>(key->phase);plan.i[3]=flags;
    plan.matteWidth=mwid;plan.matteHeight=mhei;plan.matteSourceWidth=sw;plan.matteSourceHeight=sh;plan.matteTick=tick;
    const float x=float(sw)/out.placedWidth(),y=float(sh)/out.placedHeight();
    const double a=place.rotationDegrees*3.14159265358979323846/180.0;
    const float affine[]={place.source.x*x,place.source.y*y,place.source.w*x,place.source.h*y,
      float(place.destination.x),float(place.destination.y),float(place.destination.w),float(place.destination.h),float(std::cos(a)),float(std::sin(a))};
    std::copy(std::begin(affine),std::end(affine),plan.matteGeometry);
    if(rt.hdr) {
      std::string why;
      SDL_Texture* const layer=gpu::runGpuMatteTransitionHdr(rt.gpuEffects,id,source,plan,&why);
      noteHdrTransition(rt,deck,TransitionStyle::Matte,layer!=nullptr,why);
      if(draw(layer))return true;
      return fail("HDR matte dispatch failed");
    }
    if(draw(gpu::runGpuTransition(rt.gpuEffects,id,source,plan)))return true;
    return fail("matte dispatch failed");
  }

  void sweepMatteSlots(OutputRuntime& rt,int output) {
    for(auto it=rt.matteSlots.begin();it!=rt.matteSlots.end();) {
      const auto* deck=runtimeForDeck(it->first);
      if(deck&&deck->mediaEngine&&deck->mediaEngine->matteTakeGeneration()==it->second.generation) {
        const auto v=outputTransitionView(output,it->first,*deck->mediaEngine);
        if(v.active&&v.style==TransitionStyle::Matte){++it;continue;}
      }
      deckboy::gpu::releaseGpuMatteSlot(rt.gpuEffects,kGpuMatteSlotBase+it->first);
      deckboy::gpu::releaseGpuMatteSlot(rt.gpuEffects,kGpuMatteFieldSlotBase+it->first);
      it=rt.matteSlots.erase(it);
    }
  }

  // Frees a deck's transition slot once its transition is over (the buffers
  // are the outgoing picture's size: ~100 MB at 4K).
  void sweepGpuTransitionSlots(OutputRuntime& rt) {
    for (auto it = rt.gpuTransitionSlots.begin(); it != rt.gpuTransitionSlots.end();) {
      const DeckRuntime* deck = runtimeForDeck(it->first);
      if (deck && deck->mediaEngine && deck->mediaEngine->outgoingProgress01() < 1.0) {
        ++it;
        continue;
      }
      deckboy::gpu::releaseGpuEffectsSlot(rt.gpuEffects, kGpuTransitionSlotBase + it->first);
      deckboy::gpu::releaseGpuEffectsSlot(rt.gpuEffects, kGpuLightSlotBase + it->first);
      dropCardTexturesOf(rt, kGpuTransitionSlotBase + it->first);
      it = rt.gpuTransitionSlots.erase(it);
    }
  }

  void releaseTransitionGpuWraps(OutputRuntime& runtime) {
    for (auto& [deck, wrap] : runtime.transitionGpuWraps) {
      (void) deck;
      if (wrap.texture) SDL_DestroyTexture(wrap.texture);
#if DECKBOY_INPROC_DECODE
      if (wrap.texture2D) deckboy::libav::releaseD3D11Texture(wrap.texture2D);
#endif
    }
    runtime.transitionGpuWraps.clear();
  }

  // ── WHAT ONE OUTPUT'S TRANSITION LOOKS LIKE NOW ─────────────────────────
  //
  // Every output is its own programme (James 2026-12-09, "Own"): the style
  // and time are the output's own, or the take's (the playlist's, or the
  // cue's own) when it is PLAYLIST'S, as every output saved before this is,
  // and on the desk's own monitor (outputIndex < 0). Progress is that output's own: the time
  // since the take over its own length, so a 2 s dissolve and a cut can run
  // side by side from one take. The engine keeps the outgoing picture for
  // the slowest of them (syncOutputTransitionFloors).
  OutputTransitionView outputTransitionView(int outputIndex, int deckIndex, const MediaEngine& engine) const {
    OutputTransitionView v;
    const OutputTarget* out = outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size())
      ? &project_.outputs[static_cast<std::size_t>(outputIndex)] : nullptr;
    const DeckRuntime* rt = runtimeForDeck(deckIndex);
    TransitionStyle ownStyle = TransitionStyle::Cut;
    double ownSeconds = 0.0;
    if (!out || !outputOwnTransition(*out, deckIndex, ownStyle, ownSeconds)) {
      v.style = engine.outgoingStyle();
      v.seconds = engine.outgoingSeconds();
      v.progress = engine.outgoingProgress01();
    } else if (rt && rt->lastTakeCut) {
      return v;
    } else {
      v.style = ownStyle;
      v.seconds = ownSeconds;
      v.progress = (!engine.outgoingFrame() || v.seconds <= 0.0001)
        ? 1.0 : std::clamp(engine.outgoingElapsed() / v.seconds, 0.0, 1.0);
    }
    v.active = engine.outgoingFrame() && v.seconds > 0.0001 && v.style != TransitionStyle::Cut &&
               v.progress < 1.0;
    return v;
  }

  // Blit one held frame at a given alpha, through its own bridge texture so it
  // cannot disturb the live layer's.
  static bool isPushStyle(TransitionStyle s) {
    return s == TransitionStyle::PushLeft || s == TransitionStyle::PushRight ||
           s == TransitionStyle::PushUp   || s == TransitionStyle::PushDown;
  }
  static bool isWipeStyle(TransitionStyle s) {
    return s == TransitionStyle::WipeLeft || s == TransitionStyle::WipeRight ||
           s == TransitionStyle::WipeUp   || s == TransitionStyle::WipeDown;
  }

  static SDL_Point pushTransitionOffset(TransitionStyle style, double progress,
                                        const SDL_Rect& target) {
    const double eased = progress * progress * (3.0 - 2.0 * progress);
    switch (style) {
      case TransitionStyle::PushLeft:  return {-static_cast<int>(eased * target.w), 0};
      case TransitionStyle::PushRight: return { static_cast<int>(eased * target.w), 0};
      case TransitionStyle::PushUp:    return {0, -static_cast<int>(eased * target.h)};
      default:                        return {0,  static_cast<int>(eased * target.h)};
    }
  }

  // Where the INCOMING picture sits while a transition runs: at rest, except
  // during a push. Pushes draw the incoming layer once, through its ordinary
  // processed path, translated into place. Drawing it at rest as well exposed
  // a second copy and made a differently shaped cue appear to resize.
  static SDL_Rect transitionIncomingRect(const OutputTransitionView& view, const SDL_Rect& target) {
    SDL_Rect incoming = target;
    if (view.active && isPushStyle(view.style)) {
      const TransitionStyle style = view.style;
      const SDL_Point shift = pushTransitionOffset(style, view.progress, target);
      incoming.x += shift.x;
      incoming.y += shift.y;
      switch (style) {
        case TransitionStyle::PushLeft:  incoming.x += target.w; break;
        case TransitionStyle::PushRight: incoming.x -= target.w; break;
        case TransitionStyle::PushUp:    incoming.y += target.h; break;
        default:                        incoming.y -= target.h; break;
      }
    }
    return incoming;
  }

  // ── THE TRANSITION ON THE CONTROL PREVIEW, WITH NO OUTPUT ARMED ──────────
  //
  // With an output up, the monitor is the output's own composite and shows
  // the transition already. Without one it is the deck's decoded frame, which
  // is the INCOMING cue from the moment of the take: every transition looked
  // like a cut. The practice shows of the lessons run with the output off, so
  // the Transitions lesson taught transitions on a monitor that could not show
  // one (James, 2026-11-08). This draws the same transition the output would,
  // through the same code, with a runtime bound to the control renderer.
  bool previewTransitionPending(int deckIndex) {
    DeckRuntime* deck = runtimeForDeck(deckIndex);
    return deck && deck->mediaEngine && deck->mediaEngine->outgoingFrame() &&
           deck->mediaEngine->outgoingSeconds() > 0.0001;
  }
  SDL_Rect previewIncomingRect(int deckIndex, const SDL_Rect& target) {
    DeckRuntime* deck = runtimeForDeck(deckIndex);
    if (!deck || !deck->mediaEngine) return target;
    return transitionIncomingRect(outputTransitionView(-1, deckIndex, *deck->mediaEngine), target);
  }
  // Called with the monitor already clipped to `target`.
  void renderPreviewTransition(int deckIndex, const SDL_Rect& target, int rasterW) {
    if (!controlRenderer_ || !previewTransitionPending(deckIndex)) return;
    if (!previewTransitionRuntime_) {
      previewTransitionRuntime_ = std::make_unique<OutputRuntime>();
      previewTransitionRuntime_->outputRenderer = controlRenderer_;
    }
    renderDeckTransition(*previewTransitionRuntime_, deckIndex, target, 1.0f,
                         SDL_BLENDMODE_BLEND, nullptr, true,
                         outputTransitionView(-1, deckIndex, *runtimeForDeck(deckIndex)->mediaEngine), rasterW);
  }
  // Its textures belong to the control renderer: freed before that renderer
  // is destroyed or replaced.
  void releasePreviewTransitionRuntime() {
    if (!previewTransitionRuntime_) return;
    for (auto& [key, texture] : previewTransitionRuntime_->overlayBridgeTextures) {
      (void) key;
      if (texture) SDL_DestroyTexture(texture);
    }
    previewTransitionRuntime_.reset();
  }

  void renderDeckWithTransitionIntoOutput(int outputIndex, int deckIndex,
                                          const SDL_Rect& target,
                                          int compositionIndex = -1) {
    OutputRuntime* output = runtimeForOutput(outputIndex);
    DeckRuntime* deck = runtimeForDeck(deckIndex);
    if (!output || !output->outputRenderer || !deck || !deck->mediaEngine) return;
    const SDL_Rect incoming = transitionIncomingRect(outputTransitionView(outputIndex, deckIndex, *deck->mediaEngine), target);
    SDL_Rect previousClip {};
    const bool hadClip = SDL_RenderClipEnabled(output->outputRenderer);
    if (hadClip) SDL_GetRenderClipRect(output->outputRenderer, &previousClip);
    SDL_Rect clip = target;
    if (hadClip && !SDL_GetRectIntersection(&previousClip, &target, &clip)) return;
    SDL_SetRenderClipRect(output->outputRenderer, &clip);
    const Uint64 deckT0 = uiProfileEnabled_ ? SDL_GetTicksNS() : 0;
    renderDeckLayerIntoOutput(outputIndex, deckIndex, incoming, compositionIndex);
    const Uint64 transitionT0 = uiProfileEnabled_ ? SDL_GetTicksNS() : 0;
    renderDeckTransitionIntoOutput(outputIndex, deckIndex, target, compositionIndex);
    // The outgoing picture's share, while a transition runs (DECKBOY_UI_PROFILE).
    if (uiProfileEnabled_) {
      const double layerMs = static_cast<double>(transitionT0 - deckT0) / 1e6;
      if (layerMs > 3.0) {
        std::ostringstream line;
        line << std::fixed << std::setprecision(2) << "deck " << (deckIndex + 1) << " layer draw=" << layerMs << "ms";
        uiProfileLog(line.str());
      }
    }
    if (uiProfileEnabled_ && deck->mediaEngine->outgoingSeconds() > 0.0001) {
      const double ms = static_cast<double>(SDL_GetTicksNS() - transitionT0) / 1e6;
      if (ms > 3.0) {
        std::ostringstream line;
        line << std::fixed << std::setprecision(2) << "transition " << (deckIndex + 1) << " outgoing="
             << ms << "ms style=" << static_cast<int>(deck->mediaEngine->outgoingStyle());
        uiProfileLog(line.str());
      }
    }
    SDL_SetRenderClipRect(output->outputRenderer, hadClip ? &previousClip : nullptr);
  }

  // The outgoing frame on this device, in a texture of its own (transitionGpuWraps),
  // copied there once a frame. Null where it can't be.
  SDL_Texture* wrapForTransition([[maybe_unused]] OutputRuntime& outputRuntime, [[maybe_unused]] int deckIndex,
                                 [[maybe_unused]] const DecodedFrame& frame) {
#if DECKBOY_INPROC_DECODE
    if (!canDrawGpuFrame(outputRuntime, frame)) return nullptr;
    auto& wrap = outputRuntime.transitionGpuWraps[deckIndex];
    const int ww = frame.width & ~1;
    const int wh = frame.height & ~1;
    if (!wrap.texture || wrap.width != ww || wrap.height != wh || wrap.texture->format != sdlPixelFormat(frame.format) ||
        deckboyTextureColorspace(wrap.texture) != frameColorspace(frame)) {
      if (wrap.texture) SDL_DestroyTexture(wrap.texture);
      if (wrap.texture2D) deckboy::libav::releaseD3D11Texture(wrap.texture2D);
      wrap = {};
      wrap.texture = deckboy::libav::createWrappedVideoTexture(outputRuntime.outputRenderer, ww, wh,
                                                               frame.format, &wrap.texture2D,
                                                               frameColorspace(frame));
      wrap.width = ww;
      wrap.height = wh;
    }
    if (!wrap.texture) return nullptr;
    const std::uintptr_t stamp = reinterpret_cast<std::uintptr_t>(frame.gpuTexture) ^
                                 (static_cast<std::uintptr_t>(frame.index) << 1) ^
                                 (static_cast<std::uintptr_t>(frame.gpuSubresource) << 20);
    if (wrap.stamp != stamp) {
      SDL_FlushRenderer(outputRuntime.outputRenderer);   // SDL's queued reads of the wrap first
      if (deckboy::libav::copyGpuFrameToTexture(frame, wrap.texture2D, outputRuntime.rendererD3DDevice)) wrap.stamp = stamp;
    }
    return wrap.texture;
#else
    return nullptr;
#endif
  }

  static bool frameIsHdr(const DecodedFrame& frame) {
    const SDL_TransferCharacteristics t = SDL_COLORSPACETRANSFER(frameColorspace(frame));
    return frame.hdrLinear || t == SDL_TRANSFER_CHARACTERISTICS_PQ || t == SDL_TRANSFER_CHARACTERISTICS_HLG;
  }

  // THE OUTGOING PICTURE IN LINEAR LIGHT AND HALF FLOATS, for the transitions an
  // HDR output's card draws itself (portal, shatter, clouds, ghastly and the
  // mattes): a look kept from its effects, a frame still on the card, or one in
  // memory. Null when it is an SDR picture, unless `any`: then that too.
  SDL_Texture* outgoingLight(OutputRuntime& rt, int deckIndex, const Cue& geometry, const DecodedFrame& out, bool any,
                             int& w, int& h) {
    const int slot = kGpuTransitionSlotBase + deckIndex;
    SDL_Texture* from = nullptr;
    // On SDL's GPU renderer nothing SDL has only just drawn can be read: the
    // picture goes to the card from memory, or from a result of the effects'.
    const bool lightHere = deckboy::gpu::gpuEffectsTakeLight(rt.gpuEffects);
    const int lightSlot = kGpuLightSlotBase + deckIndex;
    const auto stampOf = [&](const void* pixels) {
      return (reinterpret_cast<std::uintptr_t>(pixels) ^ (static_cast<std::uint64_t>(out.index) * 0x9E3779B97F4A7C15ull)) | 1;
    };
    if (SDL_Texture* kept = heldGpuLookFor(rt, deckIndex, out)) {
      float kw = 0.0f, kh = 0.0f;
      if (!SDL_GetTextureSize(kept, &kw, &kh)) return nullptr;
      w = static_cast<int>(kw);
      h = static_cast<int>(kh);
      if (SDL_GetNumberProperty(SDL_GetTextureProperties(kept), SDL_PROP_TEXTURE_FORMAT_NUMBER, 0) ==
          SDL_PIXELFORMAT_RGBA64_FLOAT) {
        return kept;
      }
      if (any && lightHere) {
        rt.gpuTransitionSlots[deckIndex];
        return deckboy::gpu::putGpuLightOfBytes(rt.gpuEffects, lightSlot, kept, nullptr, w, h);
      }
      if (any) from = kept;
    } else if (!any && !frameIsHdr(out)) {
      return nullptr;
    } else if (out.isGpu()) {
      w = out.width & ~1;
      h = out.height & ~1;
      from = wrapForTransition(rt, deckIndex, out);
    } else if (out.width > 1 && out.height > 1 && out.hdrLinear) {
      w = out.width;
      h = out.height;
      if (lightHere) {
        rt.gpuTransitionSlots[deckIndex];   // swept with the transition
        return out.hdrLinear->size() < static_cast<std::size_t>(w) * h * 4
                 ? nullptr
                 : deckboy::gpu::putGpuLight(rt.gpuEffects, lightSlot, out.hdrLinear->data(), w, h, stampOf(out.hdrLinear->data()));
      }
      from = hdrLinearTexture(rt, slot, geometry, out);
    } else if (out.width > 1 && out.height > 1 && !out.pixels.empty()) {
      w = out.width;
      h = out.height;
      if (lightHere) {
        rt.gpuTransitionSlots[deckIndex];
        const std::size_t bytes = static_cast<std::size_t>(w) * h * 4;
        const auto converted = out.format == FramePixelFormat::RGBA32 ? nullptr : MediaEngine::outgoingRgbaPixels(out);
        const std::uint8_t* const rgba = converted ? (converted->size() >= bytes ? converted->data() : nullptr)
                                         : out.format == FramePixelFormat::RGBA32 && out.pixels.size() >= bytes ? out.pixels.data()
                                                                                                               : nullptr;
        return rgba ? deckboy::gpu::putGpuLightOfBytes(rt.gpuEffects, lightSlot, nullptr, rgba, w, h, stampOf(out.pixels.data())) : nullptr;
      }
      from = uploadForTransition(rt, out, "transition:" + std::to_string(deckIndex));
    }
    rt.gpuTransitionSlots[deckIndex];   // swept with the transition
    return from && w > 1 && h > 1 ? pictureForEffects(rt, slot, from, w, h, true) : nullptr;
  }

  // A frame in memory, in a texture under `bridgeKey`, uploaded when it is a new
  // one. Null when it has too few bytes.
  SDL_Texture* uploadForTransition(OutputRuntime& outputRuntime, const DecodedFrame& frame, const std::string& bridgeKey) {
    SDL_Texture* tex = ensureOverlayBridgeTexture(outputRuntime, bridgeKey, frame.width, frame.height,
                                                  sdlPixelFormat(frame.format), frameColorspace(frame));
    if (!tex) return nullptr;
    // Keyed on the frame's own address and index: a held frame does not move
    // while it is being drawn, and the index changes when it is replaced.
    auto& stamp = outputRuntime.transitionUploadStamps[bridgeKey];
    const std::uintptr_t nowStamp =
      reinterpret_cast<std::uintptr_t>(frame.pixels.data()) ^
      (static_cast<std::uintptr_t>(frame.index) << 1);
    if (stamp == nowStamp) return tex;
    stamp = nowStamp;
    // THE HELD FRAME IS WHATEVER THE DECODER MADE, and a video cue that needs
    // no CPU work decodes to NV12. This used to upload every held frame as
    // RGBA -- four bytes a pixel over a buffer of one and a half -- so every
    // transition OUT of such a video drew the old picture as scrambled tiles
    // (and read past the end of the buffer doing it). Two planes, as the
    // overlay path already uploads them.
    if (frame.format == FramePixelFormat::NV12 || frame.format == FramePixelFormat::P010) {
      const int bytesPerSample = frame.format == FramePixelFormat::P010 ? 2 : 1;
      const std::size_t lumaBytes = static_cast<std::size_t>(frame.width) *
                                    static_cast<std::size_t>(frame.height) * bytesPerSample;
      if (frame.pixels.size() < lumaBytes + lumaBytes / 2) {
        stamp = 0;   // nothing went in, so nothing may be drawn from it later
        return nullptr;
      }
      const std::uint8_t* y = frame.pixels.data();
      updateVideoTextureNV(tex, y, frame.width * bytesPerSample,
                           y + lumaBytes, frame.width * bytesPerSample,
                           frame.width, frame.height, bytesPerSample);
    } else {
      updateVideoTextureRGBA(tex, frame.pixels.data(), frame.width * 4, frame.width, frame.height);
    }
    return tex;
  }

  // UPLOAD ONCE PER FRAME, not once per draw.
  //
  // Iris draws the outgoing picture sixty times behind different clips, and
  // each call was re-uploading the whole thing: a 4K frame pushed across the
  // bus sixty times a frame measured 1.3fps. The pixels have not changed
  // between those draws -- only the clip has -- so the upload is skipped when
  // the frame is the one already sitting in the texture.
  void renderTransitionFrame(OutputRuntime& outputRuntime, const DecodedFrame& frame,
                             int deckIndex, const SDL_Rect& target, Uint8 alpha,
                              const char* key = "transition", const OutputLayer* layerWarp = nullptr,
                              SDL_BlendMode blendMode = SDL_BLENDMODE_BLEND, int rasterW = 0) {
#if DECKBOY_INPROC_DECODE
    // A decoded frame still on this device: GPU-copied into a wrap of its own
    // (once per frame) and drawn from there, as the zero-copy layer path does.
    if (canDrawGpuFrame(outputRuntime, frame)) {
      auto& wrap = outputRuntime.transitionGpuWraps[deckIndex];
      if (!wrapForTransition(outputRuntime, deckIndex, frame)) return;
      Cue wrapGeometry;
      const Cue* wrapCue = nullptr;
      if (DeckRuntime* drt = runtimeForDeck(deckIndex); drt && drt->mediaEngine) {
        wrapGeometry = drt->mediaEngine->outgoingGeometryCue();
        wrapCue = &wrapGeometry;
      }
      SDL_SetTextureBlendMode(wrap.texture, blendMode);
      SDL_SetTextureAlphaMod(wrap.texture, alpha);
      renderTextureWithCueGeometry(outputRuntime.outputRenderer, wrap.texture, frame.width, frame.height,
                                   wrapCue, target, blendMode, layerWarp, rasterW);
      SDL_SetTextureAlphaMod(wrap.texture, 255);
      return;
    }
#endif
    // An HDR clip from memory leaves with the light it was shown in. Until
    // 2026-12-31 it left as its SDR pixels: its highlights fell at the take.
    if (outputRuntime.hdr && frame.hdrLinear) {
      Cue geometry;
      if (DeckRuntime* drt = runtimeForDeck(deckIndex); drt && drt->mediaEngine) geometry = drt->mediaEngine->outgoingGeometryCue();
      outputRuntime.gpuTransitionSlots[deckIndex];   // swept with the transition (sweepGpuTransitionSlots)
      if (SDL_Texture* light = hdrLinearTexture(outputRuntime, kGpuTransitionSlotBase + deckIndex, geometry, frame)) {
        SDL_SetTextureBlendMode(light, blendMode);
        SDL_SetTextureAlphaMod(light, alpha);
        renderTextureWithCueGeometry(outputRuntime.outputRenderer, light, frame.width, frame.height, &geometry, target,
                                     blendMode, layerWarp, rasterW, frame.placedWidth(), frame.placedHeight());
        SDL_SetTextureAlphaMod(light, 255);
        return;
      }
      if (const MediaEngine* engine = mediaEngineForDeck(deckIndex)) {
        noteHdrTransition(outputRuntime, deckIndex, engine->outgoingStyle(), false, "there is no half-float picture on this card");
      }
    }
    // A look kept on the card (its descriptor has no pixels): drawn as it is.
    if (SDL_Texture* kept = heldGpuLookFor(outputRuntime, deckIndex, frame)) {
      Cue keptGeometry;
      const Cue* keptCue = nullptr;
      if (DeckRuntime* drt = runtimeForDeck(deckIndex); drt && drt->mediaEngine) {
        keptGeometry = drt->mediaEngine->outgoingGeometryCue();
        keptCue = &keptGeometry;
      }
      float keptW = 0.0f, keptH = 0.0f;
      SDL_GetTextureSize(kept, &keptW, &keptH);
      SDL_SetTextureBlendMode(kept, blendMode);
      SDL_SetTextureAlphaMod(kept, alpha);
      renderTextureWithCueGeometry(outputRuntime.outputRenderer, kept, static_cast<int>(keptW),
                                   static_cast<int>(keptH), keptCue, target, blendMode, layerWarp, rasterW,
                                   frame.placedWidth(), frame.placedHeight());
      SDL_SetTextureAlphaMod(kept, 255);
      return;
    }
    SDL_Texture* tex = uploadForTransition(outputRuntime, frame, std::string(key) + ":" + std::to_string(deckIndex));
    if (!tex) return;
    // WITH THE CUE'S GEOMETRY. The outgoing picture takes the geometry its own
    // cue had (the engine kept it at beginTransition). Drawn stretched to the
    // raster, a letterboxed cue snapped to full frame as the transition began.
    Cue outgoingGeometry;
    const Cue* geometry = nullptr;
    if (DeckRuntime* rt = runtimeForDeck(deckIndex); rt && rt->mediaEngine) {
      outgoingGeometry = rt->mediaEngine->outgoingGeometryCue();
      geometry = &outgoingGeometry;
    }
    SDL_SetTextureAlphaMod(tex, alpha);
    renderTextureWithCueGeometry(outputRuntime.outputRenderer, tex, frame.width, frame.height,
                                 geometry, target, blendMode, layerWarp, rasterW,
                                 frame.placedWidth(), frame.placedHeight());
    SDL_SetTextureAlphaMod(tex, 255);
  }

  void renderOverlayFrameIntoOutput(OutputRuntime& outputRuntime,
                                    const std::string& overlayKey,
                                    const DecodedFrame& sourceFrame,
                                    const Cue& renderCue,
                                    const SDL_Rect& target) {
    if (!outputRuntime.outputRenderer || sourceFrame.width <= 0 || sourceFrame.height <= 0 ||
        sourceFrame.pixels.empty()) {
      return;
    }
    const Uint32 sourceFormat = sdlPixelFormat(sourceFrame.format);
    SDL_Texture* bridgeTexture = ensureOverlayBridgeTexture(
      outputRuntime, overlayKey, sourceFrame.width, sourceFrame.height, sourceFormat,
      frameColorspace(sourceFrame));
    if (!bridgeTexture) {
      return;
    }
    std::string cueKey = cuePreviewCacheKey(renderCue);
    auto frameIt = outputRuntime.overlayBridgeFrameIndices.find(overlayKey);
    auto cueIt = outputRuntime.overlayBridgeCueKeys.find(overlayKey);
    bool needsUpload =
      frameIt == outputRuntime.overlayBridgeFrameIndices.end() ||
      cueIt == outputRuntime.overlayBridgeCueKeys.end() ||
      frameIt->second != sourceFrame.index ||
      cueIt->second != cueKey;
    if (needsUpload) {
      if (sourceFrame.format == FramePixelFormat::NV12 || sourceFrame.format == FramePixelFormat::P010) {
        const int bytesPerSample = sourceFrame.format == FramePixelFormat::P010 ? 2 : 1;
        const std::uint8_t* y = sourceFrame.pixels.data();
        const std::uint8_t* uv = y + static_cast<std::size_t>(sourceFrame.width) *
                                     static_cast<std::size_t>(sourceFrame.height) * bytesPerSample;
        updateVideoTextureNV(bridgeTexture, y, sourceFrame.width * bytesPerSample,
                             uv, sourceFrame.width * bytesPerSample,
                             sourceFrame.width, sourceFrame.height, bytesPerSample);
      } else {
        const std::uint8_t* uploadPixels = sourceFrame.pixels.data();
        if (cueHasPixelEffects(renderCue)) {
          outputRuntime.layerBridgeScratchPixels = sourceFrame.pixels;
          applyCueVisualEffectsToPixels(outputRuntime.layerBridgeScratchPixels, renderCue);
          uploadPixels = outputRuntime.layerBridgeScratchPixels.data();
        }
        SDL_UpdateTexture(bridgeTexture, nullptr, uploadPixels, sourceFrame.width * 4);
      }
      outputRuntime.overlayBridgeFrameIndices[overlayKey] = sourceFrame.index;
      outputRuntime.overlayBridgeCueKeys[overlayKey] = std::move(cueKey);
    }
    SDL_SetTextureAlphaMod(bridgeTexture, 255);
    renderTextureWithCueGeometry(outputRuntime.outputRenderer, bridgeTexture,
                                 sourceFrame.width, sourceFrame.height, &renderCue, target);
  }

#include "app_test_card.ipp"


  // Paint a disabled output's still-visible window black exactly once. A
  // just-disabled output (New Show, or the output toggled off) otherwise leaves
  // its last frame frozen on the display because the render loop stops touching
  // it. Latched via blackedWhileDisabled so we don't do a vsync-blocking present
  // every frame; a hidden window has nothing on screen so it just latches.
  void clearDisabledOutputWindow(int outputIndex) {
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputRenderer || !runtime->outputWindow) {
      return;
    }
    if (runtime->blackedWhileDisabled) {
      return;
    }
    if ((SDL_GetWindowFlags(runtime->outputWindow) & SDL_WINDOW_HIDDEN) != 0) {
      runtime->blackedWhileDisabled = true;  // hidden: nothing to clear
      return;
    }
    SDL_SetRenderTarget(runtime->outputRenderer, nullptr);
    SDL_SetRenderDrawColor(runtime->outputRenderer, 0, 0, 0, 255);
    SDL_RenderClear(runtime->outputRenderer);
    SDL_RenderPresent(runtime->outputRenderer);
    runtime->blackedWhileDisabled = true;
  }

  // 0 at the instant it is asked for, 1 once it has fully arrived, and back
  // down to 0 as it leaves. Everything the styles do is a function of this
  // one number, so they cannot disagree about how far along it is.
  //
  // 1.0 for a style of `none`, for a time of 0, and for anything that is not
  // a lower third -- all of which must draw exactly as they always have.
  double overlayMoveProgress(int deckIndex, int cueIndex) const {
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) {
      return 1.0;
    }
    const Deck& deck = project_.decks[deckIndex];
    if (cueIndex < 0 || cueIndex >= static_cast<int>(deck.cues.size())) {
      return 1.0;
    }
    const Cue& cue = deck.cues[cueIndex];
    if (cue.kind != CueKind::LowerThird || cue.lowerThirdStyle == 0) {
      return 1.0;
    }
    const double seconds = std::clamp(cue.lowerThirdAnimSeconds, 0.0, 5.0);
    if (seconds <= 0.001) {
      return 1.0;
    }
    const Uint64 now = SDL_GetTicks();
    const auto key = std::make_pair(deckIndex, cueIndex);
    auto leaving = overlayLeavingAtMs_.find(key);
    if (leaving != overlayLeavingAtMs_.end()) {
      const double gone = static_cast<double>(now - leaving->second) / 1000.0;
      return std::clamp(1.0 - gone / seconds, 0.0, 1.0);
    }
    auto shown = overlayShownAtMs_.find(key);
    if (shown == overlayShownAtMs_.end()) {
      return 1.0;   // already up when the show opened; no arrival to play
    }
    const double up = static_cast<double>(now - shown->second) / 1000.0;
    return std::clamp(up / seconds, 0.0, 1.0);
  }

  // Eased, because a lower third that moves linearly reads as a value
  // changing and one that eases reads as a hand. Smoothstep both ways.
  static double overlayEase(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
  }

  // A recording whose frame the programme output captures for it
  // (egressProgrammeSource): what is left of its pass is its encoder. The
  // rate is worked out as the full pass does it, from the same layers.
  void renderEgressFromProgramme(int outputIndex, OutputRuntime& runtime, int compositionOutputIndex,
                                 const OutputBackendRuntimeRoute& backendRoute, int width, int height,
                                 Uint64 outputPassStartNs) {
    const OutputTarget& output = project_.outputs[static_cast<std::size_t>(outputIndex)];
    const bool streamRouteActive = output.streamEnabled && backendRoute.streamSupported;
    if (output.streamEnabled && !backendRoute.streamSupported) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "stream backend unavailable");
    }
    const double displayHz = outputDisplayRefreshHz(outputIndex);
    double fpsHint = displayHz > 1.0 ? displayHz : 30.0;
    const auto layers = outputSourceEntries(compositionOutputIndex);   // a lane's cue sets the rate on its output
    for (auto it = layers.rbegin(); it != layers.rend(); ++it) {
      const Cue* layerCue = activeCuePtr(it->second);
      if (layerCue && layerCue->kind == CueKind::Video) {
        fpsHint = std::max(1.0, layerCue->fps);
        break;
      }
    }
    if (runtime.streamLockedFps > 1.0 && streamRouteActive && !runtime.streamToFile) {
      fpsHint = runtime.streamLockedFps;
    }
    const Uint64 beforeSendNs = SDL_GetTicksNS();
    if (streamRouteActive) {
      sendOutputStreamFrame(outputIndex, width, height, fpsHint);
      recordOutputStreamFrameWritten(outputIndex);
    } else {
      stopOutputStreamRuntime(runtime);
      resetOutputStreamFpsTelemetry(runtime);
    }
    shutdownOutputDeckLink(runtime);
    shutdownOutputSpout(runtime);
    shutdownOutputSt2110(runtime);
    if (deckboy::budget::telemetryEnabled()) {
      recordOutputBudgetWall(runtime, width, height, outputPassStartNs, SDL_GetTicksNS());
    }
    recordOutputFramePresented(outputIndex);
    if (uiProfileEnabled_) {
      const Uint64 endNs = SDL_GetTicksNS();
      const double totalMs = static_cast<double>(endNs - outputPassStartNs) / 1.0e6;
      if (totalMs > uiProfileSlowFrameMs_ * 0.6) {
        std::ostringstream line;
        line << std::fixed << std::setprecision(2) << "output " << (outputIndex + 1)
             << " pass=" << totalMs << "ms (reads the programme) send="
             << static_cast<double>(endNs - beforeSendNs) / 1.0e6 << "ms";
        uiProfileLog(line.str());
      }
    }
  }

  // AN HDR OUTPUT KEEPS ITS LAST PICTURE while the shaders its next one needs are
  // still being made (the first minutes of a first start), rather than show the
  // look in 8 bits or nothing. Only a copy whose shader code didn't come with it
  // waits at all (useShippedGpuShaderCode).
  static bool heldForHdrShaders(int outputIndex, OutputRuntime& runtime, const std::string& what) {
    if (runtime.hdrHeldSince == 0) {
      runtime.hdrHeldSince = SDL_GetTicks();
      std::cerr << "effects on HDR: output " << (outputIndex + 1) << " keeps its last picture until the shaders of "
                << what << " are made" << std::endl;
    }
    return true;
  }
  bool holdForHdrShaders(int outputIndex, OutputRuntime& runtime, const std::string& viewType, int compositionOutputIndex) {
    if (!runtime.hdr || viewType == "prompter" || viewType == "multiview" ||
        viewType == "scopes" || viewType == "presenter") {
      return false;
    }
#ifndef _WIN32
    // Made as soon as an HDR output draws, in the background, so that they are
    // there before the first cue that wants them.
    ensureGpuEffects(runtime);
#endif
    for (const auto& entry : outputSourceEntries(compositionOutputIndex)) {
      if (deckIsHeldOffOutput(entry.second)) continue;
      const MediaEngine* engine = mediaEngineForDeck(entry.second);
      const Cue* cue = engine ? engine->activeCue() : nullptr;
      const DecodedFrame* frame = cue ? engine->currentFrame() : nullptr;
      // A transition with shaders of its own, out of an HDR picture; a matte's
      // are wanted for any picture here (outgoingLight).
      if (engine) {
        const OutputTransitionView view = outputTransitionView(outputIndex, entry.second, *engine);
        const DecodedFrame* leaving = view.active ? engine->outgoingFrame() : nullptr;
        const bool ownShaders = view.style == TransitionStyle::Portal || view.style == TransitionStyle::Shatter ||
                                view.style == TransitionStyle::Clouds || view.style == TransitionStyle::Ghastly;
        if (leaving && (view.style == TransitionStyle::Matte ||
                        (ownShaders && (frameIsHdr(*leaving) || runtime.heldGpuLookTextures.count(entry.second) != 0))) &&
            hdrShadersPending(runtime, {})) {
          return heldForHdrShaders(outputIndex, runtime, transitionStyleToken(view.style));
        }
      }
      if (!frame || !(deckboy::effects::cueEffectStackActive(cue->effects) || cueHasPixelEffects(*cue))) continue;
      if (!frameIsHdr(*frame) || !hdrShadersPending(runtime, cue->effects)) continue;
      return heldForHdrShaders(outputIndex, runtime, cue->name);
    }
    if (runtime.hdrHeldSince != 0) {
      std::cerr << "effects on HDR: output " << (outputIndex + 1) << " goes on after "
                << (SDL_GetTicks() - runtime.hdrHeldSince) << " ms" << std::endl;
      runtime.hdrHeldSince = 0;
    }
    return false;
  }

  // monitorOnly: the output is switched off and its composite is drawn only
  // for the desk's monitor -- small, never presented to a screen, never sent
  // anywhere (see the render loop in app_update.ipp).
  void renderOutputWindow(int outputIndex, bool monitorOnly = false) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return;
    }
    const Uint64 outputPassStartNs = SDL_GetTicksNS();
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputRenderer) {
      return;
    }
    if (!runtime->gpuTransitionSlots.empty()) sweepGpuTransitionSlots(*runtime);
    if (!runtime->matteSlots.empty()) sweepMatteSlots(*runtime,outputIndex);
    const OutputTarget& output = project_.outputs[outputIndex];
    if (!output.enabled && !monitorOnly) {
      if (outputIndex == scopesOutputIndex() && scopesCaptureRenderer_) releaseScopesCapture();
      // Egress teardown for a disabled output happens in the render loop (see
      // stopEgressForDisabledOutput) -- this function is never called for one.
      return;
    }
    if (!monitorOnly) runtime->blackedWhileDisabled = false;  // active again — re-black on next disable
    OutputBackendRuntimeRoute backendRoute = resolveOutputBackendRuntimeRoute(outputIndex);
    std::string outputType = normalizeOutputType(output.outputType);
    bool streamType = outputType == "stream";
    // No window to size from, present to or pace by: a stream, or NO SCREEN.
    const bool screenless = !outputHasScreen(output);
    int compositionOutputIndex = outputIndex;
    if (streamType &&
        output.mirrorSourceOutputIndex >= 0 &&
        output.mirrorSourceOutputIndex < static_cast<int>(project_.outputs.size()) &&
        output.mirrorSourceOutputIndex != outputIndex) {
      compositionOutputIndex = output.mirrorSourceOutputIndex;
    }
    const OutputTarget& compositionOutput = project_.outputs[compositionOutputIndex];
    // WHAT TO DRAW COMES FROM THE OUTPUT BEING MIRRORED, not from this one.
    //
    // outputType is this destination's own kind and governs EGRESS -- whether
    // there is a window or an encoder on the end of it. What gets drawn is a
    // separate question, and when this output mirrors another the honest
    // answer is "whatever that one shows". It was taken from outputType
    // regardless, so a stream mirroring a presenter view, a prompter or a
    // multiview recorded the PROGRAMME instead of the thing it was pointed
    // at -- silently, and only discoverable by watching the file afterwards.
    //
    // Without a mirror the two are the same output, so this changes nothing
    // for every show that has one destination.
    const std::string viewType = normalizeOutputType(compositionOutput.outputType);
    int hostDeckIndex = std::clamp(compositionOutput.hostDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1);
    const Deck& hostDeck = project_.decks[hostDeckIndex];

    int width = 0;
    int height = 0;
    if (monitorOnly) {
      std::tie(width, height) = monitorOnlyRenderSize(compositionOutputIndex);
    } else if (!screenless && runtime->outputWindow) {
      SDL_GetWindowSize(runtime->outputWindow, &width, &height);
    } else {
      auto [rasterW, rasterH] = outputRenderSizeForOutput(compositionOutputIndex);
      width = rasterW;
      height = rasterH;
    }
    width = std::max(1, width);
    height = std::max(1, height);
    if (project_.outputCanvasEnabled) {
      clampDeckCanvasViewToWindow(hostDeckIndex, width, height);
    }
    int targetCompositorW = width;
    int targetCompositorH = height;
    if (project_.outputCanvasEnabled) {
      auto [canvasW, canvasH] = outputCanvasRenderSize();
      targetCompositorW = canvasW;
      targetCompositorH = canvasH;
    }
    // A recording that reads another output's composite draws nothing itself.
    if (!monitorOnly) {
      const int programme = egressProgrammeSource(outputIndex);
      if (runtime->egressProgrammeLogged != programme) {
        runtime->egressProgrammeLogged = programme;
        if (programme >= 0) {
          std::cerr << "recording-capture: output " << (outputIndex + 1) << " reads output "
                    << (programme + 1) << "'s composite (no second composite)" << std::endl;
        } else {
          std::cerr << "recording-capture: output " << (outputIndex + 1) << " draws its own composite" << std::endl;
        }
      }
      if (programme >= 0) {
        renderEgressFromProgramme(outputIndex, *runtime, compositionOutputIndex, backendRoute, width, height,
                                  outputPassStartNs);
        return;
      }
    }
    // THE PICTURE BEFORE STAYS UP while the shaders of an HDR clip's look are
    // still being made (the first seconds of the first start of a new version):
    // drawn without its look, in 8 bits or not at all are all worse.
    const bool heldBefore = runtime->hdrHeldSince != 0;
    if (holdForHdrShaders(outputIndex, *runtime, viewType, compositionOutputIndex)) {
      // Nothing drawn here yet (it has just opened, or its card was reset): black,
      // not whatever the window's memory holds.
      if (!heldBefore && !runtime->compositorTexture && !screenless && !monitorOnly) {
        SDL_SetRenderTarget(runtime->outputRenderer, nullptr);
        SDL_SetRenderDrawColor(runtime->outputRenderer, 0, 0, 0, 255);
        SDL_RenderClear(runtime->outputRenderer);
        SDL_RenderPresent(runtime->outputRenderer);
      }
      return;
    }
    if (!runtime->compositorTexture
        || runtime->compositorWidth != targetCompositorW
        || runtime->compositorHeight != targetCompositorH) {
      configureOutputCompositor(outputIndex, targetCompositorW, targetCompositorH);
    }
    bool usingCompositor = runtime->compositorTexture != nullptr;
    if (usingCompositor) {
      SDL_SetRenderTarget(runtime->outputRenderer, runtime->compositorTexture);
    }
    int renderW = usingCompositor ? runtime->compositorWidth : width;
    int renderH = usingCompositor ? runtime->compositorHeight : height;
    // TRANSPARENT IN KEY+FILL MODE, opaque black otherwise.
    //
    // This one line is the whole reason key+fill is a mode on the output and
    // not just a second device setting. Cleared to opaque black, every pixel
    // of the composite has alpha 255 and a key built from it is solid white --
    // a key that keys nothing. Cleared to transparent, the layers accumulate
    // real coverage (dstA = srcA + dstA*(1-srcA), which is what
    // SDL_BLENDMODE_BLEND onto a transparent target already does), and the
    // alpha channel becomes the matte a downstream keyer needs.
    //
    // Everything sampled from this output sees it: the preview tap, a
    // recording, an NDI send. That is correct -- in this mode the output
    // genuinely is a graphic with holes in it rather than a picture.
    const bool keyFillMode = outputIndex >= 0
      && outputIndex < static_cast<int>(project_.outputs.size())
      && project_.outputs[static_cast<std::size_t>(outputIndex)].deckLinkKeyFill;
    SDL_SetRenderDrawColor(runtime->outputRenderer, 0, 0, 0,
                           keyFillMode ? 0 : 255);
    SDL_RenderClear(runtime->outputRenderer);

    SDL_Rect bounds {0, 0, renderW, renderH};
    auto outputLayers = outputSourceEntries(compositionOutputIndex);   // lanes in place of their playlists
    if (outputLayers.empty()) {
      outputLayers.emplace_back(0, hostDeckIndex);
    }
    // A RECORDING KEEPS RECORDING PROGRAMME (James, 2026-10-15). An SDR
    // recording composites its own picture and never sees this card; an HDR
    // one reads THIS compositor, so when one mirrors this output the
    // programme is drawn first, handed to it, and the card painted over.
    std::vector<int> hdrRecordingsOfThis;
    if (output.outputTestCardEnabled && runtime->hdr && !monitorOnly) {
      for (int i = 0; i < static_cast<int>(outputRuntimes_.size()); ++i) {
        if (i != outputIndex && outputRuntimes_[static_cast<std::size_t>(i)].streamHdr &&
            hdrRecordingSource(i) == outputIndex) {
          hdrRecordingsOfThis.push_back(i);
        }
      }
    }
    const bool testCardOnly = output.outputTestCardEnabled && hdrRecordingsOfThis.empty();
    if (testCardOnly) {
      renderOutputTestCard(outputIndex, runtime->outputRenderer, renderW, renderH);
    } else if (viewType == "prompter") {
      // The talent's screen, not the programme.
      renderPrompterView(outputIndex, hostDeckIndex, bounds);
    } else if (viewType == "multiview") {
      // EVERY PLAYLIST, ON A SCREEN. Drawn with the same per-deck path the
      // compositor uses for layers, so a GPU-decoded frame stays on the GPU
      // and a tile costs what a layer costs.
      renderMultiviewIntoOutput(outputIndex, bounds);
    } else if (viewType == "scopes") {
      // The picture scopes, full screen (app_scopes.ipp). Black first: the
      // scopes keep their own black, and a hole must not show the last frame.
      renderScopesIntoOutput(outputIndex, bounds);
    } else if (viewType == "presenter") {
      // Not the programme: what the OPERATOR needs to see. Same window, same
      // display picker, same arming -- a different picture.
      renderPresenterView(outputIndex, hostDeckIndex, bounds);
    } else {
      for (const auto& entry : outputLayers) {
        // AUDITION: this deck is being looked at, not shown. Skipped here
        // rather than by dropping it from outputLayers, so the transition
        // below and everything downstream still sees the same list and one
        // condition governs the whole thing.
        if (deckIsHeldOffOutput(entry.second)) {
          continue;
        }
        // ── THE TRANSITION, ON TOP OF THE INCOMING PICTURE ────────────────
        //
        // Here, in the compositor, because this is where every cue kind meets:
        // video, stills, patterns, browser, camera, NDI, capture -- they all
        // arrive as a frame. A transition written here works for all of them
        // without knowing what any of them are.
        //
        // It used to live in MediaEngine::render(), which nothing calls, so
        // every transition in the program was silently a cut no matter what
        // the operator chose.
        // A group layer is drawn in its slot (laneDrawRect); all else fills.
        const SDL_Rect place = laneDrawRect(entry.second, bounds);
        if (renderMaskedDeckLayer(outputIndex, entry.second, place, compositionOutputIndex)) {
          continue;
        }
        renderDeckWithTransitionIntoOutput(outputIndex, entry.second, place,
                                          compositionOutputIndex);
      }

      // Output window is always clean black — no status overlays or decorations.
      // The only things drawn here are the media content itself, cue overlays, and
      // the optional time/ID overlay that the operator explicitly enables.
      const Cue* activeCue = activeCuePtr(hostDeckIndex);

      if (activeCue && activeCue->kind == CueKind::Composite) {
        renderCompositeCuePlaceholder(runtime->outputRenderer, bounds, *activeCue, true);
      }

      // Audio-only cue: draw a centred waveform + info on the output window
      if (activeCue && activeCue->kind == CueKind::Audio) {
        int margin = renderW / 10;
        SDL_Rect wfRect {margin, renderH / 4, renderW - margin * 2, renderH / 3};
        const MediaEngine* eng = mediaEngineForDeck(hostDeckIndex);
        drawAudioCueVisual(runtime->outputRenderer, wfRect, *activeCue, eng);
        // Cue name
        drawText(runtime->outputRenderer, fontBase_, activeCue->name,
                 pal.light, wfRect.x, wfRect.y - 36);
        // Transport position + duration
        std::string posStr = (eng ? formatSeconds(eng->position()) : "0:00")
                           + "  /  " + formatSeconds(activeCue->duration);
        drawText(runtime->outputRenderer, fontSmall_, posStr,
                 pal.mid, wfRect.x, wfRect.y + wfRect.h + 10);
        // State badge
        std::string stateLbl = !eng ? "stopped"
                             : eng->state() == TransportState::Playing ? "playing"
                             : eng->state() == TransportState::Paused  ? "paused" : "stopped";
        drawText(runtime->outputRenderer, fontSmall_, stateLbl,
                 pal.dark, wfRect.x + wfRect.w - 60, wfRect.y - 36);
      }

      // Overlay layer stack — rendered bottom to top in push order.
      int overlaySlot = 0;
      for (int ovIdx : hostDeck.overlayActiveIndices) {
        if (ovIdx < 0 || ovIdx >= static_cast<int>(hostDeck.cues.size())) continue;
        const Cue& lc = hostDeck.cues[ovIdx];
        if (lc.kind == CueKind::LowerThird) {
         // With an effect or a style, drawn as a picture of its own the size
         // of the output (drawCueLook), so the coordinates below hold.
         drawCueLook(runtime->outputRenderer, lc, SDL_Rect {0, 0, renderW, renderH}, [&](const SDL_Rect&) {
          // Stack lower-thirds bottom-up: first slot at bottom, each extra one steps up.
          int barH = renderH / 6;
          int barY = renderH - barH - renderH / 20 - overlaySlot * (barH + 8);
          SDL_Rect bar {0, barY, renderW, barH};

          // -- HOW IT ARRIVES AND LEAVES ------------------------------
          //
          // One progress number drives all of it. A style of `none`, a time
          // of 0, or an overlay that was already up when the show opened all
          // give 1.0, which is the picture this used to draw always.
          const double moved = overlayMoveProgress(hostDeckIndex, ovIdx);
          const double eased = overlayEase(moved);
          double alphaScale = 1.0;
          if (lc.lowerThirdStyle == 1) {            // fade
            alphaScale = eased;
          } else if (lc.lowerThirdStyle == 2) {     // rise, up from below
            bar.y += static_cast<int>(std::lround((1.0 - eased) * barH));
            alphaScale = eased;
          } else if (lc.lowerThirdStyle == 3) {     // slide, in from the left
            bar.x -= static_cast<int>(std::lround((1.0 - eased) * renderW));
          } else if (lc.lowerThirdStyle == 4) {     // wipe, out from the strip
            bar.w = std::max(8, static_cast<int>(std::lround(bar.w * eased)));
          }
          // Nothing to draw yet, and nothing left to draw.
          if (alphaScale <= 0.003 || bar.w <= 0) {
            ++overlaySlot;
            return;   // out of this lower third's drawing
          }
          // THE TEXT IS CLIPPED TO THE BAR. Without this a wipe reveals the
          // bar while the words sit there in full from the first frame,
          // which is not a wipe -- it is a bar growing behind finished text.
          SDL_Rect priorClip;
          const bool hadClip = SDL_RenderClipEnabled(runtime->outputRenderer);
          if (hadClip) {
            SDL_GetRenderClipRect(runtime->outputRenderer, &priorClip);
          }
          SDL_SetRenderClipRect(runtime->outputRenderer, &bar);

          SDL_SetRenderDrawBlendMode(runtime->outputRenderer, SDL_BLENDMODE_BLEND);
          SDL_SetRenderDrawColor(runtime->outputRenderer, 8, 16, 24,
            static_cast<Uint8>(std::lround(lc.lowerThirdBgAlpha * alphaScale)));
          SDL_RenderFillRect(runtime->outputRenderer, &bar);

          // Coloured accent strip (hue shifts per slot for differentiation)
          static constexpr std::array<SDL_Color, 4> accentColors {{
            {155, 188,  15, 220},
            { 15, 155, 188, 220},
            {188,  15, 155, 220},
            {188, 155,  15, 220},
          }};
          SDL_Color acc = accentColors[static_cast<size_t>(overlaySlot) % accentColors.size()];
          SDL_SetRenderDrawColor(runtime->outputRenderer, acc.r, acc.g, acc.b,
            static_cast<Uint8>(std::lround(acc.a * alphaScale)));
          SDL_Rect strip {bar.x, bar.y, 8, bar.h};
          SDL_RenderFillRect(runtime->outputRenderer, &strip);
          SDL_SetRenderDrawBlendMode(runtime->outputRenderer, SDL_BLENDMODE_NONE);

          std::string mainTxt = lc.lowerThirdText.empty() ? lc.name : lc.lowerThirdText;
          drawText(runtime->outputRenderer, fontLarge_, mainTxt,
                   {255, 255, 255, 255}, bar.x + 24, bar.y + 14);
          if (!lc.lowerThirdSubtext.empty()) {
            drawText(runtime->outputRenderer, fontBase_, lc.lowerThirdSubtext,
                     {200, 220, 200, 255}, bar.x + 26, bar.y + barH - 36);
          }
          // The clip goes back before the next overlay in the stack, which
          // has its own bar and its own progress.
          SDL_SetRenderClipRect(runtime->outputRenderer,
                                hadClip ? &priorClip : nullptr);
          ++overlaySlot;
         });
        } else if (lc.kind == CueKind::Pip) {
          PipOverlayRuntime* pipRuntime = pipOverlayRuntimeForCue(hostDeckIndex, ovIdx);
          const DecodedFrame* pipFrame =
            (pipRuntime && pipRuntime->mediaEngine) ? pipRuntime->mediaEngine->currentFrame() : nullptr;
          if (pipFrame && pipFrame->width > 0 && pipFrame->height > 0 && !pipFrame->pixels.empty()) {
            renderOverlayFrameIntoOutput(*runtime, pipOverlayRuntimeKey(hostDeckIndex, ovIdx),
                                         *pipFrame, lc, bounds);
          }
        }
      }

      // Subtitles: drawn on the cue's PICTURE, so they move, scale and fade
      // with it (drawCueSubtitles).
      if (activeCue && activeCue->subtitleEnabled &&
          (!activeCue->subtitlePath.empty() || !activeCue->subtitleStreamId.empty())) {
        const MediaEngine* subEngine = mediaEngineForDeck(hostDeckIndex);
        const SDL_Rect pic = activeCue->kind == CueKind::Audio
          ? SDL_Rect {0, 0, renderW, renderH}
          : cueMaskRect(hostDeckIndex, *activeCue, SDL_Rect {0, 0, renderW, renderH});
        const float fade = subEngine ? static_cast<float>(subEngine->currentVisualFadeGain()) : 1.0f;
        drawCueSubtitles(runtime->outputRenderer, *activeCue, pic, SDL_Rect {0, 0, renderW, renderH},
                         subEngine ? subEngine->position() : 0.0, fade);
      }

      if (output.outputTimeOverlayEnabled || hostDeck.timeOverlayEnabled) {
        const MediaEngine* engine = mediaEngineForDeck(hostDeckIndex);
        std::string position = formatSeconds(engine ? engine->position() : 0.0);
        std::string total = formatSeconds(engine ? engine->duration() : 0.0);
        std::string timeLine = position + " / " + total;
        std::string cueIdLine = activeCue ? ("id: " + activeCue->id) : "id: --";
        std::string tcLine = "tc: " + formatTimecode(hostDeck.timecodeCurrentSeconds, hostDeck.timecodeFps);
        SDL_Rect overlay {26, 26, std::max(300, renderW / 3), 72};
        Primitives::drawFramedPanel(runtime->outputRenderer, overlay, {15, 56, 15, 204}, pal.light, pal.mid);
        drawText(runtime->outputRenderer, fontMono_, timeLine, pal.light, overlay.x + 14, overlay.y + 9);
        drawText(runtime->outputRenderer, fontSmall_, cueIdLine, pal.mid, overlay.x + 14, overlay.y + 34);
        drawText(runtime->outputRenderer, fontSmall_, tcLine, pal.mid, overlay.x + 14, overlay.y + 50);
      }
    }

    // Master video dimmer overlay. A backup desk waiting to take over holds
    // every output black here (syncHoldsOutputsDark).
    const double outputDimmer = syncHoldsOutputsDark() ? 0.0 : project_.masterDimmer;
    if (outputDimmer < 0.999) {
      SDL_SetRenderDrawBlendMode(runtime->outputRenderer, SDL_BLENDMODE_BLEND);
      SDL_SetRenderDrawColor(runtime->outputRenderer, 0, 0, 0,
        static_cast<Uint8>((1.0 - outputDimmer) * 255.0));
      SDL_RenderFillRect(runtime->outputRenderer, nullptr);
      SDL_SetRenderDrawBlendMode(runtime->outputRenderer, SDL_BLENDMODE_NONE);
    }
    float outputAlpha = std::clamp(output.outputAlpha, 0.0f, 1.0f);
    if (outputAlpha < 0.999f) {
      SDL_SetRenderDrawBlendMode(runtime->outputRenderer, SDL_BLENDMODE_BLEND);
      SDL_SetRenderDrawColor(runtime->outputRenderer, 0, 0, 0,
        static_cast<Uint8>((1.0f - outputAlpha) * 255.0f));
      SDL_RenderFillRect(runtime->outputRenderer, nullptr);
      SDL_SetRenderDrawBlendMode(runtime->outputRenderer, SDL_BLENDMODE_NONE);
    }
    // THE HOUSE FRAME GOES ON LAST, AND INSIDE. Still the compositor's render
    // target here, so the matte and the bug are part of the one picture that
    // the recording, the stream, NDI and the program monitor are all taken
    // from -- rather than something painted on the window afterwards that only
    // the operator would ever see.
    // The output's own mask cuts the programme, before the captions: a
    // caption under a heart-shaped cut would be a caption nobody can read.
    if (usingCompositor && !testCardOnly) {
      applyOutputMask(outputIndex, compositionOutputIndex, *runtime, renderW, renderH, keyFillMode);
    }
    drawLiveCaptions(outputIndex, runtime->outputRenderer, renderW, renderH);
    drawTutorialDeskEatenCaption(outputIndex, runtime->outputRenderer, renderW, renderH);
    if (output.outputTestCardEnabled && !testCardOnly) {
      for (int recording : hdrRecordingsOfThis) {
        OutputRuntime& into = outputRuntimes_[static_cast<std::size_t>(recording)];
        const double rate = recordsToFile(recording) ? recordingFps(into.egressFpsHint) : outputStreamFps(into.egressFpsHint);
        if (into.testCardCadence.take(static_cast<double>(SDL_GetTicksNS()) / 1e6, 1000.0 / std::max(1.0, rate),
                                      !into.hdrRecordFrame.empty(), recordsToFile(recording))) {
          captureHdrRecordFrame(*runtime, into, SDL_GetTicks());
        }
      }
      SDL_SetRenderTarget(runtime->outputRenderer, usingCompositor ? runtime->compositorTexture : nullptr);
      SDL_SetRenderDrawColor(runtime->outputRenderer, 0, 0, 0, 255);
      SDL_RenderClear(runtime->outputRenderer);
      renderOutputTestCard(outputIndex, runtime->outputRenderer, renderW, renderH);
    }
    if (usingCompositor) {
      drawOutputMatteAndOverlay(outputIndex, *runtime, renderW, renderH);
    }
    if (usingCompositor) {
      SDL_SetRenderTarget(runtime->outputRenderer, nullptr);
      if (!screenless && !monitorOnly) {
        SDL_SetRenderDrawColor(runtime->outputRenderer, 0, 0, 0, 255);
        SDL_RenderClear(runtime->outputRenderer);
        presentOutputCompositorToWindow(outputIndex, width, height);
      }
    }
    // A monitor-only pass sends nothing anywhere: every route is off.
    bool streamRouteActive = !monitorOnly && output.streamEnabled && backendRoute.streamSupported;
    bool ndiRouteActive = !monitorOnly && (output.ndiEnabled || output.ndiKeyEnabled) && backendRoute.ndiSupported;
    bool deckLinkRouteActive = !monitorOnly && output.deckLinkEnabled && backendRoute.deckLinkSupported;
    bool spoutRouteActive = !monitorOnly && output.spoutEnabled && backendRoute.spoutSupported;
    if (monitorOnly) {
      // Not this output's health: it is off, and only the monitor is drawing.
    } else if (output.streamEnabled && !backendRoute.streamSupported) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "stream backend unavailable");
    } else if ((output.ndiEnabled || output.ndiKeyEnabled) && !backendRoute.ndiSupported) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "ndi backend unavailable");
    } else if (output.deckLinkEnabled && !backendRoute.deckLinkSupported) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "decklink backend unavailable");
    } else if (output.spoutEnabled && !backendRoute.spoutSupported) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "spout backend unavailable");
    }
    if (!streamRouteActive) {
      stopOutputStreamRuntime(*runtime);
      resetOutputStreamFpsTelemetry(*runtime);
    }
    // ST 2110 needs no SDK, so it has no "supported" gate — the socket either
    // opens or it reports why.
    bool st2110RouteActive = !monitorOnly && output.st2110Enabled;
    // A browser watching this output on the web monitor needs the picture
    // too -- but only while one is: an idle monitor costs nothing.
    const bool webMonitorRouteActive = !monitorOnly && webMonitorWatching(outputIndex);
    // Scopes have their own full-raster tap (see app_scopes_pipeline.ipp).
    const bool scopesRouteActive = !monitorOnly && scopesWatching(outputIndex);
    // On an HDR output they read the float compositor instead, not this frame.
    const bool scopesReadHdr = scopesRouteActive && scopesReadsHdr(outputIndex, *runtime);
    const bool egressForOthers =
      streamRouteActive || ndiRouteActive || deckLinkRouteActive || spoutRouteActive ||
      st2110RouteActive || webMonitorRouteActive ||
      (!monitorOnly && std::clamp(output.outputDelayMs, 0, 5000) > 0);
    const bool scopesWireCapture = scopesRouteActive && runtime->hdr && !scopesReadHdr;
    const bool needsEgressCapture = egressForOthers || scopesWireCapture;
    // THE OUTPUT'S OWN RATE unless a clip says otherwise. This was a flat 30,
    // so a live feed, a graphic or a generator on a 50 or 60 Hz output was
    // streamed, sent and recorded at 30 -- half its motion gone.
    const double displayHz = outputDisplayRefreshHz(outputIndex);
    double fpsHint = displayHz > 1.0 ? displayHz : 30.0;
    // Which picture of that clip is showing, for a recording at its rate.
    std::uint64_t clipPicture = 0;
    double clipFps = 0.0;
    for (auto it = outputLayers.rbegin(); it != outputLayers.rend(); ++it) {
      const Cue* layerCue = activeCuePtr(it->second);
      if (layerCue && layerCue->kind == CueKind::Video) {
        fpsHint = clipFps = std::max(1.0, layerCue->fps);
        const DeckRuntime* clipDeck = runtimeForDeck(it->second);
        if (clipDeck && clipDeck->mediaEngine) clipPicture = clipDeck->mediaEngine->displayedPicture();
        break;
      }
    }
    // NO SCREEN is paced to its own rate (app_update.ipp), so that is the
    // rate it sends at and declares, whatever a clip on it runs at.
    if (output.noScreen && !streamType) fpsHint = noScreenRateHz(output);
    // Hold the rate steady while a network stream is up. Done here, before
    // anything reads fpsHint, so the encoder's declared rate, the egress
    // capture interval and the samples-per-frame the audio is cut into cannot
    // disagree with each other -- they are all derived from this one number.
    if (runtime->streamLockedFps > 1.0 && streamRouteActive && !runtime->streamToFile) {
      fpsHint = runtime->streamLockedFps;
    }
    SDL_Rect egressRect {0, 0, renderW, renderH};
    if (usingCompositor) {
      egressRect.w = std::max(1, std::min(width, renderW));
      egressRect.h = std::max(1, std::min(height, renderH));
      if (project_.outputCanvasEnabled &&
          normalizeOutputLayoutMode(output.outputLayoutMode) == "span") {
        egressRect.x = std::clamp(hostDeck.canvasViewX, 0, std::max(0, renderW - egressRect.w));
        egressRect.y = std::clamp(hostDeck.canvasViewY, 0, std::max(0, renderH - egressRect.h));
      }
    }
    if (needsEgressCapture) {
        // An HDR stream with nothing else on this output reads only the HDR
        // frame: the SDR one would be read back for nobody.
        const bool hdrOnly = runtime->streamHdr && streamRouteActive && !ndiRouteActive &&
                             !deckLinkRouteActive && !spoutRouteActive && !st2110RouteActive &&
                             !webMonitorRouteActive && std::clamp(output.outputDelayMs, 0, 5000) == 0 &&
                             !scopesWireCapture;
        captureOutputFrameForEgress(outputIndex, *runtime, egressRect, fpsHint, hdrOnly, nullptr,
                                    clipPicture, clipFps);
    } else {
      runtime->latestCapturedFrame = {};
      runtime->delayFrames.clear();
    }
    // Recordings that read this output's composite rather than drawing their
    // own (egressProgrammeSource): captured here, from this very picture --
    // never from a monitor-only pass, which is small.
    if (usingCompositor && !monitorOnly) {
      for (int i = 0; i < static_cast<int>(outputRuntimes_.size()); ++i) {
        if (i == outputIndex || egressProgrammeSource(i) != outputIndex) continue;
        OutputRuntime& recording = outputRuntimes_[static_cast<std::size_t>(i)];
        const double recordingFpsHint =
          recording.streamLockedFps > 1.0 && !recording.streamToFile ? recording.streamLockedFps : fpsHint;
        captureOutputFrameForEgress(i, recording, egressRect, recordingFpsHint, false, runtime, clipPicture, clipFps);
      }
    }
    if (scopesRouteActive) {
      scopesCaptureFrame(outputIndex, *runtime, egressRect);
    }
    // Program-monitor tap for the control window, sampled from the same
    // composite this pass is about to present so the preview stays locked to
    // the output (see captureOutputPreviewTap).
    std::optional<int> tapOutput = previewTapOutputIndex();
    const Uint64 beforeTapNs = SDL_GetTicksNS();
    loopSteps_.last = outputPassStartNs;
    loopSteps_.done("drawing the output");
    if (usingCompositor && ((tapOutput && *tapOutput == outputIndex) || outputTileWanted(outputIndex))) {
      // The window's size too: while the warp editor is open the tap is drawn
      // as the window presents it. Nothing presents a stream-only output.
      captureOutputPreviewTap(*runtime, egressRect, outputIndex,
                              screenless ? 0 : width, screenless ? 0 : height);
    } else if (runtime->previewTapSerial != 0) {
      releaseOutputPreviewTap(*runtime);
    }
    if (webMonitorRouteActive) {
      feedWebMonitor(outputIndex, *runtime);
    }
    if (ndiRouteActive) {
      sendOutputNdiFrame(outputIndex, *runtime, width, height, fpsHint);
      // After the frame, not before: a receiver's tally refers to the picture
      // it is already showing, and polling first would act on the state that
      // preceded the frame we are about to send.
      pollOutputNdiTally(outputIndex, *runtime);
    }
    if (streamRouteActive) {
      sendOutputStreamFrame(outputIndex, width, height, fpsHint);
      recordOutputStreamFrameWritten(outputIndex);
    } else {
      resetOutputStreamFpsTelemetry(*runtime);
    }
    if (deckLinkRouteActive) {
      sendOutputDeckLinkFrame(outputIndex, *runtime, width, height, fpsHint);
    } else {
      shutdownOutputDeckLink(*runtime);
    }
    if (spoutRouteActive) {
      sendOutputSpoutFrame(outputIndex, *runtime, width, height);
    } else {
      shutdownOutputSpout(*runtime);
    }
    if (st2110RouteActive) {
      sendOutputSt2110Frame(outputIndex, *runtime, width, height, fpsHint);
    } else {
      shutdownOutputSt2110(*runtime);
    }
    const Uint64 afterTapNs = SDL_GetTicksNS();
    loopSteps_.last = beforeTapNs;
    loopSteps_.done("the monitor's picture and the sends");
    if (!monitorOnly) recordOutputBudgetWall(*runtime, renderW, renderH, outputPassStartNs, afterTapNs);
    if (!outputSnapPath_.empty() && outputIndex == outputSnapIndex_ && !screenless && !monitorOnly) {
      // name.light.f32: the float compositor itself (1.0 = 203 nits), which is
      // there also where this screen takes no HDR.
      const auto endsWith = [&](const std::string& end) {
        return outputSnapPath_.size() > end.size() && outputSnapPath_.compare(outputSnapPath_.size() - end.size(), end.size(), end) == 0;
      };
      SDL_Texture* const light = usingCompositor && runtime->hdr && endsWith(".light.f32") ? runtime->compositorTexture : nullptr;
      if (light) SDL_SetRenderTarget(runtime->outputRenderer, light);
      SDL_Surface* const shot = SDL_RenderReadPixels(runtime->outputRenderer, nullptr);
      if (light) SDL_SetRenderTarget(runtime->outputRenderer, nullptr);
      if (shot) {
        const std::string& path = outputSnapPath_;
        if (endsWith(".f32")) {
          // What an HDR window actually sends the display, as numbers: a float
          // RGBA dump (width, height as int32, then RGBA float32 per pixel). In
          // scRGB, 1.0 is 80 nits. A BMP of it means nothing: SDL tonemaps it.
          if (SDL_Surface* f = SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGBA128_FLOAT)) {
            if (std::FILE* out = std::fopen(path.c_str(), "wb")) {
              const std::int32_t dims[2] = {f->w, f->h};
              std::fwrite(dims, sizeof(dims), 1, out);
              for (int y = 0; y < f->h; ++y)
                std::fwrite(static_cast<const std::uint8_t*>(f->pixels) + static_cast<std::size_t>(y) * f->pitch,
                            static_cast<std::size_t>(f->w) * 16, 1, out);
              std::fclose(out);
            }
            SDL_DestroySurface(f);
          }
        } else {
          SDL_SaveBMP(shot, path.c_str());
        }
        SDL_DestroySurface(shot);
      }
      outputSnapPath_.clear();
    }
    // Reap only already-signaled source fences, including after the optical
    // cue has gone off air. Keep STATUS independent of graphics-device access.
    const auto opticalStats = deckboy::gpu::gpuOpticalSourceStats(runtime->gpuEffects);
    runtime->opticalQueueBounded = opticalStats.bounded;
    runtime->opticalGpuSubmitted = opticalStats.submitted;
    runtime->opticalGpuDropped = opticalStats.dropped;
    runtime->opticalGpuInFlight = opticalStats.inFlight;
    runtime->opticalGpuPeak = opticalStats.peakInFlight;
    // A window output presents to its screen; an offscreen one (a stream
    // output on the GPU renderer, createOffscreenGpuRenderer) presents only
    // to hand its frame to the GPU. Either way the frame is on the GPU after
    // this, and the recording's and the monitor's reads of it go out.
    if (monitorOnly) {
      // NOTHING TO PRESENT: the window is hidden, and Windows holds a hidden
      // window's presents to about 22 a second, which would hold the desk
      // with it. Direct3D 11 needs no present -- the monitor's readback copies
      // and flushes by itself. SDL's GPU renderer (macOS and Linux) sends its
      // work to the GPU only at a present, so there it presents the hidden
      // window as a stream output does, and the readback follows.
      const char* backend = SDL_GetRendererName(runtime->outputRenderer);
      if (!backend || std::strcmp(backend, "direct3d11") != 0) {
        presentTraced(runtime->outputRenderer, "monitor", outputIndex);
        deckboy::gpu::readbacksAfterPresent(runtime->outputRenderer);
      }
      return;
    }
    if (!screenless || SDL_GetRenderWindow(runtime->outputRenderer) == nullptr) {
      if (!screenless) paceBeforePresent(runtime->outputWindow);
      loopSteps_.begin();
      presentTraced(runtime->outputRenderer, "out", outputIndex);
      loopSteps_.done(screenless ? "a stream's present" : "an output's present");
      if (!screenless) noteOutputPresentForGate(*runtime);
      deckboy::gpu::readbacksAfterPresent(runtime->outputRenderer);
      if (!screenless) serviceOutputOnTop(outputIndex, *runtime);
    }
    recordOutputFramePresented(outputIndex);
    // WHERE AN OUTPUT FRAME'S TIME GOES, under DECKBOY_UI_PROFILE: composite,
    // the control monitor's tap, the sends, the present.
    if (uiProfileEnabled_) {
      const Uint64 endNs = SDL_GetTicksNS();
      const double totalMs = static_cast<double>(endNs - outputPassStartNs) / 1.0e6;
      if (totalMs > uiProfileSlowFrameMs_ * 0.6) {
        std::ostringstream line;
        line << std::fixed << std::setprecision(2) << "output " << (outputIndex + 1)
             << " pass=" << totalMs << "ms composite+egress="
             << static_cast<double>(beforeTapNs - outputPassStartNs) / 1.0e6
             << "ms tap+sends=" << static_cast<double>(afterTapNs - beforeTapNs) / 1.0e6
             << "ms present=" << static_cast<double>(endNs - afterTapNs) / 1.0e6 << "ms";
        uiProfileLog(line.str());
      }
    }
  }
