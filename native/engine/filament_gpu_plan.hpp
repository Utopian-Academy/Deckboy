// SPDX-License-Identifier: GPL-3.0-or-later
// Independent optional filament rasterizer; no persistent particle history.
#pragma once
#include "engine/liquid_gpu_plan.hpp"
#include <limits>
namespace deckboy::liquid::gpu::filament {
constexpr int maxW=960,maxH=540;
constexpr std::uint32_t maxSegments=144*32, fixedScale=4096;
constexpr std::size_t segmentBytes=maxSegments*sizeof(Segment);
constexpr std::size_t accumBytes=std::size_t(maxW)*maxH*3*sizeof(std::uint32_t);
static_assert(sizeof(Segment)==32 && maxSegments*72ull*fixedScale<std::numeric_limits<std::uint32_t>::max());
struct alignas(16) Uniform {std::uint32_t width=0,height=0,count=0,stage=0;};
static_assert(sizeof(Uniform)==16);
struct Plan {Uniform u;SegmentPlan geometry;};
inline bool valid(const Plan& p){
 if(p.u.width<2||p.u.height<2||p.u.width>maxW||p.u.height>maxH||p.u.stage!=0||
    p.u.count<64*32||p.u.count>maxSegments||p.u.count%32||p.u.count!=p.geometry.size)return false;
 for(std::size_t i=0;i<p.geometry.size;++i){auto& s=p.geometry.segments[i];auto a=s.endpoints,b=s.colourAlpha;
   auto pos=[](float x){return std::isfinite(x)&&x>=-.2f&&x<=1.2f;};
   auto col=[](float x){return std::isfinite(x)&&x>=0&&x<=1;};
   if(!pos(a.x)||!pos(a.y)||!pos(a.z)||!pos(a.w)||!col(b.x)||!col(b.y)||!col(b.z)||!col(b.w))return false;
 }
 return true;
}
inline bool make(Settings s,double phase,int w,int h,Plan& out,bool integrated=false){
 if(w<2||h<2||w>maxW||h>maxH)return false;
 if(!makeFilaments(s,phase,out.geometry,integrated))return false;
 out.u={std::uint32_t(w),std::uint32_t(h),std::uint32_t(out.geometry.size),0};
 return valid(out);
}
} // namespace deckboy::liquid::gpu::filament
