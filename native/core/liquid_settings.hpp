// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Persistent controls and clock for the independent liquid source family.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>
namespace deckboy::liquid {
enum class Mode : int { Ferrofluid=0, InkFlow=1, LiquidLight=2, FilamentTrails=3, EndlessGates=4 };
inline constexpr std::array<std::string_view,5> ids={"ferrofluid","ink-flow","liquid-light","filament-trails","endless-gates"};
inline constexpr std::array<std::string_view,5> names={"Ferrofluid","Ink Flow","Liquid Light","Filament Trails","Endless Gates"};
inline int modeFor(std::string_view id){for(int i=0;i<5;++i)if(ids[std::size_t(i)]==id)return i;return -1;}
inline bool known(std::string_view id){return modeFor(id)>=0;}
inline bool enabled(std::string_view id){
#if defined(DECKBOY_EXPERIMENTAL_LIQUID_GENERATORS)
  return known(id);
#elif defined(DECKBOY_EXPERIMENTAL_LIQUID_LIGHT)
  return id=="liquid-light";
#else
  (void)id;return false;
#endif
}
struct Settings { float speed=0.55f, scale=0.50f, density=0.55f, turbulence=0.50f, colour=0.50f, intensity=0.70f; std::uint32_t seed=0u; };
inline float clamp01(float a){return std::clamp(std::isfinite(a)?a:0.f,0.f,1.f);}
inline Settings normalized(Settings s){
  s.speed=clamp01(s.speed);s.scale=clamp01(s.scale);s.density=clamp01(s.density);
  s.turbulence=clamp01(s.turbulence);s.colour=clamp01(s.colour);s.intensity=clamp01(s.intensity);return s;
}
inline std::uint32_t seedFrom(std::string_view id) {
  std::uint32_t h=2166136261u;for(unsigned char c:id){h^=c;h*=16777619u;}return h?h:1u;
}
inline Settings forCue(Settings s,std::string_view id){s=normalized(s);if(s.seed==0)s.seed=id.empty()?271828u:seedFrom(id);return s;}
inline std::string serialize(Settings s){
  s=normalized(s);std::ostringstream o;o.imbue(std::locale::classic());o<<std::setprecision(std::numeric_limits<float>::max_digits10);
  o<<"1\t"<<s.speed<<'\t'<<s.scale<<'\t'<<s.density<<'\t'<<s.turbulence<<'\t'<<s.colour<<'\t'<<s.intensity<<'\t'<<s.seed;
  return o.str();
}
inline bool parseSettingFields(const std::vector<std::string>& f,std::size_t offset,Settings& out){
  if(offset>f.size()||f.size()-offset<8||f[offset]!="1")return false;
  Settings s;std::array<float*,6> a{{&s.speed,&s.scale,&s.density,&s.turbulence,&s.colour,&s.intensity}};
  for(std::size_t i=0;i<a.size();++i){
    std::istringstream v(f[offset+1+i]);v.imbue(std::locale::classic());double x=0;v>>std::noskipws>>x;
    if(!v||!v.eof()||!std::isfinite(x)||x<0||x>1)return false;
    *a[i]=static_cast<float>(x);
  }
  const auto& p=f[offset+7];if(p.empty())return false;
  std::uint64_t seed=0;for(char c:p){if(c<'0'||c>'9')return false; seed=seed*10u+std::uint64_t(c-'0');if(seed>std::numeric_limits<std::uint32_t>::max())return false;}
  s.seed=static_cast<std::uint32_t>(seed);out=s;return true;
}
inline double clockSeconds(double seconds,float speed){
  return std::isfinite(seconds)?std::clamp(seconds,-1.0e8,1.0e8)*(1.5*clamp01(speed)):0.0;
}
// One clock owned by each active MediaEngine (no global map, no allocations).
// Static source dumps stay pure-time; the live phase integrates speed changes.
struct PhaseClock {
  double phase=0,last=0;bool valid=false;
  void reset() noexcept {phase=0;last=0;valid=false;}
  double tick(double wall,float speed) noexcept {
    if(!std::isfinite(wall))return phase;
    if(!valid||wall<last){last=wall;valid=true;return phase;}
    const double dt=std::min(wall-last,.25);last=wall;
    phase=std::min(1.0e8,phase+dt*1.5*clamp01(speed));return phase;
  }
};
} // namespace deckboy::liquid
