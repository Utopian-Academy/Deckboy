// SPDX-License-Identifier: GPL-3.0-or-later
// Independent TapePhysical GPU contract. No upstream noncommercial code.
#pragma once
#include "../core/tape_physical.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cmath>
namespace deckboy::tape_physical::gpu {
inline constexpr int TileRows=20, MaxPasses=26;
inline constexpr std::size_t ScratchBudget=32u*1024u*1024u;
enum class Stage:int {Down,Model,Mix};
enum class Resource:int {Current,Alternate,Small1,Small2};
struct alignas(16) Params{
 std::uint32_t kind=0,width=0,height=0,frame=0;
 std::uint32_t srcW=0,srcH=0,auxW=0,auxH=0;
 std::int32_t i0=0,i1=0,i2=0,i3=0;
 float amt=0,pA=0,pB=0,pC=0,pD=0,f0=0,f1=0,f2=0;
 float f3=0,f4=0,f5=0,f6=0,f7=0,f8=0,f9=0,f10=0,f11=0,f12=0,f13=0,f14=0;
 std::uint8_t lut[768]{};
 float tab[256]{};
};
static_assert(sizeof(Params)==1920);
static_assert(offsetof(Params,tab)==896);
struct Request {Settings settings{};double time=0,amount=0;bool active=false;};
struct Pass {Stage stage=Stage::Down;Resource source=Resource::Current,aux=Resource::Current,destination=Resource::Alternate;Params params{};int gx=0,gy=0;};
struct Plan {
 bool admitted=false;
 unsigned count=0;
 Size work{};
 std::size_t bytes=0;
 std::array<Pass,MaxPasses> passes{};
};
inline int samplerCount(Stage s) noexcept{return s==Stage::Mix?2:1;}
inline Plan makePlan(int w,int h,const Request& r,bool ready) noexcept {
 Plan plan;
 if(!ready||!r.active||w<=0||h<=0||w>8192||h>8192||
    !std::isfinite(r.time)||r.time<0||!std::isfinite(r.amount)||r.amount<=0||r.amount>1)return plan;
 auto work=workSize(w,h);if(!work.w||!work.h)return plan;
 plan.work=work;plan.bytes=std::size_t(work.w)*work.h*8;
 const auto fp=tape_physical::plan(r.settings,r.time);
 auto add=[&](Stage stage,Resource src,Resource aux,Resource dst,int ow,int oh,int iw,int ih,int groupsY)->Pass&{
  auto& p=plan.passes[plan.count++];p.stage=stage;p.source=src;p.aux=aux;p.destination=dst;
  p.params.width=static_cast<unsigned>(ow);p.params.height=static_cast<unsigned>(oh);
  p.params.srcW=static_cast<unsigned>(iw);p.params.srcH=static_cast<unsigned>(ih);
  p.gx=(ow+7)/8;p.gy=groupsY;return p;
 };
 add(Stage::Down,Resource::Current,Resource::Current,Resource::Small1,work.w,work.h,w,h,(work.h+7)/8);
 for(int start=0;start<work.h;start+=TileRows){
  const int n=std::min(TileRows,work.h-start);
  auto& pass=add(Stage::Model,Resource::Small1,Resource::Small1,Resource::Small2,work.w,work.h,work.w,work.h,(n+7)/8);
  auto& q=pass.params;q.i0=start;q.i1=n;q.i2=std::max(1,int(std::lround(2.f*work.h/fp.lines)));
  q.f0=fp.lumaGain;q.f1=fp.lumaStep;q.f2=fp.chromaStep;q.f3=fp.chromaGain;q.f4=fp.delay;
  for(int k=0;k<n;++k){
   const auto row=rowPlan(fp,(start+k+.5f)/work.h);
   q.frame=row.field;
   float* t=q.tab+12*k;
   t[0]=row.shift;t[1]=row.phaseCos;t[2]=row.phaseSin;t[3]=row.tracking;
   t[4]=row.noise;t[5]=row.dropoutStart;t[6]=row.dropoutEnd;t[7]=row.dropoutStrength;t[8]=float(row.line);
  }
 }
 auto& mix=add(Stage::Mix,Resource::Current,Resource::Small2,Resource::Alternate,w,h,w,h,(h+7)/8);
 mix.params.auxW=static_cast<unsigned>(work.w);mix.params.auxH=static_cast<unsigned>(work.h);
 mix.params.i0=std::clamp(int(std::lround(r.amount*256)),0,256);
 mix.params.i1=w>work.w*2?1:0; // same integer separable rounding as CPU.
 plan.admitted=plan.count<=MaxPasses;return plan;
}
inline bool canReserve(std::size_t current,std::size_t prior,std::size_t wanted) noexcept {
 const auto other=current-std::min(current,prior);return wanted<=ScratchBudget&&other<=ScratchBudget-wanted;
}
}
