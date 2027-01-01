// SPDX-License-Identifier: GPL-3.0-or-later
// Independent pickup-tube GPU plan. No upstream noncommercial source reused.
#pragma once
#include "../core/pickup_tube.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
namespace deckboy::pickup_gpu {
constexpr std::size_t deviceBudget=16u*1024u*1024u;
constexpr std::size_t maxSlotBytes=3u*8u*160u*160u;
constexpr unsigned maxWidth=7680,maxHeight=4320;
// RGBA16F charge[2] and signed correction, full-size RGBA8 alternate belongs to
// the existing per-renderer effect slot; no new full-size history or readback.
enum class Resource { Source, Charge0, Charge1, Correction, Alternate };
enum class Stage { Update, Correction, Composite };
struct Extent {unsigned w=0,h=0;bool operator==(const Extent&)const=default;};
struct Request {Extent source{};std::uint64_t owner=0,generation=0,frame=0;double seconds=-1.,sourceSeconds=-1.;bool hold=false;effects::pickup::Params params{};};
struct Uniforms {std::uint32_t width=0,height=0,gridW=0,gridH=0,seed=0,padding0=0,padding1=0,padding2=0;float amount=0,lag=0,exposure=0,bloom=0,temperature=0,dt=0,padding3=0,padding4=0;};
static_assert(sizeof(Uniforms)==64);
struct Pass {Stage stage=Stage::Update;Resource input=Resource::Source,aux=Resource::Charge0,dst=Resource::Charge1;Extent extent{};};
struct Capabilities {bool rgba16fSampleWrite=false,rgba8Write=false,pipelinesReady=false;};
struct Plan {bool valid=false,advance=false,reseed=false,recreate=false,releasePrevious=false;unsigned count=0,nextCharge=0;std::uint64_t ticket=0;std::size_t bytes=0;Uniforms uniforms{};std::array<Pass,3> passes{};Request request{};};
inline bool validExtent(Extent e){return e.w>0&&e.h>0&&e.w<=maxWidth&&e.h<=maxHeight;}
inline float unit(float x){return effects::pickup::unit(x);}
inline bool finiteParams(const effects::pickup::Params& p){return std::isfinite(p.amount)&&std::isfinite(p.lag)&&std::isfinite(p.exposure)&&std::isfinite(p.bloom)&&std::isfinite(p.temperature);}
inline bool timeKnown(double t){return std::isfinite(t)&&t>=0.;}
inline bool sameControls(const effects::pickup::Params& a,const effects::pickup::Params& b){return a.amount==b.amount&&a.lag==b.lag&&a.exposure==b.exposure&&a.bloom==b.bloom&&a.temperature==b.temperature;}
// Device/render thread owns this ledger; caller provides its slot reservation.
// No allocation or eviction on the show path when the hard budget is refused.
class BudgetLedger {
 std::size_t used_=0,retired_=0;
public:
 std::size_t used() const noexcept {return used_;}
 std::size_t retired() const noexcept {return retired_;}
 std::size_t availableIncluding(std::size_t own) const noexcept{return own<=used_-retired_?deviceBudget-used_+own:0u;}
 bool replace(std::size_t own,std::size_t next) noexcept {if(own>used_-retired_||next>maxSlotBytes||next>availableIncluding(own))return false;used_=used_-own+next;return true;}
 // Deferred physical textures continue to count until their actual fence.
 bool retire(std::size_t own,std::size_t deferred)noexcept{if(own>used_-retired_||deferred>own)return false;used_=used_-own+deferred;retired_+=deferred;return true;}
 bool collect(std::size_t finished)noexcept{if(finished>retired_)return false;retired_-=finished;used_-=finished;return true;}
};
inline Resource charge(unsigned i){return i==0?Resource::Charge0:Resource::Charge1;}
class History {
 Request old_{};bool valid_=false;unsigned charge_=0;std::uint64_t ticket_=0,pending_=0;std::size_t reserved_=0;
 public:
 bool valid()const noexcept{return valid_;} unsigned current()const noexcept{return charge_;} std::size_t reserved()const noexcept{return reserved_;}
 void reset()noexcept{valid_=false;reserved_=0;pending_=0;}
 Plan plan(const Request& r,Capabilities c,std::size_t remaining){
  Plan x;x.request=r;
  if(!c.pipelinesReady||!c.rgba16fSampleWrite||!c.rgba8Write||!validExtent(r.source)||!r.owner||!r.generation||!finiteParams(r.params)||r.params.amount<=.0005f){if(!r.hold){x.releasePrevious=reserved_!=0;reset();}return x;}
  const auto [gw,gh]=effects::pickup::grid(static_cast<int>(r.source.w),static_cast<int>(r.source.h));const Extent g{static_cast<unsigned>(gw),static_cast<unsigned>(gh)};
  const std::size_t bytes=static_cast<std::size_t>(gw)*static_cast<std::size_t>(gh)*24u;if(bytes>maxSlotBytes||bytes>remaining){if(!r.hold){x.releasePrevious=reserved_!=0;reset();}return x;}
  const bool clockKnown=timeKnown(r.seconds)&&timeKnown(old_.seconds),srcKnown=timeKnown(r.sourceSeconds)&&timeKnown(old_.sourceSeconds);
  const double delta=clockKnown?r.seconds-old_.seconds:static_cast<double>(r.frame>=old_.frame?r.frame-old_.frame:0)/30.;
  const double srcDelta=srcKnown?r.sourceSeconds-old_.sourceSeconds:0.;
  const bool jump=srcKnown&&(srcDelta<-.001||srcDelta>std::max(.25,2.*std::max(0.,delta)));
  const bool bad=!valid_||old_.owner!=r.owner||old_.generation!=r.generation||old_.source!=r.source||r.frame<old_.frame||delta<0.||delta>.35||jump||bytes!=reserved_;
  const bool sameMoment=r.frame==old_.frame&&std::abs(delta)<=1e-6&&std::abs(srcDelta)<=1e-6;
  // A secondary output may read only the exact completed picture. If a
  // ticket for another moment is racing or a new cue has not seeded yet,
  // fail dry rather than applying a stale correction to the new input.
  if(r.hold&&(bad||!sameMoment||pending_!=0))return x;
  const bool advance=!r.hold&&(bad||!sameMoment);
  x.valid=true;x.reseed=bad;x.advance=advance;x.bytes=bytes;x.recreate=reserved_!=bytes||old_.generation!=r.generation||old_.source!=r.source;x.ticket=++ticket_;pending_=x.ticket;x.nextCharge=advance?(bad?0u:1u-charge_):charge_;
  x.uniforms={r.source.w,r.source.h,g.w,g.h,bad?1u:0u,0,0,0,unit(r.params.amount),unit(r.params.lag),unit(r.params.exposure),unit(r.params.bloom),unit(r.params.temperature),static_cast<float>(std::clamp(delta,0.,.12)),0,0};
  if(advance)x.passes[x.count++]={Stage::Update,Resource::Source,charge(1u-x.nextCharge),charge(x.nextCharge),g};
  // remaining is the device budget including this slot's prior reservation.
  // Same moment/controls and held secondary output can reuse the completed
  // correction grid; a changed setting recomputes only the small correction.
  if(advance||!sameControls(r.params,old_.params))x.passes[x.count++]={Stage::Correction,Resource::Source,charge(x.nextCharge),Resource::Correction,g};
  x.passes[x.count++]={Stage::Composite,Resource::Source,Resource::Correction,Resource::Alternate,r.source};
  return x;
 }
 // Renderer must call only after all passes were successfully submitted and
 // resource accounting reserved; a stale or failed commit invalidates state.
 bool commit(const Plan& p,bool success)noexcept{if(!p.valid||p.ticket!=pending_||!success){reset();return false;}pending_=0;if(p.advance){old_=p.request;charge_=p.nextCharge;reserved_=p.bytes;valid_=true;}else if(valid_)old_.params=p.request.params;return valid_;}
};
} // namespace deckboy::pickup_gpu
