// SPDX-License-Identifier: GPL-3.0-or-later
// Optional offline projection calibration demonstrator. Part of class App.
// NEVER drives a live output or camera. Only controlRenderer_ shows patterns.
#if defined(DECKBOY_EXPERIMENTAL_PROJECTION_CALIBRATION)
  deckboy::projection::CalibrationSession projectionCalibration_;
  std::uint64_t projectionCalibrationSessionCounter_ = 0;
  std::string projectionCalibrationBeforeMaskId_;
  std::string projectionCalibrationCreatedMaskId_;
  std::optional<MaskModel> projectionCalibrationMaskSnapshot_;
  static bool projectionMaskExact(const MaskModel& a,const MaskModel& b) {
    if(a.id!=b.id||a.name!=b.name||a.invert!=b.invert||a.feather!=b.feather||
       a.grow!=b.grow||a.opacity!=b.opacity||a.offsetX!=b.offsetX||a.offsetY!=b.offsetY||
       a.scale!=b.scale||a.rotation!=b.rotation||a.lfo!=b.lfo||a.paths.size()!=b.paths.size())return false;
    for(size_t i=0;i<a.paths.size();i++){
      const auto& x=a.paths[i];const auto& y=b.paths[i];
      if(x.subtract!=y.subtract||x.closed!=y.closed||x.name!=y.name||x.points.size()!=y.points.size())return false;
      for(size_t j=0;j<x.points.size();j++){
        const auto& u=x.points[j];const auto& v=y.points[j];
        if(u.x!=v.x||u.y!=v.y||u.inX!=v.inX||u.inY!=v.inY||u.outX!=v.outX||u.outY!=v.outY)return false;
      }
    }
    return true;
  }
  bool projectionCalibrationMaskEligible() const {
    if (!focusedOutput().maskId.empty() || project_.masks.size() >= 256) return false;
    std::size_t points=0,paths=0;
    for (const auto& mask:project_.masks) for (const auto& path:mask.paths) {
      if (++paths>512 || path.points.size()>8192-points) return false;
      points+=path.points.size();
    }
    return true;
  }
  bool projectionCalibrationEligible() {
    if (!settingsOpen_ || settingsTab_ != 3 || settingsVideoSubTab_ != 1 ||
        project_.outputFollowDisplay || project_.outputCanvasEnabled ||
        project_.hdrOutputs || project_.hdrAutoOutputs ||
        recordingActive() || project_.webMonitorEnabled ||
        project_.focusedOutputIndex < 0 ||
        static_cast<std::size_t>(project_.focusedOutputIndex) >= project_.outputs.size()) return false;
    // Even other enabled destinations are refused for the simulator stage.
    for (const auto& output : project_.outputs) {
      if (output.enabled || output.streamEnabled || output.ndiEnabled ||
          output.ndiKeyEnabled || output.deckLinkEnabled || output.spoutEnabled || output.st2110Enabled) return false;
    }
    for (const auto& deck : project_.decks) if (deck.ndiEnabled) return false;
    const auto& output = project_.outputs[static_cast<std::size_t>(project_.focusedOutputIndex)];
    if (output.outputId.empty() || output.noScreen || output.outputType != "window" ||
        output.mirrorSourceOutputIndex >= 0 || !output.slices.empty() ||
        output.outputOrientationDegrees != 0 || output.outputFlipHorizontal ||
        output.outputFlipVertical || output.outputTestCardEnabled ||
        output.aoiPixelForPixel || output.aoiLeft != 0.f || output.aoiRight != 0.f ||
        output.aoiTop != 0.f || output.aoiBottom != 0.f ||
        output.warpGridOffsets.size() > 162 ||
        project_.outputRenderWidth < 2 || project_.outputRenderHeight < 2 ||
        project_.outputRenderWidth > 3840 || project_.outputRenderHeight > 2160) return false;
    // Hardware inactive even if a stale enabled flag has not yet caught up.
    for (const auto& rt : outputRuntimes_) {
      if (!rt.outputWindow) continue;
      const auto flags=SDL_GetWindowFlags(rt.outputWindow);
      if (!(flags & SDL_WINDOW_HIDDEN) || (flags & SDL_WINDOW_FULLSCREEN)) return false;
    }
    return true;
  }
  deckboy::projection::Identity projectionCalibrationIdentity() const {
    if (project_.focusedOutputIndex < 0 ||
        static_cast<std::size_t>(project_.focusedOutputIndex) >= project_.outputs.size()) return {};
    const auto& out = project_.outputs[static_cast<std::size_t>(project_.focusedOutputIndex)];
    auto [w,h]=fixedOutputRenderSize();
    return {out.outputId,currentProjectFile_.string(),projectEditSerial_,
      {static_cast<unsigned>(std::max(0,w)),static_cast<unsigned>(std::max(0,h))},
      out.displayName + "/" + std::to_string(out.displayIndex)};
  }
  const char* projectionCalibrationStatus() const {
    using deckboy::projection::Phase;
    switch (projectionCalibration_.phase()) {
      case Phase::Armed: return "Simulation ready";
      case Phase::Capturing: return "Capturing simulated scan";
      case Phase::Ready: return "Scan complete: review proposal";
      case Phase::Applied: return "Calibration applied to inactive output";
      case Phase::Cancelled: return "Calibration cancelled";
      case Phase::Rejected: return "Calibration rejected: output or show changed";
      case Phase::Failed: return "Calibration scan failed";
      default: return "Calibration not armed";
    }
  }
  void projectionCalibrationTick() {
    using namespace deckboy::projection;
    if (!projectionCalibration_.active()) return; // no allocation/action when off
    if (!projectionCalibrationEligible()) { projectionCalibration_.cancel(Phase::Rejected); return; }
    if (focusedOutput().maskId != projectionCalibrationBeforeMaskId_) { projectionCalibration_.cancel(Phase::Rejected); return; }
    if (!projectionCalibration_.verify(projectionCalibrationIdentity(),readWarp(focusedOutput()),
          SDL_GetTicks(),true)) return;
    if (projectionCalibration_.phase() == Phase::Capturing) projectionCalibration_.captureStep();
    else projectionCalibration_.tickDepth(SDL_GetTicks());
  }
  bool handleProjectionCalibrationAction(int action) {
    using namespace deckboy::projection;
    if (action < kSettingsActionProjectionCalibrationArm ||
        action > kSettingsActionProjectionGridPreview) return false;
    // Local operator only: generic remote CLICK must not arm, scan, or edit.
    if (remoteDispatchDepth_ != 0 || remoteCallerIsNetwork_) return true;

    if (action == kSettingsActionProjectionCalibrationCancel) {
      projectionCalibration_.cancel(); return true;
    }
    if (!projectionCalibrationEligible()) {
      if (projectionCalibration_.active()) projectionCalibration_.cancel(Phase::Rejected);
      triggerToast("Calibration requires an inactive fixed-raster window output");
      return true;
    }
    auto id = projectionCalibrationIdentity();
    auto prior = readWarp(focusedOutput());
    const auto now = SDL_GetTicks();
    if (action == kSettingsActionProjectionCalibrationArm) {
      if (projectionCalibration_.arm(std::move(id),std::move(prior),
          ++projectionCalibrationSessionCounter_,now)) {
        projectionCalibrationBeforeMaskId_=focusedOutput().maskId;
        projectionCalibrationCreatedMaskId_.clear();
        projectionCalibrationMaskSnapshot_.reset();
      }
      return true;
    }
    if (action == kSettingsActionProjectionCalibrationUndo) {
      auto restore = projectionCalibration_.prepareUndo(id,prior,true);
      if (!restore) { triggerToast("Calibration rejected: output or show changed"); return true; }
      std::optional<std::vector<MaskModel>> maskLibrary;
      std::string restoreMask=projectionCalibrationBeforeMaskId_;
      if (!projectionCalibrationCreatedMaskId_.empty()) {
        const auto* mask=findMask(projectionCalibrationCreatedMaskId_);
        if (!mask || focusedOutput().maskId!=projectionCalibrationCreatedMaskId_ ||
            countMaskUses(projectionCalibrationCreatedMaskId_)!=1 ||
            !projectionCalibrationMaskSnapshot_ || !projectionMaskExact(*mask,*projectionCalibrationMaskSnapshot_)) {
          triggerToast("Calibration rejected: output or show changed"); return true;
        }
        maskLibrary=project_.masks;
        auto& list=*maskLibrary;
        list.erase(std::remove_if(list.begin(),list.end(),[&](const MaskModel& m){
          return m.id==projectionCalibrationCreatedMaskId_;}),list.end());
      } else if (focusedOutput().maskId!=projectionCalibrationBeforeMaskId_) {
        triggerToast("Calibration rejected: output or show changed"); return true;
      }
      pushUndoSnapshot(true);
      installWarp(focusedOutputMutable(),std::move(*restore));
      if (maskLibrary) {
        project_.masks.swap(*maskLibrary);
        focusedOutputMutable().maskId.swap(restoreMask);
      }
      markProjectDirty(); projectionCalibration_.cancel();
      return true;
    }
    if (focusedOutput().maskId!=projectionCalibrationBeforeMaskId_) {
      projectionCalibration_.cancel(Phase::Rejected); return true;
    }
    if (!projectionCalibration_.verify(id,prior,now,true)) return true;
    if (action == kSettingsActionProjectionCalibrationPreview) projectionCalibration_.previewNext();
    else if (action == kSettingsActionProjectionCalibrationCapture) projectionCalibration_.start();
    else if (action == kSettingsActionProjectionMaskPreview) {
      if (!projectionCalibration_.previewMask()) triggerToast("Simulated mask unavailable");
    } else if (action == kSettingsActionProjectionMaskInclude) {
      if (!projectionCalibration_.includesMask() && !projectionCalibrationMaskEligible()) {
        triggerToast("Existing output mask preserved"); return true;
      }
      if (!projectionCalibration_.toggleMask()) triggerToast("Simulated mask unavailable");
    } else if (action == kSettingsActionProjectionDepthPreview) {
      projectionCalibration_.previewDepth(now);
    } else if (action == kSettingsActionProjectionGridPreview) {
      projectionCalibration_.previewGrid();
    } else if (action == kSettingsActionProjectionCalibrationApply) {
      auto next = projectionCalibration_.prepareApply(id,prior,now,true);
      if (!next) return true;
      // Build all replacement state BEFORE mutating the live project. The
      // explicit click is the only commit; installWarp itself cannot throw.
      auto installed = *next;
      std::optional<std::vector<MaskModel>> maskLibrary;
      std::string newMaskId,createdMaskId;
      std::optional<MaskModel> maskSnapshot;
      if (projectionCalibration_.includesMask()) {
        const auto& proposed=projectionCalibration_.maskProposal();
        if (!proposed || !projectionCalibrationMaskEligible()) {
          triggerToast("Existing output mask preserved"); return true;
        }
        // Materialize the exact inverse-warped normalized path in the existing
        // output mask model, not a post-warp texture or a cue/layer edit.
        MaskModel m; m.id=nextMaskId(); m.name="Simulated projection mask";
        deckboy::masks::MaskPath path;path.name=m.name;
        for(const auto& pt:proposed->sourcePath) {
          if (!finite(pt) || pt.x<0 || pt.y<0 || pt.x>1 || pt.y>1) return true;
          path.points.push_back({float(pt.x),float(pt.y),0,0,0,0});
        }
        if(path.points.size()<3||path.points.size()>128)return true;
        m.paths.push_back(std::move(path));
        newMaskId=m.id; createdMaskId=m.id;
        maskSnapshot=m;
        maskLibrary=project_.masks; maskLibrary->push_back(std::move(m));
      }
      ++id.editSerial;
      pushUndoSnapshot(true);
      installWarp(focusedOutputMutable(),std::move(*next));
      if (maskLibrary) {
        project_.masks.swap(*maskLibrary);
        focusedOutputMutable().maskId.swap(newMaskId);
      }
      projectionCalibrationCreatedMaskId_.swap(createdMaskId);
      projectionCalibrationMaskSnapshot_.swap(maskSnapshot);
      markProjectDirty();
      projectionCalibration_.markApplied(std::move(id),std::move(installed));
    }
    return true;
  }
  void drawProjectionCalibrationPreview(const SDL_Rect& r) {
    using namespace deckboy::projection;
    if (r.w <= 0 || r.h <= 0) return;
    Primitives::fillRect(controlRenderer_,r,pal.dark);
    if (projectionCalibration_.depthView() && projectionCalibration_.phase()==Phase::Ready) {
      const auto& pixels=projectionCalibration_.depthPixels();
      SDL_SetRenderDrawColor(controlRenderer_,180,180,180,255);
      for(unsigned y=0;y<previewH;y++)for(unsigned x=0;x<previewW;x++) {
        if(!pixels[size_t(y)*previewW+x])continue;
        SDL_FRect q{float(r.x)+float(x)*float(r.w)/float(previewW),
          float(r.y)+float(y)*float(r.h)/float(previewH),float(r.w)/float(previewW),float(r.h)/float(previewH)};
        SDL_RenderFillRect(controlRenderer_,&q);
      }
    } else if (projectionCalibration_.maskView() && projectionCalibration_.maskProposal()) {
      const auto& path=projectionCalibration_.maskProposal()->projectorPath;
      const auto raster=projectionCalibration_.raster();
      SDL_SetRenderDrawColor(controlRenderer_,pal.light.r,pal.light.g,pal.light.b,255);
      for(size_t k=0;k<path.size();k++){
        auto a=path[k],b=path[(k+1)%path.size()];
        SDL_RenderLine(controlRenderer_,float(r.x+a.x*r.w/raster.w),float(r.y+a.y*r.h/raster.h),
          float(r.x+b.x*r.w/raster.w),float(r.y+b.y*r.h/raster.h));
      }
    } else if (const auto& p = projectionCalibration_.proposal(); p) {
      // The actual proposed corner/grid coordinates, not a picture of a camera.
      const auto base = std::array<Point,4>{Point{0,0},Point{double(p->raster.w),0},
        Point{double(p->raster.w),double(p->raster.h)},Point{0,double(p->raster.h)}};
      std::array<Point,4> corners=base;
      for(unsigned k=0;k<4;k++){corners[k].x+=p->cornerOffsets[k].x;corners[k].y+=p->cornerOffsets[k].y;}
      auto at=[&](unsigned x,unsigned y){
        auto q=bilerp(corners,double(x)/(p->cols-1),double(y)/(p->rows-1));
        auto d=p->gridOffsets[size_t(y)*p->cols+x];
        return SDL_FPoint{float(r.x+(q.x+d.x)*r.w/p->raster.w),float(r.y+(q.y+d.y)*r.h/p->raster.h)};
      };
      SDL_SetRenderDrawColor(controlRenderer_,pal.light.r,pal.light.g,pal.light.b,255);
      for(unsigned y=0;y<p->rows;y++)for(unsigned x=0;x<p->cols;x++){
        auto a=at(x,y);
        if(x+1<p->cols){auto b=at(x+1,y);SDL_RenderLine(controlRenderer_,a.x,a.y,b.x,b.y);}
        if(y+1<p->rows){auto b=at(x,y+1);SDL_RenderLine(controlRenderer_,a.x,a.y,b.x,b.y);}
      }
    } else if (projectionCalibration_.phase() == Phase::Armed) {
      // Downsampled static preview, manually advanced only. Never flash patterns
      // during a capture; the virtual capture stream has no renderer handle.
      const auto raster=projectionCalibration_.raster();
      constexpr unsigned cols=64,rows=32;
      SDL_SetRenderDrawColor(controlRenderer_,200,200,200,255);
      for(unsigned y=0;y<rows;y++)for(unsigned x=0;x<cols;x++){
        if(!pattern(raster,projectionCalibration_.previewPattern(),x*raster.w/cols,y*raster.h/rows))continue;
        SDL_FRect q{float(r.x)+float(x)*float(r.w)/float(cols),float(r.y)+float(y)*float(r.h)/float(rows),
          float(r.w)/float(cols),float(r.h)/float(rows)};
        SDL_RenderFillRect(controlRenderer_,&q);
      }
    }
  }
#endif
