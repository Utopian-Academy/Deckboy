// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "projection_calibration_scene.hpp"
#include <string>
#include <utility>
namespace deckboy::projection {
struct Identity {
 std::string outputId,projectPath;
 uint64_t editSerial=0;
 Shape raster;
 std::string displayFingerprint;
 bool operator==(const Identity& o) const {
  return outputId==o.outputId&&projectPath==o.projectPath&&editSerial==o.editSerial&&
    raster.w==o.raster.w&&raster.h==o.raster.h&&displayFingerprint==o.displayFingerprint;
 }
};
// Only the existing output's warp fields are represented. No mask, blend,
// destination, route, orientation, display, or source state can be written here.
struct WarpFields {
 bool enabled=false,smooth=true;
 std::string mode="linear";
 std::array<float,8> corners{};
 int cols=0,rows=0;
 std::vector<float> offsets;
 bool operator==(const WarpFields&) const=default;
};
// The same adapter is called by the native App and standalone test. Only
// exact OutputTarget warp field names are assigned.
template<class Output> WarpFields readWarp(const Output& o){
 return {o.warpEnabled,o.warpGridSmooth,o.warpMode,
  {o.warpTopLeftX,o.warpTopLeftY,o.warpTopRightX,o.warpTopRightY,
   o.warpBottomRightX,o.warpBottomRightY,o.warpBottomLeftX,o.warpBottomLeftY},
  o.warpGridCols,o.warpGridRows,o.warpGridOffsets};
}
template<class Output> void installWarp(Output& o,WarpFields w) noexcept{
 o.warpEnabled=w.enabled;o.warpGridSmooth=w.smooth;o.warpMode.swap(w.mode);
 o.warpTopLeftX=w.corners[0];o.warpTopLeftY=w.corners[1];
 o.warpTopRightX=w.corners[2];o.warpTopRightY=w.corners[3];
 o.warpBottomRightX=w.corners[4];o.warpBottomRightY=w.corners[5];
 o.warpBottomLeftX=w.corners[6];o.warpBottomLeftY=w.corners[7];
 o.warpGridCols=w.cols;o.warpGridRows=w.rows;o.warpGridOffsets.swap(w.offsets);
}
inline std::optional<WarpFields> toFields(const WarpProposal& p){
 if(!p.session||!projectorOk(p.raster)||p.cols<2||p.cols>9||p.rows<2||p.rows>9||
    p.gridOffsets.size()!=size_t(p.cols)*p.rows)return {};
 WarpFields w;w.enabled=true;w.smooth=false;w.cols=int(p.cols);w.rows=int(p.rows);
 unsigned k=0;
 for(auto a:p.cornerOffsets){
  if(!finite(a)||std::abs(a.x)>p.raster.w||std::abs(a.y)>p.raster.h)return {};
  w.corners[k++]=float(a.x);w.corners[k++]=float(a.y);
 }
 for(auto a:p.gridOffsets){
  if(!finite(a)||std::abs(a.x)>p.raster.w||std::abs(a.y)>p.raster.h)return {};
  w.offsets.push_back(float(a.x));w.offsets.push_back(float(a.y));
 }
 return w;
}
enum class Phase { Idle,Armed,Capturing,Ready,Applied,Cancelled,Rejected,Failed };
class CalibrationSession {
 // Explicitly synthetic optical mapping. No camera or output handles exist.
 static constexpr Shape camera{384,216};
 Phase phase_=Phase::Idle;
 Identity identity_;
 WarpFields before_,after_;
 uint64_t session_=0,armedAt_=0;
 unsigned preview_=0,next_=0;
 bool scenePass_=false,includeMask_=false;
 unsigned maskRegion_=0,depthIndex_=0;
 uint64_t depthTick_=0;
 enum class View { Grid,Mask,Depth };
 View view_=View::Grid;
 std::optional<Map> referenceMap_,sceneMap_;
 std::optional<MaskProposal> maskProposal_;
 Preview depthPreview_{};
 std::optional<Decoder> decoder_;
 std::vector<uint8_t> luminance_;
 std::optional<WarpProposal> proposal_;
public:
 Phase phase()const{return phase_;}
 unsigned previewPattern()const{return preview_;}
 unsigned progress()const{return next_+(scenePass_?count(identity_.raster):0);}
 unsigned targetProgress()const{return 2*count(identity_.raster);}
 bool maskView()const{return view_==View::Mask;}
 bool depthView()const{return view_==View::Depth;}
 bool includesMask()const{return includeMask_;}
 unsigned maskRegion()const{return maskRegion_;}
 int disparity()const{return depthIndex_==0?-12:depthIndex_==1?-6:0;}
 const Preview& depthPixels()const{return depthPreview_;}
 const std::optional<MaskProposal>& maskProposal()const{return maskProposal_;}
 Shape raster()const{return identity_.raster;}
 const std::optional<WarpProposal>& proposal()const{return proposal_;}
 bool active()const{return phase_==Phase::Armed||phase_==Phase::Capturing||phase_==Phase::Ready;}
 bool arm(Identity identity,WarpFields before,uint64_t session,uint64_t now){
  if(active()||!session||identity.outputId.empty()||!projectorOk(identity.raster)||
    identity.raster.w>3840||identity.raster.h>2160)return false;
  identity_=std::move(identity);before_=std::move(before);session_=session;armedAt_=now;
  proposal_.reset();decoder_.reset();luminance_.clear();referenceMap_.reset();sceneMap_.reset();maskProposal_.reset();
  preview_=2;next_=0;scenePass_=false;includeMask_=false;maskRegion_=0;view_=View::Grid;phase_=Phase::Armed;return true;
 }
 void cancel(Phase why=Phase::Cancelled){
  decoder_.reset();luminance_.clear();proposal_.reset();referenceMap_.reset();sceneMap_.reset();maskProposal_.reset();
  includeMask_=false;view_=View::Grid;phase_=why;
 }
 bool verify(const Identity& identity,const WarpFields& current,uint64_t now,bool eligible){
  if(!active())return false;
  if(!eligible||!(identity==identity_)||!(current==before_)||now<armedAt_||now-armedAt_>120000){
   cancel(Phase::Rejected);return false;
  }
  return true;
 }
 bool previewNext(){
  if(phase_!=Phase::Armed)return false;
  preview_=(preview_+1)%count(identity_.raster);return true;
 }
 bool start(){
  if(phase_!=Phase::Armed)return false;
  if(session_>std::numeric_limits<uint64_t>::max()/2-1){cancel(Phase::Failed);return false;}
  decoder_.emplace(camera,identity_.raster,session_*2,5);
  luminance_.resize(size_t(camera.w)*camera.h);
  phase_=Phase::Capturing;next_=0;return true;
 }
 // Exactly one synthetic capture per service tick; 82,944 sample operations.
 // Fake monotonic timestamps are explicitly simulator-only, not exposure proof.
 bool captureStep(){
  if(phase_!=Phase::Capturing||!decoder_)return false;
  const auto p=identity_.raster;
  for(unsigned y=0;y<camera.h;y++)for(unsigned x=0;x<camera.w;x++){
   const double u=double(x)/(camera.w-1),v=double(y)/(camera.h-1);
   unsigned X=unsigned((.07+.84*u+.025*v*v)*double(p.w-1));
   if(scenePass_)X=std::min(p.w-1,X+unsigned(simulatedDisparity(x,y)));
   unsigned Y=unsigned((.06+.86*v+.015*u*u)*double(p.h-1));
   const unsigned ambient=25+(x+y)%15;
   luminance_[size_t(y)*camera.w+x]=uint8_t(ambient+pattern(p,next_,X,Y)*3/5);
  }
  const uint64_t t=100+uint64_t(next_)*20;
  if(!decoder_->push({session_*2+unsigned(scenePass_),next_,t,t-10},luminance_)){cancel(Phase::Failed);return false;}
  ++next_;
  if(next_==count(p)){
   auto m=decoder_->finish();decoder_.reset();
   if(!m){cancel(Phase::Failed);return false;}
   if(!scenePass_){
    referenceMap_=std::move(*m);
    proposal_=grid(*referenceMap_,{Point{15,15},Point{368,15},Point{368,200},Point{15,200}},5,5);
    if(!proposal_){cancel(Phase::Failed);return false;}
    scenePass_=true;next_=0;decoder_.emplace(camera,identity_.raster,session_*2+1,5);
   }else{
    sceneMap_=std::move(*m);luminance_.clear();phase_=Phase::Ready;
   }
  }
  return true;
 }
 bool previewMask(){
  if(phase_!=Phase::Ready||!referenceMap_||!sceneMap_||!proposal_)return false;
  if(view_==View::Mask){maskRegion_=1-maskRegion_;includeMask_=false;}
  view_=View::Mask;
  maskProposal_=sceneMaskProposal(*referenceMap_,*sceneMap_,*proposal_,maskRegion_);
  if(!maskProposal_)includeMask_=false;
  return bool(maskProposal_);
 }
 bool toggleMask(){
  if(phase_!=Phase::Ready||!maskProposal_)return false;
  includeMask_=!includeMask_;return true;
 }
 bool previewDepth(uint64_t now){
  if(phase_!=Phase::Ready||!referenceMap_||!sceneMap_)return false;
  view_=View::Depth;depthIndex_=0;depthTick_=now;
  depthPreview_=depthPreview(*referenceMap_,*sceneMap_,disparity());return true;
 }
 void tickDepth(uint64_t now){
  if(phase_!=Phase::Ready||view_!=View::Depth||now<depthTick_||now-depthTick_<900)return;
  depthTick_=now;depthIndex_=(depthIndex_+1)%3;
  depthPreview_=depthPreview(*referenceMap_,*sceneMap_,disparity());
 }
 void previewGrid(){if(phase_==Phase::Ready)view_=View::Grid;}
 // UI must pass eligible output, same source/show/raster/geometry and explicit
 // approval. Returning fields does not write any OutputTarget.
 std::optional<WarpFields> prepareApply(const Identity& id,const WarpFields& current,uint64_t now,bool eligible){
  if(phase_!=Phase::Ready||!verify(id,current,now,eligible)||!proposal_)return {};
  return toFields(*proposal_);
 }
 void markApplied(Identity identity,WarpFields after){
  identity_=std::move(identity);after_=std::move(after);phase_=Phase::Applied;proposal_.reset();referenceMap_.reset();sceneMap_.reset();maskProposal_.reset();includeMask_=false;
 }
 std::optional<WarpFields> prepareUndo(const Identity& id,const WarpFields& current,bool eligible)const{
  if(phase_!=Phase::Applied||!eligible||!(id==identity_)||!(current==after_))return {};
  return before_;
 }
};
}
