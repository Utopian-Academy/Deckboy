// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Candidate GPU uniforms for the independent procedural source family.
// Not bound to SourcePlan or admitted to a production backend yet.
#pragma once
#include "engine/liquid_generators.hpp"
#include <cstddef>
#include <type_traits>
namespace deckboy::liquid::gpu {
struct alignas(16) F4 {float x=0,y=0,z=0,w=0;};
struct alignas(16) Params {
  std::uint32_t mode=0,width=0,height=0,seed=0;
  F4 timeHueScaleIntensity,densityTurbulence;
  std::array<F4,12> blobs;
  std::array<F4,12> gates;
  std::array<F4,12> gateParams;
  std::array<F4,12> gateColours;
};
static_assert(std::is_standard_layout_v<Params> && sizeof(F4)==16 && alignof(Params)==16);
static_assert(offsetof(Params,timeHueScaleIntensity)==16 && offsetof(Params,densityTurbulence)==32);
static_assert(offsetof(Params,blobs)==48 && offsetof(Params,gates)==240 && offsetof(Params,gateParams)==432 && offsetof(Params,gateColours)==624 && sizeof(Params)==816);
inline bool make(Mode mode,Settings s,double time,int w,int h,Params& out,bool integratedPhase=false){
 if(w<1||h<1||w>1920||h>1080||std::size_t(w)*std::size_t(h)>2073600u||int(mode)<0||int(mode)>4||mode==Mode::FilamentTrails)return false;
 const Moment m(mode,s,time,integratedPhase);Params p{};
 p.mode=std::uint32_t(mode);p.width=std::uint32_t(w);p.height=std::uint32_t(h);p.seed=m.p.seed;
 p.timeHueScaleIntensity={float(m.t),m.hue,m.p.scale,m.p.intensity};p.densityTurbulence={m.p.density,m.p.turbulence,0,0};
 for(std::size_t i=0;i<m.blob.size();++i){const auto& b=m.blob[i];p.blobs[i]={b.x,b.y,b.r,b.phase};}
 for(std::size_t i=0;i<m.gate.size();++i){const auto& g=m.gate[i];p.gates[i]={g.co,g.si,g.sx,g.sy};p.gateParams[i]={g.r,g.z,g.presence,0};p.gateColours[i]={g.colour.r,g.colour.g,g.colour.b,0};}
 out=p;return true;
}
inline bool valid(const Params& p){
 if(!p.width||!p.height||p.width>1920||p.height>1080||std::size_t(p.width)*p.height>2073600u||p.mode>4||p.mode==3||!p.seed)return false;
 const auto finite4=[](const F4& x){return std::isfinite(x.x)&&std::isfinite(x.y)&&std::isfinite(x.z)&&std::isfinite(x.w);};
 if(!finite4(p.timeHueScaleIntensity)||!finite4(p.densityTurbulence)||std::abs(p.timeHueScaleIntensity.x)>1.5e8f)return false;
 const auto norm=[](float f){return f>=0&&f<=1;};
 if(!norm(p.timeHueScaleIntensity.y)||!norm(p.timeHueScaleIntensity.z)||!norm(p.timeHueScaleIntensity.w)||!norm(p.densityTurbulence.x)||!norm(p.densityTurbulence.y))return false;
 for(std::size_t i=0;i<p.blobs.size();++i)if(!finite4(p.blobs[i])||p.blobs[i].z<=0||!finite4(p.gates[i])||!finite4(p.gateParams[i])||!finite4(p.gateColours[i]))return false;
 return true;
}
// Filaments use bounded instanced segments, not a compute pixel loop over all
// paths. Rendering requires a separate native graphics dispatch and blending.
struct alignas(16) Segment {F4 endpoints;F4 colourAlpha;};
struct SegmentPlan {std::array<Segment,144u*32u> segments{};std::size_t size=0;};
inline bool makeFilaments(Settings s,double time,SegmentPlan& out,bool integratedPhase=false){
 const Moment m(Mode::FilamentTrails,s,time,integratedPhase);out.size=0;
 const int count=64+int(m.p.density*80),steps=32;
 auto point=[&](int i,double at){
  const float a=hash(m.p.seed+std::uint32_t(i)*17u)*2*pi,b=hash(m.p.seed+std::uint32_t(i)*17u+1u)*2*pi;
  const float r=(.19f+.72f*hash(m.p.seed+std::uint32_t(i)*17u+2u))*(.75f+.5f*m.p.scale);
  const float z=float(at*(.42f+.13f*std::sin(a)));
  return std::array<float,2>{.5f+(.49f*r)*std::sin(z+a)+.09f*std::sin(2.3f*z+b),.5f+(.49f*r)*std::cos(z*1.08f+b)+.08f*std::cos(2.1f*z+a)};
 };
 for(int i=0;i<count;++i){const RGB c=spectral(float(i)/float(count)+.05f*m.t,m.hue);
  for(int j=steps-1;j>=0;--j){
   const float lag=float(j)*(.040f+.025f*m.p.turbulence);const auto a=point(i,m.t-lag),b=point(i,m.t-lag-.04f);
   const float alpha=(.23f+.65f*m.p.intensity)*std::pow(1.f-float(j)/steps,1.32f);
   if(out.size>=out.segments.size())return false;
   out.segments[out.size++]={{a[0],a[1],b[0],b[1]},{c.r,c.g,c.b,alpha}};
  }
 }
 return true;
}
} // namespace deckboy::liquid::gpu
