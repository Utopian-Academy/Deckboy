// ============================================================================
// app_render_inspector.ipp — the cue inspector.
//
// renderInspectorBody(): the selected cue's settings, row by row, with the
// per-kind chain that decides which rows a cue of each kind gets. Moved out
// of app_render_main.ipp unchanged; renderMainPanel() there still calls it.
//
// Part of class App — included inside the class body in main.cpp.
// Do NOT compile this file separately.
// ============================================================================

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
      // A cue that plays a converted copy has its way back here.
      const bool hasOriginal = !selectedCue->originalPath.empty() && !cueConverting;
      const bool showConvert = convReason.has_value() || cueConverting || hasOriginal;
      const int summaryBtnCount = showConvert ? 4 : 3;
      int kSummaryBtnW = uiScaled(60);
      for (const char* label : {"COPY", "PASTE", "RESET", hasOriginal ? "ORIGINAL" : "CONVERT"}) {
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
                             cueConverting ? "..." : hasOriginal ? "ORIGINAL" : "CONVERT",
                             paletteInkOnFill(cueConverting ? pal.mid : pal.dark));
        if (hasOriginal) {
          quickButtons_.push_back({convertRect, QuickAction::UseOriginalFile, "The cue goes back to its first file; the copy is kept"});
        } else if (!cueConverting) {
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

    auto drawInspectorStatusRow = [&](int rowY, const std::string& label, const std::string& value, bool warning,
                                      bool valueAlreadyLocalized = false) {
      return inspDrawStatusRow(ix, rowY, label, value, warning, valueAlreadyLocalized);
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
          // OBJECT AUDIO: only where there is a room to stand in, the named
          // outputs (app_object_audio.ipp).
          if (!project_.namedAudioOutputs.empty()) {
            drawQuickRow(ay, "room", QuickAction::AudioObjectToggle,
                         selectedCue->audioObject.on
                           ? deckboy::core::i18n::translate("on") + "  " + roomPointLabel(selectedCue->audioObject.x, selectedCue->audioObject.y)
                           : std::string("off"),
                         QuickAction::AudioObjectToggle, QuickAction::AudioObjectToggle, true,
                         selectedCue->audioObject.on,
                         "Place this cue in the room the named outputs make, and move it across it");
            ay += kInspectorRowStep;
            if (selectedCue->audioObject.on) {
              ay = inspDrawObjectRoom(ix, ay, *selectedCue);
              drawQuickRow(ay, "spread", QuickAction::AudioObjectSpreadDec,
                           std::to_string(static_cast<int>(std::lround(selectedCue->audioObject.spread * 100.0f))),
                           QuickAction::AudioObjectSpreadInc, QuickAction::ToggleLoop, false, false,
                           "0 a point; 100 fills a side of the room");
              ay += kInspectorRowStep;
              ay = drawInspectorActionRow(ay, "lay out speakers", QuickAction::AudioObjectLayout,
                                          "Put every named output round the room: the first pair in front, "
                                          "the rest behind");
            }
          }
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

        auto drawGotoTargetForSelection = [&](int y) {
          return inspDrawEditableRow(ix, y, "goto target",
                                     stringMixedLabel([&](const Cue& cue) { return cue.gotoTarget; }, "(none)"),
                                     QuickAction::EditGotoTarget,
                                     "Set goto target for selected cues",
                                     pal.deep);
        };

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
          ry = drawGotoTargetForSelection(ry);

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

        if (!allVideoAudio) {   // with sound and clips it is under the end action
          ry = drawGotoTargetForSelection(ry);
        }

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
      // Slot 10: the end action's goto target, under it (discussion #63).
      (void)inspDrawEndActionRows(ix, ry + kRowStep * 9, *selectedCue);
      {
        int rowCursor = 11;
        std::string loopStr = cueRepeatsText(*selectedCue);
        drawQuickRow(ry + kRowStep * rowCursor, "repeats", QuickAction::LoopCountDec, loopStr, QuickAction::LoopCountInc,
                     QuickAction::ToggleLoop, false, false, "Fixed repeat count — 0 = loop forever");
        rowCursor += 1;

        drawQuickRow(ry + kRowStep * rowCursor, "speed", QuickAction::SpeedDec, fmtFloat(selectedCue->playbackSpeed, 2) + "x", QuickAction::SpeedInc,
                     QuickAction::ToggleLoop, false, false, "Playback speed: 0.25–4.0×");
        rowCursor += 1;
        // THE DJ DECKS (app_dj_tempo.ipp): the track's tempo, - and + halve and
        // double it, a click finds it; SYNC plays it at the VJ tempo.
        if (cueHasTempo(*selectedCue)) {
          drawQuickRow(ry + kRowStep * rowCursor, "tempo", QuickAction::TempoHalf, cueTempoText(*selectedCue),
                       QuickAction::TempoDouble, QuickAction::ToggleLoop, false, false,
                       "The track's tempo, found from its sound. Click to find it; - and + halve and double it",
                       true, QuickAction::TempoDetect);
          rowCursor += 1;
          drawQuickRow(ry + kRowStep * rowCursor, "sync", QuickAction::TempoSync,
                       deckboy::core::i18n::format("to {1} BPM", {formatBpm(project_.vjTempoBpm)}),
                       QuickAction::TempoSync, QuickAction::ToggleLoop, false, false,
                       "Set the speed so it plays at the VJ tempo; the pitch stays",
                       true, QuickAction::TempoSync);
          rowCursor += 1;
        }

        // THE DECK'S EQ (DJ decks, app_dj_mix.ipp): bass, mid and treble of the
        // playlist this cue is on; a click on the value is KILL.
        rowCursor += drawDeckEqRows(ry + kRowStep * rowCursor, kRowStep,
                                    [&](int y, const char* label, QuickAction dec, const std::string& value,
                                        QuickAction inc, QuickAction kill, bool killed) {
                                      (void)killed;
                                      drawQuickRow(y, label, dec, value, inc, QuickAction::ToggleLoop, false, false,
                                                   "This playlist's EQ, 3 dB a step; click the level for KILL and again to bring it back",
                                                   true, kill);
                                    });

        if (cueDirectionApplies(*selectedCue)) {
          drawQuickRow(ry + kRowStep * rowCursor, "direction", QuickAction::DirectionPrev,
                       cueDirectionStateText(*selectedCue), QuickAction::DirectionNext,
                       QuickAction::DirectionNext, false, false,
                       "Forward, reverse, or bounce (there and back). Reverse and bounce play a copy "
                       "Deckboy makes once; it plays forwards until the copy is ready");
          rowCursor += 1;
          drawQuickRow(ry + kRowStep * rowCursor, "live upscale", QuickAction::ToggleLiveUpscale,
                       cueLiveUpscaleStateText(*selectedCue), QuickAction::ToggleLiveUpscale,
                       QuickAction::ToggleLiveUpscale, true, selectedCue->liveUpscale,
                       "Drawn bigger than its own size, the picture goes through the graphics card's own "
                       "upscaler as it plays: NVIDIA's RTX Video Super Resolution or Intel's, on Windows. "
                       "8-bit SDR video without effects");
          rowCursor += 1;
        }

        if (selectedCue->kind == CueKind::Video && !selectedCue->path.empty()) {
          drawQuickRow(ry + kRowStep * rowCursor, "upscale", QuickAction::UpscalePrev,
                       upscaleChoiceText(), QuickAction::UpscaleNext, QuickAction::UpscaleNext, false, false,
                       "How much bigger the upscaled copy is (2, 3 or 4 times), and for what: camera pictures "
                       "(general) or drawn ones (animation)");
          rowCursor += 1;
          drawChoiceRow(ry + kRowStep * rowCursor, "upscale copy", cueUpscaleStateText(*selectedCue),
                        QuickAction::UpscaleMake,
                        "A sharper, bigger copy made by Real-ESRGAN in the encoder queue. It arrives as a new cue "
                        "after this one, which keeps its file");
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

        drawQuickRow(ry + kRowStep * rowCursor, "scaling", QuickAction::ToggleHardPixels,
                     selectedCue->hardPixels ? "hard pixels" : "smooth",
                     QuickAction::ToggleHardPixels, QuickAction::ToggleHardPixels, true, selectedCue->hardPixels,
                     "Smooth for video and photos. Hard pixels keeps every pixel square when the picture is "
                     "drawn bigger or smaller: for pixel art");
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
          quickButtons_.push_back({tagBtn, QuickAction::CycleColorTag, "K — cycle cue color tag"});
          quickButtons_.push_back({tagLabelRect, QuickAction::CycleColorTag, "K — cycle cue color tag"});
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
        playbackY = inspDrawEndActionRows(ix, playbackY, *selectedCue);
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
            if (row.id == NumericParam::NeonRaster) {
              // Translated choices may be much longer than the fixed 24-byte
              // numeric buffer: give the full UTF-8 text to the row renderer.
              const std::string rasterLabel = value >= 0.5
                  ? deckboy::core::i18n::translate("Native raster")
                  : deckboy::core::i18n::translate("Detail raster");
              ndY += inspDrawQuickRow(ix, ndY, row.key, QuickAction::NumericParamDec, rasterLabel,
                QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
                row.tip, true, QuickAction::EditNumericParam, static_cast<int>(row.id));
              ndY += kInspectorRowStep;
              continue;
            }
            if (row.id == NumericParam::NeonView) {
              std::snprintf(text, sizeof(text), "%s", neonDriftViewName(static_cast<int>(value)));
            } else if (row.id == NumericParam::NeonPalette) {
              std::snprintf(text, sizeof(text), "%s", neonDriftPaletteName(static_cast<int>(value)));
            } else if (row.id == NumericParam::NeonObjects) {
              std::snprintf(text, sizeof(text), "%s", neonDriftObjectsName(static_cast<int>(value)));
            } else if (row.id == NumericParam::NeonPictureOn) {
              std::snprintf(text, sizeof(text), "%s", neonDriftPictureOnName(static_cast<int>(value)));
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
          ndY = inspDrawNeonDriftAssets(ix, ndY, *selectedCue);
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
      if (selectedCue->kind == CueKind::Pattern &&
          normalizePatternTypeId(selectedCue->path) == "optical-lab") {
        auto section = beginInspectorSection(ry, "Optical Laboratory", cueSectionMoireOpen_,
          QuickAction::CueSectionMoireToggle, uiCatalogueKey("Collapse/expand the optical laboratory's controls"));
        int y = section.bodyStartY;
        if (cueSectionMoireOpen_) {
          for (const auto& row : deckboy::params::paramRowsForCue(*selectedCue, true)) {
            if (row.id == NumericParam::None) {
              const SDL_Rect head {ix.ctrl.x + ix.inset, y, ix.ctrlW - ix.inset * 2, ix.rowH};
              drawTextSafe(controlRenderer_, fontSmall_, head, row.key, pal.fgSoft);
              y += kInspectorRowStep;
              continue;
            }
            double value = 0;
            if (!readNumericParam(*selectedCue, row.id, value)) continue;
            char text[40];
            if (row.id == NumericParam::OpticalMode)
              std::snprintf(text, sizeof(text), "%s", deckboy::optical::modeName(static_cast<int>(value)));
            else if (row.id == NumericParam::OpticalMotion)
              std::snprintf(text, sizeof(text), "%s", deckboy::optical::motionName(static_cast<int>(value)));
            else if (row.id == NumericParam::OpticalPeriod)
              std::snprintf(text, sizeof(text), "%.0f s", value);
            else if (row.id == NumericParam::OpticalSeed)
              std::snprintf(text, sizeof(text), "%.0f", value);
            else if (row.id == NumericParam::OpticalThickness || row.id == NumericParam::OpticalLambda)
              std::snprintf(text, sizeof(text), "%.1f nm", value);
            else if (row.id == NumericParam::OpticalAngle)
              std::snprintf(text, sizeof(text), "%.1f deg", value);
            else
              std::snprintf(text, sizeof(text), "%.1f%%", value);
            const int id = static_cast<int>(row.id);
            if (!deckboy::params::opticalLfoControl(row.id)) {
              y += inspDrawQuickRow(ix, y, row.key, QuickAction::NumericParamDec, text,
                QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
                row.tip, true, QuickAction::EditNumericParam, id);
              y += kInspectorRowStep;
              continue;
            }
            const auto it = selectedCue->paramLfo.find(id);
            const deckboy::effects::ParamLfo still;
            const auto& lfo = it == selectedCue->paramLfo.end() ? still : it->second;
            const int packed = kParamLfoPackBase + id;
            y += inspDrawQuickRow(ix, y, row.key, QuickAction::NumericParamDec, text,
              QuickAction::NumericParamInc, QuickAction::ToggleLoop, false, false,
              row.tip, true, QuickAction::EditNumericParam, id,
              QuickAction::EffectLfoToggle, lfo.on, packed, "~", "Put this control on an oscillator");
            y += kInspectorRowStep;
            if (lfo.on) y = inspDrawLfoRowFor(ix, y, lfo, packed);
          }
        }
        finishInspectorSection(section, y);
        ry = y + kInspectorSectionGap;
      }
      if (selectedCue->kind == CueKind::Pattern &&
          deckboy::liquid::enabled(normalizePatternTypeId(selectedCue->path))) {
        auto section = beginInspectorSection(ry, generatorPatternName(selectedCue->path), cueSectionMoireOpen_,
          QuickAction::CueSectionMoireToggle, "Collapse/expand the generator controls");
        int y = section.bodyStartY;
        if (cueSectionMoireOpen_) {
          for (const auto& row : deckboy::params::paramRowsForCue(*selectedCue)) {
            double value=0;
            if(!readNumericParam(*selectedCue,row.id,value)) continue;
            char text[40];const int id=static_cast<int>(row.id);
            if(row.id==NumericParam::LiquidSeed) {
              std::snprintf(text,sizeof(text),"%.0f",value);
              y += inspDrawQuickRow(ix,y,row.key,QuickAction::NumericParamDec,text,
                QuickAction::NumericParamInc,QuickAction::ToggleLoop,false,false,row.tip,true,QuickAction::EditNumericParam,id);
              y += kInspectorRowStep;continue;
            }
            std::snprintf(text,sizeof(text),"%.0f%%",value);
            const auto it=selectedCue->paramLfo.find(id);
            const deckboy::effects::ParamLfo still;
            const auto& lfo=it==selectedCue->paramLfo.end()?still:it->second;
            const int packed=kParamLfoPackBase+id;
            y += inspDrawQuickRow(ix,y,row.key,QuickAction::NumericParamDec,text,
              QuickAction::NumericParamInc,QuickAction::ToggleLoop,false,false,row.tip,true,QuickAction::EditNumericParam,id,
              QuickAction::EffectLfoToggle,lfo.on,packed,"~","Put this control on an oscillator");
            y += kInspectorRowStep;
            if(lfo.on)y=inspDrawLfoRowFor(ix,y,lfo,packed);
          }
        }
        finishInspectorSection(section,y);
        ry=y+kInspectorSectionGap;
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
            const auto rawReason = shader ? shader->problem : std::string("not loaded");
            const auto lines = wrapForWidth(fontSmall_, deckboy::core::asset_ui::reasonForDisplay(rawReason),
                                            textW - uiScaled(12), !deckboy::core::i18n::activeIsCypher());
            SDL_Rect box {textX, shY, textW, static_cast<int>(lines.size()) * proseH + uiScaled(8)};
            drawUIPanel(box, look.fill, look.border, look.border);
            int ly = box.y + uiScaled(4);
            for (const auto& line : lines) {
              drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {textX + uiScaled(6), ly, textW - uiScaled(12), proseH}, line, look.ink, false);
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
          isFiresideType(normalizePatternTypeId(selectedCue->path))) {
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

        // Pixel art is mostly stills, and this row was on video only.
        if (selectedCue->kind != CueKind::Composite) {
          drawQuickRow(playbackY, "scaling", QuickAction::ToggleHardPixels,
                       selectedCue->hardPixels ? "hard pixels" : "smooth",
                       QuickAction::ToggleHardPixels, QuickAction::ToggleHardPixels, true, selectedCue->hardPixels,
                       "Smooth for video and photos. Hard pixels keeps every pixel square when the picture is "
                       "drawn bigger or smaller: for pixel art");
          playbackY += kRowStep;
        }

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

        playbackY = inspDrawEndActionRows(ix, playbackY, *selectedCue);

        std::string loopStr = cueRepeatsText(*selectedCue);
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
        playbackY = inspDrawEndActionRows(ix, playbackY, *selectedCue);
        {
          std::string loopStr = cueRepeatsText(*selectedCue);
          drawQuickRow(playbackY, "repeats", QuickAction::LoopCountDec, loopStr, QuickAction::LoopCountInc,
                       QuickAction::ToggleLoop, false, false, "Fixed repeat count — 0 = loop forever");
        }
        playbackY += kRowStep;
        // A SOUND'S SPEED AND TEMPO, for the DJ decks (app_dj_tempo.ipp). A
        // sound cue always had a speed (the engine plays it), but no row for
        // it, and SYNC changes it.
        drawQuickRow(playbackY, "speed", QuickAction::SpeedDec, fmtFloat(selectedCue->playbackSpeed, 2) + "x",
                     QuickAction::SpeedInc, QuickAction::ToggleLoop, false, false, "Playback speed: 0.25–4.0×");
        playbackY += kRowStep;
        drawQuickRow(playbackY, "tempo", QuickAction::TempoHalf, cueTempoText(*selectedCue),
                     QuickAction::TempoDouble, QuickAction::ToggleLoop, false, false,
                     "The track's tempo, found from its sound. Click to find it; - and + halve and double it",
                     true, QuickAction::TempoDetect);
        playbackY += kRowStep;
        drawQuickRow(playbackY, "sync", QuickAction::TempoSync,
                     deckboy::core::i18n::format("to {1} BPM", {formatBpm(project_.vjTempoBpm)}),
                     QuickAction::TempoSync, QuickAction::ToggleLoop, false, false,
                     "Set the speed so it plays at the VJ tempo; the pitch stays",
                     true, QuickAction::TempoSync);
        playbackY += kRowStep;
        // THE DECK'S EQ (DJ decks, app_dj_mix.ipp), as for a clip.
        playbackY += kRowStep * drawDeckEqRows(playbackY, kRowStep,
                                               [&](int y, const char* label, QuickAction dec, const std::string& value,
                                                   QuickAction inc, QuickAction kill, bool killed) {
                                                 (void)killed;
                                                 drawQuickRow(y, label, dec, value, inc, QuickAction::ToggleLoop, false, false,
                                                              "This playlist's EQ, 3 dB a step; click the level for KILL and again to bring it back",
                                                              true, kill);
                                               });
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
        if (const std::string dry = gpuOnlyEffectLeftOut(*selectedCue); !dry.empty()) {
          fxY = drawInspectorMessageRow(fxY, dry);
        }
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
          // Wide enough for the widest row label: R, or a source number up to 24.
          const int labelW = measuredTextWidth(fontSmall_, selectedCue->audioChannelMode
                                                             ? std::to_string(cueAudioSourceCount(*selectedCue))
                                                             : std::string("R")) + uiScaled(10);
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
                                     // INK ON THE TILE, the pairing every theme keeps
                                     // legible. pal.light was the tile's own colour on
                                     // the default theme (screen_tile defaults to
                                     // screen_light), so a full cell drew nothing.
                                     gain > 0.85f ? pal.deep : pal.dark);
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

    // The matte is a transition on the incoming cue, independent of cue kind.
    if (selectedCue && (parseTransitionStyleToken(selectedCue->cueTransitionStyle.empty()
            ? focusedDeck().transitionStyle : selectedCue->cueTransitionStyle) == TransitionStyle::Matte ||
            !selectedCue->matteWipe.path.empty())) {
      int y = inspectorSectionBottomMax_ + kInspectorSectionGap;
      y = drawInspectorMessageRow(y,"LUMINANCE MATTE");
      y = drawInspectorActionRow(y,selectedCue->matteWipe.path.empty() ? uiCatalogueKey("load image or shader") : uiCatalogueKey("change matte file"),
          QuickAction::MatteLoad,uiCatalogueKey("Select a local PNG/JPEG or ISF shader; the matte is prepared before TAKE"));
      y = drawInspectorActionRow(y,uiCatalogueKey("animated built-in"),QuickAction::MatteBuiltin,uiCatalogueKey("Use the built-in animated luminance field"));
      y = drawChoiceRow(y,"fit",matteLayoutName(selectedCue->matteWipe.layout),QuickAction::MatteLayout,
            "Stretch, fit with transparent-black bars, or fill with a centred crop");
      y = drawChoiceRow(y,"invert",selectedCue->matteWipe.invert?"on":"off",QuickAction::MatteInvert,"Reveal light pixels first");
      char feather[24];std::snprintf(feather,sizeof(feather),"%.2f",selectedCue->matteWipe.feather);
      drawQuickRow(y,"feather",QuickAction::MatteFeatherDec,feather,QuickAction::MatteFeatherInc,
          QuickAction::MatteFeatherInc,false,false,"Softness in normalized luminance, 0 is hard");
      y+=kInspectorRowStep;
      if (!selectedCue->matteWipe.path.empty()) {
        const bool ready=selectedCue->matteAsset&&selectedCue->matteAsset->ok();
        const auto value=ready ? fs::path(selectedCue->matteAsset->path).filename().string() :
          deckboy::core::asset_ui::reasonForDisplay(selectedCue->matteAsset ? selectedCue->matteAsset->problem : std::string("unavailable"));
        y=drawInspectorStatusRow(y,"source",value,!ready,true);
      }
      inspectorSectionBottomMax_=y;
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
