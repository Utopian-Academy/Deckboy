// SPDX-License-Identifier: GPL-3.0-or-later
// Versioned optional source section of a Deckboy visual look preset.
// Captures six continuous liquid controls plus effective layout identity.
// Never changes cue kind, seed, LFO, phase or transport.
#pragma once
#include "liquid_settings.hpp"
#include <optional>
namespace deckboy::liquid::preset {
struct Look {
  std::string type;
  Settings values;  // seed is resolved, nonzero: identity only, not recalled
  bool operator==(const Look& b) const noexcept {
    return type==b.type && values.seed==b.values.seed && values.speed==b.values.speed &&
      values.scale==b.values.scale && values.density==b.values.density &&
      values.turbulence==b.values.turbulence && values.colour==b.values.colour &&
      values.intensity==b.values.intensity;
  }
};
inline bool valid(const Look& x) noexcept {
  if(!known(x.type)||!x.values.seed)return false;
  for(float v:{x.values.speed,x.values.scale,x.values.density,x.values.turbulence,x.values.colour,x.values.intensity})
    if(!std::isfinite(v)||v<0||v>1)return false;
  return true;
}
inline std::optional<Look> capture(std::string_view type,const Settings& current,std::string_view cueId) {
  Look x{std::string(type),current};
  if(!x.values.seed) x.values.seed=cueId.empty()?271828u:seedFrom(cueId);
  if(!valid(x))return {};
  return x;
}
// Four native modes quantize density into an object count. Never sweep
// through a topology boundary in a supposedly smooth on-air morph. Ink Flow
// uses density as continuous frequency; values within the same bucket are safe.
inline int densityTopology(std::string_view type,float density) noexcept {
  if(!std::isfinite(density)||density<0||density>1)return -1;
  switch(static_cast<Mode>(modeFor(type))) {
    case Mode::Ferrofluid:return 4+int(density*3);
    case Mode::LiquidLight:return 6+int(density*5);
    case Mode::FilamentTrails:return 64+int(density*80);
    case Mode::EndlessGates:return 6+int(density*6);
    case Mode::InkFlow:return 0;
    default:return -1;
  }
}
inline bool compatible(const Look& a,const Look& b) noexcept {
  return valid(a)&&valid(b)&&a.type==b.type&&a.values.seed==b.values.seed&&
    densityTopology(a.type,a.values.density)==densityTopology(b.type,b.values.density);
}
inline Look interpolate(const Look& a,const Look& b,double t) {
  if(t<=0||!compatible(a,b)||!std::isfinite(t))return a;
  if(t>=1)return b;
  Look x=a;
  x.values.speed=std::lerp(a.values.speed,b.values.speed,float(t));
  x.values.scale=std::lerp(a.values.scale,b.values.scale,float(t));
  x.values.density=std::lerp(a.values.density,b.values.density,float(t));
  x.values.turbulence=std::lerp(a.values.turbulence,b.values.turbulence,float(t));
  x.values.colour=std::lerp(a.values.colour,b.values.colour,float(t));
  x.values.intensity=std::lerp(a.values.intensity,b.values.intensity,float(t));
  return x;
}
inline bool apply(Settings& current,std::string_view type,std::string_view cueId,const Look& target) {
  const auto from=capture(type,current,cueId);
  if(!from||!compatible(*from,target))return false;
  const auto originalSeed=current.seed;
  current=target.values;current.seed=originalSeed;return true;
}
// Append-only extension to preset_deck. Older readers ignore these trailing
// columns, old rows stay byte-compatible, unknown versions fail closed.
inline std::string suffix(const std::optional<Look>& x) {
  if(!x||!valid(*x))return {};
  return "\tliquid_source_look\t"+x->type+"\t"+serialize(x->values);
}
inline std::optional<Look> parse(const std::vector<std::string>& fields,std::size_t offset) {
  if(offset>fields.size()||fields.size()-offset<10||fields[offset]!="liquid_source_look")return {};
  Look x; x.type=fields[offset+1];
  if(!parseSettingFields(fields,offset+2,x.values)||!valid(x))return {};
  return x;
}
} // namespace deckboy::liquid::preset
