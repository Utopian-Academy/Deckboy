// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "projection_calibration.hpp"
namespace deckboy::projection {
// Staged input contract for a future trusted camera backend. Deliberately not
// wired to currentFrame(): display index, media PTS, and pipe-read arrival are
// not a camera exposure timestamp. No camera or projector operation here.
struct CaptureIdentity {
 uint64_t session=0,sourceGeneration=0,sourceToken=0,clockDomain=0;
 Shape raster;
 bool operator==(const CaptureIdentity& o)const{
  return session==o.session&&sourceGeneration==o.sourceGeneration&&sourceToken==o.sourceToken&&
   clockDomain==o.clockDomain&&raster.w==o.raster.w&&raster.h==o.raster.h;
 }
};
struct Exposure {
 CaptureIdentity identity;
 uint64_t frameIndex=0,sequence=0,presentedTick=0,exposureStartTick=0,exposureEndTick=0,arrivalTick=0;
 bool actualCamera=false,exposureFromTrustedDriver=false,presentationFence=false,placeholder=false,rgbaCpu=false,held=false;
 std::span<const uint8_t> rgba;
};
class CaptureAdapter {
 CaptureIdentity identity_;
 uint64_t settle_=0,maxAge_=0,previousFrame_=0,previousEnd_=0,previousPresent_=0,next_=0;
 bool seen_=false,failed_=false;
 std::vector<uint8_t> luminance_;
public:
 CaptureAdapter(CaptureIdentity id,uint64_t settle,uint64_t maxAge):identity_(id),settle_(settle),maxAge_(maxAge){
  if(!id.session||!id.sourceGeneration||!id.sourceToken||!id.clockDomain||
    !cameraOk(id.raster)||!settle||!maxAge){failed_=true;return;}
  luminance_.resize(size_t(id.raster.w)*id.raster.h);
 }
 // Synchronous owned luminance copy; caller must run on safe capture worker
 // with a stable DecodedFrame-equivalent buffer and verified timestamp domain.
 // On rejection invalidate the whole session to avoid mixed-frame decoding.
 std::optional<Stamp> consume(const Exposure& e,uint64_t now){
  if(failed_||!(e.identity==identity_)||!e.actualCamera||!e.exposureFromTrustedDriver||
    !e.presentationFence||e.placeholder||e.held||!e.rgbaCpu||e.rgba.size()!=luminance_.size()*4||
    e.sequence!=next_||!e.presentedTick||e.exposureStartTick<e.presentedTick||
    e.exposureStartTick-e.presentedTick<settle_||e.exposureEndTick<=e.exposureStartTick||
    e.arrivalTick<e.exposureEndTick||now<e.arrivalTick||now-e.exposureEndTick>maxAge_||
    (seen_&&(e.frameIndex<=previousFrame_||e.exposureStartTick<=previousEnd_||e.presentedTick<=previousPresent_))){
   failed_=true;return {};
  }
  for(size_t i=0;i<luminance_.size();i++){
   const auto* px=e.rgba.data()+4*i;
   luminance_[i]=uint8_t((54u*px[0]+183u*px[1]+19u*px[2]+128u)>>8); // Rec.709 luma approximation
  }
  seen_=true;previousFrame_=e.frameIndex;previousEnd_=e.exposureEndTick;previousPresent_=e.presentedTick;++next_;
  return Stamp{identity_.session,e.sequence,e.exposureEndTick,e.presentedTick};
 }
 std::span<const uint8_t> luminance()const{return failed_||!seen_?std::span<const uint8_t>{}:std::span<const uint8_t>{luminance_};}
};
}
