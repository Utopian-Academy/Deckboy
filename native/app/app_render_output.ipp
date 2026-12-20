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

  // ══ PRESENTER VIEW ═══════════════════════════════════════════════════════
  //
  // What the person running the show needs, on a screen the audience cannot
  // see: the slide that is up, the one before it, the one after it, the notes
  // for the one that is up, and the time.
  //
  // It is an OUTPUT rather than a second control window, which means it
  // inherits the display picker, fullscreen, arming and disarming, and the
  // health reporting -- all of which a presenter screen needs and none of
  // which had to be written again. Put programme on the projector and the
  // presenter view on the laptop, exactly as a slide deck does it.
  //
  // EVERY PART OF IT IS THE OPERATOR'S TO SET: three layouts, each panel
  // switchable on its own, the three colours, and the size of the notes. A
  // presenter screen is usually somebody else's laptop in somebody else's
  // room, and "can you make the notes bigger" is a request that arrives four
  // minutes before doors.
  //
  // The CURRENT picture is drawn by the ordinary layer path into a smaller
  // rect, so it is the real live frame with the cue's own geometry and
  // effects -- not an approximation of it. PREVIOUS and NEXT come from the
  // same thumbnail cache the playlist rows use, so they cost nothing extra.

  // The five colours a presenter screen draws with, from the three the
  // operator chose. The two derived ones are MIXES TOWARDS THE BACKGROUND
  // rather than fixed greys: on a white presenter screen the soft ink has to
  // get darker and on a black one lighter, and one fixed grey disappears on
  // whichever of the two it was not chosen for.
  struct PresenterInk {
    SDL_Color background {12, 14, 12, 255};
    SDL_Color ink {232, 240, 228, 255};
    SDL_Color soft {150, 168, 148, 255};
    SDL_Color accent {143, 191, 96, 255};
    SDL_Color rule {52, 62, 52, 255};
  };

  static SDL_Color presenterMix(SDL_Color a, SDL_Color b, double t) {
    const auto channel = [t](std::uint8_t from, std::uint8_t to) {
      return static_cast<std::uint8_t>(
        std::clamp<long>(std::lround(from + (to - from) * t), 0, 255));
    };
    return SDL_Color {channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b), 255};
  }

  static PresenterInk presenterInkFor(const OutputTarget::PresenterOptions& opt) {
    PresenterInk screen;
    // An unreadable presenter screen is worse than a plain one, so a colour
    // that does not parse keeps the default rather than becoming black.
    if (const auto c = tryParseColor(opt.background)) screen.background = *c;
    if (const auto c = tryParseColor(opt.ink)) screen.ink = *c;
    if (const auto c = tryParseColor(opt.accent)) screen.accent = *c;
    screen.soft = presenterMix(screen.ink, screen.background, 0.42);
    screen.rule = presenterMix(screen.ink, screen.background, 0.80);
    return screen;
  }

  // ── WHERE THE FOUR PANELS GO ─────────────────────────────────────────────
  //
  // Everything below produces the same thing -- four rectangles -- and the
  // drawing code takes them without caring which route they came by. The three
  // named layouts REFLOW: switch a panel off and the others take its room,
  // which is what you want from a preset. A custom layout does not reflow,
  // because it is the arrangement somebody chose and rearranging it under them
  // would be a bug rather than a courtesy.
  struct PresenterPlacement {
    SDL_Rect live {0, 0, 0, 0};
    SDL_Rect previous {0, 0, 0, 0};
    SDL_Rect next {0, 0, 0, 0};
    SDL_Rect notes {0, 0, 0, 0};
  };

  // One panel's place as fractions of the body, which is how a custom layout is
  // stored: a layout laid out on a 1080 laptop is then the same shape on the 4K
  // screen it ends up on.
  struct PresenterFrac {
    double x = 0.0, y = 0.0, w = 0.0, h = 0.0;
    bool valid() const { return w > 0.001 && h > 0.001; }
  };

  struct PresenterFracs {
    PresenterFrac live, previous, next, notes;
  };

  // "live:0,0,0.72,0.68|prev:0.74,0,0.26,0.33|next:...|notes:..."
  static PresenterFracs parsePresenterLayout(const std::string& text) {
    PresenterFracs out;
    std::size_t at = 0;
    while (at < text.size()) {
      const std::size_t bar = text.find('|', at);
      const std::string chunk =
        text.substr(at, bar == std::string::npos ? std::string::npos : bar - at);
      at = (bar == std::string::npos) ? text.size() : bar + 1;
      const std::size_t colon = chunk.find(':');
      if (colon == std::string::npos) continue;
      const std::string name = trim(chunk.substr(0, colon));
      double v[4] = {0, 0, 0, 0};
      int count = 0;
      std::size_t from = colon + 1;
      while (count < 4 && from <= chunk.size()) {
        const std::size_t comma = chunk.find(',', from);
        const std::string field = chunk.substr(
          from, comma == std::string::npos ? std::string::npos : comma - from);
        try {
          v[count++] = std::stod(trim(field));
        } catch (...) {
          break;
        }
        if (comma == std::string::npos) break;
        from = comma + 1;
      }
      if (count < 4) continue;
      // Clamped on the way in, not on the way out: a layout that puts a panel
      // off the screen is unrecoverable from the presenter screen itself,
      // which is often the only one anybody is looking at.
      PresenterFrac frac {std::clamp(v[0], 0.0, 0.98), std::clamp(v[1], 0.0, 0.98),
                          std::clamp(v[2], 0.02, 1.0), std::clamp(v[3], 0.02, 1.0)};
      frac.w = std::min(frac.w, 1.0 - frac.x);
      frac.h = std::min(frac.h, 1.0 - frac.y);
      if (name == "live") out.live = frac;
      else if (name == "prev" || name == "previous") out.previous = frac;
      else if (name == "next") out.next = frac;
      else if (name == "notes") out.notes = frac;
    }
    return out;
  }

  static std::string formatPresenterLayout(const PresenterFracs& f) {
    auto one = [](const char* name, const PresenterFrac& r) {
      char buf[96];
      std::snprintf(buf, sizeof(buf), "%s:%.4g,%.4g,%.4g,%.4g", name, r.x, r.y,
                    r.w, r.h);
      return std::string(buf);
    };
    std::string out;
    if (f.live.valid()) out += one("live", f.live);
    if (f.previous.valid()) out += (out.empty() ? "" : "|") + one("prev", f.previous);
    if (f.next.valid()) out += (out.empty() ? "" : "|") + one("next", f.next);
    if (f.notes.valid()) out += (out.empty() ? "" : "|") + one("notes", f.notes);
    return out;
  }

  // Fractions back to pixels, inset by the padding so neighbouring panels do
  // not touch. A fraction that rounds to nothing comes back empty rather than
  // one pixel wide, so the drawing code's "is this panel here?" test is the
  // same for hidden and for vanishingly small.
  static SDL_Rect presenterFracToRect(const PresenterFrac& f, const SDL_Rect& body,
                                      int pad) {
    if (!f.valid()) return SDL_Rect {0, 0, 0, 0};
    const int x = body.x + static_cast<int>(std::lround(f.x * body.w));
    const int y = body.y + static_cast<int>(std::lround(f.y * body.h));
    const int w = static_cast<int>(std::lround(f.w * body.w)) - pad;
    const int h = static_cast<int>(std::lround(f.h * body.h)) - pad;
    if (w < 16 || h < 16) return SDL_Rect {0, 0, 0, 0};
    return SDL_Rect {x, y, w, h};
  }

  // What a named layout looks like, BEFORE anything is switched off. These are
  // also what "copy the current layout" hands the operator to start editing
  // from, which is why they live here as data rather than as arithmetic
  // scattered through the drawing code.
  static PresenterFracs presenterPresetFracs(const std::string& layout) {
    PresenterFracs f;
    if (layout == "filmstrip") {
      f.previous = {0.00, 0.00, 0.26, 0.44};
      f.live     = {0.27, 0.00, 0.46, 0.44};
      f.next     = {0.74, 0.00, 0.26, 0.44};
      f.notes    = {0.00, 0.45, 1.00, 0.55};
    } else if (layout == "notes") {
      f.previous = {0.00, 0.00, 0.26, 0.23};
      f.live     = {0.27, 0.00, 0.46, 0.23};
      f.next     = {0.74, 0.00, 0.26, 0.23};
      f.notes    = {0.00, 0.24, 1.00, 0.76};
    } else {                                   // wide, and anything unknown
      f.live     = {0.00, 0.00, 0.72, 0.68};
      f.previous = {0.73, 0.00, 0.27, 0.33};
      f.next     = {0.73, 0.34, 0.27, 0.34};
      f.notes    = {0.00, 0.70, 1.00, 0.30};
    }
    return f;
  }

  // A rounded card. There is no rounded-rect primitive in the renderer and one
  // is not worth adding for this: a radius's worth of one-pixel bands, each
  // inset by the corner circle's own width at that row, draws it exactly.
  static void presenterRounded(SDL_Renderer* ren, const SDL_Rect& box, int radius,
                               SDL_Color color) {
    const int r = std::clamp(radius, 0, std::min(box.w, box.h) / 2);
    if (r <= 0) {
      Primitives::fillRect(ren, box, color);
      return;
    }
    Primitives::fillRect(ren, SDL_Rect {box.x, box.y + r, box.w, box.h - r * 2},
                         color);
    for (int i = 0; i < r; ++i) {
      const double dy = r - i - 0.5;
      const int inset = r - static_cast<int>(std::lround(
        std::sqrt(std::max(0.0, static_cast<double>(r) * r - dy * dy))));
      Primitives::fillRect(ren, SDL_Rect {box.x + inset, box.y + i,
                                          box.w - inset * 2, 1}, color);
      Primitives::fillRect(ren, SDL_Rect {box.x + inset, box.y + box.h - 1 - i,
                                          box.w - inset * 2, 1}, color);
    }
  }

  // A caption in a soft pill rather than bare text on the background. It costs
  // nothing, it groups the label with the thing it names, and it is the one
  // place on this screen where the accent colour earns its keep.
  SDL_Rect presenterPill(SDL_Renderer* ren, const SDL_Rect& at,
                         const std::string& text, TTF_Font* font,
                         SDL_Color fill, SDL_Color ink) {
    const int padX = std::max(4, at.h / 3);
    // The label helper insets the rect it is given before it measures, so the
    // pill is grown by that inset as well -- sized to the text alone, the
    // longest caption ("PREVIOUS") came out as "PREVIO...".
    const SDL_Rect probe {at.x, at.y, measuredTextWidth(font, text) + padX * 2, at.h};
    const int inset = std::max(0, probe.w - safeTextRect(probe).w);
    const int width = std::min(at.w, probe.w + inset);
    const SDL_Rect pill {at.x, at.y, std::max(8, width), at.h};
    presenterRounded(ren, pill, at.h / 2, fill);
    drawCenteredTextSafe(ren, font, pill, text, ink);
    return pill;
  }

  // Where the speaker is in the deck, as the slides themselves.
  //
  // The same little cards the slide importer fills in, for the same reason:
  // "42 of 109" is a fact you have to do arithmetic on, and a row with a lit
  // card two-thirds along is one you read at a glance from a lectern. Sampled
  // to whatever fits, so a hundred-slide deck does not become a row of
  // one-pixel slivers.
  void presenterDeckStrip(SDL_Renderer* ren, const SDL_Rect& bar, int liveIndex,
                          int total, const PresenterInk& screen) {
    if (bar.w <= 0 || bar.h <= 0 || total <= 0) {
      return;
    }
    const int gap = std::max(2, bar.h / 5);
    const int cardH = std::max(4, bar.h);
    const int cardW = std::max(6, (cardH * 4) / 3);
    const int cards = std::clamp((bar.w + gap) / (cardW + gap), 1, total);
    const int rowW = cards * cardW + (cards - 1) * gap;
    const int x0 = bar.x + (bar.w - rowW) / 2;
    // Which card stands for the live cue: its position in the deck, scaled
    // into the row. With one card per cue this is the identity.
    const int lit = (total <= 1) ? 0
      : std::clamp((liveIndex * (cards - 1)) / std::max(1, total - 1), 0, cards - 1);
    for (int i = 0; i < cards; ++i) {
      const SDL_Rect card {x0 + i * (cardW + gap), bar.y, cardW, cardH};
      if (i == lit) {
        presenterRounded(ren, card, std::max(1, cardH / 4), screen.accent);
      } else if (i < lit) {
        presenterRounded(ren, card, std::max(1, cardH / 4), screen.rule);
      } else {
        presenterRounded(ren, card, std::max(1, cardH / 4),
                         presenterMix(screen.rule, screen.background, 0.55));
      }
    }
  }

  // Split a row between the pictures that are switched on, giving the live one
  // the larger share. A slot that is off comes back zero-width, and the last
  // slot on the row absorbs the rounding so the right edge always lands on the
  // right edge.
  static void presenterSplitRow(const SDL_Rect& strip, int gap, bool wantPrev,
                                bool wantNext, double liveWeight, SDL_Rect& prev,
                                SDL_Rect& live, SDL_Rect& next) {
    prev = live = next = SDL_Rect {0, 0, 0, 0};
    const double weight =
      (wantPrev ? 1.0 : 0.0) + liveWeight + (wantNext ? 1.0 : 0.0);
    const int gaps = (wantPrev ? 1 : 0) + (wantNext ? 1 : 0);
    const int usable = std::max(1, strip.w - gap * gaps);
    int x = strip.x;
    if (wantPrev) {
      prev = SDL_Rect {x, strip.y, static_cast<int>(std::lround(usable / weight)),
                       strip.h};
      x += prev.w + gap;
    }
    live = SDL_Rect {x, strip.y,
                     static_cast<int>(std::lround(usable * liveWeight / weight)),
                     strip.h};
    if (wantNext) {
      x += live.w + gap;
      next = SDL_Rect {x, strip.y, std::max(1, strip.x + strip.w - x), strip.h};
    } else {
      live.w = std::max(1, strip.x + strip.w - live.x);
    }
  }

  // A cue's still from the thumbnail cache, letterboxed into `picture` on an
  // output. False when there is no still yet, and then one is asked for --
  // through the queue the playlist rows use, one request a frame, so a
  // presenter screen or a multiview NEXT window is never left waiting for the
  // playlist to happen to draw that row.
  bool drawCueStillOnOutput(OutputRuntime& runtime, const Cue& cue, int deckIndex, int cueIndex,
                            const SDL_Rect& picture, const char* bridgeName) {
    SDL_Renderer* ren = runtime.outputRenderer;
    // THE SAME CACHE THE PLAYLIST ROWS USE, and under the same lock -- it is
    // filled by a decode running on another thread.
    const std::string key = cueVisualCacheKey(cue);
    {
      std::lock_guard<std::mutex> lk(thumbnailMutex_);
      const auto found = selectedThumbnailCache_.find(key);
      if (found != selectedThumbnailCache_.end() && !found->second.pixels.empty()) {
        const DecodedFrame& thumb = found->second;
        SDL_Texture* tex = ensureOverlayBridgeTexture(runtime, bridgeName,
                                                      thumb.width, thumb.height,
                                                      sdlPixelFormat(thumb.format));
        if (tex) {
          SDL_UpdateTexture(tex, nullptr, thumb.pixels.data(), thumb.width * 4);
          const double k = std::min(static_cast<double>(picture.w) / thumb.width,
                                    static_cast<double>(picture.h) / thumb.height);
          const SDL_Rect dst {
            picture.x + static_cast<int>((picture.w - thumb.width * k) / 2),
            picture.y + static_cast<int>((picture.h - thumb.height * k) / 2),
            std::max(1, static_cast<int>(thumb.width * k)),
            std::max(1, static_cast<int>(thumb.height * k))};
          SDL_RenderTexture(ren, tex, nullptr, &dst);
          return true;
        }
      }
    }
    wantCueStill(key, deckIndex, cueIndex);
    return false;
  }

  // Ask for a still of one cue, unless another request is already waiting.
  void wantCueStill(const std::string& key, int deckIndex, int cueIndex) {
    if (deckIsPhone(deckIndex)) return;   // its media is on the phone
    if (rowThumbWantedKey_.empty() && deckIndex >= 0 && cueIndex >= 0) {
      rowThumbWantedKey_ = key;
      rowThumbWantedDeck_ = deckIndex;
      rowThumbWantedCue_ = cueIndex;
    }
  }

  // One still on the presenter screen: a caption, the picture letterboxed so
  // the slide keeps its own shape, and the cue's number and name under it.
  void presenterSlot(OutputRuntime& runtime, const SDL_Rect& box,
                     const std::string& caption, const Cue* cue, int deckIndex,
                     int cueIndex, const PresenterInk& screen, TTF_Font* font,
                     const char* bridgeName, const char* emptyText) {
    if (box.w <= 0 || box.h <= 0) {
      return;
    }
    SDL_Renderer* ren = runtime.outputRenderer;
    const int labelH = std::max(12, textLineHeight(font));
    const SDL_Rect picture {box.x, box.y + labelH, box.w,
                            std::max(16, box.h - labelH * 2)};
    const int radius = std::max(2, labelH / 2);
    presenterPill(ren, SDL_Rect {box.x, box.y, box.w, labelH}, caption, font,
                  presenterMix(screen.rule, screen.background, 0.35), screen.soft);
    // A card, not a hole: the mount is rounded and the picture sits on it, so
    // an empty slot still reads as somewhere a slide goes.
    presenterRounded(ren, picture, radius,
                     presenterMix(screen.rule, screen.background, 0.25));
    const SDL_Rect inner {picture.x + 2, picture.y + 2, std::max(1, picture.w - 4),
                          std::max(1, picture.h - 4)};
    presenterRounded(ren, inner, std::max(1, radius - 1), SDL_Color {0, 0, 0, 255});
    if (!cue) {
      drawCenteredTextSafe(ren, font, picture, emptyText, screen.soft);
      return;
    }
    // Said out loud while it is on its way, because "no preview yet" and "no
    // such slide" are different facts and an empty black box reports them
    // identically.
    if (!drawCueStillOnOutput(runtime, *cue, deckIndex, cueIndex, picture, bridgeName)) {
      drawCenteredTextSafe(ren, font, picture, "preview pending", screen.soft);
    }
    // The cue's name is the show's, not the desk's: never through the cypher.
    drawTextSafe(ren, font,
                 SDL_Rect {box.x + labelH / 2, picture.y + picture.h, box.w, labelH},
                 cueDisplayToken(*cue, cueIndex) + "  " + cue->name, screen.ink,
                 /*localise=*/false);
  }

  // The notes panel: a SCROLLING DOCUMENT, including builds.
  //
  // A cue's notes split on a line of exactly "---". The pane shows every part
  // up to the one being spoken, the current one in full ink and the parts
  // already said dimmed, and scrolls to keep the speaker's place. That makes
  // it a note SCROLL rather than a note switch: what has already been said
  // stays in front of them, which is how a lectern works.
  //
  // The scroll is in PIXELS and EASED. It used to stop at a line boundary with
  // a "... more below" marker, which named the problem instead of solving it --
  // the words the speaker still had to say were three lines under the bottom of
  // the panel and nothing could reach them. Now the clicker scrolls, and the
  // text glides under the eye rather than being replaced by different text.
  void presenterNotes(SDL_Renderer* ren, const SDL_Rect& box, const Cue* cue,
                      int deckIndex, const PresenterInk& screen,
                      TTF_Font* headFont, TTF_Font* bodyFont) {
    if (box.w <= 0 || box.h <= 0) {
      return;
    }
    const int headH = std::max(12, textLineHeight(headFont));
    const std::vector<std::string> parts =
      noteBuildParts(cue ? cue->notes : std::string());
    const int step = std::clamp(presenterNoteStepFor(deckIndex), 0,
                                std::max(0, static_cast<int>(parts.size()) - 1));

    // The heading, and the builds as DOTS -- filled for said, ringed for the
    // one being said, hollow for still to come. "build 3 of 4" is a fact to do
    // arithmetic on; four dots is one you read.
    const SDL_Rect headRect {box.x, box.y, box.w, headH};
    const SDL_Rect pill = presenterPill(
      ren, headRect, "NOTES", headFont,
      presenterMix(screen.rule, screen.background, 0.35), screen.soft);
    if (parts.size() > 1) {
      const int dot = std::max(4, headH / 3);
      const int gap = std::max(2, dot / 2);
      int dx = pill.x + pill.w + dot;
      for (std::size_t i = 0; i < parts.size() && dx + dot < box.x + box.w; ++i) {
        const SDL_Rect at {dx, box.y + (headH - dot) / 2, dot, dot};
        const int part = static_cast<int>(i);
        if (part == step) {
          presenterRounded(ren,
                           SDL_Rect {at.x - gap / 2, at.y - gap / 2,
                                     dot + gap, dot + gap},
                           (dot + gap) / 2, screen.accent);
        } else {
          presenterRounded(ren, at, dot / 2,
                           part < step
                             ? screen.soft
                             : presenterMix(screen.rule, screen.background, 0.4));
        }
        dx += dot + gap * 2;
      }
    }

    const int textY = box.y + headH + headH / 3;
    const SDL_Rect text {box.x, textY, box.w,
                         std::max(16, box.y + box.h - textY)};
    const int lineH = std::max(14, textLineHeight(bodyFont));
    if (!cue || cue->notes.empty()) {
      presenterNoteMetrics_[deckIndex] = PresenterNoteMetrics {};
      drawTextSafe(ren, bodyFont, SDL_Rect {text.x, text.y, text.w, lineH},
                   cue ? "(no notes for this cue)" : "", screen.soft);
      return;
    }

    // Wrapped on spaces here: the shared text helpers draw exactly one line,
    // and a presenter's notes are the one thing on this screen that is prose
    // rather than a label.
    //
    // MEASURED AGAINST THE RECT THE TEXT ACTUALLY GETS. drawTextSafe insets
    // through safeTextRect before drawing, so a line wrapped to the full box
    // width is a few pixels too long and comes back ellipsized -- the wrap and
    // the draw have to agree about what "fits" or every long line loses its
    // last word to an ellipsis.
    const int wrapW = std::max(
      16, safeTextRect(SDL_Rect {text.x, text.y, text.w, lineH}).w);
    struct NoteLine {
      std::string text;
      bool current = false;
    };
    std::vector<NoteLine> lines;
    int currentFirst = 0;
    for (int part = 0; part <= step; ++part) {
      const bool isCurrent = (part == step);
      if (isCurrent) {
        currentFirst = static_cast<int>(lines.size());
      }
      if (part > 0) {
        lines.push_back(NoteLine {std::string(), isCurrent});
      }
      std::istringstream paragraphs(parts[static_cast<std::size_t>(part)]);
      std::string paragraph;
      while (std::getline(paragraphs, paragraph)) {
        std::istringstream words(paragraph);
        std::string word;
        std::string line;
        while (words >> word) {
          const std::string attempt = line.empty() ? word : (line + " " + word);
          if (measuredTextWidth(bodyFont, attempt) > wrapW && !line.empty()) {
            lines.push_back(NoteLine {line, isCurrent});
            line = word;
          } else {
            line = attempt;
          }
        }
        lines.push_back(NoteLine {line, isCurrent});
      }
    }

    // PUBLISHED FOR THE TRANSPORT. The wrap depends on the font and the box,
    // so only the renderer can say how many lines there are or how many fit,
    // and the clicker needs both to know whether "forward" means scroll this
    // build or move to the next one.
    const int rows = std::max(1, text.h / lineH);
    presenterNoteMetrics_[deckIndex] =
      PresenterNoteMetrics {static_cast<int>(lines.size()), rows, currentFirst};

    // Eased in real time, so the speed is the same whatever the frame rate.
    const double target =
      static_cast<double>(presenterNoteTopRow(deckIndex)) * lineH;
    double& scroll = presenterNoteScroll_[deckIndex];
    Uint64& clock = presenterNoteScrollClock_[deckIndex];
    if (clock == 0) {
      scroll = target;                     // first frame: start where we are
    } else if (animationNow_ > clock) {
      const double dt = static_cast<double>(animationNow_ - clock) / 1000.0;
      // A ten-per-second exponential: about a fifth of a second to cross most
      // of the gap, which reads as "it moved" rather than as an animation to
      // sit through. Snapped at the end so it does not creep for ever.
      scroll += (target - scroll) * (1.0 - std::exp(-10.0 * std::min(dt, 0.25)));
      if (std::fabs(target - scroll) < 0.5) {
        scroll = target;
      }
    }
    clock = animationNow_;

    // Clipped, because a scrolling document has rows half in and half out.
    SDL_Rect previousClip {};
    const bool hadClip = SDL_RenderClipEnabled(ren) == true;
    if (hadClip) {
      SDL_GetRenderClipRect(ren, &previousClip);
    }
    SDL_SetRenderClipRect(ren, &text);
    const int firstRow = std::max(0, static_cast<int>(scroll / lineH) - 1);
    const int lastRow = std::min(static_cast<int>(lines.size()),
                                 firstRow + rows + 3);
    for (int row = firstRow; row < lastRow; ++row) {
      const NoteLine& line = lines[static_cast<std::size_t>(row)];
      if (line.text.empty()) {
        continue;
      }
      const int y = text.y + static_cast<int>(std::lround(row * lineH - scroll));
      drawTextSafe(ren, bodyFont, SDL_Rect {text.x, y, text.w, lineH}, line.text,
                   line.current ? screen.ink : screen.soft, /*localise=*/false);
    }
    if (hadClip) {
      SDL_SetRenderClipRect(ren, &previousClip);
    } else {
      SDL_SetRenderClipRect(ren, nullptr);
    }

    // A soft fade at whichever edge still has text beyond it, instead of a line
    // of words saying so. It costs no row, it cannot be mistaken for part of
    // the note, and it goes on meaning the same thing while the text is moving.
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    const int fadeH = std::max(6, lineH);
    const int bands = 10;
    const int bandH = std::max(1, fadeH / bands);
    const bool fadeTop = scroll > 0.5;
    const bool fadeBottom = presenterNoteMoreBelow(deckIndex);
    for (int i = 0; i < bands; ++i) {
      if (fadeTop) {
        SDL_SetRenderDrawColor(
          ren, screen.background.r, screen.background.g, screen.background.b,
          static_cast<std::uint8_t>(std::lround(
            (1.0 - static_cast<double>(i) / bands) * 235.0)));
        const SDL_FRect top {static_cast<float>(text.x),
                             static_cast<float>(text.y + i * bandH),
                             static_cast<float>(text.w),
                             static_cast<float>(bandH)};
        SDL_RenderFillRect(ren, &top);
      }
      if (fadeBottom) {
        SDL_SetRenderDrawColor(
          ren, screen.background.r, screen.background.g, screen.background.b,
          static_cast<std::uint8_t>(std::lround(
            (static_cast<double>(i + 1) / bands) * 235.0)));
        const SDL_FRect bottom {
          static_cast<float>(text.x),
          static_cast<float>(text.y + text.h - fadeH + i * bandH),
          static_cast<float>(text.w), static_cast<float>(bandH)};
        SDL_RenderFillRect(ren, &bottom);
      }
    }
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
  }

  void renderPresenterView(int outputIndex, int deckIndex, const SDL_Rect& bounds) {
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputRenderer) return;
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) return;
    if (deckIndex < 0 || deckIndex >= static_cast<int>(project_.decks.size())) return;
    SDL_Renderer* ren = runtime->outputRenderer;
    const Deck& deck = project_.decks[deckIndex];
    const OutputTarget::PresenterOptions& opt =
      project_.outputs[static_cast<std::size_t>(outputIndex)].presenter;
    const PresenterInk screen = presenterInkFor(opt);

    SDL_SetRenderDrawColor(ren, screen.background.r, screen.background.g,
                           screen.background.b, 255);
    SDL_RenderClear(ren);

    // Sized from the WINDOW, not from the operator's UI scale: this screen is
    // usually a different size from theirs and is read from further away.
    const int pad = std::max(8, bounds.w / 80);
    const int headerH = std::max(28, bounds.h / 14);
    const int footerH = opt.showTimers ? std::max(24, bounds.h / 18) : 0;
    auto pick = [this](TTF_Font* base, int size) {
      TTF_Font* sized = fontAtSize(base, size);
      return sized ? sized : base;
    };
    TTF_Font* titleFont = pick(fontBase_, std::clamp(bounds.h / 26, 12, 72));
    TTF_Font* labelFont = pick(fontSmall_, std::clamp(bounds.h / 46, 10, 36));
    // The notes size is the operator's, against the screen rather than against
    // the interface -- 1.0 is already comfortable from a lectern and most
    // people want more.
    TTF_Font* notesFont = pick(
      fontBase_, std::clamp(static_cast<int>(std::lround(bounds.h / 38.0 *
                                                         opt.notesScale)),
                            11, 96));

    const Cue* liveCue = activeCuePtr(deckIndex);
    const int nextIndex = nextCueIndexForDeck(deckIndex);
    const Cue* nextCue = (nextIndex >= 0 && nextIndex < static_cast<int>(deck.cues.size()))
                           ? &deck.cues[static_cast<std::size_t>(nextIndex)] : nullptr;
    const int prevIndex = presenterPreviousCueIndex(deckIndex);
    const Cue* prevCue = (prevIndex >= 0 && prevIndex < static_cast<int>(deck.cues.size()))
                           ? &deck.cues[static_cast<std::size_t>(prevIndex)] : nullptr;

    // ── header: what is live, and the time of day ────────────────────────
    {
      const SDL_Rect header {bounds.x + pad, bounds.y + pad, bounds.w - pad * 2,
                             headerH};
      int titleW = header.w;
      if (opt.showClock) {
        const std::time_t now = std::time(nullptr);
        std::tm local {};
#ifdef _WIN32
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        char clock[16];
        std::snprintf(clock, sizeof(clock), "%02d:%02d:%02d", local.tm_hour,
                      local.tm_min, local.tm_sec);
        const int clockW = std::max(headerH * 3, bounds.w / 6);
        drawTextSafe(ren, titleFont,
                     SDL_Rect {header.x + header.w - clockW, header.y, clockW,
                               header.h},
                     clock, screen.soft);
        titleW = header.w - clockW - pad;
      }
      // A live cue's name is the show's and is drawn as typed; the
      // placeholder is the desk's and is translated like any label.
      const std::string title =
        liveCue ? (cueDisplayToken(*liveCue, deck.activeIndex) + "   " + liveCue->name)
                : std::string("- nothing live -");
      drawTextSafe(ren, titleFont,
                   SDL_Rect {header.x, header.y, std::max(1, titleW), header.h},
                   title, screen.ink, /*localise=*/liveCue == nullptr);
    }

    // ── body: where each panel goes, per layout ──────────────────────────
    const int bodyLeft = bounds.x + pad;
    const int bodyW = bounds.w - pad * 2;
    const int bodyTop = bounds.y + pad + headerH + pad;
    const int bodyBottom =
      bounds.y + bounds.h - pad - (footerH > 0 ? footerH + pad : 0);
    const int bodyH = std::max(80, bodyBottom - bodyTop);

    SDL_Rect liveBox {}, prevBox {}, nextBox {}, notesBox {};
    // HOW MUCH OF THE SCREEN THE WORDS GET. Each layout has its own sensible
    // share and this scales it, so "give the notes more room" is one control
    // rather than a choice between three fixed arrangements. Past 1.0 -- and
    // with the pictures switched off -- the notes take the lot, which is what
    // somebody reading a long script from a lectern actually wants.
    const bool anyPicture = opt.showLive || opt.showPrevious || opt.showNext;
    auto notesHeightFrom = [&](double baseShare) {
      if (!opt.showNotes) return 0;
      if (!anyPicture) return bodyH;
      const double share = std::clamp(baseShare * opt.notesShare, 0.05, 0.92);
      return std::clamp(static_cast<int>(std::lround(bodyH * share)),
                        std::max(32, bodyH / 12), bodyH - std::max(48, bodyH / 8));
    };

    if (opt.layout == "custom" && !opt.customLayout.empty()) {
      // EXACTLY WHERE THEY WERE PUT. No reflow, no share: those are what the
      // presets do for somebody who has not arranged the screen themselves,
      // and applying them here would move panels the operator had placed.
      // Switching a panel off leaves its space empty, which is the honest
      // result of switching a panel off in a layout you laid out.
      const SDL_Rect body {bodyLeft, bodyTop, bodyW, bodyH};
      const PresenterFracs f = parsePresenterLayout(opt.customLayout);
      if (opt.showLive) liveBox = presenterFracToRect(f.live, body, pad);
      if (opt.showPrevious) prevBox = presenterFracToRect(f.previous, body, pad);
      if (opt.showNext) nextBox = presenterFracToRect(f.next, body, pad);
      if (opt.showNotes) notesBox = presenterFracToRect(f.notes, body, pad);
    } else if (opt.layout == "filmstrip") {
      // Previous / current / next across the top, notes large below.
      const int notesH = notesHeightFrom(0.55);
      const int stripH = std::max(0, bodyH - notesH - (notesH > 0 ? pad : 0));
      if (stripH > 0 && anyPicture) {
        presenterSplitRow(SDL_Rect {bodyLeft, bodyTop, bodyW, stripH}, pad,
                          opt.showPrevious, opt.showNext, opt.showLive ? 1.8 : 0.0,
                          prevBox, liveBox, nextBox);
      }
      if (notesH > 0) {
        notesBox = SDL_Rect {bodyLeft, bodyTop + stripH + (stripH > 0 ? pad : 0),
                             bodyW, notesH};
      }
    } else if (opt.layout == "notes") {
      // Notes dominate; the pictures ride a thin strip on top.
      const int notesH = notesHeightFrom(0.76);
      const int stripH = std::max(0, bodyH - notesH - (notesH > 0 ? pad : 0));
      if (stripH > 0 && anyPicture) {
        presenterSplitRow(SDL_Rect {bodyLeft, bodyTop, bodyW, stripH}, pad,
                          opt.showPrevious, opt.showNext, opt.showLive ? 1.35 : 0.0,
                          prevBox, liveBox, nextBox);
      }
      if (notesH > 0) {
        notesBox = SDL_Rect {bodyLeft, bodyTop + stripH + (stripH > 0 ? pad : 0),
                             bodyW, notesH};
      }
    } else {
      // "wide", and anything unrecognised: current large on the left, the
      // other two stacked beside it, notes across the bottom.
      const int notesH = notesHeightFrom(0.30);
      const int picsH = std::max(0, bodyH - notesH - (notesH > 0 ? pad : 0));
      if (picsH > 0 && anyPicture) {
        const bool side = opt.showPrevious || opt.showNext;
        // With the live picture off there is no "large one", so the two
        // remaining slides share the row instead of hugging one edge.
        if (!opt.showLive) {
          presenterSplitRow(SDL_Rect {bodyLeft, bodyTop, bodyW, picsH}, pad,
                            opt.showPrevious, opt.showNext, 0.0, prevBox, liveBox,
                            nextBox);
          liveBox = SDL_Rect {0, 0, 0, 0};
        } else {
          const int sideW = side ? std::max(120, (bodyW * 26) / 100) : 0;
          liveBox = SDL_Rect {bodyLeft, bodyTop,
                              std::max(80, bodyW - sideW - (side ? pad : 0)), picsH};
          if (side) {
            const int sideX = bodyLeft + bodyW - sideW;
            if (opt.showPrevious && opt.showNext) {
              const int half = std::max(40, (picsH - pad) / 2);
              prevBox = SDL_Rect {sideX, bodyTop, sideW, half};
              nextBox = SDL_Rect {sideX, bodyTop + half + pad, sideW,
                                  std::max(40, picsH - half - pad)};
            } else if (opt.showPrevious) {
              prevBox = SDL_Rect {sideX, bodyTop, sideW, picsH};
            } else {
              nextBox = SDL_Rect {sideX, bodyTop, sideW, picsH};
            }
          }
        }
      }
      if (notesH > 0) {
        notesBox = SDL_Rect {bodyLeft, bodyTop + picsH + (picsH > 0 ? pad : 0),
                             bodyW, notesH};
      }
    }

    // ── the live picture, through the ordinary layer path ────────────────
    if (opt.showLive && liveBox.w > 0 && liveBox.h > 0) {
      const int labelH = std::max(12, textLineHeight(labelFont));
      const SDL_Rect picture {liveBox.x, liveBox.y + labelH, liveBox.w,
                              std::max(16, liveBox.h - labelH)};
      presenterPill(ren, SDL_Rect {liveBox.x, liveBox.y, liveBox.w, labelH},
                    "LIVE", labelFont, screen.accent,
                    presenterMix(screen.accent, screen.background, 0.86));
      const int radius = std::max(2, labelH / 2);
      presenterRounded(ren, picture, radius, screen.accent);
      const SDL_Rect inner {picture.x + 2, picture.y + 2,
                            std::max(1, picture.w - 4), std::max(1, picture.h - 4)};
      presenterRounded(ren, inner, std::max(1, radius - 1),
                       SDL_Color {0, 0, 0, 255});
      renderDeckWithTransitionIntoOutput(outputIndex, deckIndex, inner);
    }
    presenterSlot(*runtime, prevBox, "PREVIOUS", prevCue, deckIndex, prevIndex,
                  screen, labelFont, "presenter_prev", "nothing before this");
    presenterSlot(*runtime, nextBox, "NEXT", nextCue, deckIndex, nextIndex,
                  screen, labelFont, "presenter_next", "end of list");
    if (opt.showNotes) {
      presenterNotes(ren, notesBox, liveCue, deckIndex, screen, labelFont, notesFont);
    }

    // ── footer: where you are in the deck, how long this has been up ─────
    if (footerH > 0) {
      const SDL_Rect footer {bodyLeft, bounds.y + bounds.h - footerH - pad, bodyW,
                             footerH};
      std::string left = "--:--";
      std::string right;
      if (const DeckRuntime* rt = runtimeForDeck(deckIndex)) {
        if (rt->mediaEngine) {
          const double pos = rt->mediaEngine->position();
          const double dur = rt->mediaEngine->duration();
          left = "elapsed  " + formatSeconds(pos);
          if (dur > 0.0) {
            right = "remaining  " + formatSeconds(rt->mediaEngine->roomSecondsLeft(dur, pos));
          }
        }
      }
      // What the clicker will do next, when it is going to scroll or reveal
      // rather than change the slide. Nobody should have to find that out by
      // pressing it in front of a room.
      const int builds = presenterBuildsRemaining(deckIndex);
      if (opt.buildsConsumeAdvance && builds > 0) {
        right = std::to_string(builds) + " more before the next cue";
      }
      const int sideW = std::max(uiScaled(90), bodyW / 5);
      drawTextSafe(ren, labelFont,
                   SDL_Rect {footer.x, footer.y, sideW, footer.h}, left,
                   screen.soft);
      if (!right.empty()) {
        drawTextSafe(ren, labelFont,
                     SDL_Rect {footer.x + footer.w - sideW, footer.y, sideW,
                               footer.h},
                     right, screen.soft);
      }
      // The deck itself, between the two readouts: a row of little slides with
      // the live one lit. "42 of 109" is a fact to do arithmetic on; a lit card
      // two-thirds along the row is one you read at a glance from a lectern.
      const int stripH = std::max(4, footer.h / 3);
      presenterDeckStrip(
        ren,
        SDL_Rect {footer.x + sideW + pad, footer.y + (footer.h - stripH) / 2,
                  std::max(1, footer.w - (sideW + pad) * 2), stripH},
        deck.activeIndex, static_cast<int>(deck.cues.size()), screen);
    }
  }

  // ══ PROMPTER ═════════════════════════════════════════════════════════════
  //
  // The talent's screen: the script, very large, scrolling up through a fixed
  // reading line at a pace measured in lines per minute -- and MIRRORED,
  // because a teleprompter's beamsplitter reverses the picture on its way to
  // the reader's eye.
  //
  // An output rather than a cue kind, like the presenter view, and for one
  // reason beyond convenience: prompter text is real typography at whatever
  // size the reader needs, and the engine's frame generators have a three-by-
  // five digit table. A script belongs where the text renderer lives.
  //
  // The script comes from the output's own `script` when it has one, and from
  // the LIVE CUE'S NOTES when it does not -- so a deck-driven show prompts
  // from the same words the presenter view is showing the operator, and a talk
  // with no slides can carry its own.

  // Where the script is scrolled to, per output, in pixels, and when it was
  // last advanced. Per OUTPUT rather than per deck: two prompters on one deck
  // are two readers, and they do not have to be in the same place.
  std::map<int, double> prompterScroll_;
  std::map<int, Uint64> prompterClock_;
  // Jog requests in LINES, waiting for a frame that knows how tall a line is.
  std::map<int, double> prompterJog_;

  double prompterScrollFor(int outputIndex) const {
    const auto at = prompterScroll_.find(outputIndex);
    return at == prompterScroll_.end() ? 0.0 : at->second;
  }

  // The words this output is prompting: its own script, or the live cue's
  // notes when it has none.
  std::string prompterScriptFor(const OutputTarget& output, int deckIndex) const {
    if (!output.prompter.script.empty()) {
      return output.prompter.script;
    }
    const Cue* live = activeCuePtr(deckIndex);
    return live ? live->notes : std::string();
  }

  void renderPrompterView(int outputIndex, int deckIndex, const SDL_Rect& bounds) {
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputRenderer) return;
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) return;
    SDL_Renderer* ren = runtime->outputRenderer;
    const OutputTarget& output = project_.outputs[static_cast<std::size_t>(outputIndex)];
    const OutputTarget::PrompterOptions& opt = output.prompter;

    PresenterInk screen;
    if (const auto c = tryParseColor(opt.background)) screen.background = *c;
    if (const auto c = tryParseColor(opt.ink)) screen.ink = *c;
    if (const auto c = tryParseColor(opt.accent)) screen.accent = *c;
    screen.soft = presenterMix(screen.ink, screen.background, 0.45);
    screen.rule = presenterMix(screen.ink, screen.background, 0.78);

    // MIRRORED OUTPUT IS A FLIP OF THE WHOLE PICTURE, so it is drawn once into
    // a target texture and blitted back reversed. Mirroring each string as it
    // is drawn would reverse the glyphs but not their order, which is not the
    // same thing and is unreadable in the glass.
    const bool mirror = opt.mirrorHorizontal || opt.mirrorVertical;
    SDL_Texture* target = nullptr;
    SDL_Texture* savedTarget = nullptr;
    if (mirror) {
      target = ensureOverlayBridgeTargetTexture(*runtime, "prompter", bounds.w,
                                                bounds.h);
      if (target) {
        savedTarget = SDL_GetRenderTarget(ren);
        SDL_SetRenderTarget(ren, target);
      }
    }
    const SDL_Rect frame = mirror && target
                             ? SDL_Rect {0, 0, bounds.w, bounds.h}
                             : bounds;

    SDL_SetRenderDrawColor(ren, screen.background.r, screen.background.g,
                           screen.background.b, 255);
    SDL_RenderClear(ren);

    // Type sized from the SCREEN, scaled by the reader's own setting. A
    // prompter is read from two or three metres away by somebody who must not
    // look like they are reading, so the default is much larger than anything
    // else in this application.
    auto pick = [this](TTF_Font* base, int size) {
      TTF_Font* sized = fontAtSize(base, size);
      return sized ? sized : base;
    };
    const int pt = std::clamp(
      static_cast<int>(std::lround(frame.h / 18.0 * opt.fontScale)), 12, 200);
    TTF_Font* font = pick(fontBase_, pt);
    const int lineH = std::max(16, textLineHeight(font));
    const int pad = std::max(16, frame.w / 20);
    const SDL_Rect column {frame.x + pad, frame.y, std::max(32, frame.w - pad * 2),
                           frame.h};

    // Wrapped to the column, measured against the rect the text is actually
    // drawn into -- the same inset trap the presenter's notes fell into.
    const int wrapW = std::max(
      16, safeTextRect(SDL_Rect {column.x, column.y, column.w, lineH}).w);
    std::vector<std::string> lines;
    {
      std::istringstream paragraphs(prompterScriptFor(output, deckIndex));
      std::string paragraph;
      while (std::getline(paragraphs, paragraph)) {
        // A line of "---" is a note BUILD separator everywhere else in this
        // application; on a prompter it is simply a break in the script, and
        // showing the dashes would have the reader say them.
        if (trim(paragraph) == "---") {
          lines.push_back(std::string());
          continue;
        }
        std::istringstream words(paragraph);
        std::string word;
        std::string line;
        while (words >> word) {
          const std::string attempt = line.empty() ? word : (line + " " + word);
          if (measuredTextWidth(font, attempt) > wrapW && !line.empty()) {
            lines.push_back(line);
            line = word;
          } else {
            line = attempt;
          }
        }
        lines.push_back(line);
      }
    }

    // ── the pace ────────────────────────────────────────────────────────
    //
    // Lines per minute, not pixels per second: a reading pace belongs to the
    // READER and has to mean the same thing when the type size or the screen
    // changes. Advanced from the wall clock so it is honest at any frame rate.
    const int readingY = frame.y + static_cast<int>(
      std::lround(std::clamp(opt.readingLineFraction, 0.05, 0.95) * frame.h));
    double& scroll = prompterScroll_[outputIndex];
    Uint64& clock = prompterClock_[outputIndex];
    if (clock != 0 && opt.running && animationNow_ > clock) {
      const double dt = static_cast<double>(animationNow_ - clock) / 1000.0;
      scroll += (opt.linesPerMinute / 60.0) * lineH * std::min(dt, 0.5);
    }
    clock = animationNow_;
    // Spend any jog the operator asked for, now that a line has a height.
    if (auto jog = prompterJog_.find(outputIndex); jog != prompterJog_.end()) {
      scroll += jog->second * lineH;
      prompterJog_.erase(jog);
    }
    // Never past the end: the last line comes to REST ON the reading line
    // rather than sailing off above it and leaving the reader looking at an
    // empty screen with no way to tell whether the script had finished or the
    // prompter had broken. One line short of the full height is what parks it
    // there -- the full height scrolls it away.
    const double maxScroll =
      std::max(0.0, (static_cast<double>(lines.size()) - 1.0) * lineH);
    scroll = std::clamp(scroll, 0.0, maxScroll);

    // ── the script ──────────────────────────────────────────────────────
    SDL_Rect previousClip {};
    const bool hadClip = SDL_RenderClipEnabled(ren) == true;
    if (hadClip) SDL_GetRenderClipRect(ren, &previousClip);
    SDL_SetRenderClipRect(ren, &frame);
    const int firstRow = std::max(
      0, static_cast<int>((scroll - (readingY - frame.y)) / lineH) - 1);
    const int rows = frame.h / lineH + 3;
    for (int row = firstRow; row < firstRow + rows &&
                             row < static_cast<int>(lines.size()); ++row) {
      const std::string& line = lines[static_cast<std::size_t>(row)];
      if (line.empty()) continue;
      const int y = readingY + static_cast<int>(std::lround(row * lineH - scroll));
      if (y + lineH < frame.y || y > frame.y + frame.h) continue;
      // The line being read is in full ink; what is coming is dimmer. A
      // reader's eye finds the bright line without hunting for it.
      const bool onTheLine = y <= readingY && y + lineH > readingY;
      drawTextSafe(ren, font, SDL_Rect {column.x, y, column.w, lineH}, line,
                   onTheLine ? screen.ink : screen.soft, /*localise=*/false);
    }
    if (hadClip) SDL_SetRenderClipRect(ren, &previousClip);
    else SDL_SetRenderClipRect(ren, nullptr);

    // ── the reading line ────────────────────────────────────────────────
    if (opt.showReadingLine) {
      // WEDGES AT THE EDGES, NOT A RULE THROUGH THE WORDS. A full-width line
      // struck straight through the sentence the reader is saying, which is
      // the one line on the screen that has to be easy to read. The marker is
      // in the margins, where every real prompter puts it, with a short stub
      // reaching in from each side so the eye still lands on the right row.
      const int thick = std::max(2, lineH / 14);
      const int wedge = std::max(8, lineH / 2);
      const int stub = std::max(wedge, pad - wedge / 2);
      Primitives::fillRect(ren, SDL_Rect {frame.x, readingY - thick / 2, stub,
                                          thick}, screen.accent);
      Primitives::fillRect(ren, SDL_Rect {frame.x + frame.w - stub,
                                          readingY - thick / 2, stub, thick},
                           screen.accent);
      for (int i = 0; i < wedge; ++i) {
        // Half a wedge tall at the edge, tapering to nothing. Scaling this by
        // the rule's THICKNESS as well made each marker a triangle a hundred
        // pixels high filling the margin.
        const int h = std::max(1, (wedge - i) / 2);
        Primitives::fillRect(ren, SDL_Rect {frame.x + i, readingY - h, 1, h * 2},
                             screen.accent);
        Primitives::fillRect(ren,
                             SDL_Rect {frame.x + frame.w - 1 - i, readingY - h, 1,
                                       h * 2},
                             screen.accent);
      }
    }

    // Paused is worth saying: a stopped prompter and a prompter that has run
    // out of script look identical to the person reading it.
    if (!opt.running) {
      // NOT `small`: it is a macro in the Windows headers, along with near,
      // far, min and max, and a local with that name silently stops being C++.
      TTF_Font* status = pick(fontSmall_, std::clamp(frame.h / 40, 10, 40));
      const int h = std::max(14, textLineHeight(status));
      drawTextSafe(ren, status,
                   SDL_Rect {frame.x + pad / 2, frame.y + frame.h - h * 2,
                             frame.w - pad, h},
                   lines.empty() ? "no script" : "paused", screen.accent);
    }

    // ── into the glass ──────────────────────────────────────────────────
    if (mirror && target) {
      SDL_SetRenderTarget(ren, savedTarget);
      const SDL_FRect dst {static_cast<float>(bounds.x), static_cast<float>(bounds.y),
                           static_cast<float>(bounds.w), static_cast<float>(bounds.h)};
      SDL_FlipMode flip = SDL_FLIP_NONE;
      if (opt.mirrorHorizontal && opt.mirrorVertical) {
        flip = static_cast<SDL_FlipMode>(SDL_FLIP_HORIZONTAL | SDL_FLIP_VERTICAL);
      } else if (opt.mirrorHorizontal) {
        flip = SDL_FLIP_HORIZONTAL;
      } else if (opt.mirrorVertical) {
        flip = SDL_FLIP_VERTICAL;
      }
      SDL_RenderTextureRotated(ren, target, nullptr, &dst, 0.0, nullptr, flip);
    }
  }

  // ── A LOWER THIRD ─────────────────────────────────────────────────────
  //
  // Drawn straight into the output's renderer, like the rest of a text cue,
  // over NOTHING: no card, so whatever sits under this playlist in the
  // output's layer stack shows round it.
  //
  // One progress value from 0 (not there) to 1 (fully on) drives every move,
  // in and out alike: IN counts up from the cue's start, OUT counts down from
  // the moment it was told to go -- `outStartedAt`, on the same transport
  // clock, or its time on screen running out. So OUT with "slide from left"
  // leaves the way it came.
  // WHERE EACH CHARACTER ENDS, in bytes: a letter with the marks and joiners
  // riding on it. A typewriter reveals these, never bytes -- an Arabic letter
  // is two bytes and a Japanese one three, so counting bytes cut letters in
  // half and typed those scripts two and three times faster than English.
  static std::vector<std::size_t> characterEnds(const std::string& s) {
    namespace bidi = deckboy::core::bidi;
    std::vector<std::size_t> ends;
    for (std::size_t at = 0; at < s.size();) {
      char32_t cp = 0;
      at += bidi::decodeUtf8(s, at, cp);
      while (at < s.size()) {
        char32_t next = 0;
        const std::size_t len = bidi::decodeUtf8(s, at, next);
        const auto cls = bidi::classOf(next);
        if (cls != bidi::BidiClass::NSM && cls != bidi::BidiClass::BN) break;
        at += len;
      }
      ends.push_back(at);
    }
    return ends;
  }

  // THE PIECES A WOBBLING LINE MOVES AS, left to right as they are seen.
  //
  // A character with its marks, in the scripts whose letters stand alone:
  // Latin, Greek, Cyrillic, Han, kana, Hangul. A WORD everywhere else -- in
  // Arabic, Persian, the Indic scripts, Thai -- because letters drawn one at a
  // time there lose their joins and conjuncts, and a wobbling name that has
  // come apart is not the same name. Right-to-left runs are reversed so the
  // line wobbles in place rather than backwards.
  static std::vector<std::string> wobbleUnits(const std::string& line) {
    namespace bidi = deckboy::core::bidi;
    auto standsAlone = [](char32_t cp) {
      return cp < 0x0590 ||                       // Latin, Greek, Cyrillic, IPA, marks
             (cp >= 0x1E00 && cp <= 0x1FFF) ||    // Latin and Greek extended
             (cp >= 0x2000 && cp <= 0x2BFF) ||    // punctuation and symbols
             (cp >= 0x2E80 && cp <= 0x9FFF) ||    // CJK, kana
             (cp >= 0xAC00 && cp <= 0xD7AF) ||    // Hangul
             (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFF00 && cp <= 0xFFEF) ||
             (cp >= 0x20000 && cp <= 0x3FFFF);
    };
    std::vector<std::string> out;
    for (const bidi::Run& run : bidi::visualRuns(line)) {
      const std::string text = line.substr(run.begin, run.end - run.begin);
      bool simple = true;
      for (std::size_t at = 0; at < text.size();) {
        char32_t cp = 0;
        at += bidi::decodeUtf8(text, at, cp);
        if (!standsAlone(cp)) simple = false;
      }
      std::vector<std::string> units;
      for (std::size_t at = 0; at < text.size();) {
        const std::size_t start = at;
        char32_t cp = 0;
        at += bidi::decodeUtf8(text, at, cp);
        if (simple || cp == ' ') {
          // The character, and any marks or joiners riding on it.
          while (at < text.size()) {
            char32_t next = 0;
            const std::size_t len = bidi::decodeUtf8(text, at, next);
            const auto cls = bidi::classOf(next);
            if (cls != bidi::BidiClass::NSM && cls != bidi::BidiClass::BN) break;
            at += len;
          }
        } else {
          // The word.
          while (at < text.size() && text[at] != ' ') {
            char32_t next = 0;
            at += bidi::decodeUtf8(text, at, next);
          }
        }
        units.push_back(text.substr(start, at - start));
      }
      if (run.rightToLeft()) std::reverse(units.begin(), units.end());
      out.insert(out.end(), units.begin(), units.end());
    }
    return out;
  }

  void renderLowerThirdIntoOutput(SDL_Renderer* renderer, const Cue& cue,
                                  const SDL_Rect& target, double seconds,
                                  double outStartedAt) {
    const LowerThirdDesign& d = cue.lowerThird;
    // The words: the first two lines of the body.
    std::string title = cue.textBody;
    std::string subtitle;
    if (const std::size_t nl = title.find('\n'); nl != std::string::npos) {
      subtitle = title.substr(nl + 1);
      title = title.substr(0, nl);
      if (const std::size_t nl2 = subtitle.find('\n'); nl2 != std::string::npos) {
        subtitle = subtitle.substr(0, nl2);
      }
    }
    for (std::string* s : {&title, &subtitle}) {
      if (!s->empty() && s->back() == '\r') s->pop_back();
    }
    if (title.empty() && subtitle.empty()) {
      return;
    }
    // A NAME WRITTEN RIGHT TO LEFT STARTS AT THE RIGHT. An Arabic or Persian
    // strap is laid out as the mirror of a Latin one -- words against the
    // right edge of their box, the accent on the side the eye starts from --
    // wherever on the frame the side setting puts it.
    const bool rtlText =
      deckboy::render::shaping::resolvesRightToLeft(title.empty() ? subtitle : title);

    // ── WHERE IT IS IN ITS LIFE ─────────────────────────────────────────
    double outAt = outStartedAt;
    if (outAt < 0.0 && d.holdSeconds > 0.0) {
      outAt = std::max(0.0, d.inSeconds) + d.holdSeconds;
    }
    const bool leaving = outAt >= 0.0 && seconds >= outAt;
    const LowerThirdMove move = leaving ? d.moveOut : d.moveIn;
    double p = 1.0;
    if (leaving) {
      p = d.outSeconds > 0.0 ? 1.0 - std::clamp((seconds - outAt) / d.outSeconds, 0.0, 1.0)
                             : 0.0;
    } else {
      p = d.inSeconds > 0.0 ? std::clamp(seconds / d.inSeconds, 0.0, 1.0) : 1.0;
    }
    if (move == LowerThirdMove::None) {
      // A cut has no ramp: it is present at cue time zero and gone at OUT,
      // regardless of the saved animation durations.
      p = leaving ? 0.0 : 1.0;
    }
    if (p <= 0.0) {
      return;
    }
    auto easeOut = [](double x) { return 1.0 - std::pow(1.0 - x, 3.0); };
    // The subtitle trails the title a touch on the moves that travel, so the
    // two arrive as two things rather than one slab.
    const double pSub = std::clamp((p - 0.12) / 0.88, 0.0, 1.0);

    // ── MEASURE ─────────────────────────────────────────────────────────
    const double unit = static_cast<double>(target.h);
    const double titleH = unit * 0.058 * std::clamp(d.size, 0.5, 2.0);
    // The pixel face reads larger than the sans at one height, so ARCADE's
    // mono subtitle sits nearer the title's size or it looks like a footnote.
    const double subH = titleH * (d.look == LowerThirdLook::Arcade ? 0.78 : 0.62);
    const double pad = titleH * 0.45;
    const SDL_Color barColour = lowerThirdColour(d.bar);
    const SDL_Color accent = lowerThirdColour(d.accent);
    auto inkOn = [](SDL_Color fill) {
      const int lum = (fill.r * 299 + fill.g * 587 + fill.b * 114) / 1000;
      return lum > 150 ? SDL_Color {18, 22, 30, 255} : SDL_Color {250, 250, 250, 255};
    };
    const bool boxless = d.look == LowerThirdLook::Line || d.look == LowerThirdLook::Hairline ||
                        d.look == LowerThirdLook::Bracket || d.look == LowerThirdLook::Crosshair ||
                        d.look == LowerThirdLook::Credit || d.look == LowerThirdLook::Rail;
    const bool arcade = d.look == LowerThirdLook::Arcade;
    // The materials some looks bring with them rather than take from the
    // palette: a scroll is parchment whatever colour the bar is set to, and a
    // neon sign is dark so the tube can glow.
    const SDL_Color parchment {238, 224, 184, 255};
    const SDL_Color parchmentDark {196, 170, 112, 255};
    const SDL_Color sepia {74, 46, 20, 255};
    const SDL_Color neonBody {static_cast<Uint8>(barColour.r * 0.22 + 8),
                              static_cast<Uint8>(barColour.g * 0.22 + 8),
                              static_cast<Uint8>(barColour.b * 0.22 + 12), 255};
    const SDL_Color neonInk {static_cast<Uint8>(accent.r + (255 - accent.r) * 0.55),
                             static_cast<Uint8>(accent.g + (255 - accent.g) * 0.55),
                             static_cast<Uint8>(accent.b + (255 - accent.b) * 0.55), 255};
    // ARCADE writes the title in the accent -- the border's colour -- the way a
    // game writes its headings, and the subtitle in whichever ink reads on the box.
    SDL_Color titleInk = boxless ? SDL_Color {250, 250, 250, 255}
                       : arcade ? accent
                       : inkOn(d.look == LowerThirdLook::Tag ? accent : barColour);
    SDL_Color subInk = boxless ? SDL_Color {225, 228, 235, 255}
                     : inkOn(d.look == LowerThirdLook::Boxes ? accent : barColour);
    switch (d.look) {
      case LowerThirdLook::Split:  titleInk = inkOn(accent); break;
      case LowerThirdLook::Scroll: titleInk = sepia;
                                   subInk = SDL_Color {112, 78, 40, 255}; break;
      case LowerThirdLook::Neon:   titleInk = neonInk;
                                   subInk = SDL_Color {220, 224, 232, 255}; break;
      case LowerThirdLook::Comic:  titleInk = inkOn(barColour);
                                   subInk = inkOn(barColour); break;
      case LowerThirdLook::Bulletin:
      case LowerThirdLook::Tab: titleInk = inkOn(accent); subInk = inkOn(barColour); break;
      case LowerThirdLook::Flag: titleInk = inkOn(accent); subInk = titleInk; break;
      case LowerThirdLook::Scoreboard:
      case LowerThirdLook::Dotmatrix: titleInk = {255, 188, 69, 255}; subInk = {236, 200, 130, 255}; break;
      case LowerThirdLook::Terminal: titleInk = {124, 249, 157, 255}; subInk = {83, 191, 122, 255}; break;
      case LowerThirdLook::Ledger: titleInk = {34, 77, 57, 255}; subInk = {48, 82, 64, 255}; break;
      case LowerThirdLook::Stamp: titleInk = {171, 39, 43, 255}; subInk = titleInk; break;
      case LowerThirdLook::Dossier:
      case LowerThirdLook::Index:
      case LowerThirdLook::Survey:
      case LowerThirdLook::Ticket:
      case LowerThirdLook::Stacked:
      case LowerThirdLook::Window:
      case LowerThirdLook::Diskette:
      case LowerThirdLook::Cassette:
      case LowerThirdLook::Cartridge:
      case LowerThirdLook::Sticky:
      case LowerThirdLook::Notebook:
      case LowerThirdLook::Sketch: titleInk = {44, 46, 44, 255}; subInk = {68, 68, 59, 255}; break;
      case LowerThirdLook::Circuit: titleInk = {220, 236, 192, 255}; subInk = {180, 208, 156, 255}; break;
      case LowerThirdLook::Theatre:
      case LowerThirdLook::Marquee: titleInk = {255, 226, 168, 255}; subInk = {241, 220, 187, 255}; break;
      case LowerThirdLook::Pennant:
      case LowerThirdLook::Ribbon:
      case LowerThirdLook::Caption:
      case LowerThirdLook::Placard:
      case LowerThirdLook::Film:
      case LowerThirdLook::Blueprint:
      case LowerThirdLook::Equalizer:
      case LowerThirdLook::Confetti: titleInk = {250, 247, 233, 255}; subInk = {232, 230, 215, 255}; break;
      default: break;
    }
    // And its faces are the desk's own: the pixel face for the title, mono under it.
    TTF_Font* titleFont = arcade && fontPixelTitle_ ? fontPixelTitle_ : fontLarge_;
    TTF_Font* subFont = arcade && fontMono_ ? fontMono_ : fontLarge_;
    if (d.look == LowerThirdLook::Terminal || d.look == LowerThirdLook::Scoreboard ||
        d.look == LowerThirdLook::Blueprint || d.look == LowerThirdLook::Ledger ||
        d.look == LowerThirdLook::Dossier || d.look == LowerThirdLook::Index) {
      titleFont = fontMono_ ? fontMono_ : fontLarge_;
      subFont = titleFont;
    } else if (d.look == LowerThirdLook::Dotmatrix) {
      // The pixel face has no Arabic. Its unusually short line would enlarge
      // the fallback until descenders run into the role; the LED mask supplies
      // the material while the sans line keeps joined scripts at their size.
      titleFont = !rtlText && fontPixel_ ? fontPixel_ : fontLarge_;
      subFont = fontMono_ ? fontMono_ : fontLarge_;
    }
    // A desk-sized mono face enlarged onto 4K turns the paper looks into pixel
    // art. Cache a face at the output's size; never resize the shared UI font.
    if (d.look > LowerThirdLook::Scroll) {
      if (TTF_Font* sized = fontAtSize(titleFont, std::clamp(static_cast<int>(std::ceil(titleH)), 24, 256)))
        titleFont = sized;
      if (TTF_Font* sized = fontAtSize(subFont, std::clamp(static_cast<int>(std::ceil(subH)), 18, 192)))
        subFont = sized;
    }

    // Keep marks with their letters. Prefixes remain in logical order so the
    // shaper can join Arabic, then the partial title anchors at its right edge.
    const std::vector<std::size_t> titleEnds = characterEnds(title);
    std::string shownTitle = title;
    if (move == LowerThirdMove::Typewriter || d.look == LowerThirdLook::Terminal ||
        d.look == LowerThirdLook::Dotmatrix) {
      const double letters = d.look == LowerThirdLook::Terminal
        ? std::clamp((p - 0.18) / 0.72, 0.0, 1.0)
        : d.look == LowerThirdLook::Dotmatrix ? std::clamp((p - 0.1) / 0.9, 0.0, 1.0)
                                             : std::clamp((p - 0.3) / 0.7, 0.0, 1.0);
      const std::size_t keep = std::min(titleEnds.size(), static_cast<std::size_t>(
        std::lround(letters * static_cast<double>(titleEnds.size()))));
      shownTitle = title.substr(0, keep == 0 ? 0 : titleEnds[keep - 1]);
    }
    const TextTextureEntry* titleTex = title.empty() ? nullptr
      : cachedTextTexture(renderer, titleFont, title, titleInk);
    const TextTextureEntry* shownTex = shownTitle.empty() ? nullptr
      : (shownTitle == title ? titleTex
                             : cachedTextTexture(renderer, titleFont, shownTitle, titleInk));
    const TextTextureEntry* subTex = subtitle.empty() ? nullptr
      : cachedTextTexture(renderer, subFont, subtitle, subInk);
    auto widthAt = [](const TextTextureEntry* t, double h) {
      return (t && t->h > 0) ? scaledLabelWidth(*t, h) : 0.0;
    };
    const double titleW = widthAt(titleTex, titleH);   // the FULL title: the box
    const double subW = widthAt(subTex, subH);          // does not grow as it types

    // ── LAY IT OUT, at rest ─────────────────────────────────────────────
    struct Box { double x, y, w, h; SDL_Color fill; int alpha; };
    std::vector<Box> boxes;
    std::vector<std::size_t> scrollRolls;   // the rolled ends, which travel as it unrolls
    double scrollRollW = 0.0;
    double titleX = 0.0, titleY = 0.0, subX = 0.0, subY = 0.0;
    double blockW = 0.0, blockH = 0.0;
    const double accentW = titleH * 0.16;
    // Placement belongs to the operator; reading direction belongs to the words.
    const bool placedRight = d.side == 2;
    const bool rightSide = placedRight || rtlText;
    // Most of the new materials carry two lines. Keep their text measuring
    // in one place, but leave the silhouette and the space round it to the
    // look. A short name still needs enough width for the end furniture.
    auto stackText = [&](double left, double right, double top, double bottomPad,
                         double gap) {
      blockW = std::max({titleW, subW, titleH * 2.0}) + left + right;
      blockH = top + titleH + (subTex ? gap + subH : 0.0) + bottomPad;
      titleX = left;
      subX = left;
      titleY = top;
      subY = top + titleH + gap;
    };
    // These are output materials, not desk chrome. Triangles share one mesh
    // per layer, so a ring of bulbs costs two submissions, not one per bulb.
    struct Point { double x, y; };
    std::vector<SDL_Vertex> underWords, overWordsMesh;
    underWords.reserve(6000);
    overWordsMesh.reserve(3000);
    bool overWords = false;
    auto triangle = [&](Point a, Point b, Point c, SDL_Color colour, int opacity = 255) {
      auto& mesh = overWords ? overWordsMesh : underWords;
      const SDL_FColor ink {colour.r / 255.0f, colour.g / 255.0f, colour.b / 255.0f,
                            std::clamp(opacity, 0, 255) / 255.0f};
      for (const Point pt : {a, b, c}) {
        mesh.push_back({{static_cast<float>(pt.x), static_cast<float>(pt.y)}, ink, {0, 0}});
      }
    };
    auto polygon = [&](std::initializer_list<Point> points, SDL_Color colour, int opacity = 255) {
      if (points.size() < 3) return;
      const Point* pts = points.begin();
      for (std::size_t i = 1; i + 1 < points.size(); ++i) triangle(pts[0], pts[i], pts[i + 1], colour, opacity);
    };
    auto rect = [&](double x, double y, double w, double h, SDL_Color colour, int opacity = 255) {
      if (w <= 0.0 || h <= 0.0) return;
      polygon({{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}, colour, opacity);
    };
    auto stroke = [&](double x1, double y1, double x2, double y2, double width,
                      SDL_Color colour, int opacity = 255) {
      const double length = std::hypot(x2 - x1, y2 - y1);
      if (length < 0.001) return;
      const double nx = (y1 - y2) * width / (2.0 * length);
      const double ny = (x2 - x1) * width / (2.0 * length);
      polygon({{x1 + nx, y1 + ny}, {x2 + nx, y2 + ny},
               {x2 - nx, y2 - ny}, {x1 - nx, y1 - ny}}, colour, opacity);
    };
    constexpr double tau = 6.283185307179586;
    // Every lamp uses the same circle. Recomputing its trigonometry for each
    // dark LED made the dot sign cost more than the rest of the catalogue.
    static const auto discDirections = [] {
      std::array<Point, 24> points {};
      for (int i = 0; i < 24; ++i) {
        const double a = 6.283185307179586 * i / 24;
        points[i] = {std::cos(a), std::sin(a)};
      }
      return points;
    }();
    auto disc = [&](double x, double y, double radius, SDL_Color colour, int opacity = 255,
                    int segments = 24) {
      for (int i = 0; i < segments; ++i) {
        const Point a = discDirections[i * 24 / segments];
        const Point b = discDirections[((i + 1) * 24 / segments) % 24];
        triangle({x, y}, {x + radius * a.x, y + radius * a.y},
                 {x + radius * b.x, y + radius * b.y}, colour, opacity);
      }
    };
    auto ring = [&](double x, double y, double radius, double width, SDL_Color colour,
                    double start = 0.0, double sweep = 6.283185307179586, int opacity = 255) {
      if (radius <= 0.0) return;
      width = std::min(width, radius);
      for (int i = 0; i < 32; ++i) {
        const double a = start + sweep * i / 32.0, b = start + sweep * (i + 1) / 32.0;
        polygon({{x + radius * std::cos(a), y + radius * std::sin(a)},
                 {x + radius * std::cos(b), y + radius * std::sin(b)},
                 {x + (radius - width) * std::cos(b), y + (radius - width) * std::sin(b)},
                 {x + (radius - width) * std::cos(a), y + (radius - width) * std::sin(a)}}, colour, opacity);
      }
    };
    auto pill = [&](double x, double y, double w, double h, SDL_Color colour) {
      // One surface: overlapping discs turn into three different opacities
      // during a fade, even when they look seamless at full alpha.
      // Twelve chords per end visibly facet a 4K capsule. Keep enough for a
      // smooth silhouette at double size without growing work with the raster.
      constexpr int halfSegments = 32;
      constexpr int pointCount = 2 * (halfSegments + 1);
      Point perimeter[pointCount];
      for (int side = 0; side < 2; ++side) for (int i = 0; i <= halfSegments; ++i) {
        const double a = -tau / 4 + side * tau / 2 + i * tau / (2 * halfSegments);
        perimeter[side * (halfSegments + 1) + i] = {x + (side == 0 ? w - h / 2 : h / 2) + h / 2 * std::cos(a),
                                  y + h / 2 + h / 2 * std::sin(a)};
      }
      for (int i = 0; i < pointCount; ++i)
        triangle({x + w / 2, y + h / 2}, perimeter[i], perimeter[(i + 1) % pointCount], colour);
    };
    auto edge = [&](double x, double y, double w, double h, double line, SDL_Color colour, int opacity = 255) {
      rect(x, y, w, line, colour, opacity); rect(x, y + h - line, w, line, colour, opacity);
      rect(x, y, line, h, colour, opacity); rect(x + w - line, y, line, h, colour, opacity);
    };
    const SDL_Color black {12, 15, 19, 255}, white {250, 247, 233, 255};
    const SDL_Color paper {245, 237, 212, 255}, redInk {171, 39, 43, 255};
    const SDL_Color gold {220, 178, 83, 255}, amber {255, 188, 69, 255};
    const SDL_Color pencil {46, 52, 57, 255}, greenInk {48, 102, 78, 255};
    const double q = p * p * (3.0 - 2.0 * p);
    auto entryPhase = [&](double start, double end) { return std::clamp((p - start) / (end - start), 0.0, 1.0); };
    double lookDx = 0.0, lookDy = 0.0, lookScale = 1.0, lookAngle = 0.0;
    double wordsAlpha = 1.0, wordLeft = 0.0, wordRight = 1.0;
    double wordsClipMin = -1.0e9;
    double wordsClipMax = 1.0e9;
    switch (d.look) {
      case LowerThirdLook::Boxes: {
        const double tw = titleW + pad * 2.0;
        const double th = titleH + pad;
        const double sw = subTex ? subW + pad * 1.6 : 0.0;
        const double sh = subTex ? subH + pad * 0.7 : 0.0;
        const double indent = pad * 0.8;
        blockW = std::max(tw, indent + sw);
        blockH = th + sh;
        const double tx = rightSide ? blockW - tw : 0.0;
        const double sx = rightSide ? blockW - indent - sw : indent;
        boxes.push_back({tx, 0.0, tw, th, barColour, 255});
        if (subTex) boxes.push_back({sx, th, sw, sh, accent, 255});
        titleX = tx + pad; titleY = pad * 0.5;
        subX = sx + pad * 0.8; subY = th + pad * 0.35;
        break;
      }
      case LowerThirdLook::Line: {
        const double rule = std::max(2.0, titleH * 0.11);
        blockW = std::max(titleW, subW);
        blockH = titleH + pad * 0.35 + rule + (subTex ? pad * 0.35 + subH : 0.0);
        titleX = rightSide ? blockW - titleW : 0.0; titleY = 0.0;
        boxes.push_back({0.0, titleH + pad * 0.35, blockW, rule, accent, 255});
        subX = rightSide ? blockW - subW : 0.0;
        subY = titleH + pad * 0.7 + rule;
        break;
      }
      case LowerThirdLook::Tag: {
        const double tw = titleW + pad * 2.0;
        const double th = titleH + pad;
        const double sw = subTex ? subW + pad * 1.6 : 0.0;
        const double sh = subTex ? subH + pad * 0.7 : 0.0;
        blockW = tw + sw;
        blockH = th;
        const double tx = rightSide ? sw : 0.0;
        const double sx = rightSide ? 0.0 : tw;
        boxes.push_back({tx, 0.0, tw, th, accent, 255});
        if (subTex) boxes.push_back({sx, (th - sh) / 2.0, sw, sh, barColour, 235});
        titleX = tx + pad; titleY = pad * 0.5;
        subX = sx + pad * 0.8; subY = (th - sh) / 2.0 + pad * 0.35;
        break;
      }
      case LowerThirdLook::Glass: {
        blockW = static_cast<double>(target.w);
        blockH = pad * 1.4 + titleH + (subTex ? subH + pad * 0.25 : 0.0);
        boxes.push_back({0.0, 0.0, blockW, blockH, barColour, 175});
        boxes.push_back({0.0, 0.0, blockW, std::max(2.0, titleH * 0.06), accent, 255});
        const double margin = target.w * 0.055;
        const double textW = std::max(titleW, subW);
        const double tx = d.side == 0 ? margin
                        : d.side == 2 ? blockW - margin - textW
                                      : (blockW - textW) / 2.0;
        // The full-width look places the words by the side setting itself,
        // so right to left only decides which edge of that block the two
        // lines share.
        titleX = d.side == 1 ? (blockW - titleW) / 2.0
               : rightSide ? tx + textW - titleW : tx;
        subX = d.side == 1 ? (blockW - subW) / 2.0
             : rightSide ? tx + textW - subW : tx;
        titleY = pad * 0.7;
        subY = titleY + titleH + pad * 0.25;
        break;
      }
      case LowerThirdLook::Arcade: {
        // Three boxes, back to front: a hard shadow down and right in a dark
        // shade of the accent, the accent as a thick border, the colour inside.
        const double border = std::max(2.0, titleH * 0.10);
        const double drop = titleH * 0.22;
        const double gap = subTex ? pad * 0.45 : 0.0;
        const double innerW = std::max(titleW, subW) + pad * 2.0;
        const double innerH = pad * 1.1 + titleH + (subTex ? gap + subH : 0.0) + pad * 0.9;
        blockW = innerW + border * 2.0;
        blockH = innerH + border * 2.0;
        const SDL_Color shade {static_cast<Uint8>(accent.r * 0.42), static_cast<Uint8>(accent.g * 0.42),
                               static_cast<Uint8>(accent.b * 0.42), 255};
        boxes.push_back({drop, drop, blockW, blockH, shade, 255});
        boxes.push_back({0.0, 0.0, blockW, blockH, accent, 255});
        boxes.push_back({border, border, innerW, innerH, barColour, 255});
        const double inX = border + pad;
        titleX = rightSide ? blockW - border - pad - titleW : inX;
        subX = rightSide ? blockW - border - pad - subW : inX;
        titleY = border + pad * 1.1;
        subY = titleY + titleH + gap;
        break;
      }
      // ── CLEAN ─────────────────────────────────────────────────────────
      case LowerThirdLook::Split: {
        // A news strap: the name on a solid accent block, the role on a
        // strip of the bar colour under it, square and flush.
        const double tw = titleW + pad * 2.0;
        const double th = titleH + pad;
        const double sw = subTex ? std::max(tw, subW + pad * 2.0) : 0.0;
        const double sh = subTex ? subH + pad * 0.8 : 0.0;
        blockW = std::max(tw, sw);
        blockH = th + sh;
        const double tx = rightSide ? blockW - tw : 0.0;
        boxes.push_back({tx, 0.0, tw, th, accent, 255});
        if (subTex) boxes.push_back({rightSide ? blockW - sw : 0.0, th, sw, sh, barColour, 245});
        titleX = tx + pad; titleY = pad * 0.5;
        subX = rightSide ? blockW - pad - subW : pad;
        subY = th + pad * 0.4;
        break;
      }
      case LowerThirdLook::Card: {
        // A card with its corners taken off, a soft shadow under it, and a
        // small accent dot at the name. Picked from the desk it arrives on
        // paper, which is the look; the bar colour still decides it.
        const double dot = titleH * 0.34;
        const double textW = std::max(titleW, subW);
        blockW = pad * 2.6 + dot + textW;
        blockH = pad * 1.6 + titleH + (subTex ? subH + pad * 0.2 : 0.0);
        const double cut = std::min(pad * 0.5, blockH * 0.2);
        const double off = titleH * 0.10;
        const SDL_Color shadow {0, 0, 0, 255};
        boxes.push_back({off + cut, off, blockW - cut * 2.0, blockH, shadow, 60});
        boxes.push_back({off, off + cut, blockW, blockH - cut * 2.0, shadow, 60});
        boxes.push_back({cut, 0.0, blockW - cut * 2.0, blockH, barColour, 250});
        boxes.push_back({0.0, cut, cut, blockH - cut * 2.0, barColour, 250});
        boxes.push_back({blockW - cut, cut, cut, blockH - cut * 2.0, barColour, 250});
        const double dotX = rightSide ? blockW - pad - dot : pad;
        titleY = pad * 0.8;
        boxes.push_back({dotX, titleY + (titleH - dot) / 2.0, dot, dot, accent, 255});
        const double tx = rightSide ? pad : pad * 1.6 + dot;
        titleX = rightSide ? blockW - pad * 1.6 - dot - titleW : tx;
        subX = rightSide ? blockW - pad * 1.6 - dot - subW : tx;
        subY = titleY + titleH + pad * 0.2;
        break;
      }
      case LowerThirdLook::Hairline: {
        // No box: a fine rule above the words in the accent, a square at its
        // start, and room to breathe.
        const double rule = std::max(1.0, titleH * 0.035);
        const double sq = titleH * 0.22;
        blockW = std::max(titleW, subW) + sq * 1.6;
        blockH = sq + pad * 0.5 + titleH + (subTex ? pad * 0.2 + subH : 0.0);
        boxes.push_back({rightSide ? blockW - sq : 0.0, 0.0, sq, sq, accent, 255});
        boxes.push_back({0.0, (sq - rule) / 2.0, blockW, rule, accent, 230});
        titleY = sq + pad * 0.5;
        titleX = rightSide ? blockW - titleW : 0.0;
        subX = rightSide ? blockW - subW : 0.0;
        subY = titleY + titleH + pad * 0.2;
        break;
      }
      // ── MAGICAL ───────────────────────────────────────────────────────
      case LowerThirdLook::Sparkle: {
        // The bar, and stars round it that twinkle on the cue's clock -- so
        // they scrub, and two outputs twinkle together.
        const double textW = std::max(titleW, subW);
        blockW = textW + pad * 2.0 + accentW;
        blockH = pad * 1.4 + titleH + (subTex ? subH + pad * 0.25 : 0.0);
        boxes.push_back({0.0, 0.0, blockW, blockH, barColour, 240});
        boxes.push_back({rightSide ? blockW - accentW : 0.0, 0.0, accentW, blockH, accent, 255});
        const double tx = rightSide ? pad : accentW + pad;
        titleX = rightSide ? blockW - accentW - pad - titleW : tx;
        subX = rightSide ? blockW - accentW - pad - subW : tx;
        titleY = pad * 0.7;
        subY = titleY + titleH + pad * 0.25;
        // Places round the edge, fixed so a star does not wander; only its
        // size and brightness move.
        static const double kSpots[][2] = {
          {0.06, -0.30}, {0.30, -0.18}, {0.55, -0.34}, {0.82, -0.22}, {1.04, 0.10},
          {0.96, 1.16}, {0.70, 1.28}, {0.42, 1.14}, {0.16, 1.24}, {-0.05, 0.62},
        };
        int k = 0;
        for (const auto& spot : kSpots) {
          const double phase = seconds * 1.4 + k * 0.37;
          const double tw = 0.5 + 0.5 * std::sin(phase * 2.0 * 3.14159265358979);
          const double r = titleH * (0.14 + 0.24 * tw);
          const double sx = spot[0] * blockW;
          const double sy = spot[1] * blockH;
          const SDL_Color star = (k % 3 == 0) ? accent : SDL_Color {255, 250, 225, 255};
          const int a = static_cast<int>(110 + 145 * tw);
          const double thin = std::max(1.5, r * 0.26);
          boxes.push_back({sx - r, sy - thin / 2.0, r * 2.0, thin, star, a});
          boxes.push_back({sx - thin / 2.0, sy - r, thin, r * 2.0, star, a});
          const double d2 = r * 0.45;
          boxes.push_back({sx - d2 / 2.0, sy - d2 / 2.0, d2, d2, star, a});
          ++k;
        }
        break;
      }
      case LowerThirdLook::Neon: {
        // A dark sign, an accent tube round it drawn as layers of glow.
        const double tube = std::max(2.0, titleH * 0.07);
        const double textW = std::max(titleW, subW);
        blockW = textW + pad * 2.4;
        blockH = pad * 1.6 + titleH + (subTex ? subH + pad * 0.3 : 0.0);
        boxes.push_back({0.0, 0.0, blockW, blockH, neonBody, 225});
        for (int layer = 4; layer >= 0; --layer) {
          const double o = tube * (layer * 1.1);
          const int a = layer == 0 ? 255 : static_cast<int>(150 / layer);
          const SDL_Color c = layer == 0 ? neonInk : accent;
          const double t = tube + o * 0.5;
          boxes.push_back({-o, -o, blockW + o * 2.0, t, c, a});
          boxes.push_back({-o, blockH + o - t, blockW + o * 2.0, t, c, a});
          boxes.push_back({-o, -o, t, blockH + o * 2.0, c, a});
          boxes.push_back({blockW + o - t, -o, t, blockH + o * 2.0, c, a});
        }
        titleX = rightSide ? blockW - pad * 1.2 - titleW : pad * 1.2;
        subX = rightSide ? blockW - pad * 1.2 - subW : pad * 1.2;
        titleY = pad * 0.8;
        subY = titleY + titleH + pad * 0.3;
        break;
      }
      case LowerThirdLook::Comic: {
        // A heavy black outline, a halftone shadow down and right, and the
        // whole panel tilted (below, with the move).
        const double line = std::max(3.0, titleH * 0.12);
        const double textW = std::max(titleW, subW);
        const double innerW = textW + pad * 2.2;
        const double innerH = pad * 1.4 + titleH + (subTex ? subH + pad * 0.2 : 0.0);
        blockW = innerW + line * 2.0;
        blockH = innerH + line * 2.0;
        const double drop = titleH * 0.30;
        const double step = std::max(4.0, titleH * 0.17);
        int row = 0;
        for (double y = drop; y < blockH + drop; y += step, ++row) {
          for (double x = drop + ((row & 1) ? step / 2.0 : 0.0); x < blockW + drop; x += step) {
            if (x < blockW - line && y < blockH - line) continue;   // hidden behind the panel
            const double dotR = step * 0.32;
            boxes.push_back({x - dotR, y - dotR, dotR * 2.0, dotR * 2.0,
                             SDL_Color {12, 12, 12, 255}, 200});
          }
        }
        boxes.push_back({0.0, 0.0, blockW, blockH, SDL_Color {12, 12, 12, 255}, 255});
        boxes.push_back({line, line, innerW, innerH, barColour, 255});
        boxes.push_back({line, line + innerH - line * 0.8, innerW, line * 0.8, accent, 255});
        titleX = rightSide ? blockW - line - pad * 1.1 - titleW : line + pad * 1.1;
        subX = rightSide ? blockW - line - pad * 1.1 - subW : line + pad * 1.1;
        titleY = line + pad * 0.6;
        subY = titleY + titleH + pad * 0.2;
        break;
      }
      case LowerThirdLook::Scroll: {
        // Parchment, with a rolled end each side standing proud of it and a
        // ribbon of the accent under the name.
        const double roll = titleH * 0.42;
        const double textW = std::max(titleW, subW);
        const double bodyW = textW + pad * 3.0;
        const double bodyH = pad * 1.6 + titleH + (subTex ? subH + pad * 0.3 : 0.0);
        const double over = titleH * 0.22;
        blockW = bodyW + roll * 2.0;
        blockH = bodyH + over * 2.0;
        boxes.push_back({roll, over, bodyW, bodyH, parchment, 250});
        boxes.push_back({roll, over, bodyW, std::max(1.0, titleH * 0.04), parchmentDark, 255});
        boxes.push_back({roll, over + bodyH - std::max(1.0, titleH * 0.04), bodyW,
                         std::max(1.0, titleH * 0.04), parchmentDark, 255});
        scrollRollW = roll;
        for (int side = 0; side < 2; ++side) {
          const double rx = side == 0 ? 0.0 : blockW - roll;
          for (const Box& part : {Box {rx, 0.0, roll, blockH, parchmentDark, 255},
                                  Box {rx + roll * 0.18, 0.0, roll * 0.28, blockH, parchment, 200},
                                  Box {rx + roll * 0.70, 0.0, roll * 0.12, blockH, sepia, 90}}) {
            scrollRolls.push_back(boxes.size());
            boxes.push_back(part);
          }
        }
        titleX = roll + (bodyW - titleW) / 2.0;
        titleY = over + pad * 0.7;
        boxes.push_back({roll + (bodyW - titleW) / 2.0, titleY + titleH + pad * 0.05,
                         titleW, std::max(1.5, titleH * 0.06), accent, 220});
        subX = roll + (bodyW - subW) / 2.0;
        subY = titleY + titleH + pad * 0.3;
        break;
      }
      case LowerThirdLook::Bulletin: {
        stackText(pad, pad * 2, pad * 0.55, pad * 0.65, pad * 0.65);
        const double splitY = titleY + titleH + pad * 0.3;
        const double reach = blockW * easeOut(entryPhase(0.0, 0.7));
        polygon({{0, 0}, {reach, 0}, {reach - pad * 0.65, splitY}, {0, splitY}}, accent);
        rect((1 - q) * pad * 3, splitY + pad * 0.12, blockW * q, blockH - splitY, barColour);
        rect(0, -pad * 0.28, blockW * entryPhase(0.3, 1), titleH * 0.055, accent);
        wordRight = entryPhase(0.2, 0.95);
        wordsClipMax = std::min(reach - pad * 0.65, blockW * q);
        break;
      }
      case LowerThirdLook::Dateline: {
        stackText(pad * 2.4, pad, pad * 0.6, pad * 0.65, pad * 0.3);
        rect(0, 0, blockW * q, blockH, barColour);
        rect(0, 0, pad * 1.65, blockH, accent);
        for (int i = 0; i < 3; ++i) rect(pad * 0.35, pad * (0.7 + i * 0.7),
            pad * (i == 1 ? 0.65 : 0.95) * entryPhase(i * 0.12, 0.5 + i * 0.12), titleH * 0.07, inkOn(accent));
        rect(pad * 2.4, blockH - pad * 0.32, (blockW - pad * 3.4) * q, titleH * 0.035, accent);
        wordRight = entryPhase(0.25, 1);
        wordsClipMax = blockW * q;
        break;
      }
      case LowerThirdLook::Sideline: {
        stackText(pad * 1.8, pad * 1.8, pad * 0.5, pad * 0.5, pad * 0.35);
        polygon({{pad, 0}, {blockW, 0}, {blockW - pad, blockH}, {0, blockH}}, barColour);
        for (int i = 0; i < 3; ++i) {
          const double x = -pad * (1.9 - i * 0.6) - (1 - entryPhase(i * 0.12, 0.8)) * pad * 3;
          polygon({{x + pad, 0}, {x + pad * 1.35, 0}, {x + pad * 0.35, blockH}, {x, blockH}}, accent);
        }
        stroke(pad, blockH, blockW - pad, blockH, titleH * 0.09, accent);
        lookDx = (1 - q) * pad * 4; wordsAlpha = entryPhase(0.25, 0.85);
        break;
      }
      case LowerThirdLook::Scoreboard: {
        stackText(pad, pad, pad * 0.7, pad * 0.65, pad * 0.65);
        rect(0, 0, blockW, blockH, black);
        edge(0, 0, blockW, blockH, titleH * 0.07, {80, 77, 65, 255});
        const int cells = std::max(1, static_cast<int>(titleEnds.size()));
        const double cellW = titleW / cells;
        for (int i = 0; i < cells; ++i) {
          const double x = titleX + i * cellW + cellW * 0.055;
          const double turn = std::clamp((p - 0.08 - 0.5 * i / cells) / 0.4, 0.0, 1.0);
          rect(x, titleY - titleH * 0.07, cellW * 0.89, titleH * 1.14, {39, 42, 42, 255});
          // The flap folds about its seam; scaling a whole letter looks like
          // a squash, and loses the mechanical action of a split-flap cell.
          const double fold = std::cos(turn * tau / 2);
          rect(x, titleY + titleH * 0.5 - std::max(0.0, fold) * titleH * 0.57,
               cellW * 0.89, std::abs(fold) * titleH * 0.57,
               {static_cast<Uint8>(39 + 25 * std::sin(turn * tau / 2)), 43, 42, 255});
        }
        overWords = true;
        stroke(titleX, titleY + titleH * 0.51, titleX + titleW, titleY + titleH * 0.51,
               titleH * 0.035, black);
        overWords = false;
        wordsAlpha = entryPhase(0.4, 1);
        break;
      }
      case LowerThirdLook::Podium: {
        stackText(titleH * 2.0, pad, pad * 0.65, pad * 0.7, pad * 0.3);
        rect(titleH * 1.6, 0, blockW - titleH * 1.6, blockH, barColour);
        rect(titleH * 1.6, blockH - pad * 0.22, (blockW - titleH * 1.6) * q, pad * 0.22, gold);
        const double mx = titleH * 0.85, my = blockH / 2;
        disc(mx, my, titleH * 0.9 * q, gold); disc(mx, my, titleH * 0.74 * q, {82, 59, 24, 255});
        ring(mx, my, titleH * 0.62 * q, titleH * 0.035, gold);
        for (int i = 0; i < 5; ++i) {
          const double a = tau * i / 5 - tau / 4;
          triangle({mx + titleH * 0.46 * std::cos(a), my + titleH * 0.46 * std::sin(a)},
                   {mx + titleH * 0.18 * std::cos(a + 1.1), my + titleH * 0.18 * std::sin(a + 1.1)},
                   {mx + titleH * 0.18 * std::cos(a - 1.1), my + titleH * 0.18 * std::sin(a - 1.1)}, gold);
        }
        lookDy = (1 - q) * blockH; wordsAlpha = entryPhase(0.25, 0.9);
        break;
      }
      case LowerThirdLook::Pennant:
      case LowerThirdLook::Flag: {
        const bool pennant = d.look == LowerThirdLook::Pennant;
        stackText(pad * 1.2, titleH * 1.3, pad * 0.65, pad * 0.65, pad * 0.25);
        const double reach = blockW * q;
        const double mast = titleH * 0.07;
        stroke(0, -pad * 0.55, 0, blockH + pad * 0.45, mast, pennant ? gold : white);
        disc(0, -pad * 0.6, mast * 1.25, pennant ? gold : white);
        for (int i = 0; i < 28; ++i) {
          const double u = i / 28.0, v = (i + 1) / 28.0;
          const auto wave = [&](double t) { return titleH * 0.07 * t * std::sin(seconds * 3 - t * 8); };
          const auto top = [&](double t) {
            return pennant ? std::max(0.0, blockW * t - (blockW - titleH)) / titleH * blockH / 2 : 0.0;
          };
          const SDL_Color cloth = pennant ? SDL_Color{155, 36, 51, 255} : accent;
          const double shade = 0.90 + 0.10 * std::sin(seconds * 3 - u * 8);
          const SDL_Color foldInk {static_cast<Uint8>(cloth.r * shade), static_cast<Uint8>(cloth.g * shade),
                                   static_cast<Uint8>(cloth.b * shade), 255};
          polygon({{reach * u, top(u) + wave(u)}, {reach * v, top(v) + wave(v)},
                   {reach * v, blockH - top(v) + wave(v)},
                   {reach * u, blockH - top(u) + wave(u)}}, foldInk);
          if (pennant) {
            stroke(reach * u, top(u) + wave(u), reach * v, top(v) + wave(v), titleH * 0.025, gold);
            stroke(reach * u, blockH - top(u) + wave(u), reach * v, blockH - top(v) + wave(v), titleH * 0.025, gold);
          }
        }
        wordRight = entryPhase(0.15, 0.9);
        wordsClipMax = reach - pad * 0.3;
        break;
      }
      case LowerThirdLook::Ribbon: {
        stackText(pad * 1.5, pad * 1.5, pad * 0.65, pad * 0.65, pad * 0.3);
        const double l = blockW * (1 - q) / 2, r = blockW - l;
        // Each notched tail is two convex halves: a triangle fan across the
        // whole concave outline fills the notch back in.
        for (int tail = 0; tail < 2; ++tail) {
          const double end = tail ? r : l, direction = tail ? 1.0 : -1.0;
          const double outer = end + direction * pad * 1.4;
          const double inner = end - direction * pad;
          const double notch = end + direction * pad * 0.7;
          polygon({{outer, pad * 0.5}, {inner, pad * 0.5}, {inner, blockH / 2 + pad * 0.5},
                   {notch, blockH / 2 + pad * 0.5}}, {112, 33, 53, 255});
          polygon({{notch, blockH / 2 + pad * 0.5}, {inner, blockH / 2 + pad * 0.5},
                   {inner, blockH + pad * 0.5}, {outer, blockH + pad * 0.5}}, {112, 33, 53, 255});
        }
        rect(l, 0, r - l, blockH, {185, 47, 72, 255});
        stroke(l, pad * 0.2, r, pad * 0.2, titleH * 0.04, gold);
        stroke(l, blockH - pad * 0.2, r, blockH - pad * 0.2, titleH * 0.04, gold);
        triangle({l, blockH}, {l + pad, blockH}, {l + pad, blockH + pad * 0.5}, black, 100);
        triangle({r, blockH}, {r - pad, blockH}, {r - pad, blockH + pad * 0.5}, black, 100);
        wordsClipMin = l; wordsClipMax = r;
        break;
      }
      case LowerThirdLook::Ledger: {
        stackText(pad * 1.5, pad * 1.1, pad * 0.8, pad * 0.8, pad * 0.65);
        rect(pad * 0.15, pad * 0.18, blockW, blockH, black, 80);
        rect(0, 0, blockW, blockH, paper);
        for (int i = 0; i < 7; ++i) rect(pad * 0.4, blockH * (i + 0.5) / 7,
          (blockW - pad * 0.8) * entryPhase(i * 0.035, 0.75 + i * 0.035), titleH * 0.018, greenInk, 90);
        stroke(pad * 0.85, 0, pad * 0.85, blockH, titleH * 0.035, greenInk);
        stroke(blockW - pad * 0.6, 0, blockW - pad * 0.6, blockH, titleH * 0.025, greenInk, 100);
        lookDx = -(1 - q) * blockW * 0.3; wordsAlpha = entryPhase(0.2, 0.85);
        break;
      }
      case LowerThirdLook::Dossier: {
        stackText(pad * 1.3, pad * 1.3, pad * 1.25, pad * 0.85, pad * 0.35);
        const SDL_Color manila {215, 180, 116, 255};
        rect(pad * 0.13, pad * 0.35, blockW, blockH, black, 80);
        polygon({{0, pad * 0.6}, {0, 0}, {blockW * 0.34, 0}, {blockW * 0.39, pad * 0.6},
                 {blockW, pad * 0.6}, {blockW, blockH}, {0, blockH}}, manila);
        rect(pad * 0.4, pad * 0.95 + (1 - q) * pad, blockW - pad * 0.8, blockH - pad * 1.35, paper);
        stroke(pad * 0.8, blockH - pad * 0.2, blockW - pad * 0.8, blockH - pad * 0.2, titleH * 0.035, {145, 107, 55, 255});
        rect(pad * 0.5, pad * 0.18, pad * 1.6, titleH * 0.07, redInk);
        lookDy = (1 - q) * blockH * 0.6; lookAngle = -1.0 - (1 - q) * 7;
        wordsAlpha = entryPhase(0.25, 0.9);
        break;
      }
      case LowerThirdLook::Index: {
        stackText(pad * 1.3, pad * 1.3, pad * 1.0, pad * 0.7, pad * 0.4);
        rect(pad * 0.12, pad * 0.14, blockW, blockH, black, 90);
        rect(0, 0, blockW, blockH, white);
        stroke(0, pad * 0.65, blockW * q, pad * 0.65, titleH * 0.055, redInk);
        for (double y = pad * 1.5; y < blockH - pad * 0.25; y += pad * 0.95)
          stroke(0, y, blockW, y, titleH * 0.014, {98, 142, 171, 255}, 100);
        lookDx = (1 - q) * blockW * 0.5; lookAngle = (1 - q) * 9;
        wordsAlpha = entryPhase(0.2, 0.9);
        break;
      }
      case LowerThirdLook::Bracket: {
        stackText(pad * 1.25, pad * 1.25, pad * 0.7, pad * 0.7, pad * 0.35);
        const double spread = (1 - q) * pad * 3;
        for (int i = 0; i < 4; ++i) {
          const double x = i % 2 ? blockW + spread : -spread;
          const double y = i / 2 ? blockH + spread : -spread;
          stroke(x, y, x + (i % 2 ? -pad : pad), y, titleH * 0.08, accent);
          stroke(x, y, x, y + (i / 2 ? -pad : pad), titleH * 0.08, accent);
        }
        wordsAlpha = entryPhase(0.35, 0.95); lookScale = 1 + (1 - q) * 0.08;
        break;
      }
      case LowerThirdLook::Crosshair: {
        stackText(titleH * 2.0, pad * 0.5, pad * 0.7, pad * 0.7, pad * 0.4);
        const double x = titleH * 0.8 - (1 - q) * pad * 3, y = blockH / 2;
        const double spin = (1 - q) * tau + seconds * 0.13;
        ring(x, y, titleH * 0.73, titleH * 0.035, {139, 235, 185, 255}, spin, tau * 0.78);
        ring(x, y, titleH * 0.56, titleH * 0.02, accent, -spin, tau * 0.6);
        for (int i = 0; i < 4; ++i) {
          const double a = spin + i * tau / 4;
          stroke(x + titleH * 0.59 * std::cos(a), y + titleH * 0.59 * std::sin(a),
                 x + titleH * 0.88 * std::cos(a), y + titleH * 0.88 * std::sin(a), titleH * 0.035, white);
        }
        stroke(x - pad * 0.22, y, x + pad * 0.22, y, titleH * 0.025, white);
        stroke(x, y - pad * 0.22, x, y + pad * 0.22, titleH * 0.025, white);
        stroke(titleX, blockH - pad * 0.3, titleX + (blockW - titleX) * q, blockH - pad * 0.3, titleH * 0.025, accent);
        wordsAlpha = entryPhase(0.3, 1);
        break;
      }
      case LowerThirdLook::Caption: {
        stackText(pad * 0.65, pad * 0.65, pad * 0.35, pad * 0.35, pad * 0.55);
        rect(titleX - pad * 0.65, 0, (titleW + pad * 1.3) * easeOut(entryPhase(0, 0.7)), titleH + pad * 0.7, black);
        if (subTex) rect(subX - pad * 0.65, subY - pad * 0.2, (subW + pad * 1.3) * easeOut(entryPhase(0.2, 1)), subH + pad * 0.55, black);
        wordRight = entryPhase(0.15, 0.9);
        break;
      }
      case LowerThirdLook::Credit: {
        stackText(pad, pad, pad * 0.9, pad * 0.9, pad * 0.6);
        titleX = (blockW - titleW) / 2; subX = (blockW - subW) / 2;
        const double half = blockW * 0.34 * q;
        stroke(blockW / 2 - half, 0, blockW / 2 + half, 0, titleH * 0.025, gold);
        stroke(blockW / 2 - half, blockH, blockW / 2 + half, blockH, titleH * 0.025, gold);
        wordsAlpha = entryPhase(0.3, 1); lookDy = (1 - q) * pad * 2;
        break;
      }
      case LowerThirdLook::Theatre: {
        stackText(pad * 2.0, pad * 2.0, pad * 1.0, pad * 1.0, pad * 0.35);
        rect(0, 0, blockW, blockH, {43, 13, 23, 255});
        edge(pad * 0.2, pad * 0.2, blockW - pad * 0.4, blockH - pad * 0.4, titleH * 0.055, gold);
        overWords = true;
        const double curtainW = pad * 0.6 + (blockW / 2 - pad * 0.6) * (1 - q);
        // Clip the ink as well: during a fade the curtains are translucent,
        // but the name must still wait for the opening between them.
        wordsClipMin = curtainW;
        wordsClipMax = blockW - curtainW;
        for (int side = 0; side < 2; ++side) {
          for (int i = 0; i < 12; ++i) {
            const double fold = 0.5 + 0.5 * std::sin(i * 1.7);
            const SDL_Color velvet {static_cast<Uint8>(100 + fold * 65), 20, 37, 255};
            rect(side == 0 ? curtainW * i / 12 : blockW - curtainW + curtainW * i / 12,
                 pad * 0.4, curtainW / 12 + titleH * 0.003, blockH - pad * 0.8, velvet);
          }
        }
        stroke(pad * 0.3, pad * 0.33, blockW - pad * 0.3, pad * 0.33, titleH * 0.07, gold);
        overWords = false;
        break;
      }
      case LowerThirdLook::Placard: {
        stackText(pad * 1.4, pad * 1.4, pad * 0.65, pad * 0.65, pad * 0.4);
        rect(pad * 0.2, pad * 0.25, blockW, blockH, black, 120);
        rect(0, 0, blockW, blockH, {246, 214, 76, 255});
        rect(pad * 0.45, pad * 0.3, blockW - pad * 0.9, blockH - pad * 0.6, black);
        for (int i = 0; i < 4; ++i) disc(i % 2 ? blockW - pad * 0.23 : pad * 0.23,
            i / 2 ? blockH - pad * 0.23 : pad * 0.23, titleH * 0.045, pencil);
        lookAngle = (1 - q) * 14 * std::cos(p * tau); lookDy = -(1 - q) * blockH;
        break;
      }
      case LowerThirdLook::Rail: {
        stackText(pad * 0.4, pad * 0.4, pad * 0.6, pad * 1.1, pad * 0.3);
        const double y = blockH - pad * 0.55;
        stroke(0, y, blockW * q, y, titleH * 0.09, accent);
        stroke(0, y + pad * 0.25, blockW * q, y + pad * 0.25, titleH * 0.025, white);
        for (int i = 0; i < 6; ++i) {
          const double x = blockW * (i + 0.15) / 6;
          if (x <= blockW * q) disc(x, y, titleH * 0.09, white);
        }
        disc(blockW * q, y, titleH * 0.14, accent);
        wordRight = entryPhase(0.1, 0.9);
        break;
      }
      case LowerThirdLook::Survey: {
        stackText(titleH * 1.8, pad * 1.0, pad * 0.75, pad * 0.75, pad * 0.3);
        rect(0, 0, blockW, blockH, {238, 226, 199, 255});
        const double x = titleH * 0.85, y = blockH / 2;
        ring(x, y, titleH * 0.63, titleH * 0.025, pencil, -tau / 4, tau * q);
        triangle({x, y - titleH * 0.58 * q}, {x - pad * 0.25, y + pad * 0.3}, {x + pad * 0.25, y}, redInk);
        triangle({x, y + titleH * 0.58 * q}, {x - pad * 0.25, y}, {x + pad * 0.25, y - pad * 0.3}, pencil);
        for (int i = 0; i < 24; ++i) rect(blockW * i / 24, blockH - pad * (i % 4 == 0 ? 0.35 : 0.16),
            titleH * 0.025, pad * (i % 4 == 0 ? 0.35 : 0.16), pencil);
        wordRight = entryPhase(0.2, 1);
        break;
      }
      case LowerThirdLook::Tab: {
        stackText(pad, pad * 1.3, pad * 0.65, pad * 0.65, pad * 0.45);
        const double splitY = subY - pad * 0.2;
        polygon({{0, 0}, {blockW - pad, 0}, {blockW, pad}, {blockW, splitY}, {0, splitY}}, accent);
        rect(0, splitY, blockW * entryPhase(0.25, 1), blockH - splitY, barColour);
        lookDy = -(1 - q) * pad * 4; wordsAlpha = entryPhase(0.25, 0.85);
        break;
      }
      case LowerThirdLook::Ticket: {
        stackText(titleH * 1.8, pad, pad * 0.8, pad * 0.8, pad * 0.3);
        const double stub = titleH * 1.3, notch = pad * 0.3;
        rect(notch, 0, blockW - notch * 2, blockH, paper);
        for (int i = 0; i < 8; ++i) {
          const double y = blockH * i / 8;
          rect(0, y + notch, notch, blockH / 8 - notch * 2, redInk);
          rect(blockW - notch, y + notch, notch, blockH / 8 - notch * 2, paper);
        }
        rect(notch, 0, stub - notch, blockH, redInk);
        for (int i = 0; i < 10; ++i) rect(stub - titleH * 0.025, blockH * (i + 0.2) / 10,
            titleH * 0.05, blockH * 0.055, paper);
        for (int i = 0; i < 11; ++i) rect(pad * 0.35, pad * 0.6 + i * (blockH - pad * 1.3) / 11,
            stub - pad * 0.8, titleH * (i % 3 == 0 ? 0.035 : 0.06), paper, 180);
        lookAngle = (1 - q) * -12; lookDx = (1 - q) * -blockW * 0.2;
        wordsAlpha = entryPhase(0.15, 0.8);
        break;
      }
      case LowerThirdLook::Capsule: {
        stackText(pad * 1.5, pad * 1.5, pad * 0.5, pad * 0.5, pad * 0.35);
        const double width = std::max(blockH, blockH + (blockW - blockH) * q);
        const double x = (blockW - width) / 2;
        pill(x, 0, width, blockH, accent);
        pill(x + titleH * 0.045, titleH * 0.045, width - titleH * 0.09, blockH - titleH * 0.09, barColour);
        wordsClipMin = x + pad * 0.7; wordsClipMax = x + width - pad * 0.7;
        wordsAlpha = entryPhase(0.45, 1);
        break;
      }
      case LowerThirdLook::Film: {
        stackText(pad, pad, pad * 1.35, pad * 1.35, pad * 0.3);
        const double railH = pad * 0.7, holeW = pad * 0.6, pitch = pad * 1.1;
        rect(0, railH, blockW, blockH - railH * 2, black);
        for (int side = 0; side < 2; ++side) {
          const double y = side == 0 ? 0 : blockH - railH;
          rect(0, y, blockW, railH * 0.15, black);
          rect(0, y + railH * 0.85, blockW, railH * 0.15, black);
          const double roll = std::fmod(seconds * pad * 0.85, pitch);
          for (double x = -pitch + roll; x < blockW; x += pitch) {
            const double left = std::max(0.0, x + holeW), right = std::min(blockW, x + pitch);
            rect(left, y + railH * 0.15, right - left, railH * 0.7, black);
          }
        }
        edge(0, railH, blockW, blockH - railH * 2, titleH * 0.025, {109, 91, 63, 255});
        wordRight = q; lookDx = -(1 - q) * blockW * 0.25;
        break;
      }
      case LowerThirdLook::Stacked: {
        stackText(pad * 1.2, pad * 1.2, pad * 0.7, pad * 0.7, pad * 0.35);
        const double spread = pad * (0.4 + (1 - q) * 3);
        polygon({{-spread, spread}, {blockW - spread, -spread * 0.3}, {blockW, blockH}, {0, blockH + spread}}, {40, 161, 164, 255});
        polygon({{spread, -spread}, {blockW + spread, spread * 0.2}, {blockW, blockH + spread}, {0, blockH}}, {227, 97, 80, 255});
        rect(0, 0, blockW, blockH, paper);
        wordsAlpha = entryPhase(0.3, 0.9); lookAngle = -1.5;
        break;
      }
      case LowerThirdLook::Terminal: {
        stackText(pad * 1.1, pad * 1.8, pad * 0.85, pad * 0.85, pad * 0.45);
        rect(0, 0, blockW, blockH, {4, 17, 11, 255});
        edge(0, 0, blockW, blockH, titleH * 0.035, {50, 135, 77, 255});
        for (int i = 0; i < 36; ++i) rect(0, blockH * i / 36, blockW, titleH * 0.012, {102, 226, 132, 255}, 18);
        overWords = true;
        if (p < 1 || std::fmod(seconds, 1.0) < 0.55) {
          const double cursorW = titleH * 0.38;
          const double cursorX = rightSide && !rtlText
            ? titleX + titleW - widthAt(shownTex, titleH) - titleH * 0.06 - cursorW
            : titleX + widthAt(shownTex, titleH) + titleH * 0.06;
          rect(cursorX, titleY + titleH * 0.1, cursorW, titleH * 0.85, titleInk);
        }
        overWords = false;
        break;
      }
      case LowerThirdLook::Window: {
        stackText(pad * 0.9, pad * 0.9, pad * 1.3, pad * 0.65, pad * 0.3);
        const double open = entryPhase(0.1, 0.65);
        if (p < 0.65) {
          for (int i = 0; i < 4; ++i) {
            const double f = std::clamp(open - i * 0.08, 0.03, 1.0);
            edge((blockW * (1 - f)) / 2, blockH * (1 - f) / 2, blockW * f, blockH * f, titleH * 0.025, white);
          }
        } else {
          rect(pad * 0.18, pad * 0.2, blockW, blockH, black, 100);
          rect(0, 0, blockW, blockH, {192, 194, 195, 255});
          stroke(0, 0, blockW, 0, titleH * 0.08, white); stroke(0, 0, 0, blockH, titleH * 0.08, white);
          stroke(0, blockH, blockW, blockH, titleH * 0.08, pencil); stroke(blockW, 0, blockW, blockH, titleH * 0.08, pencil);
          rect(pad * 0.2, pad * 0.2, blockW - pad * 0.4, pad * 0.7, {22, 42, 113, 255});
          rect(blockW - pad * 0.85, pad * 0.3, pad * 0.45, pad * 0.45, {192, 194, 195, 255});
          stroke(blockW - pad * 0.78, pad * 0.37, blockW - pad * 0.47, pad * 0.67, titleH * 0.025, pencil);
          stroke(blockW - pad * 0.78, pad * 0.67, blockW - pad * 0.47, pad * 0.37, titleH * 0.025, pencil);
        }
        wordsAlpha = entryPhase(0.65, 0.8);
        break;
      }
      case LowerThirdLook::Diskette: {
        stackText(titleH * 3.25, pad, pad * 0.8, pad * 0.8, pad * 0.3);
        const double side = std::max(blockH, titleH * 2.7);
        blockH = side;
        titleY = (side - titleH - (subTex ? subH + pad * 0.3 : 0)) / 2;
        subY = titleY + titleH + pad * 0.3;
        const double slide = easeOut(entryPhase(0.15, 0.95));
        const double shift = (1 - slide) * (blockW - side);
        // Fallback ascenders and descenders extend beyond the primary line.
        // Fit the paper to the ink, so Arabic marks stay inside the nameplate.
        const SDL_FRect titleBounds = titleTex ? scaledLabelRect(*titleTex, titleX, titleY, titleH) : SDL_FRect{};
        const SDL_FRect subBounds = subTex ? scaledLabelRect(*subTex, subX, subY, subH) : titleBounds;
        const double paperTop = std::min(side * 0.16, titleBounds.y - pad * 0.3);
        const double paperBottom = std::max(side * 0.86, subBounds.y + subBounds.h + pad * 0.3);
        rect(side * 0.8, paperTop, (blockW - side * 0.8) * slide, paperBottom - paperTop, {222, 224, 217, 255});
        rect(side * 0.8, paperTop, (blockW - side * 0.8) * slide, titleH * 0.07, accent);
        titleX -= shift; subX -= shift; wordsAlpha = entryPhase(0.2, 0.7);
        wordsClipMin = side;
        overWords = true;
        polygon({{0, 0}, {side * 0.83, 0}, {side, side * 0.17}, {side, side}, {0, side}}, {49, 57, 78, 255});
        edge(side * 0.05, side * 0.06, side * 0.88, side * 0.89, titleH * 0.025, {97, 105, 122, 255});
        rect(side * 0.25, 0, side * 0.43, side * 0.4, black);
        const double shutter = side * 0.17 * entryPhase(0.2, 0.8);
        rect(side * 0.18 + shutter, 0, side * 0.47, side * 0.39, {168, 179, 187, 255});
        rect(side * 0.44 + shutter, side * 0.045, side * 0.11, side * 0.28, black);
        stroke(side * 0.23 + shutter, side * 0.035, side * 0.23 + shutter, side * 0.35, titleH * 0.025, white);
        rect(side * 0.14, side * 0.5, side * 0.72, side * 0.44, white);
        rect(side * 0.14, side * 0.5, side * 0.72, side * 0.07, redInk);
        for (int i = 0; i < 3; ++i) stroke(side * 0.2, side * (0.67 + i * 0.085), side * 0.8,
            side * (0.67 + i * 0.085), titleH * 0.018, {130, 147, 159, 255});
        rect(side * 0.045, side * 0.88, side * 0.055, side * 0.055, black);
        overWords = false;
        break;
      }
      case LowerThirdLook::Cassette: {
        stackText(pad * 1.4, pad * 1.4, pad * 0.65, titleH * 1.6, pad * 0.3);
        const double cut = pad * 0.45;
        polygon({{cut, 0}, {blockW - cut, 0}, {blockW, cut}, {blockW, blockH}, {0, blockH}, {0, cut}}, {45, 44, 42, 255});
        rect(pad * 0.5, pad * 0.35, blockW - pad, subY + subH + pad * 0.2, paper);
        rect(pad * 0.5, pad * 0.35, blockW - pad, titleH * 0.08, redInk);
        const double reelY = blockH - titleH * 0.82;
        pill(blockW * 0.25 - titleH * 0.5, reelY - titleH * 0.48, blockW * 0.5 + titleH, titleH * 0.96, black);
        overWords = true;
        for (int side = 0; side < 2; ++side) {
          const double x = blockW * (side == 0 ? 0.27 : 0.73);
          disc(x, reelY, titleH * 0.44, {183, 173, 146, 255});
          ring(x, reelY, titleH * 0.35, titleH * 0.075, {74, 61, 44, 255});
          disc(x, reelY, titleH * 0.12, black);
          for (int i = 0; i < 6; ++i) {
            const double a = seconds * 1.8 + i * tau / 6;
            stroke(x + titleH * 0.15 * std::cos(a), reelY + titleH * 0.15 * std::sin(a),
                   x + titleH * 0.3 * std::cos(a), reelY + titleH * 0.3 * std::sin(a), titleH * 0.055, black);
          }
        }
        overWords = false;
        for (int i = 0; i < 4; ++i) disc(i % 2 ? blockW - pad * 0.24 : pad * 0.24,
            i / 2 ? blockH - pad * 0.24 : pad * 0.24, titleH * 0.035, white);
        lookDy = (1 - q) * blockH * 0.6; lookAngle = (1 - q) * -5;
        break;
      }
      case LowerThirdLook::Cartridge: {
        stackText(pad * 2, pad * 2, pad * 0.9, pad * 1.25, pad * 0.3);
        polygon({{pad * 0.5, 0}, {blockW - pad * 0.5, 0}, {blockW, pad * 0.5},
                 {blockW, blockH}, {0, blockH}, {0, pad * 0.5}}, {141, 147, 152, 255});
        for (int side = 0; side < 2; ++side) for (int i = 0; i < 7; ++i) {
          const double x = side == 0 ? pad * 0.2 : blockW - pad * 1.25;
          rect(x, pad * 0.9 + i * (blockH - pad * 1.8) / 7, pad * 1.05, titleH * 0.045, {77, 84, 91, 255});
        }
        rect(pad * 1.55, pad * 0.35, blockW - pad * 3.1, blockH - pad * 1.25, {224, 215, 181, 255});
        rect(pad * 1.55, pad * 0.35, blockW - pad * 3.1, pad * 0.35, {173, 59, 45, 255});
        rect(blockW * 0.3, blockH - pad * 0.5, blockW * 0.4, pad * 0.5, black);
        for (int i = 0; i < 14; ++i) rect(blockW * (0.32 + i * 0.027), blockH - pad * 0.45,
            blockW * 0.014, pad * 0.4, gold);
        lookDy = -(1 - q) * blockH; lookScale = 1 + 0.045 * std::sin(p * tau * 2) * (1 - p);
        break;
      }
      case LowerThirdLook::Blueprint: {
        stackText(pad * 1.8, pad * 1.8, pad * 1.25, pad * 1.25, pad * 0.35);
        rect(0, 0, blockW, blockH, {22, 67, 126, 255});
        for (int i = 0; i <= 32; ++i) rect(blockW * i / 32, 0, titleH * 0.014, blockH, white, i % 4 == 0 ? 30 : 14);
        for (int i = 0; i <= 12; ++i) rect(0, blockH * i / 12, blockW, titleH * 0.014, white, i % 4 == 0 ? 30 : 14);
        const double span = (blockW / 2 - pad * 0.65) * q;
        for (int i = 0; i < 2; ++i) {
          const double y = i == 0 ? pad * 0.55 : blockH - pad * 0.55;
          stroke(blockW / 2 - span, y, blockW / 2 + span, y, titleH * 0.025, white);
          for (int side = 0; side < 2; ++side) {
            const double x = blockW / 2 + (side ? span : -span);
            stroke(x - pad * 0.16, y + pad * 0.2, x + pad * 0.16, y - pad * 0.2, titleH * 0.025, white);
          }
        }
        stroke(pad * 0.65, blockH / 2 * (1 - q), pad * 0.65, blockH / 2 * (1 + q), titleH * 0.025, white);
        wordsClipMin = blockW * (1 - q) / 2; wordsClipMax = blockW * (1 + q) / 2;
        break;
      }
      case LowerThirdLook::Circuit: {
        stackText(pad * 2.5, pad * 2.5, pad * 0.85, pad * 0.85, pad * 0.35);
        rect(0, 0, blockW, blockH, {20, 72, 51, 255});
        edge(pad * 0.2, pad * 0.2, blockW - pad * 0.4, blockH - pad * 0.4, titleH * 0.025, {70, 126, 83, 255});
        for (int side = 0; side < 2; ++side) for (int i = 0; i < 5; ++i) {
          const double sign = side == 0 ? 1.0 : -1.0;
          const double x = side == 0 ? pad * 0.45 : blockW - pad * 0.45;
          const double y = pad * 0.5 + i * (blockH - pad) / 4;
          const double endX = x + sign * pad * (1.0 + (i % 2) * 0.5);
          stroke(x, y, endX, y, titleH * 0.035, gold, static_cast<int>(255 * q));
          stroke(endX, y, endX + sign * pad * 0.3, y + pad * 0.3, titleH * 0.035, gold, static_cast<int>(255 * q));
          ring(x, y, titleH * 0.075, titleH * 0.025, gold);
          const double pulse = std::fmod(seconds * 0.45 + i * 0.17, 1.0);
          disc(x + (endX - x) * pulse, y, titleH * 0.045, {188, 255, 164, 255}, static_cast<int>(255 * q));
        }
        rect(pad * 2.05, pad * 0.45, blockW - pad * 4.1, blockH - pad * 0.9, {13, 40, 29, 255});
        wordRight = entryPhase(0.2, 0.9);
        break;
      }
      case LowerThirdLook::Equalizer: {
        stackText(titleH * 2.5, pad, pad * 0.65, pad * 0.65, pad * 0.35);
        rect(0, 0, blockW, blockH, {13, 20, 27, 255});
        // Listen to the programme's host, not the graphics playlist: its own
        // silent text cue can never tell us what the audience is hearing.
        const int host = project_.outputs.empty() ? -1 : project_.outputs[0].hostDeckIndex;
        const auto* programme = runtimeForDeck(host);
        // The audio analysis retains its last sample when transport stops.
        // Only a playing host can drive the lamps above their idle motion.
        const double level = programme && programme->mediaEngine &&
                             programme->mediaEngine->state() == TransportState::Playing
          ? std::clamp(static_cast<double>(programme->mediaEngine->programAudioLevel01()), 0.0, 1.0) : 0.0;
        for (int i = 0; i < 9; ++i) {
          const double response = std::clamp(std::sqrt(level) * (0.68 + 0.32 * std::sin(seconds * 9 + i * 1.8)), 0.0, 1.0);
          const double idle = 0.055 + 0.045 * (0.5 + 0.5 * std::sin(seconds * 1.5 + i));
          const double lit = 12 * std::max(response, idle) * q;
          for (int j = 0; j < 12; ++j) rect(pad * 0.4 + i * titleH * 0.2,
              blockH - pad * 0.55 - (j + 1) * (blockH - pad * 1.1) / 12,
              titleH * 0.13, (blockH - pad * 1.1) / 15,
              j > 9 ? SDL_Color{241, 97, 66, 255} : j > 6 ? amber : SDL_Color{70, 221, 154, 255},
              static_cast<int>(25 + 230 * std::clamp(lit - j, 0.0, 1.0)));
        }
        stroke(titleX, blockH - pad * 0.25, titleX + (blockW - titleX - pad) * q, blockH - pad * 0.25, titleH * 0.025, accent);
        wordsAlpha = entryPhase(0.2, 0.9); lookScale = 0.94 + q * 0.06;
        break;
      }
      case LowerThirdLook::Dotmatrix: {
        stackText(pad * 1.2, pad * 1.2, pad * 0.8, pad * 0.8, pad * 0.45);
        rect(0, 0, blockW, blockH, {24, 19, 13, 255});
        edge(0, 0, blockW, blockH, titleH * 0.06, {100, 76, 42, 255});
        // A fixed dot pitch is a material, not a screen-pixel effect: it scales
        // with the lettering and costs the same number of cells at 4K.
        const double pitch = titleH / 10;
        for (double y = pad * 0.3; y < blockH - pad * 0.2; y += pitch)
          for (double x = pad * 0.3; x < blockW - pad * 0.2; x += pitch)
            // At 720p these are subpixel lamps. Six sides retain their shape
            // at 4K without submitting reel-sized meshes for every dark LED.
            disc(x, y, pitch * 0.18, amber, 24, 6);
        overWords = true;
        for (double x = titleX; x < titleX + titleW; x += pitch)
          rect(x, titleY, pitch * 0.23, titleH, {24, 19, 13, 255});
        for (double y = titleY; y < titleY + titleH; y += pitch)
          rect(titleX, y, titleW, pitch * 0.23, {24, 19, 13, 255});
        overWords = false;
        wordsAlpha = entryPhase(0.1, 0.35);
        break;
      }
      case LowerThirdLook::Stamp: {
        stackText(pad * 1.3, pad * 1.3, pad * 0.85, pad * 0.85, pad * 0.45);
        rect(pad * 0.18, pad * 0.2, blockW, blockH, black, 65);
        rect(0, 0, blockW, blockH, paper);
        edge(pad * 0.2, pad * 0.2, blockW - pad * 0.4, blockH - pad * 0.4, titleH * 0.095, redInk);
        edge(pad * 0.48, pad * 0.48, blockW - pad * 0.96, blockH - pad * 0.96, titleH * 0.022, redInk);
        for (int i = 0; i < 50; ++i) {
          const double x = pad * 0.2 + (blockW - pad * 0.4) * ((i * 37) % 101) / 101;
          rect(x, i % 2 ? pad * 0.22 : blockH - pad * 0.39, titleH * 0.02, titleH * 0.045, paper);
        }
        lookScale = 1 + 0.8 * std::pow(1 - entryPhase(0, 0.65), 2);
        lookAngle = -3 + (1 - p) * 4 * std::sin(p * tau * 4);
        lookDy = -(1 - q) * pad * 2; wordsAlpha = entryPhase(0.0, 0.3);
        break;
      }
      case LowerThirdLook::Sticky: {
        stackText(pad * 1.35, pad * 1.8, pad * 1.2, pad * 1.25, pad * 0.4);
        const double curl = pad * 1.1;
        polygon({{pad * 0.2, pad * 0.2}, {blockW + pad * 0.2, pad * 0.2},
                 {blockW + pad * 0.4, blockH - curl}, {blockW - curl, blockH + pad * 0.4}, {pad * 0.2, blockH}}, black, 75);
        polygon({{0, 0}, {blockW, 0}, {blockW, blockH - curl}, {blockW - curl, blockH}, {0, blockH}}, {250, 227, 110, 255});
        rect(0, 0, blockW, pad * 0.55, {231, 202, 87, 255});
        triangle({blockW - curl, blockH - curl}, {blockW, blockH - curl}, {blockW - curl, blockH}, {255, 247, 179, 255});
        lookDy = -(1 - q) * blockH * 1.6;
        lookAngle = 2 + 16 * (1 - q) * std::sin(p * tau * 1.3);
        break;
      }
      case LowerThirdLook::Notebook: {
        stackText(pad * 2.2, pad, pad * 0.8, pad * 0.8, pad * 0.5);
        rect(pad * 0.15, pad * 0.18, blockW, blockH, black, 90);
        rect(0, 0, blockW, blockH, {247, 245, 227, 255});
        for (int i = 0; i < 7; ++i) stroke(pad * 0.7, blockH * (i + 0.5) / 7, blockW,
            blockH * (i + 0.5) / 7, titleH * 0.018, {91, 143, 189, 255}, 120);
        stroke(pad * 1.7, 0, pad * 1.7, blockH, titleH * 0.03, redInk, 180);
        overWords = true;
        for (int i = 0; i < 6; ++i) {
          const double y = blockH * (i + 0.5) / 6;
          disc(pad * 0.45, y, titleH * 0.08, {93, 86, 69, 255});
          ring(pad * 0.16, y, titleH * 0.18, titleH * 0.06, {165, 169, 169, 255}, tau * 0.1, tau * 0.8);
          ring(pad * 0.16, y, titleH * 0.18, titleH * 0.018, white, tau * 0.15, tau * 0.5);
        }
        overWords = false;
        lookAngle = (1 - q) * -16; lookDx = -(1 - q) * pad * 3;
        wordsAlpha = entryPhase(0.25, 0.85);
        break;
      }
      case LowerThirdLook::Sketch: {
        stackText(pad, pad, pad * 0.75, pad * 0.75, pad * 0.35);
        rect(0, 0, blockW, blockH, {239, 235, 218, 255});
        for (int i = 0; i < 3; ++i) {
          const double o = titleH * (0.025 + i * 0.055);
          stroke(-o, pad * 0.1 + o, blockW * q, -o, titleH * 0.02, pencil, 180 - i * 35);
          stroke(blockW + o, 0, blockW - o, blockH * q, titleH * 0.02, pencil, 180 - i * 35);
          stroke(blockW, blockH + o, blockW * (1 - q), blockH - o, titleH * 0.02, pencil, 180 - i * 35);
        }
        stroke(pad, titleY + titleH + pad * 0.1, pad + titleW * q, titleY + titleH, titleH * 0.045, redInk);
        wordRight = entryPhase(0.1, 1);
        break;
      }
      case LowerThirdLook::Confetti: {
        stackText(pad * 1.4, pad * 1.4, pad * 0.75, pad * 0.75, pad * 0.35);
        pill(0, 0, blockW, blockH, {100, 43, 131, 255});
        lookScale = 0.85 + 0.15 * q + 0.1 * std::sin(p * tau) * (1 - p);
        overWords = true;
        static const SDL_Color colours[] = {{255, 201, 65, 255}, {243, 108, 146, 255},
                                            {74, 213, 195, 255}, {248, 241, 221, 255}};
        for (int i = 0; i < 38; ++i) {
          const double t = p;
          const double velocity = ((i * 37) % 79) / 79.0;
          const double x = blockW / 2 + (velocity - 0.5) * (blockW + pad * 5) * t;
          const double y = blockH * 0.15 - titleH * (2 + (i % 5) * 0.3) * t + titleH * 5 * t * t;
          const double a = i + p * tau * 2, len = titleH * 0.15;
          stroke(x, y, x + len * std::cos(a), y + len * std::sin(a), titleH * 0.055,
                 colours[i % 4], static_cast<int>(255 * (1 - entryPhase(0.72, 1))));
        }
        overWords = false;
        wordsAlpha = entryPhase(0.15, 0.75);
        break;
      }
      case LowerThirdLook::Marquee: {
        stackText(pad * 1.8, pad * 1.8, pad * 1.55, pad * 1.55, pad * 0.35);
        rect(0, 0, blockW, blockH, {35, 24, 24, 255});
        edge(pad * 0.14, pad * 0.14, blockW - pad * 0.28, blockH - pad * 0.28, titleH * 0.06, {140, 98, 48, 255});
        edge(pad * 0.9, pad * 0.9, blockW - pad * 1.8, blockH - pad * 1.8, titleH * 0.035, gold);
        overWords = true;
        const int nx = 20, ny = 6, count = 2 * (nx + ny);
        for (int i = 0; i < count; ++i) {
          double x, y;
          if (i < nx) { x = pad * 0.5 + (blockW - pad) * i / nx; y = pad * 0.5; }
          else if (i < nx + ny) { x = blockW - pad * 0.5; y = pad * 0.5 + (blockH - pad) * (i - nx) / ny; }
          else if (i < nx * 2 + ny) { x = blockW - pad * 0.5 - (blockW - pad) * (i - nx - ny) / nx; y = blockH - pad * 0.5; }
          else { x = pad * 0.5; y = blockH - pad * 0.5 - (blockH - pad) * (i - nx * 2 - ny) / ny; }
          const bool lit = p < 1 ? i < p * count : (i + static_cast<int>(seconds * 7)) % 4 != 0;
          if (lit) disc(x, y, titleH * 0.115, amber, 40);
          disc(x, y, titleH * 0.07, lit ? SDL_Color{255, 222, 146, 255} : SDL_Color{99, 70, 37, 255});
          if (lit) disc(x - titleH * 0.02, y - titleH * 0.02, titleH * 0.022, white);
        }
        overWords = false;
        wordsAlpha = entryPhase(0.3, 0.85);
        break;
      }
      case LowerThirdLook::Bar:
      default: {
        const double textW = std::max(titleW, subW);
        blockW = textW + pad * 2.0 + accentW;
        blockH = pad * 1.4 + titleH + (subTex ? subH + pad * 0.25 : 0.0);
        boxes.push_back({0.0, 0.0, blockW, blockH, barColour, 240});
        boxes.push_back({rightSide ? blockW - accentW : 0.0, 0.0, accentW, blockH, accent, 255});
        const double tx = rightSide ? pad : accentW + pad;
        titleX = rightSide ? blockW - accentW - pad - titleW : tx;
        subX = rightSide ? blockW - accentW - pad - subW : tx;
        titleY = pad * 0.7;
        subY = titleY + titleH + pad * 0.25;
        break;
      }
    }

    // Mirror the furniture with the words: moving just the words puts a right-
    // aligned name on top of a cassette reel or a folder tab. Textures themselves
    // stay unmirrored, preserving the shaper's glyph order and Arabic joins.
    if (d.look > LowerThirdLook::Scroll && rightSide) {
      titleX = blockW - titleX - titleW;
      subX = blockW - subX - subW;
      for (Box& box : boxes) box.x = blockW - box.x - box.w;
      for (auto* mesh : {&underWords, &overWordsMesh})
        for (SDL_Vertex& vertex : *mesh) vertex.position.x = static_cast<float>(blockW - vertex.position.x);
      const double oldLeft = wordLeft;
      wordLeft = 1.0 - wordRight;
      wordRight = 1.0 - oldLeft;
      const double oldMin = wordsClipMin;
      wordsClipMin = blockW - wordsClipMax;
      wordsClipMax = blockW - oldMin;
      lookDx = -lookDx;
      lookAngle = -lookAngle;
    }
    // Long names shrink as a complete object, furniture included. The original
    // thirteen retain their existing layout; the added materials leave room
    // for a right-side anchor and a small tilt without crossing the frame.
    const double layoutFit = d.look > LowerThirdLook::Scroll
      ? std::min(1.0, target.w * 0.84 / std::max(1.0, blockW)) : 1.0;
    // Where the block sits on the frame.
    // Sideline's three slashes stand outside the plate. At double size a
    // short name does not trigger fitting, so reserve their overhang too.
    const double marginX = std::max(target.w * 0.055,
      d.look == LowerThirdLook::Sideline ? pad * 2.4 * layoutFit : 0.0);
    const double bottom = target.h * std::clamp(d.height, 0.0, 0.8);
    double blockX = target.x + marginX;
    if (d.look == LowerThirdLook::Glass) {
      blockX = target.x;
    } else if (d.side == 1) {
      blockX = target.x + (target.w - blockW * layoutFit) / 2.0;
    } else if (placedRight) {
      blockX = target.x + target.w - marginX - blockW * layoutFit;
    }
    const double blockY = target.y + target.h - bottom - blockH * layoutFit;

    // ── THE MOVE ────────────────────────────────────────────────────────
    const double e = easeOut(p);
    double alpha = 1.0;
    double dx = 0.0, dy = 0.0, scale = 1.0;
    double barFrac = 1.0;       // Grow / Typewriter: how much of each box is drawn
    double textAlpha = 1.0;
    double wipe = 1.0;
    switch (move) {
      case LowerThirdMove::Fade:
        alpha = p;
        break;
      case LowerThirdMove::SlideLeft:
        dx = -(1.0 - e) * (blockX - target.x + blockW + 8.0);
        break;
      case LowerThirdMove::SlideRight:
        dx = (1.0 - e) * (target.x + target.w - blockX + 8.0);
        break;
      case LowerThirdMove::SlideUp:
        dy = (1.0 - e) * (target.y + target.h - blockY + 8.0);
        break;
      case LowerThirdMove::Wipe:
        wipe = e;
        break;
      case LowerThirdMove::Grow:
        barFrac = easeOut(std::clamp(p / 0.6, 0.0, 1.0));
        textAlpha = std::clamp((p - 0.5) / 0.5, 0.0, 1.0);
        break;
      case LowerThirdMove::Typewriter:
        barFrac = easeOut(std::clamp(p / 0.35, 0.0, 1.0));
        textAlpha = 1.0;
        break;
      case LowerThirdMove::Pop: {
        // Back-out: past 1 and back, the overshoot that makes it spring.
        const double c1 = 1.70158;
        const double c3 = c1 + 1.0;
        const double x = p - 1.0;
        scale = std::max(0.0, 1.0 + c3 * x * x * x + c1 * x * x);
        alpha = std::clamp(p * 3.0, 0.0, 1.0);
        break;
      }
      default:
        break;
    }
    // ARCADE BREATHES. Once it is fully in, a slow bob and a small tilt, on the
    // cue's own clock -- so it scrubs, and two outputs showing it tilt
    // together. Measured from the end of the move in, so the move in is
    // untouched. It KEEPS GOING THROUGH THE MOVE OUT: it used to stop the
    // moment the strap began to leave, so the tilt and the bob snapped to zero
    // mid-swing and the strap jumped as it went (James, 2026-12-02).
    scale *= lookScale;
    dx += lookDx * layoutFit;
    dy += lookDy * layoutFit;
    double angle = lookAngle;
    if ((arcade || d.wiggle) && (leaving || p >= 1.0)) {
      const double idle = std::max(0.0, seconds - std::max(0.0, d.inSeconds));
      const double w = 2.0 * 3.14159265358979 * idle / 1.2;
      const double ramp = std::clamp(idle / 0.3, 0.0, 1.0);   // eases into the wobble
      angle += ramp * (-1.5 + 1.0 * std::sin(w));
      dy += ramp * -titleH * 0.08 * (0.5 - 0.5 * std::cos(w));
    }
    // COMIC sits at a jaunty angle from the start, through every move.
    if (d.look == LowerThirdLook::Comic) {
      angle += -3.0;
    }
    // NEON STRIKES. For half a second after it arrives the sign stutters on
    // and off the way a tube does catching, then holds -- on the cue clock,
    // so it scrubs.
    if (d.look == LowerThirdLook::Neon && !leaving) {
      const double since = seconds - std::max(0.0, d.inSeconds) * 0.6;
      if (since > 0.0 && since < 0.55) {
        static const bool kPattern[] = {true, false, true, true, false, true, false, true, true, true, false};
        const int slot = static_cast<int>(since / 0.05);
        if (!kPattern[std::min(slot, 10)]) {
          alpha *= 0.25;
        }
      }
    }
    const double cx = blockX + blockW * layoutFit / 2.0;
    const double cy = blockY + blockH * layoutFit / 2.0;
    auto place = [&](double x, double y, double w, double h) {
      SDL_FRect r;
      r.x = static_cast<float>(cx + (x - blockW / 2.0) * layoutFit * scale + dx);
      r.y = static_cast<float>(cy + (y - blockH / 2.0) * layoutFit * scale + dy);
      r.w = static_cast<float>(w * layoutFit * scale);
      r.h = static_cast<float>(h * layoutFit * scale);
      return r;
    };

    // Clipped to the frame, and to the wipe when there is one.
    SDL_Rect previousClip {};
    const bool hadClip = SDL_RenderClipEnabled(renderer);
    if (hadClip) {
      SDL_GetRenderClipRect(renderer, &previousClip);
    }
    SDL_Rect clip = target;
    if (wipe < 1.0) {
      const int shown = static_cast<int>(std::lround(blockW * layoutFit * wipe));
      const double wipeX = d.look > LowerThirdLook::Scroll && rightSide
        ? blockX + blockW * layoutFit * (1.0 - wipe) : blockX;
      clip = SDL_Rect {static_cast<int>(std::floor(wipeX)), target.y,
                       std::max(0, shown), target.h};
      SDL_GetRectIntersection(&clip, &target, &clip);
    }
    SDL_SetRenderClipRect(renderer, &clip);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    // THE SCROLL UNROLLS. Its two rolled ends start together in the middle and
    // travel out to the edges as it comes in, the parchment and the words
    // showing only between them, and roll back up on the way out -- the same
    // progress the move runs on, so it scrubs. Fully open it is drawn exactly
    // as it always was.
    double unroll = 1.0;
    if (!scrollRolls.empty() && p < 1.0) {
      unroll = p * p * (3.0 - 2.0 * p);
    }
    const bool unrolling = unroll < 1.0;
    const double openHalf = (blockW / 2.0 - scrollRollW) * unroll;
    if (unrolling) {
      const SDL_FRect span = place(blockW / 2.0 - openHalf, 0.0, openHalf * 2.0, blockH);
      SDL_Rect open {static_cast<int>(std::floor(span.x)), clip.y,
                     static_cast<int>(std::ceil(span.w)), clip.h};
      SDL_GetRectIntersection(&open, &clip, &open);
      SDL_SetRenderClipRect(renderer, &open);
    }
    auto isRoll = [&](std::size_t i) {
      return std::find(scrollRolls.begin(), scrollRolls.end(), i) != scrollRolls.end();
    };

    // Where the block's centre lands after the move: everything tilts about it.
    const float pivotX = static_cast<float>(cx + dx);
    const float pivotY = static_cast<float>(cy + dy);
    const double rad = angle * 3.14159265358979 / 180.0;
    const float cosA = static_cast<float>(std::cos(rad));
    const float sinA = static_cast<float>(std::sin(rad));
    for (std::size_t bi = 0; bi < boxes.size(); ++bi) {
      const Box& b = boxes[bi];
      if (unrolling && isRoll(bi)) {
        continue;   // drawn last, over the words, where they have travelled to
      }
      double w = b.w * barFrac;
      double x = rightSide ? b.x + (b.w - w) : b.x;
      SDL_FRect r = place(x, b.y, w, b.h);
      const Uint8 a8 = static_cast<Uint8>(std::clamp(b.alpha * alpha, 0.0, 255.0));
      if (angle == 0.0) {
        SDL_SetRenderDrawColor(renderer, b.fill.r, b.fill.g, b.fill.b, a8);
        SDL_RenderFillRect(renderer, &r);
        continue;
      }
      // A tilted box is two triangles; FillRect can only draw it square.
      const SDL_FColor col {b.fill.r / 255.0f, b.fill.g / 255.0f, b.fill.b / 255.0f, a8 / 255.0f};
      const float xs[4] = {r.x, r.x + r.w, r.x + r.w, r.x};
      const float ys[4] = {r.y, r.y, r.y + r.h, r.y + r.h};
      SDL_Vertex v[4];
      for (int k = 0; k < 4; ++k) {
        const float ox = xs[k] - pivotX, oy = ys[k] - pivotY;
        v[k].position = SDL_FPoint {pivotX + ox * cosA - oy * sinA, pivotY + ox * sinA + oy * cosA};
        v[k].color = col;
        v[k].tex_coord = SDL_FPoint {0.0f, 0.0f};
      }
      const int idx[6] = {0, 1, 2, 0, 2, 3};
      SDL_RenderGeometry(renderer, nullptr, v, 4, idx, 6);
    }

    auto drawMesh = [&](std::vector<SDL_Vertex>& mesh) {
      for (SDL_Vertex& vertex : mesh) {
        const double x = rightSide ? blockW - (blockW - vertex.position.x) * barFrac
                                   : vertex.position.x * barFrac;
        const SDL_FRect point = place(x, vertex.position.y, 0, 0);
        const float ox = point.x - pivotX, oy = point.y - pivotY;
        vertex.position = {pivotX + ox * cosA - oy * sinA, pivotY + ox * sinA + oy * cosA};
        vertex.color.a *= static_cast<float>(alpha);
      }
      if (!mesh.empty()) SDL_RenderGeometry(renderer, nullptr, mesh.data(), static_cast<int>(mesh.size()), nullptr, 0);
    };
    drawMesh(underWords);

    auto drawWords = [&](const TextTextureEntry* tex, double x, double y, double h,
                         double a, double fold = 1.0, double top = 0.0, double bottomPart = 1.0) {
      if (!tex || !tex->texture || tex->h <= 0 || a <= 0.0) {
        return;
      }
      const SDL_FRect scaled = scaledLabelRect(*tex, x, y, h);
      const double fullW = scaled.w;
      y = scaled.y;
      h = scaled.h;
      const double left = std::clamp(std::max(wordLeft, (wordsClipMin - x) / std::max(1.0, fullW)), 0.0, 1.0);
      const double right = std::clamp(std::min(wordRight, (wordsClipMax - x) / std::max(1.0, fullW)), left, 1.0);
      if (right <= left) return;
      const double w = fullW * (right - left);
      x += fullW * left;
      y += h * (top + (top == 0.0 ? (bottomPart - top) * (1 - fold) : 0.0));
      h *= (bottomPart - top) * fold;
      SDL_FRect source {static_cast<float>(tex->w * left), static_cast<float>(tex->h * top),
                        static_cast<float>(tex->w * (right - left)), static_cast<float>(tex->h * (bottomPart - top))};
      auto paint = [&](SDL_FRect dst) {
        if (angle == 0.0) SDL_RenderTexture(renderer, tex->texture, &source, &dst);
        else {
          const SDL_FPoint about {pivotX - dst.x, pivotY - dst.y};
          SDL_RenderTextureRotated(renderer, tex->texture, &source, &dst, angle, &about, SDL_FLIP_NONE);
        }
      };
      if (boxless) {
        SDL_SetTextureColorMod(tex->texture, 0, 0, 0);
        SDL_SetTextureAlphaMod(tex->texture, static_cast<Uint8>(std::clamp(150.0 * a, 0.0, 255.0)));
        paint(place(x + h * 0.05, y + h * 0.05, w, h));
        SDL_SetTextureColorMod(tex->texture, 255, 255, 255);
      }
      SDL_SetTextureAlphaMod(tex->texture, static_cast<Uint8>(std::clamp(255.0 * a, 0.0, 255.0)));
      paint(place(x, y, w, h));
      SDL_SetTextureAlphaMod(tex->texture, 255);
    };
    const bool travels = move == LowerThirdMove::SlideLeft || move == LowerThirdMove::SlideRight ||
                         move == LowerThirdMove::SlideUp;
    textAlpha *= wordsAlpha;
    // Slices of ONE shaped texture keep connected scripts connected. Flaps
    // count characters and run from the reading edge, never from UTF-8 bytes.
    if (d.look == LowerThirdLook::Scoreboard && !titleEnds.empty()) {
      const double seam = titleTex ? std::clamp(
        (titleTex->lineH * 0.5 + titleTex->top) / std::max(1.0, static_cast<double>(titleTex->h)), 0.0, 1.0) : 0.5;
      for (std::size_t i = 0; i < titleEnds.size(); ++i) {
        if (move == LowerThirdMove::Typewriter &&
            i >= static_cast<std::size_t>(std::lround(std::clamp((p - 0.3) / 0.7, 0.0, 1.0) * titleEnds.size()))) break;
        const double turn = std::clamp((p - 0.08 - 0.5 * i / titleEnds.size()) / 0.4, 0.0, 1.0);
        if (turn <= 0.0) continue;
        const std::size_t visual = rightSide ? titleEnds.size() - 1 - i : i;
        wordLeft = static_cast<double>(visual) / titleEnds.size();
        wordRight = static_cast<double>(visual + 1) / titleEnds.size();
        drawWords(titleTex, titleX, titleY, titleH, alpha * textAlpha * std::min(1.0, turn * 2), 1.0, 0.0, seam);
        if (turn > 0.5) drawWords(titleTex, titleX, titleY, titleH, alpha * textAlpha,
                                 std::max(0.01, -std::cos(turn * tau / 2)), seam, 1.0);
      }
      wordLeft = 0.0;
      wordRight = 1.0;
    } else {
      const double shownX = (rtlText && shownTex && shownTex != titleTex)
        ? titleX + titleW - widthAt(shownTex, titleH) : titleX;
      drawWords(shownTex, shownX, titleY, titleH, alpha * textAlpha);
    }
    // The subtitle trails on the moves that travel: drawn a little further
    // back along the same path.
    // Only where the subtitle has no box of its own to stay inside: on the
    // boxed looks the box travels with the block, and words trailing out of
    // it look like a fault rather than a flourish.
    if (travels && boxless && pSub < 1.0) {
      // The title's offset is (1 - e) of the way along the path; the
      // subtitle's is (1 - eSub), so it sits the difference further back.
      const double eSub = easeOut(pSub);
      double extraX = 0.0;
      double extraY = 0.0;
      if (move == LowerThirdMove::SlideLeft) {
        extraX = (eSub - e) * (blockX - target.x + blockW + 8.0);
      } else if (move == LowerThirdMove::SlideRight) {
        extraX = (e - eSub) * (target.x + target.w - blockX + 8.0);
      } else {
        extraY = (e - eSub) * (target.y + target.h - blockY + 8.0);
      }
      drawWords(subTex, subX + extraX, subY + extraY, subH, alpha * wordsAlpha);
    } else {
      drawWords(subTex, subX, subY, subH,
                alpha * (move == LowerThirdMove::Typewriter || d.look == LowerThirdLook::Terminal
                           ? std::clamp((p - 0.85) / 0.15, 0.0, 1.0) : textAlpha));
    }

    drawMesh(overWordsMesh);

    if (unrolling) {
      SDL_SetRenderClipRect(renderer, &clip);
      const double mid = blockW / 2.0;
      for (std::size_t i : scrollRolls) {
        const Box& b = boxes[i];
        // The left end's inner edge sits at mid - openHalf, the right end's at
        // mid + openHalf.
        const double shift = b.x < mid ? (mid - openHalf - scrollRollW)
                                       : (mid + openHalf) - (blockW - scrollRollW);
        SDL_FRect rr = place(b.x + shift, b.y, b.w, b.h);
        SDL_SetRenderDrawColor(renderer, b.fill.r, b.fill.g, b.fill.b,
                               static_cast<Uint8>(std::clamp(b.alpha * alpha, 0.0, 255.0)));
        SDL_RenderFillRect(renderer, &rr);
      }
    }

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderClipRect(renderer, hadClip ? &previousClip : nullptr);
  }

  // ── TEXT AS A SOURCE ──────────────────────────────────────────────────
  //
  // Words on the screen as the deck's PICTURE, not an overlay on someone
  // else's: a title card, a holding slide, a scrolling notice, a crawl.
  //
  // Everything moves on the cue's TRANSPORT position rather than a wall
  // clock. That is what makes a text cue scrub, pause and loop like any other
  // cue -- and it is why two outputs showing the same deck cannot drift apart,
  // which a wall clock would guarantee they eventually did.
  void renderTextCueIntoOutput(SDL_Renderer* renderer, const Cue& cue,
                               const SDL_Rect& target, double seconds,
                               double lowerThirdOutAt = -1.0) {
    if (!renderer || !fontLarge_ || target.w <= 0 || target.h <= 0) {
      return;
    }
    // With an effect or a style, as a picture of its own (drawCueLook).
    drawCueLook(renderer, cue, target, [&](const SDL_Rect& at) {
      renderTextCueWords(renderer, cue, at, seconds, lowerThirdOutAt);
    });
  }

  void renderTextCueWords(SDL_Renderer* renderer, const Cue& cue,
                          const SDL_Rect& target, double seconds,
                          double lowerThirdOutAt = -1.0) {
    if (!renderer || !fontLarge_ || target.w <= 0 || target.h <= 0) {
      return;
    }
    if (cue.lowerThird.on) {
      renderLowerThirdIntoOutput(renderer, cue, target, seconds, lowerThirdOutAt);
      return;
    }
    const double speed = std::clamp(cue.textSpeed, 0.05, 20.0);
    const double t = std::max(0.0, seconds) * speed;

    // The card behind the words. Alpha 0 means the text sits over whatever is
    // already on the output, which is how a text cue becomes a caption.
    if (cue.textBgAlpha > 0) {
      SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
      SDL_SetRenderDrawColor(renderer, 0, 0, 0,
                             static_cast<Uint8>(std::clamp(cue.textBgAlpha, 0, 255)));
      SDL_RenderFillRect(renderer, &target);
    }

    std::vector<std::string> lines;
    {
      std::string body = cue.textBody;
      std::size_t start = 0;
      while (start <= body.size()) {
        std::size_t nlPos = body.find('\n', start);
        if (nlPos == std::string::npos) nlPos = body.size();
        std::string line = body.substr(start, nlPos - start);
        if (!line.empty() && line.back() == '\r') {
          line.pop_back();
        }
        lines.push_back(line);
        start = nlPos + 1;
      }
    }
    if (lines.empty()) {
      return;
    }

    // TYPEWRITER REVEALS CHARACTERS, so it is applied before anything is
    // measured -- the block has to be laid out from what is actually visible,
    // or the text would jump as each letter arrived.
    if (cue.textAnimation == CueTextAnimation::Typewriter) {
      std::size_t budget = static_cast<std::size_t>(std::max(0.0, t * 18.0));
      for (std::string& line : lines) {
        const std::vector<std::size_t> ends = characterEnds(line);
        if (budget >= ends.size()) {
          budget -= ends.size();
        } else {
          line = line.substr(0, budget == 0 ? 0 : ends[budget - 1]);
          budget = 0;
        }
      }
    }

    // SIZED AS A FRACTION OF THE RASTER, never in points: a card that reads on
    // a 1080 screen has to read on a 2160 one, and a point size cannot promise
    // that. The font is rendered once at its own size and scaled, which is
    // also what keeps one cached texture per line rather than one per size.
    const double lineH = std::max(1.0, target.h * std::clamp(cue.textSizePct, 1.0, 100.0) / 100.0);
    const double lineStep = lineH * 1.18;
    double blockH = lineStep * static_cast<double>(lines.size());

    double alpha = 1.0;
    double originY = target.y + (target.h - blockH) / 2.0;
    double crawlX = 0.0;
    double bounceDegrees = 0.0;   // Bounce: the block's tilt, about its own centre

    switch (cue.textAnimation) {
      case CueTextAnimation::FadeIn:
        alpha = std::clamp(t, 0.0, 1.0);
        break;
      case CueTextAnimation::ScrollUp:
        // Starts below the frame and leaves above it, so a credit roll runs
        // clean off both edges rather than popping.
        originY = target.y + target.h - (t * lineStep * 2.0);
        break;
      case CueTextAnimation::Crawl:
        // One line, right to left. The whole block width has to clear the
        // frame before it wraps, so nothing is ever half on screen at the
        // start of a pass.
        crawlX = target.w - std::fmod(t * target.w * 0.25,
                                      static_cast<double>(target.w) * 2.0);
        blockH = lineStep;
        originY = target.y + (target.h - blockH) / 2.0;
        break;
      case CueTextAnimation::Pulse:
        // Never all the way out: a holding slide that vanishes reads as a
        // fault, and the point of this one is to prove the machine is alive.
        alpha = 0.72 + 0.28 * std::sin(t * 2.2);
        break;
      case CueTextAnimation::Bounce: {
        // BOUNCE: the whole block sits a little off level, rocks, and hops
        // on a 1.2 s beat -- the Arcade Lower Third's breathing, eased in
        // over its first third of a second.
        const double w = 2.0 * 3.14159265358979 * t / 1.2;
        const double ramp = std::clamp(t / 0.3, 0.0, 1.0);
        bounceDegrees = ramp * (-2.0 + 1.2 * std::sin(w));
        originY -= ramp * lineH * 0.12 * std::fabs(std::sin(w / 2.0));
        break;
      }
      case CueTextAnimation::Wobble:
        // Nothing to set up: wobble is per CHARACTER, handled in the draw
        // loop below. The block itself stays exactly where a still card
        // would be, so turning it on never moves the words off their mark.
        break;
      case CueTextAnimation::Typewriter:
      case CueTextAnimation::None:
        break;
    }

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    // ── WOBBLE: EVERY CHARACTER ON ITS OWN ORBIT ──────────────────────────
    //
    // The one animation here that moves the letters AGAINST each other rather
    // than the block as a whole, which is why it cannot ride the cached
    // per-line texture the others use: each glyph is drawn on its own, at a
    // phase taken from its position in the line.
    //
    // The line is MEASURED FIRST and only then drawn, so alignment is the
    // alignment of the resting line -- a right-aligned wobble that took its
    // width from the wobbling glyphs would breathe in and out from the edge.
    if (cue.textAnimation == CueTextAnimation::Wobble) {
      const double amp = lineH * 0.14;
      for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].empty()) {
          continue;
        }
        // The pieces that move -- see wobbleUnits -- in the order they are
        // seen. These used to be BYTES, so every letter outside plain ASCII
        // came out as two or three broken boxes, an accented Latin one too.
        const std::vector<std::string> units = wobbleUnits(lines[i]);
        std::vector<const TextTextureEntry*> glyphs;
        std::vector<double> widths;
        double lineW = 0.0;
        double scale = 1.0;
        for (const std::string& unit : units) {
          const bool blank = unit.find_first_not_of(" \t") == std::string::npos;
          const TextTextureEntry* g =
            blank ? nullptr : cachedTextTexture(renderer, fontLarge_, unit, cue.textColor);
          glyphs.push_back(g);
          if (!g || g->h <= 0) {
            widths.push_back(lineH * 0.3 * static_cast<double>(std::max<std::size_t>(1, unit.size())));
            lineW += widths.back();
            continue;
          }
          scale = lineH / static_cast<double>(g->lineH > 0 ? g->lineH : g->h);
          widths.push_back(g->w * scale);
          lineW += widths.back();
        }
        // Same fit-both-ways correction as the non-wobble loop above, and
        // the same reason: lineW so far is sized from lineH alone and can
        // run past target.w on a long line. Rescale the glyph widths (and
        // the shared per-glyph scale the draw loop below reads) together so
        // the whole line — and the wobble amplitude, in step — shrinks
        // rather than spilling off the frame.
        double lineAmp = amp;
        if (lineW > target.w && lineW > 0.0) {
          const double corr = target.w / lineW;
          scale *= corr;
          lineW *= corr;
          lineAmp *= corr;
          for (double& wd : widths) {
            wd *= corr;
          }
        }
        double x = target.x + (target.w - lineW) / 2.0;
        if (cue.textAlign == 0) {
          x = target.x + target.w / 24.0;
        } else if (cue.textAlign == 2) {
          x = target.x + target.w - lineW - target.w / 24.0;
        }
        const double baseY = originY + lineStep * static_cast<double>(i);
        for (std::size_t c = 0; c < glyphs.size(); ++c) {
          const TextTextureEntry* g = glyphs[c];
          if (g && g->texture && g->h > 0) {
            const double phase = t * 3.1 + static_cast<double>(c) * 0.7 +
                                 static_cast<double>(i) * 1.3;
            const int w = std::max(1, static_cast<int>(std::lround(g->w * scale)));
            const int h = std::max(1, static_cast<int>(std::lround(g->h * scale)));
            SDL_FRect dst {
              static_cast<float>(x + std::cos(phase * 0.8) * lineAmp * 0.5),
              static_cast<float>(baseY - g->top * scale + std::sin(phase) * lineAmp),
              static_cast<float>(w), static_cast<float>(h)};
            SDL_SetTextureAlphaMod(g->texture, 255);
            SDL_RenderTexture(renderer, g->texture, nullptr, &dst);
          }
          x += widths[c];
        }
      }
      SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
      return;
    }

    for (std::size_t i = 0; i < lines.size(); ++i) {
      if (lines[i].empty()) {
        continue;
      }
      const TextTextureEntry* entry =
        cachedTextTexture(renderer, fontLarge_, lines[i], cue.textColor);
      if (!entry || !entry->texture || entry->h <= 0) {
        continue;
      }
      // FIT BOTH WAYS, not just the line height. Scaling purely to lineH
      // (a fraction of target.h) sizes the text correctly top-to-bottom but
      // leaves its width wherever a long line naturally lands -- nothing
      // clamped that to target.w, so a long enough line ran off both edges
      // of whatever was drawing it, preview and output alike. Reported as
      // the text preview escaping the preview window at a smaller UI scale,
      // which is exactly when a line that used to just barely fit stops
      // fitting.
      double scale = lineH / static_cast<double>(entry->lineH > 0 ? entry->lineH : entry->h);
      const double maxW = std::max(1.0, static_cast<double>(target.w));
      if (entry->w * scale > maxW) {
        scale = maxW / static_cast<double>(entry->w);
      }
      const int w = std::max(1, static_cast<int>(std::lround(entry->w * scale)));
      const int h = std::max(1, static_cast<int>(std::lround(entry->h * scale)));
      int x = target.x + (target.w - w) / 2;              // centre
      if (cue.textAlign == 0) {
        x = target.x + target.w / 24;                     // left, with a margin
      } else if (cue.textAlign == 2) {
        x = target.x + target.w - w - target.w / 24;      // right
      }
      if (cue.textAnimation == CueTextAnimation::Crawl) {
        x = target.x + static_cast<int>(std::lround(crawlX));
      }
      const int y = static_cast<int>(std::lround(originY + lineStep * static_cast<double>(i) -
                                                 entry->top * scale));
      // Off the frame entirely: nothing to draw, and nothing to pay for.
      if (y + h < target.y || y > target.y + target.h) {
        continue;
      }
      SDL_SetTextureAlphaMod(entry->texture,
                             static_cast<Uint8>(std::clamp(alpha, 0.0, 1.0) * 255.0));
      SDL_FRect dst {static_cast<float>(x), static_cast<float>(y),
                     static_cast<float>(w), static_cast<float>(h)};
      if (bounceDegrees != 0.0) {
        // Every line turns about the BLOCK's centre, so the lines tilt as one.
        const SDL_FPoint centre {static_cast<float>(target.x + target.w / 2.0 - dst.x),
                                 static_cast<float>(originY + blockH / 2.0 - dst.y)};
        SDL_RenderTextureRotated(renderer, entry->texture, nullptr, &dst, bounceDegrees, &centre, SDL_FLIP_NONE);
      } else {
        SDL_RenderTexture(renderer, entry->texture, nullptr, &dst);
      }
      // PUT BACK, because the texture is SHARED: the cache hands the same one
      // to the control window and to every other output, and a leftover alpha
      // would follow it there.
      SDL_SetTextureAlphaMod(entry->texture, 255);
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
  }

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
  bool ensureGpuEffects(OutputRuntime& runtime) {
    if (!runtime.gpuEffectsTried) {
      if (!deckboy::gpu::gpuEffectsShadersReady(runtime.outputRenderer)) {
        return false;  // Keep the CPU path; retry after background compilation.
      }
      runtime.gpuEffectsTried = true;
      runtime.gpuEffects = deckboy::gpu::createGpuEffects(runtime.outputRenderer);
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
  bool deckSourcesCanStayOnGpu(int deckIndex) {
    static const bool cpuOnly = [] {
      const char* v = std::getenv("DECKBOY_CPU_SOURCES");
      return v && *v && *v != '0';
    }();
    if (cpuOnly || laneParentDeck(deckIndex) < 0 ||
        laneParentDeck(deckIndex) >= static_cast<int>(project_.decks.size())) return false;
    const auto& cues = deckData(deckIndex).cues;   // a lane: its playlist's cues
    if (std::none_of(cues.begin(), cues.end(), [](const Cue& c) {
          return c.kind == CueKind::Pattern && MediaEngine::patternMadeOnGpu(c.path);
        })) {
      return false;
    }
    const bool hasShader = std::any_of(cues.begin(), cues.end(), [](const Cue& c) { return isShaderCue(c); });
    bool any = false;
    for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
      OutputRuntime* runtime = runtimeForOutput(i);
      if (!project_.outputs[static_cast<std::size_t>(i)].enabled || !runtime || !runtime->outputRenderer) continue;
      if (!ensureGpuEffects(*runtime)) return false;
      // A shader needs a device that takes SPIR-V, MSL or HLSL (not Direct3D 12).
      if (hasShader && !deckboy::gpu::gpuEffectsRunIsf(runtime->gpuEffects, nullptr)) return false;
      any = true;
    }
    return any;
  }

  // A layer's effects from its NV12 picture on the GPU (`nv12`: the zero-copy
  // wrap or the NV12 upload). The result texture, or null when they cannot
  // run here -- the caller then takes the CPU path rather than show the
  // picture without its look.
  // nv12 null: from the decoder's own surface (frame.gpuTexture), which also
  // takes 10-bit SDR P010 -- the frames SDL cannot wrap.
  SDL_Texture* runLayerEffectsFromNv12(OutputRuntime& runtime, int deckIndex, const Cue& cue,
                                       const DecodedFrame& frame, SDL_Texture* nv12, const SDL_Rect& target,
                                       const OutputLayer* layerWarp) {
    const bool fromDecoder = !nv12 && frame.isGpu() && frame.gpuKind == DecodedFrame::GpuKind::D3D11Texture;
    const SDL_TransferCharacteristics transfer = SDL_COLORSPACETRANSFER(frameColorspace(frame));
    const bool sdr = transfer != SDL_TRANSFER_CHARACTERISTICS_PQ && transfer != SDL_TRANSFER_CHARACTERISTICS_HLG;
    if ((!nv12 && !fromDecoder) ||
        !(frame.format == FramePixelFormat::NV12 || (fromDecoder && frame.format == FramePixelFormat::P010 && sdr)) ||
        cueHasPixelEffects(cue) || cueAudioChainNeedsPicture(cue)) {
      return nullptr;
    }
    const DeckRuntime* deckRuntime = runtimeForDeck(deckIndex);
    std::vector<deckboy::effects::CueEffect> modulated;
    const deckboy::effects::LfoTakeScope onceFrom(cue.id);
    const bool moving = deckboy::effects::modulateCueEffectStack(
      cue.effects, lfoSeconds_, lfoBeats_, modulated,
      deckRuntime && deckRuntime->mediaEngine ? deckRuntime->mediaEngine->programAudioLevel01() : 0.0);
    const auto& stack = moving ? modulated : cue.effects;
    if (!deckboy::gpu::gpuEffectsSupportStack(stack) || !ensureGpuEffects(runtime) ||
        !deckboy::gpu::gpuEffectsTakeNv12(runtime.gpuEffects)) {
      return nullptr;
    }
    const std::string key = cuePreviewCacheKey(cue);
    const bool animates = deckboy::effects::cueEffectStackAnimates(cue.effects) || moving;
    auto& ran = runtime.layerGpuFxRan[deckIndex];
    if (auto cached = runtime.layerGpuFxTextures.find(deckIndex);
        !animates && cached != runtime.layerGpuFxTextures.end() && cached->second &&
        ran.first == frame.index && ran.second == key) {
      return cached->second;
    }
    const int shrink = layerFxShrinkFor(deckIndex, frame, cue, target, layerWarp, true);
    deckboy::effects::CueEffectContext ctx;
    ctx.frameIndex = frame.index;
    ctx.seconds = lfoSeconds_;
    ctx.pixelScale = 1.0 / shrink;
    // An effect that remembers (Mega Ripple's water) reads the deck's own
    // slots and advances them once a frame, exactly as the CPU path does.
    ctx.effectState = effectStateForDeck(deckIndex, stack.size());
    ctx.stateHold = !claimDeckFeedbackAdvance(deckIndex);
    const auto began = std::chrono::steady_clock::now();
    SDL_Texture* done =
      fromDecoder ? deckboy::gpu::runGpuEffectsDecoded(runtime.gpuEffects, deckIndex, frame.gpuTexture,
                                                       frame.gpuSubresource, frame.width, frame.height, shrink,
                                                       static_cast<unsigned>(frameColorspace(frame)), stack, ctx)
                  : deckboy::gpu::runGpuEffectsNv12(runtime.gpuEffects, deckIndex, nv12, frame.width,
                                                    frame.height, shrink,
                                                    static_cast<unsigned>(frameColorspace(frame)), stack, ctx);
    noteEffectChainCost(deckIndex, std::chrono::duration<double, std::milli>(
                                     std::chrono::steady_clock::now() - began).count());
    if (!done) {
      runtime.layerGpuFxTextures.erase(deckIndex);
      return nullptr;
    }
    runtime.layerGpuFxTextures[deckIndex] = done;
    ran = {frame.index, key};
    runtime.layerLookFrames.erase(deckIndex);
    auto& look = runtime.layerGpuLooks[deckIndex];
    look.key = key;
    look.index = frame.index;
    look.logicalWidth = frame.width;
    look.logicalHeight = frame.height;
    return done;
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
    if (sourceFrame == sourceRuntime->mediaEngine->outgoingFrame() &&
        outputTransitionView(outputIndex, sourceDeckIndex, *sourceRuntime->mediaEngine).active) return;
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
        if (wrapped) {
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
      if (sourceFrame->gpuDevice && sourceFrame->gpuDevice == outputRuntime->rendererD3DDevice) {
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
                  *sourceFrame, outputRuntime->layerGpuTexture2Ds[sourceDeckIndex])) {
              outputRuntime->layerGpuFrameIndices[sourceDeckIndex] = sourceFrame->index;
            }
          }
          // WITH ITS EFFECTS, run on the GPU from this very texture: the
          // decode stayed NV12 for it (MediaEngine::setEffectsOnGpu). If they
          // cannot run here, the frame goes down the CPU bridge below instead
          // -- it is never drawn without its look.
          SDL_Texture* zeroCopyDraw = gpuTexture;
          const Uint64 zeroCopyT1 = uiProfileEnabled_ ? SDL_GetTicksNS() : 0;
          if (deckboy::effects::cueEffectStackActive(sourceCue->effects)) {
            zeroCopyDraw = runLayerEffectsFromNv12(*outputRuntime, sourceDeckIndex, *sourceCue, *sourceFrame,
                                                   gpuTexture, target, layerWarp);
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
      if (sourceFrame->gpuDevice && sourceFrame->gpuDevice == outputRuntime->rendererD3DDevice) {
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
                outputRuntime->gpuEffects, sourceDeckIndex, sourceFrame->gpuTexture, sourceFrame->gpuSubresource,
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
        cachedGpuDescriptor.format = FramePixelFormat::NV12;
        cachedGpuDescriptor.colorspace = frameColorspace(*sourceFrame);
        sourceFrame = &cachedGpuDescriptor;
      }
    }
#endif
    // AN NV12 PICTURE WITH EFFECTS. The decode stays NV12 when the effects can
    // run on the GPU (MediaEngine::setEffectsOnGpu); when they cannot run on
    // THIS output after all, it is converted here, so the CPU path below runs
    // them -- the NV12 branch would otherwise upload it without its look.
    DecodedFrame nv12AsRgba;
    if (!sourceFrame->isGpu() && sourceFrame->format == FramePixelFormat::NV12 && !sourceFrame->pixels.empty() &&
        deckboy::effects::cueEffectStackActive(sourceCue->effects) &&
        (cueHasPixelEffects(*sourceCue) || cueAudioChainNeedsPicture(*sourceCue) ||
         !deckboy::gpu::gpuEffectsSupportStack(sourceCue->effects) || !ensureGpuEffects(*outputRuntime) ||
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
      deckboy::effects::cueEffectStackHasLfo(sourceCue->effects);
    bool needsUpload =
      frameIt == outputRuntime->layerBridgeFrameIndices.end() ||
      cueIt == outputRuntime->layerBridgeCueKeys.end() ||
      frameIt->second != sourceFrame->index ||
      cueIt->second != cueKey ||
      newPixels ||
      stackAnimates ||
      shrinkChanged;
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
        // A SOURCE MADE ON THE CARD (MediaEngine::planGpuSource): drawn at
        // full size from its plan, never filled or uploaded. The engine only
        // makes a plan for a cue with no look of its own to run, so there is
        // nothing to apply here. On failure the small picture below stands in.
        outputRuntime->layerGpuFxTextures[sourceDeckIndex] = made;
        drewOnGpu = true;
        // Its desk copy, when one has come back: the desk's picture, with no
        // trace on the CPU.
        int deskW = 0, deskH = 0;
        std::uint64_t deskMoment = 0;
        if (sourceFrame->gpuSource->deskW > 0 && sourceRuntime && sourceRuntime->mediaEngine &&
            deckboy::gpu::readGpuSourceDesk(outputRuntime->gpuEffects, sourceDeckIndex, outputRuntime->gpuSourceDesk,
                                            deskW, deskH, deskMoment)) {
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
            // Only advance a driver when something will actually read it --
            // decoding a clip nobody is puppeteering would be a cost with no
            // picture to show for it.
            if (!sourceCue->motionDriverPath.empty()) {
              fxCtx.motion = advanceMotionDriver(sourceDeckIndex, *sourceCue);
            }
            fxCtx.effectState =
              effectStateForDeck(sourceDeckIndex, sourceCue->effects.size());
            fxCtx.stateHold = !claimDeckFeedbackAdvance(sourceDeckIndex);
            fxCtx.textMode =
              textModeRendererFor(sourceDeckIndex, *sourceCue);
            // The deck's own played sound, for the picture effects that DRAW
            // with it. Copied per frame only when the chain actually contains
            // one: it is a few thousand floats, and every other cue would pay
            // for it otherwise.
            std::vector<float>& audioTrace = deckAudioTraceScratch(sourceDeckIndex);
            if (sourceRuntime && sourceRuntime->mediaEngine &&
                deckboy::effects::cueEffectStackDrawsWithAudio(sourceCue->effects)) {
              sourceRuntime->mediaEngine->copyRecentProgramAudio(audioTrace);
              fxCtx.audioSamples = audioTrace.empty() ? nullptr : audioTrace.data();
              fxCtx.audioSampleCount = audioTrace.size();
            }
            // Any armed LFO, evaluated for this frame. Returns false and costs
            // nothing when the cue has none, which is almost every cue.
            std::vector<deckboy::effects::CueEffect> modulated;
            const deckboy::effects::LfoTakeScope onceFrom(sourceCue->id);
            // The deck's own sound feeds any LFO set to Audio -- the picture
            // half of the loop the Ouroboros audio effect closes.
            const bool moving = deckboy::effects::modulateCueEffectStack(
              sourceCue->effects, lfoSeconds_, lfoBeats_, modulated,
              sourceRuntime->mediaEngine->programAudioLevel01());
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
                ensureGpuEffects(*outputRuntime)) {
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
                                                    sourceDeckIndex, "out", true);
    if (!out || out->width <= 0 || out->height <= 0) return;
    if (out->pixels.empty() && !out->isGpu() && !heldGpuLookFor(rt, sourceDeckIndex, *out)) return;

    const double progress = view.progress;
    if (progress >= 1.0) {
      engine.releaseHeldFrameIfTransitionDone();
      return;
    }

    const TransitionStyle style = view.style;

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
                                            int deckIndex, const char* role, bool allowGpu = false) {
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
  bool canDrawGpuFrame(const OutputRuntime& runtime, const DecodedFrame& frame) const {
#if DECKBOY_INPROC_DECODE && defined(_WIN32)
    return frame.isGpu() && frame.gpuKind == DecodedFrame::GpuKind::D3D11Texture &&
           frame.format == FramePixelFormat::NV12 && frame.gpuDevice &&
           frame.gpuDevice == runtime.rendererD3DDevice;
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
  static constexpr int kGpuTransitionSlotBase = 1 << 20;   // clear of the playlists' own slots

  // A decoded frame still on this output's device that the video processor
  // can convert: NV12, or 10-bit SDR (an HDR frame's tone mapping is SDL's,
  // on the CPU path).
  bool decoderFrameOnCard(const OutputRuntime& runtime, const DecodedFrame& frame) const {
#if DECKBOY_INPROC_DECODE && defined(_WIN32)
    if (!frame.isGpu() || frame.gpuKind != DecodedFrame::GpuKind::D3D11Texture || !frame.gpuTexture ||
        !frame.gpuDevice || frame.gpuDevice != runtime.rendererD3DDevice) {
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

  bool drawGpuTransitionLayer(OutputRuntime& rt, int deckIndex, MediaEngine& engine, const DecodedFrame& out,
                              TransitionStyle style, double progress, double seconds, float heldGain,
                              const SDL_Rect& target, SDL_BlendMode transitionBlend, const OutputLayer* layerWarp) {
    // DECKBOY_CPU_TRANSITIONS=1: the CPU builders only (DECKBOY_CPU_EFFECTS=1
    // turns these off with the rest of the GPU effects).
    static const bool cpuOnly = [] {
      const char* v = std::getenv("DECKBOY_CPU_TRANSITIONS");
      return v && *v && *v != '0';
    }();
    if (cpuOnly || !ensureGpuEffects(rt)) return false;
    // `out` is a look kept for the transition (with its effects in it), or
    // the held frame itself.
    auto isSavedLook = [&](const DecodedFrame* f) {
      for (const auto* frames : {&rt.heldLookFrames, &rt.layerLookFrames}) {
        auto it = frames->find(deckIndex);
        if (it != frames->end() && &it->second.second == f) return true;
      }
      return false;
    };
    deckboy::gpu::TransitionSource source;
    std::shared_ptr<const std::vector<std::uint8_t>> converted;   // alive until the upload
    const DecodedFrame* picture = &out;
    const DecodedFrame* held = engine.outgoingFrame();
    int w = 0, h = 0;
    std::uint64_t stamp = 0;
    SDL_Texture* kept = heldGpuLookFor(rt, deckIndex, out);
    if (!isSavedLook(&out) && held && decoderFrameOnCard(rt, *held)) {
      picture = held;
      source.decoderTexture2D = held->gpuTexture;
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
      stamp = reinterpret_cast<std::uintptr_t>(kept) ^ (static_cast<std::uint64_t>(out.index) << 1);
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
      const int ww = frame.width & ~1;
      const int wh = frame.height & ~1;
      if (!wrap.texture || wrap.width != ww || wrap.height != wh) {
        if (wrap.texture) SDL_DestroyTexture(wrap.texture);
        if (wrap.texture2D) deckboy::libav::releaseD3D11Texture(wrap.texture2D);
        wrap = {};
        wrap.texture = deckboy::libav::createWrappedVideoTexture(outputRuntime.outputRenderer, ww, wh,
                                                                 FramePixelFormat::NV12, &wrap.texture2D,
                                                                 frameColorspace(frame));
        wrap.width = ww;
        wrap.height = wh;
      }
      if (!wrap.texture) return;
      const std::uintptr_t stamp = reinterpret_cast<std::uintptr_t>(frame.gpuTexture) ^
                                   (static_cast<std::uintptr_t>(frame.index) << 1) ^
                                   (static_cast<std::uintptr_t>(frame.gpuSubresource) << 20);
      if (wrap.stamp != stamp) {
        SDL_FlushRenderer(outputRuntime.outputRenderer);   // SDL's queued reads of the wrap first
        if (deckboy::libav::copyGpuFrameToTexture(frame, wrap.texture2D)) wrap.stamp = stamp;
      }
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
    const Uint32 format = sdlPixelFormat(frame.format);
    const std::string bridgeKey = std::string(key) + ":" + std::to_string(deckIndex);
    SDL_Texture* tex = ensureOverlayBridgeTexture(
      outputRuntime, bridgeKey, frame.width, frame.height, format, frameColorspace(frame));
    if (!tex) return;
    // Keyed on the frame's own address and index: a held frame does not move
    // while it is being drawn, and the index changes when it is replaced.
    auto& stamp = outputRuntime.transitionUploadStamps[bridgeKey];
    const std::uintptr_t nowStamp =
      reinterpret_cast<std::uintptr_t>(frame.pixels.data()) ^
      (static_cast<std::uintptr_t>(frame.index) << 1);
    const bool needUpload = stamp != nowStamp;
    stamp = nowStamp;
    // WITH THE CUE'S GEOMETRY. The outgoing picture takes the geometry its own
    // cue had (the engine kept it at beginTransition). Drawn stretched to the
    // raster, a letterboxed cue snapped to full frame as the transition began.
    Cue outgoingGeometry;
    const Cue* geometry = nullptr;
    if (DeckRuntime* rt = runtimeForDeck(deckIndex); rt && rt->mediaEngine) {
      outgoingGeometry = rt->mediaEngine->outgoingGeometryCue();
      geometry = &outgoingGeometry;
    }
    auto drawPlaced = [&]() {
      SDL_SetTextureAlphaMod(tex, alpha);
      renderTextureWithCueGeometry(outputRuntime.outputRenderer, tex, frame.width, frame.height,
                                   geometry, target, blendMode, layerWarp, rasterW,
                                   frame.placedWidth(), frame.placedHeight());
      SDL_SetTextureAlphaMod(tex, 255);
    };
    if (!needUpload) {
      drawPlaced();
      return;
    }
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
        return;
      }
      const std::uint8_t* y = frame.pixels.data();
      updateVideoTextureNV(tex, y, frame.width * bytesPerSample,
                           y + lumaBytes, frame.width * bytesPerSample,
                           frame.width, frame.height, bytesPerSample);
    } else {
      updateVideoTextureRGBA(tex, frame.pixels.data(), frame.width * 4, frame.width, frame.height);
    }
    drawPlaced();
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
  }

  // THE TEST CARD (core/test_card.hpp). One card, drawn at the raster this
  // output really composites at, never scaled: grid, circle, bars, greys,
  // PLUGE and a motion lane over the whole raster -- the whole CANVAS when
  // outputs span one, so the pattern runs continuously across the wall -- and
  // per screen its edges, safe areas, blend lines, its number and what it is
  // being sent. It replaces the picture on this output only; no deck or cue
  // is touched, so turning it off is straight back to programme.
  //
  // The same drawing makes the exported movie files (exportTestCard), so a
  // file loaded onto a player or a switcher IS the card.
  struct TestCardScreenText {
    deckboy::core::testcard::Screen geom;
    std::vector<std::pair<std::string, SDL_Color>> lines;
  };
  struct TestCardTextures {
    SDL_Texture* canvas = nullptr;
    int canvasW = 0, canvasH = 0;
    SDL_Texture* patch = nullptr;
    int patchCell = 0;
  };

  static constexpr SDL_Color kTestCardInk {240, 240, 240, 255};
  static constexpr SDL_Color kTestCardSoft {170, 176, 186, 255};
  static constexpr SDL_Color kTestCardWarn {255, 176, 64, 255};

  void drawTestCardFrame(SDL_Renderer* renderer, TestCardTextures& tex, int width, int height,
                         const std::vector<TestCardScreenText>& screens, double t, bool hdr) {
    namespace tc = deckboy::core::testcard;
    if (!tex.canvas || tex.canvasW != width || tex.canvasH != height) {
      if (tex.canvas) SDL_DestroyTexture(tex.canvas);
      std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
      tc::drawCanvas(pixels.data(), width, height);
      tex.canvas = deckboyCreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, width, height);
      if (tex.canvas) {
        SDL_UpdateTexture(tex.canvas, nullptr, pixels.data(), width * 4);
        SDL_SetTextureBlendMode(tex.canvas, SDL_BLENDMODE_NONE);
      }
      tex.canvasW = width;
      tex.canvasH = height;
    }
    if (tex.canvas) {
      SDL_RenderTexture(renderer, tex.canvas, static_cast<const SDL_FRect*>(nullptr),
                        static_cast<const SDL_FRect*>(nullptr));
    }
    const tc::Layout canvasLayout = tc::layoutFor(width, height);
    std::vector<tc::Box> boxes;
    for (const TestCardScreenText& screenText : screens) {
      const tc::Screen& screen = screenText.geom;
      const tc::Layout screenLayout = tc::layoutFor(screen.w, screen.h);
      const int cell = screenLayout.cell;

      // The 1-pixel patches in this screen's four corners.
      if (!tex.patch || tex.patchCell != cell) {
        if (tex.patch) SDL_DestroyTexture(tex.patch);
        std::vector<std::uint8_t> patch(static_cast<std::size_t>(cell) * 2 * cell * 4);
        tc::drawResolutionPatch(patch.data(), cell);
        tex.patch = deckboyCreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, cell * 2, cell);
        if (tex.patch) {
          SDL_UpdateTexture(tex.patch, nullptr, patch.data(), cell * 2 * 4);
          SDL_SetTextureBlendMode(tex.patch, SDL_BLENDMODE_NONE);
        }
        tex.patchCell = cell;
      }
      if (tex.patch) {
        const int inset = std::max(2, cell / 6);
        const SDL_Rect corners[4] {
          {screen.x + inset, screen.y + inset, cell * 2, cell},
          {screen.x + screen.w - inset - cell * 2, screen.y + inset, cell * 2, cell},
          {screen.x + inset, screen.y + screen.h - inset - cell, cell * 2, cell},
          {screen.x + screen.w - inset - cell * 2, screen.y + screen.h - inset - cell, cell * 2, cell},
        };
        for (const SDL_Rect& c : corners) {
          const SDL_FRect dst {static_cast<float>(c.x), static_cast<float>(c.y),
                               static_cast<float>(c.w), static_cast<float>(c.h)};
          SDL_RenderTexture(renderer, tex.patch, nullptr, &dst);
        }
      }

      boxes.clear();
      tc::screenBoxes(screen, canvasLayout, t, boxes);
      SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
      for (const tc::Box& b : boxes) {
        SDL_SetRenderDrawColor(renderer, b.c.r, b.c.g, b.c.b, b.c.a);
        const SDL_FRect r {static_cast<float>(b.x), static_cast<float>(b.y),
                           static_cast<float>(b.w), static_cast<float>(b.h)};
        SDL_RenderFillRect(renderer, &r);
      }

      // HDR HIGHLIGHTS, on an HDR output only: patches at 203 (reference
      // white), 400, 600, 1000 and 2000 nits in a labelled column on the left
      // wing. The compositor is linear light with 1.0 = the reference white,
      // and SDL linearises a draw colour as sRGB, so each is handed over
      // sRGB-encoded. Measured in the back buffer: 203/400/600/1000/2000 nits.
      if (hdr) {
        static constexpr int kNits[5] {203, 400, 600, 1000, 2000};
        const int patchW = cell * 4 / 5;
        const int patchH = cell * 3 / 4;
        const int left = screen.x + screenLayout.cx - cell * 15 / 2;
        const int top = screen.y + screenLayout.cy - cell * 4;
        TTF_Font* nitsFont = fontAtSize(fontBase_, std::clamp(cell / 4, 8, 120));
        for (int i = 0; i < 5; ++i) {
          drawTextRaw(renderer, nitsFont ? nitsFont : fontBase_, std::to_string(kNits[i]) + " nits",
                      SDL_Color {235, 235, 235, 255}, left + patchW + cell / 6, top + i * cell + patchH / 4);
          const float linear = static_cast<float>(kNits[i]) / 203.0f;
          const float encoded = linear <= 0.0031308f ? linear * 12.92f
                                                     : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
          SDL_SetRenderDrawColorFloat(renderer, encoded, encoded, encoded, 1.0f);
          const SDL_FRect r {static_cast<float>(left), static_cast<float>(top + i * cell),
                             static_cast<float>(patchW), static_cast<float>(patchH)};
          SDL_RenderFillRect(renderer, &r);
        }
      }

      // THE IDENT: Deckboy's name in its own pixel face on a cartridge-label
      // plate, at the top of the circle -- whose card this is, on every screen.
      {
        TTF_Font* pixel = fontAtSize(fontPixel_, std::clamp(cell * 2 / 5, 8, 160));
        if (!pixel) pixel = fontPixel_;
        const std::string word = "DECKBOY";
        const int textW = measuredWidthIn(pixel, word);
        const int plateW = textW + cell;
        const int plateH = cell * 3 / 4;
        const SDL_FRect plate {static_cast<float>(screen.x + screenLayout.cx - plateW / 2),
                               static_cast<float>(screen.y + screenLayout.cy - cell * 5 + cell / 8),
                               static_cast<float>(plateW), static_cast<float>(plateH)};
        SDL_SetRenderDrawColor(renderer, 18, 24, 10, 255);
        SDL_RenderFillRect(renderer, &plate);
        SDL_SetRenderDrawColor(renderer, 156, 196, 60, 255);
        for (int i = 0; i < std::max(1, cell / 30); ++i) {
          const SDL_FRect edge {plate.x + i, plate.y + i, plate.w - 2 * i, plate.h - 2 * i};
          SDL_RenderRect(renderer, &edge);
        }
        drawTextRaw(renderer, pixel, word, SDL_Color {176, 220, 72, 255},
                    static_cast<int>(plate.x) + (plateW - textW) / 2,
                    static_cast<int>(plate.y) + (plateH - textLineHeight(pixel)) / 2);
      }

      // The screen's number, big, in Deckboy's pixel face (the identify),
      // and beside it what this screen is being sent.
      const tc::Box info = tc::infoBox(screen);
      TTF_Font* numberFont = fontAtSize(fontPixel_, std::clamp(cell * 2, 12, 600));
      if (!numberFont) numberFont = fontPixel_;
      const std::string number = std::to_string(screen.number);
      drawTextRaw(renderer, numberFont, number, SDL_Color {255, 255, 255, 255}, info.x + cell / 2, info.y + cell / 2);
      const int textX = info.x + cell / 2 + std::max(cell * 3 / 2, measuredWidthIn(numberFont, number)) + cell / 2;
      // Every line inside the box: a long screen name or three layers make
      // a line wider than the box, and then all the lines get smaller
      // together, so they still read as one block.
      int fontPx = std::clamp(cell * 9 / 25, 8, 160);
      TTF_Font* font = fontAtSize(fontBase_, fontPx);
      if (!font) font = fontBase_;
      const int room = info.x + info.w - cell / 4 - textX;
      int widest = 0;
      for (const auto& line : screenText.lines) widest = std::max(widest, measuredWidthIn(font, line.first));
      if (room > 0 && widest > room) {
        fontPx = std::max(8, fontPx * room / widest);
        if (TTF_Font* smaller = fontAtSize(fontBase_, fontPx)) font = smaller;
      }
      const int lineH = std::max(8, textLineHeight(font));
      int textY = info.y + cell / 3;
      for (const auto& line : screenText.lines) {
        drawTextRaw(renderer, font, line.first, line.second, textX, textY);
        textY += lineH;
      }
    }
  }

  void renderOutputTestCard(int outputIndex, SDL_Renderer* renderer, int width, int height) {
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!renderer || !runtime || width <= 0 || height <= 0 ||
        outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return;
    }
    const OutputTarget& output = project_.outputs[static_cast<std::size_t>(outputIndex)];
    // ONE clock for every output, so screens in step show the same sweep and
    // the same count. It starts when the first card goes up.
    const Uint64 nowNs = SDL_GetTicksNS();
    if (testCardEpochNs_ == 0) testCardEpochNs_ = nowNs;
    const double t = static_cast<double>(nowNs - testCardEpochNs_) / 1e9;

    // WHICH PART OF THE RASTER THIS SCREEN SHOWS: its piece of the canvas,
    // its area of interest, or all of it -- the same rectangle the present
    // step crops, so the border and arrows land on this screen's glass.
    int windowW = width, windowH = height;
    if (runtime->outputWindow) {
      SDL_GetWindowSizeInPixels(runtime->outputWindow, &windowW, &windowH);
    }
    SDL_Rect view {0, 0, width, height};
    const float aoiL = std::clamp(output.aoiLeft, 0.0f, kAoiMaxEdge);
    const float aoiR = std::clamp(output.aoiRight, 0.0f, kAoiMaxEdge);
    const float aoiT = std::clamp(output.aoiTop, 0.0f, kAoiMaxEdge);
    const float aoiB = std::clamp(output.aoiBottom, 0.0f, kAoiMaxEdge);
    if (aoiL > 0.001f || aoiR > 0.001f || aoiT > 0.001f || aoiB > 0.001f) {
      view = {static_cast<int>(aoiL * width), static_cast<int>(aoiT * height),
              std::max(1, static_cast<int>((1.0f - aoiL - aoiR) * width)),
              std::max(1, static_cast<int>((1.0f - aoiT - aoiB) * height))};
    } else if (project_.outputCanvasEnabled &&
               normalizeOutputLayoutMode(output.outputLayoutMode) == "span" && !project_.decks.empty()) {
      const Deck& deck = project_.decks[static_cast<std::size_t>(
        std::clamp(output.hostDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1))];
      view.w = std::min(windowW, width);
      view.h = std::min(windowH, height);
      view.x = std::clamp(deck.canvasViewX, 0, std::max(0, width - view.w));
      view.y = std::clamp(deck.canvasViewY, 0, std::max(0, height - view.h));
    }

    // What the screen is, measured where it can be.
    double refreshHz = 0.0;
    int displayW = 0, displayH = 0;
    if (runtime->outputWindow) {
      if (const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(runtime->outputWindow))) {
        refreshHz = mode->refresh_rate;
        displayW = mode->w;
        displayH = mode->h;
      }
    }
    if (refreshHz <= 0.0) refreshHz = runtime->fpsMeasured > 1.0 ? runtime->fpsMeasured : 60.0;

    TestCardScreenText screen;
    screen.geom.x = view.x; screen.geom.y = view.y; screen.geom.w = view.w; screen.geom.h = view.h;
    screen.geom.number = outputIndex + 1;
    screen.geom.refreshHz = refreshHz;
    screen.geom.blendL = output.edgeBlendLeft; screen.geom.blendR = output.edgeBlendRight;
    screen.geom.blendT = output.edgeBlendTop; screen.geom.blendB = output.edgeBlendBottom;
    auto line = [&](const std::string& text, SDL_Color color) { screen.lines.emplace_back(text, color); };
    // Its name, and only its name, as the multiview says it: "OUTPUT 2", or
    // "SCHOOL HALL" once renamed. The big number beside it is the identify
    // (James, 2026-12-10).
    line(toUpper(outputLabel(outputIndex)), kTestCardInk);
    // The raster, the rate, and the screen it is on, so two projectors of
    // one make can be told apart by where they are plugged in.
    std::string size = std::to_string(view.w) + "x" + std::to_string(view.h) + "  " + formatRefreshRateLabel(refreshHz);
    bool scaled = false;
    if (runtime->outputWindow) {
      const char* screenName = SDL_GetDisplayName(SDL_GetDisplayForWindow(runtime->outputWindow));
      if (screenName && *screenName) size += "  on " + std::string(screenName);
      // 1:1 is the claim the corner patches test; say whether it should hold.
      if (displayW > 0) {
        scaled = !(view.w == windowW && view.h == windowH);
        if (!scaled) size += ", 1:1";
      }
    }
    line(size, kTestCardInk);
    if (scaled) line("SCALED to " + std::to_string(windowW) + "x" + std::to_string(windowH), kTestCardWarn);
    std::string route;
    auto add = [&](const std::string& part) { route += route.empty() ? part : " + " + part; };
    if (runtime->outputWindow && outputHasScreen(output)) add("WINDOW");
    if (normalizeOutputType(output.outputType) == "stream") {
      add(toUpper(normalizeOutputStreamProtocol(output.streamProtocol)));
    }
    if (output.ndiEnabled) add("NDI");
    if (output.deckLinkEnabled) add("DECKLINK");
    if (output.spoutEnabled) add("SPOUT");
    if (output.st2110Enabled) add("ST 2110");
    if (route.empty()) route = "NO DESTINATION";
    route += runtime->hdr
      ? "  HDR, SDR white " + std::to_string(std::clamp(project_.hdrSdrWhiteNits, 80, 500)) + " nits"
      : "  SDR  BT.709";
    line(route, kTestCardInk);
    // What feeds it. Fed by more than one playlist, each with its layer, as
    // the remote's OUTPUT reply names them: A at the bottom, the last on top
    // (James, 2026-12-10: "which layer each deck is if fed by multiple").
    std::string shows;
    const int deckCount = static_cast<int>(project_.decks.size());
    if (output.mirrorSourceOutputIndex >= 0 &&
        output.mirrorSourceOutputIndex < static_cast<int>(project_.outputs.size()) &&
        output.mirrorSourceOutputIndex != outputIndex) {
      shows = "MIRRORS " + toUpper(outputLabel(output.mirrorSourceOutputIndex));
    } else if (deckCount > 0) {
      std::vector<int> stack {std::clamp(output.hostDeckIndex, 0, deckCount - 1)};
      for (const OutputLayer& layer : output.layerDecks) {
        if (layer.deckIndex >= 0 && layer.deckIndex < deckCount) stack.push_back(layer.deckIndex);
      }
      if (stack.size() == 1) {
        shows = "SHOWS " + deckLabel(stack.front());
      } else {
        shows = "SHOWS";
        for (std::size_t i = 0; i < stack.size(); ++i) {
          shows += "  " + layerLetter(static_cast<int>(i)) + ": " + deckLabel(stack[i]);
          if (i + 1 == stack.size()) shows += " (top)";
        }
      }
    }
    if (!shows.empty()) line(shows, kTestCardInk);
    std::string shaping;
    if (output.warpEnabled) shaping += "WARP ON  ";
    if (output.edgeBlendLeft > 0.001f || output.edgeBlendRight > 0.001f ||
        output.edgeBlendTop > 0.001f || output.edgeBlendBottom > 0.001f) {
      shaping += "BLEND (orange lines)";
    }
    if (!shaping.empty()) line(shaping, kTestCardSoft);

    TestCardTextures tex {runtime->testCardCanvas, runtime->testCardCanvasW, runtime->testCardCanvasH,
                          runtime->testCardPatch, runtime->testCardPatchCell};
    drawTestCardFrame(renderer, tex, width, height, {screen}, t, runtime->hdr);
    runtime->testCardCanvas = tex.canvas;
    runtime->testCardCanvasW = tex.canvasW;
    runtime->testCardCanvasH = tex.canvasH;
    runtime->testCardPatch = tex.patch;
    runtime->testCardPatchCell = tex.patchCell;
  }

  // ── THE TEST CARD AS MOVIE FILES ─────────────────────────────────────────
  //
  // For a player, a switcher or an LED processor that stays behind after the
  // laptop leaves: the moving card rendered to H.264 files at the rasters the
  // show uses. With a canvas, ONE render of the whole canvas is cut into a file
  // per output (each its own piece, with its own number) plus the whole canvas,
  // so the files play back as one continuous wall and a panel out of step is
  // visible -- the sweep jumps and the counters disagree. Without a canvas, one
  // file at the focused output's raster, or at a size asked for.
  //
  // Rendered a few frames per tick on a software renderer, so the desk keeps
  // running; a writer thread feeds ffmpeg, one process per file. SDR only.
  struct TestCardExportJob {
    struct File {
      SDL_Rect crop {};
      std::string path;
      ChildProcess process;
    };
    int width = 0, height = 0, fps = 60, totalFrames = 0, nextFrame = 0;
    SDL_Surface* surface = nullptr;
    SDL_Renderer* renderer = nullptr;
    TestCardTextures tex;
    std::vector<TestCardScreenText> screens;
    std::vector<std::unique_ptr<File>> files;
    dbfs::path folder;
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::vector<std::uint8_t>> queue;
    bool allQueued = false;
    std::atomic<bool> failed {false};
    std::atomic<bool> finished {false};
    std::atomic<int> cleanFiles {0};
    std::atomic<bool> abandon {false};
    std::thread writer;
    // Quitting mid-export: stop the encoders rather than wait out a long
    // file, and never leave the writer thread running into std::terminate.
    ~TestCardExportJob() {
      abandon = true;
      {
        std::lock_guard<std::mutex> lock(mutex);
        allQueued = true;
        queue.clear();
      }
      cv.notify_all();
      if (writer.joinable()) writer.join();
    }
  };

  // The export in progress, if any.
  std::unique_ptr<TestCardExportJob> testCardExport_;

  static bool writeAllToFd(int fd, const std::uint8_t* data, std::size_t size) {
    while (size) {
#ifdef _WIN32
      const int wrote = _write(fd, data, static_cast<unsigned>(std::min<std::size_t>(size, 1u << 20)));
#else
      const auto wrote = ::write(fd, data, size);
#endif
      if (wrote <= 0) return false;
      data += wrote;
      size -= static_cast<std::size_t>(wrote);
    }
    return true;
  }

  // Returns a reason when the export cannot start, empty when it did.
  std::string exportTestCard(double seconds, int fps, int askW, int askH, const dbfs::path& folderIn) {
    namespace tc = deckboy::core::testcard;
    if (testCardExport_) return "a test card export is already running";
    seconds = std::clamp(seconds, 1.0, 600.0);
    fps = std::clamp(fps, 1, 240);
    auto job = std::make_unique<TestCardExportJob>();
    job->fps = fps;
    job->totalFrames = static_cast<int>(std::lround(seconds * fps));
    std::error_code ec;
    job->folder = folderIn.empty() ? Paths::stateDir() / "test-cards" : folderIn;
    dbfs::create_directories(job->folder, ec);

    auto screenFor = [&](int number, SDL_Rect r, const std::string& name) {
      TestCardScreenText s;
      s.geom.x = r.x; s.geom.y = r.y; s.geom.w = r.w; s.geom.h = r.h;
      s.geom.number = number;
      s.geom.refreshHz = fps;
      // The name alone, as on a live card: the big number beside it is the
      // identify ("OUTPUT 2  Output 2" said it twice).
      s.lines.emplace_back(toUpper(name), kTestCardInk);
      s.lines.emplace_back(std::to_string(r.w) + "x" + std::to_string(r.h) + "  " + std::to_string(fps) + " fps file",
                           kTestCardInk);
      s.lines.emplace_back("H.264  SDR  BT.709", kTestCardInk);
      s.lines.emplace_back("1:1 only when played at " + std::to_string(r.w) + "x" + std::to_string(r.h), kTestCardSoft);
      s.lines.emplace_back("loop point: the counter restarts", kTestCardSoft);
      return s;
    };
    std::vector<std::pair<SDL_Rect, std::string>> cuts;   // crop, file name stem
    if (askW > 0 && askH > 0) {
      job->width = askW; job->height = askH;
      job->screens.push_back(screenFor(1, {0, 0, askW, askH}, "custom"));
      cuts.push_back({{0, 0, askW, askH}, "Deckboy test card " + std::to_string(askW) + "x" + std::to_string(askH)});
    } else if (project_.outputCanvasEnabled) {
      std::tie(job->width, job->height) = outputCanvasRenderSize();
      cuts.push_back({{0, 0, job->width, job->height},
                      "Deckboy test card canvas " + std::to_string(job->width) + "x" + std::to_string(job->height)});
      for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
        const OutputTarget& out = project_.outputs[static_cast<std::size_t>(i)];
        if (!out.enabled || normalizeOutputLayoutMode(out.outputLayoutMode) != "span" ||
            !outputHasScreen(out) || project_.decks.empty()) continue;
        // The piece the live card shows on this screen: its window's pixels
        // where it has one (renderOutputTestCard crops the same way).
        auto [rw, rh] = outputRenderSizeForOutput(i);
        if (const OutputRuntime* rt = runtimeForOutput(i); rt && rt->outputWindow) {
          int ww = 0, wh = 0;
          if (SDL_GetWindowSizeInPixels(rt->outputWindow, &ww, &wh) && ww > 0 && wh > 0) {
            rw = ww;
            rh = wh;
          }
        }
        const Deck& deck = project_.decks[static_cast<std::size_t>(
          std::clamp(out.hostDeckIndex, 0, static_cast<int>(project_.decks.size()) - 1))];
        SDL_Rect r {0, 0, std::min(rw, job->width), std::min(rh, job->height)};
        r.x = std::clamp(deck.canvasViewX, 0, std::max(0, job->width - r.w));
        r.y = std::clamp(deck.canvasViewY, 0, std::max(0, job->height - r.h));
        const std::string name = out.name.empty() ? outputDefaultName(i) : out.name;
        job->screens.push_back(screenFor(i + 1, r, name));
        cuts.push_back({r, "Deckboy test card output " + std::to_string(i + 1) + " " +
                           std::to_string(r.w) + "x" + std::to_string(r.h)});
      }
      if (job->screens.empty()) job->screens.push_back(screenFor(1, cuts[0].first, "canvas"));
    } else {
      const int i = std::clamp(project_.focusedOutputIndex, 0, std::max(0, static_cast<int>(project_.outputs.size()) - 1));
      std::tie(job->width, job->height) = outputRenderSizeForOutput(i);
      const std::string name = project_.outputs.empty() ? std::string("Output 1")
        : (project_.outputs[static_cast<std::size_t>(i)].name.empty() ? outputDefaultName(i)
                                                                      : project_.outputs[static_cast<std::size_t>(i)].name);
      job->screens.push_back(screenFor(i + 1, {0, 0, job->width, job->height}, name));
      cuts.push_back({{0, 0, job->width, job->height}, "Deckboy test card output " + std::to_string(i + 1) + " " +
                                                        std::to_string(job->width) + "x" + std::to_string(job->height)});
    }
    // H.264 4:2:0 wants even dimensions; every cut is rounded down to them.
    job->width &= ~1;
    job->height &= ~1;
    if (job->width < 16 || job->height < 16) return "the raster is too small to export";
    job->surface = SDL_CreateSurface(job->width, job->height, SDL_PIXELFORMAT_RGBA32);
    job->renderer = job->surface ? SDL_CreateSoftwareRenderer(job->surface) : nullptr;
    if (!job->renderer) {
      if (job->surface) SDL_DestroySurface(job->surface);
      return std::string("could not make a renderer: ") + SDL_GetError();
    }
    for (auto& cut : cuts) {
      auto file = std::make_unique<TestCardExportJob::File>();
      file->crop = cut.first;
      file->crop.w &= ~1;
      file->crop.h &= ~1;
      file->path = (job->folder / (cut.second + ".mp4")).string();
      const std::vector<std::string> args {
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
        "-f", "rawvideo", "-pix_fmt", "rgba",
        "-s", std::to_string(file->crop.w) + "x" + std::to_string(file->crop.h),
        "-r", std::to_string(fps), "-i", "-",
        "-c:v", "libx264", "-preset", "medium", "-crf", "12", "-pix_fmt", "yuv420p",
        "-g", std::to_string(fps),
        "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-color_range", "tv",
        // In the bitstream too: players and switchers read the VUI, and x264
        // leaves it unset from the options above (measured: "unknown").
        "-x264-params", "colorprim=bt709:transfer=bt709:colormatrix=bt709",
        "-movflags", "+faststart", file->path};
      if (!spawnProcess(file->process, args, SpawnOptions::pipedStdin()) || file->process.writeFd < 0) {
        for (auto& started : job->files) started->process.stop();
        SDL_DestroyRenderer(job->renderer);
        SDL_DestroySurface(job->surface);
        return "ffmpeg did not start (is it installed?)";
      }
      job->files.push_back(std::move(file));
    }
    TestCardExportJob* raw = job.get();
    job->writer = std::thread([raw] {
      deckboyReleaseSdlStateAtThreadExit();
      std::vector<std::uint8_t> crop;
      for (;;) {
        std::vector<std::uint8_t> frame;
        {
          std::unique_lock<std::mutex> lock(raw->mutex);
          raw->cv.wait(lock, [raw] { return !raw->queue.empty() || raw->allQueued; });
          if (raw->queue.empty()) break;
          frame = std::move(raw->queue.front());
          raw->queue.pop_front();
        }
        raw->cv.notify_all();
        for (auto& file : raw->files) {
          const SDL_Rect& c = file->crop;
          const std::uint8_t* data = frame.data();
          std::size_t size = frame.size();
          if (c.x != 0 || c.y != 0 || c.w != raw->width || c.h != raw->height) {
            crop.resize(static_cast<std::size_t>(c.w) * c.h * 4);
            for (int y = 0; y < c.h; ++y) {
              std::memcpy(crop.data() + static_cast<std::size_t>(y) * c.w * 4,
                          frame.data() + (static_cast<std::size_t>(c.y + y) * raw->width + c.x) * 4,
                          static_cast<std::size_t>(c.w) * 4);
            }
            data = crop.data();
            size = crop.size();
          }
          if (file->process.writeFd < 0 || !writeAllToFd(file->process.writeFd, data, size)) raw->failed = true;
        }
      }
      for (auto& file : raw->files) {
        if (raw->abandon) {
          file->process.stop();
        } else if (file->process.finish(60000)) {
          ++raw->cleanFiles;
        }
      }
      raw->finished = true;
    });
    testCardExport_ = std::move(job);
    triggerToast("exporting the test card: " + std::to_string(testCardExport_->files.size()) + " file(s), " +
                 std::to_string(static_cast<int>(std::lround(seconds))) + " s");
    return {};
  }

  // A few frames a tick, never more than ~8 ms of the desk's frame.
  void serviceTestCardExport() {
    if (!testCardExport_) return;
    TestCardExportJob& job = *testCardExport_;
    const Uint64 started = SDL_GetTicksNS();
    while (job.nextFrame < job.totalFrames && !job.failed && SDL_GetTicksNS() - started < 8000000ULL) {
      {
        std::lock_guard<std::mutex> lock(job.mutex);
        if (job.queue.size() >= 4) break;
      }
      const double t = static_cast<double>(job.nextFrame) / job.fps;
      SDL_SetRenderDrawColor(job.renderer, 0, 0, 0, 255);
      SDL_RenderClear(job.renderer);
      drawTestCardFrame(job.renderer, job.tex, job.width, job.height, job.screens, t, false);
      SDL_FlushRenderer(job.renderer);
      std::vector<std::uint8_t> frame(static_cast<std::size_t>(job.width) * job.height * 4);
      for (int y = 0; y < job.height; ++y) {
        std::memcpy(frame.data() + static_cast<std::size_t>(y) * job.width * 4,
                    static_cast<const std::uint8_t*>(job.surface->pixels) + static_cast<std::size_t>(y) * job.surface->pitch,
                    static_cast<std::size_t>(job.width) * 4);
      }
      {
        std::lock_guard<std::mutex> lock(job.mutex);
        job.queue.push_back(std::move(frame));
      }
      job.cv.notify_all();
      ++job.nextFrame;
    }
    if ((job.nextFrame >= job.totalFrames || job.failed) && !job.allQueued) {
      {
        std::lock_guard<std::mutex> lock(job.mutex);
        job.allQueued = true;
        if (job.failed) job.queue.clear();
      }
      job.cv.notify_all();
    }
    if (!job.finished) return;
    job.writer.join();
    purgeTextTextureCache(job.renderer);
    if (job.tex.canvas) SDL_DestroyTexture(job.tex.canvas);
    if (job.tex.patch) SDL_DestroyTexture(job.tex.patch);
    SDL_DestroyRenderer(job.renderer);
    SDL_DestroySurface(job.surface);
    const int total = static_cast<int>(job.files.size());
    if (!job.failed && job.cleanFiles == total) {
      triggerToast("test card exported: " + std::to_string(total) + " file(s) in " + job.folder.string());
    } else {
      triggerToast("test card export failed (" + std::to_string(job.cleanFiles.load()) + " of " +
                   std::to_string(total) + " files written)", ToastKind::Warning, kToastReadableMs);
    }
    testCardExport_.reset();
  }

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
        captureHdrRecordFrame(*runtime, outputRuntimes_[static_cast<std::size_t>(recording)], SDL_GetTicks());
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
    for (auto it = outputLayers.rbegin(); it != outputLayers.rend(); ++it) {
      const Cue* layerCue = activeCuePtr(it->second);
      if (layerCue && layerCue->kind == CueKind::Video) {
        fpsHint = std::max(1.0, layerCue->fps);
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
        captureOutputFrameForEgress(outputIndex, *runtime, egressRect, fpsHint, hdrOnly);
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
        captureOutputFrameForEgress(i, recording, egressRect, recordingFpsHint, false, runtime);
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
    if (!outputSnapPath_.empty() && outputIndex == outputSnapIndex_ && !screenless && !monitorOnly) {
      if (SDL_Surface* shot = SDL_RenderReadPixels(runtime->outputRenderer, nullptr)) {
        const std::string& path = outputSnapPath_;
        if (path.size() > 4 && path.compare(path.size() - 4, 4, ".f32") == 0) {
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
      presentTraced(runtime->outputRenderer, "out", outputIndex);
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
