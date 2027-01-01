// SPDX-License-Identifier: GPL-3.0-or-later
// Independent Deckboy beat-synchronous preset parameter morph. No external code.
#pragma once
#include "cue_effects.hpp"
#include "liquid_preset_look.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <vector>

namespace deckboy::look_morph {
using effects::CueEffect;
using effects::CueEffectKind;
using effects::ParamLfo;
constexpr std::size_t maxEffects = 16;
constexpr std::size_t maxDecks = 16;
enum class Phase { Idle, Waiting, Running, Finished, Cancelled };
struct Clock {
  double armed=0, origin=0, bpm=0, start=0, duration=0, last=0;
  Phase phase=Phase::Idle;
  bool arm(double now, double beat, double tempo, int length) {
    if (!(std::isfinite(now) && std::isfinite(beat) && std::isfinite(tempo)) ||
        tempo<20 || tempo>300 || (length!=4 && length!=8 && length!=16)) return false;
    armed=last=now; origin=beat; bpm=tempo;
    // Next beat, unless the action is within a tiny phase epsilon of one.
    start=now+(std::ceil(beat-1e-7)-beat)*60/bpm;
    duration=length*60/bpm; phase=Phase::Waiting; return true;
  }
  double step(double now, double beat, double tempo) {
    if (phase!=Phase::Waiting && phase!=Phase::Running) return -1;
    if (!std::isfinite(now) || !std::isfinite(beat) || !std::isfinite(tempo) ||
        now<last || std::abs(tempo-bpm)>0.02 ||
        std::abs(beat-(origin+(now-armed)*bpm/60))>0.25) {
      phase=Phase::Cancelled; return -1;
    }
    last=now;
    if(now<start) return 0;
    double t=std::clamp((now-start)/duration,0.0,1.0);
    phase=t>=1?Phase::Finished:Phase::Running;
    return t;
  }
};
struct Look {
  int fit=0;
  // sx, sy, ox, oy, rotation, crops L/R/T/B; brightness contrast sat hue, key tol/soft
  std::array<float,9> geometry{1,1,0,0,0,0,0,0,0};
  std::array<float,6> grade{1,1,1,0,60,20};
  bool key=false;
  std::array<std::uint8_t,4> color{0,255,0,255};
  std::array<ParamLfo,9> geometryLfo{};
  std::vector<CueEffect> fx;
  std::optional<deckboy::liquid::preset::Look> liquid;
  bool operator==(const Look&) const = default;
};
// Preset/scratch stacks never own a musical session binding. The same
// ordered kinds retain existing identity; a true topology replacement is dry.
inline void replaceEffects(std::vector<CueEffect>& destination,const std::vector<CueEffect>& source) {
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
  std::array<std::uint64_t,maxEffects> tokens{};
  bool same=destination.size()==source.size()&&destination.size()<=tokens.size();
  if(same)for(std::size_t i=0;i<destination.size();++i){
    if(destination[i].kind!=source[i].kind){same=false;break;}
    tokens[i]=destination[i].musicalRouteToken;
  }
  destination=source;
  effects::clearMusicalEffectTokens(destination);
  if(same)for(std::size_t i=0;i<destination.size();++i)destination[i].musicalRouteToken=tokens[i];
#else
  destination=source;
#endif
}
inline bool finite(const Look& a) {
  if(a.fit<0 || a.fit>3 || a.fx.size()>maxEffects) return false;
  if(a.liquid&&!deckboy::liquid::preset::valid(*a.liquid))return false;
  for(float x:a.geometry) if(!std::isfinite(x)) return false;
  for(float x:a.grade) if(!std::isfinite(x)) return false;
  // Match existing normalized geometry/grade domains; reject malformed preset, not clamp silently.
  if(a.geometry[0]<=0 || a.geometry[1]<=0 ||
     std::abs(a.geometry[2])>1e6f || std::abs(a.geometry[3])>1e6f ||
     std::abs(a.geometry[4])>36000.f) return false;
  for(std::size_t k=5;k<9;++k) if(a.geometry[k]<0 || a.geometry[k]>1) return false;
  if(a.geometry[5]+a.geometry[6]>=1 || a.geometry[7]+a.geometry[8]>=1) return false;
  for(std::size_t k=0;k<3;++k) if(a.grade[k]<0 || a.grade[k]>2) return false;
  if(std::abs(a.grade[3])>180 || a.grade[4]<0 || a.grade[4]>442 || a.grade[5]<0 || a.grade[5]>442) return false;
  for(const auto& f:a.fx) {
    if(!std::isfinite(f.amount) || f.amount<0 || f.amount>1 ||
       f.kind<=CueEffectKind::None || f.kind>=CueEffectKind::Count) return false;
    for(int k=0;k<6;++k) {float x=effects::cueEffectParam(f,k); if(!std::isfinite(x)||x<0||x>1) return false;}
  }
  return true;
}
inline bool statelessTopology(CueEffectKind k) {
  switch(k) {
    case CueEffectKind::Invert: case CueEffectKind::Posterise: case CueEffectKind::Solarise:
    case CueEffectKind::Threshold: case CueEffectKind::Vignette: case CueEffectKind::Grain:
    case CueEffectKind::Scanlines: case CueEffectKind::ChannelOffset: case CueEffectKind::Levels:
    case CueEffectKind::Curves: case CueEffectKind::Colour: case CueEffectKind::ColourReplace:
    case CueEffectKind::Blur: case CueEffectKind::Sharpen: case CueEffectKind::Glow:
    case CueEffectKind::Mirror: case CueEffectKind::Mosaic: case CueEffectKind::Edges:
    case CueEffectKind::LumaKey: return true;
    default: return false;
  }
}
inline bool compatible(const Look& a,const Look& b) {
  if(!finite(a)||!finite(b)||a.geometryLfo!=b.geometryLfo) return false;
  if(bool(a.liquid)!=bool(b.liquid)||(a.liquid&&!deckboy::liquid::preset::compatible(*a.liquid,*b.liquid)))return false;
  // Unchanged effects (including an existing operator oscillator) stay exact.
  if(a.fx==b.fx) return true;
  // A morph must never create an unexpected flashing effect, change decoder
  // datamosh modes, or rewrite an active oscillator during a dry handover.
  const auto forbidden=[](const auto& stack) {
    for(const auto& f:stack) {
      if(f.kind==CueEffectKind::Strobe || f.kind==CueEffectKind::Datamosh) return true;
      for(const auto& lfo:f.lfo) if(lfo.on) return true;
    }
    return false;
  };
  if(forbidden(a.fx)||forbidden(b.fx)) return false;
  bool same=a.fx.size()==b.fx.size();
  if(same) for(std::size_t k=0;k<a.fx.size();++k) if(a.fx[k].kind!=b.fx[k].kind) same=false;
  // No stale per-slot feedback history can leak into a different algorithm.
  // Until the real renderer's history migration is qualified, permit topology
  // changes only between independent stateless operations.
  if(!same) {
    for(const auto& f:a.fx) if(!statelessTopology(f.kind)) return false;
    for(const auto& f:b.fx) if(!statelessTopology(f.kind)) return false;
  }
  return true;
}
inline float angle(float a,float b,double t) {
  double x=a+std::remainder(static_cast<double>(b)-a,360.0)*t;
  return static_cast<float>(std::remainder(x,360.0));
}
inline bool sameDiscrete(const CueEffect& a,const CueEffect& b) {
  CueEffect x=a,y=b;
  x.amount=y.amount=0;
  for(int k=0;k<6;++k) effects::cueEffectParam(x,k)=effects::cueEffectParam(y,k)=0;
  // Chladni style is a discrete enum encoded in E; its other sliders change meaning.
  if(a.kind==CueEffectKind::Chladni && b.kind==a.kind && effects::chladniStyle(a)!=effects::chladniStyle(b)) return false;
  return x==y;
}
inline Look interpolate(const Look& a,const Look& b,double t) {
  if(t<=0) return a;
  if(t>=1) return b;
  Look r=t<0.5?a:b;
  if(a.liquid&&b.liquid)r.liquid=deckboy::liquid::preset::interpolate(*a.liquid,*b.liquid,t);
  for(std::size_t i=0;i<r.geometry.size();++i) r.geometry[i]=i==4?angle(a.geometry[i],b.geometry[i],t):std::lerp(a.geometry[i],b.geometry[i],static_cast<float>(t));
  for(std::size_t i=0;i<r.grade.size();++i) r.grade[i]=i==3?angle(a.grade[i],b.grade[i],t):std::lerp(a.grade[i],b.grade[i],static_cast<float>(t));
  for(std::size_t i=0;i<r.color.size();++i) r.color[i]=static_cast<std::uint8_t>(std::lround(std::lerp(float(a.color[i]),float(b.color[i]),float(t))));
  if(a.fx==b.fx) return r;
  // Never run two chains simultaneously, reorder slots while they are active,
  // or interpolate a discrete enum. Changed topology dips to dry then rises.
  bool matching=a.fx.size()==b.fx.size();
  if(matching) for(std::size_t k=0;k<a.fx.size();++k) if(a.fx[k].kind!=b.fx[k].kind) matching=false;
  if(!matching) {
    for(auto& f:r.fx) f.amount*=static_cast<float>(std::abs(2*t-1));
    return r;
  }
  for(std::size_t i=0;i<r.fx.size();++i) {
    auto& f=r.fx[i]; const auto& x=a.fx[i];const auto& y=b.fx[i];
    if(!sameDiscrete(x,y)) {f.amount*=static_cast<float>(std::abs(2*t-1));continue;}
    f.amount=std::lerp(x.amount,y.amount,float(t));
    for(int k=0;k<6;++k) effects::cueEffectParam(f,k)=std::lerp(effects::cueEffectParam(x,k),effects::cueEffectParam(y,k),float(t));
  }
  return r;
}
}
