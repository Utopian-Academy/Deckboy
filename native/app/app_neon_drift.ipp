// ============================================================================
// app_neon_drift.ipp -- NEON DRIFT'S OWN FILES AND COLOURS.
//
// A Neon Drift cue can fly past the operator's own things: a picture or a
// clip on its panels (and, by "Picture on", on cube screens, lantern panes
// and ribbons), a logo cut out as a solid, up to four 3D models (OBJ, STL,
// glTF, GLB), and seven colours of its own when Colours is "yours". The paths
// live in NeonDriftSettings; the engine loads and bakes them in the
// background (neon_drift_source.ipp) and the card draws them like the rest.
//
// Part of class App -- included inside the class body in main.cpp.
// Do NOT compile this file separately.
// ============================================================================

  Cue* selectedNeonDriftCue() {
    Cue* cue = selectedCueMutable();
    if (!cue || cue->kind != CueKind::Pattern || normalizePatternTypeId(cue->path) != "neondrift") return nullptr;
    return cue;
  }

  // The colour picker's target when it edits one of the seven colours.
  int* neonColourTarget() {
    if (!colourPicker_.open || colourPicker_.neonColour < 0 || colourPicker_.neonColour >= 7) return nullptr;
    Cue* cue = selectedNeonDriftCue();
    if (!cue || cue != colourPicker_.cue) return nullptr;
    return &cue->neonDrift.colours[static_cast<std::size_t>(colourPicker_.neonColour)];
  }

  void openNeonColourPicker(int which) {
    Cue* cue = selectedNeonDriftCue();
    if (!cue || which < 0 || which >= 7) return;
    const bool same = colourPicker_.open && colourPicker_.neonColour == which && colourPicker_.cue == cue;
    closeColourPicker();
    if (same) return;
    colourPicker_.open = true;
    colourPicker_.cue = cue;
    colourPicker_.neonColour = which;
    colourPicker_.whole = true;
    colourPicker_.anchor = lastInlineEditorAnchorRect_;
    lastInlineEditorAnchorRect_ = SDL_Rect {};
    std::error_code madeEc;
    dbfs::create_directories(colourLibraryFolder(), madeEc);
    colourLibraries_ = deckboy::colours::loadColourLibraries(colourLibraryFolder());
  }

  // A file's own name, for toasts and inspector rows.
  static std::string neonDriftFileName(const std::string& path) {
    if (path.empty()) return "none";
    return fs::path(path).filename().string();
  }

  // Sets one of the paths: what = 'P' picture, 'L' logo, 'M' adds a model.
  // Empty clears the picture or the logo. False, with a toast, when it can't.
  bool setNeonDriftFile(char what, const std::string& path) {
    Cue* cue = selectedNeonDriftCue();
    if (!cue) {
      failRemoteCommand("select a Neon Drift cue first");
      return false;
    }
    NeonDriftSettings& n = cue->neonDrift;
    if (what == 'M' && !path.empty() &&
        static_cast<int>(n.models.size()) >= kNeonDriftMaxModels) {
      triggerToast("Neon Drift holds " + std::to_string(kNeonDriftMaxModels) +
                     " models. Take one off first.", ToastKind::Warning, kToastReadableMs);
      return false;
    }
    pushUndoSnapshot();
    if (what == 'P') n.picture = path;
    else if (what == 'L') n.logo = path;
    else if (what == 'M') n.models.push_back(path);
    markProjectDirty();
    const char* kind = what == 'P' ? "picture" : what == 'L' ? "logo" : "model";
    triggerToast(path.empty() ? std::string("Neon Drift ") + kind + ": none"
                              : std::string("Neon Drift ") + kind + ": " + neonDriftFileName(path));
    return true;
  }

  void pickNeonDriftFile(char what) {
    if (!selectedNeonDriftCue()) {
      failRemoteCommand("select a Neon Drift cue first");
      return;
    }
    // Static: SDL needs the filters to stay valid until the callback, which
    // comes later and on another thread.
    static const std::vector<SDL_DialogFileFilter> kPictureFilters {
      {"Pictures and video", "png;jpg;jpeg;bmp;gif;webp;tif;tiff;mp4;mov;m4v;mkv;webm;avi;mxf"},
      {"All files", "*"},
    };
    static const std::vector<SDL_DialogFileFilter> kLogoFilters {
      {"Pictures", "png;jpg;jpeg;bmp;gif;webp;tif;tiff"},
      {"All files", "*"},
    };
    static const std::vector<SDL_DialogFileFilter> kModelFilters {
      {"3D models", "obj;stl;gltf;glb"},
      {"All files", "*"},
    };
    const auto& filters = what == 'P' ? kPictureFilters : what == 'L' ? kLogoFilters : kModelFilters;
    showOpenFileDialog(filters, /*allowMany=*/false, [this, what](std::vector<std::string> chosen) {
      if (chosen.empty() || chosen.front().empty()) return;
      setNeonDriftFile(what, chosen.front());
    });
  }

  void clearNeonDriftFile(char what) {
    Cue* cue = selectedNeonDriftCue();
    if (!cue) return;
    NeonDriftSettings& n = cue->neonDrift;
    if (what == 'M') {
      if (n.models.empty()) return;
      pushUndoSnapshot();
      const std::string gone = n.models.back();
      n.models.pop_back();
      markProjectDirty();
      triggerToast("Neon Drift model off: " + neonDriftFileName(gone));
      playUiSound(UiSoundEffect::Toggle);
      return;
    }
    if ((what == 'P' ? n.picture : n.logo).empty()) return;
    setNeonDriftFile(what, {});
    playUiSound(UiSoundEffect::Toggle);
  }

  // An inspector row for one of the files: its name, CHOOSE (or CHANGE, or
  // ADD for models) and X. For models the name lists them all.
  int inspDrawNeonFileRow(const InspectorCtx& ix, int rowY, const char* label, const std::string& name,
                          bool hasOne, bool canAdd, QuickAction pick, QuickAction clear,
                          const char* pickWord, const char* pickTip, const char* clearTip) {
    const int gap = 4;
    const int contentW = ix.ctrlW - ix.inset * 2;
    const int rx = ix.ctrl.x + ix.inset;
    const int changeW = std::max(uiScaled(64), measuredWidthIn(fontSmall_, "CHANGE") + uiScaled(14));
    const int clearW = ix.rowH;
    const int labelW = inspLabelColumnWidth(ix, contentW, gap * 3 + changeW + clearW);
    drawTextSafe(controlRenderer_, ix.labelFont, SDL_Rect {rx, rowY, labelW, ix.rowH}, label, pal.fg);
    const int cx = rx + labelW + gap;
    const int middleW = contentW - labelW - gap * 3 - (canAdd ? changeW : 0) - (hasOne ? clearW + gap : 0) +
                        (canAdd ? 0 : gap);
    const SDL_Rect middle {cx, rowY, std::max(0, middleW), ix.rowH};
    drawUIPanel(middle, pal.mid, pal.deep, pal.light);
    drawTextSafe(controlRenderer_, fontSmall_,
                 SDL_Rect {middle.x + uiScaled(6), rowY, std::max(0, middle.w - uiScaled(10)), ix.rowH}, name,
                 pal.deep);
    if (canAdd) quickButtons_.push_back({middle, pick, pickTip});
    int bx = middle.x + middle.w + gap;
    if (canAdd) {
      const SDL_Rect change {bx, rowY, changeW, ix.rowH};
      drawUIPanel(change, pal.tile, pal.deep, pal.mid);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, change, pickWord, pal.fg);
      quickButtons_.push_back({change, pick, pickTip});
      bx += changeW + gap;
    }
    if (hasOne) {
      const SDL_Rect x {bx, rowY, clearW, ix.rowH};
      drawUIPanel(x, pal.tile, pal.deep, pal.mid);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, x, "X", pal.fg);
      quickButtons_.push_back({x, clear, clearTip});
    }
    return rowY + ix.rowStep;
  }

  // The seven colours as chips, when Colours is "yours". A chip opens the
  // colour picker on that colour.
  int inspDrawNeonColourChips(const InspectorCtx& ix, int rowY, const Cue& cue) {
    const int gap = 4;
    const int contentW = ix.ctrlW - ix.inset * 2;
    const int rx = ix.ctrl.x + ix.inset;
    const int labelW = inspLabelColumnWidth(ix, contentW, gap * 8 + uiScaled(20) * 7);
    drawTextSafe(controlRenderer_, ix.labelFont, SDL_Rect {rx, rowY, labelW, ix.rowH}, "your colours", pal.fg);
    const int cellW = std::max(uiScaled(14), (contentW - labelW - gap * 7) / 7);
    int cx = rx + labelW + gap;
    for (int i = 0; i < 7; ++i) {
      const SDL_Rect chip {cx, rowY, cellW, ix.rowH};
      const bool lit = colourPicker_.open && colourPicker_.neonColour == i;
      drawUIPanel(chip, sdlColourOf(static_cast<std::uint32_t>(cue.neonDrift.colours[static_cast<std::size_t>(i)])),
                  lit ? pal.light : pal.deep, pal.mid);
      quickButtons_.push_back({chip, QuickAction::NeonColourPick,
                               "One of the seven colours things glow in: any colour, from the screen, a hex or a name",
                               i});
      cx += cellW + gap;
    }
    return rowY + ix.rowStep;
  }

  // The files and colours under Neon Drift's numbers.
  int inspDrawNeonDriftAssets(const InspectorCtx& ix, int rowY, const Cue& cue) {
    const NeonDriftSettings& n = cue.neonDrift;
    if (n.palette == kNeonDriftPalettes - 1) {
      rowY = inspDrawNeonColourChips(ix, rowY, cue);
    }
    rowY = inspDrawNeonFileRow(ix, rowY, "picture", neonDriftFileName(n.picture), !n.picture.empty(), true,
                               QuickAction::NeonPickPicture, QuickAction::NeonClearPicture,
                               n.picture.empty() ? "CHOOSE" : "CHANGE",
                               "A picture or a clip for its panels (and screens, lanterns or ribbons: Picture on)",
                               "No picture");
    rowY = inspDrawNeonFileRow(ix, rowY, "logo", neonDriftFileName(n.logo), !n.logo.empty(), true,
                               QuickAction::NeonPickLogo, QuickAction::NeonClearLogo,
                               n.logo.empty() ? "CHOOSE" : "CHANGE",
                               "A logo, cut out by its see-through parts (or its corner colour) and flown as a solid",
                               "No logo");
    std::string names;
    for (const auto& m : n.models) names += (names.empty() ? "" : ", ") + neonDriftFileName(m);
    rowY = inspDrawNeonFileRow(ix, rowY, "models", names.empty() ? std::string("none") : names, !n.models.empty(),
                               static_cast<int>(n.models.size()) < kNeonDriftMaxModels, QuickAction::NeonAddModel,
                               QuickAction::NeonRemoveModel, "ADD",
                               "Add a 3D model to fly past: OBJ, STL, glTF or GLB (up to four)",
                               "Take the last model off");
    return rowY;
  }
