// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Session-only source routes. Never writes cue state or advances source phase.
#pragma once
#include "core/liquid_settings.hpp"
#include "engine/musical_runtime.hpp"

namespace deckboy::source_music {
namespace music=deckboy::experimental::musical;
inline constexpr unsigned kindOffset=0x10000u;
inline constexpr std::array<const char*,3> labels={"Scale","Turbulence","Intensity"};
struct Identity {
  std::string_view cueUuid;
  int mode=-1; // only the normalized exact five source kinds
  std::uint32_t seed=0; // effective seed, never a parameter
  unsigned manualMask=0; // owner supplies original cue's active LFO mask
};
inline Identity identity(std::string_view uuid,std::string_view type,
                         const liquid::Settings& settings,unsigned manualMask) noexcept {
  return {uuid,liquid::enabled(type)?liquid::modeFor(type):-1,
    settings.seed?settings.seed:liquid::seedFrom(uuid),manualMask};
}
inline bool isSource(const music::RouteKey& k) noexcept {
  return k.effectToken==0&&k.effectKind>=kindOffset&&k.effectKind<kindOffset+5;
}
inline bool owns(const Identity& source,const music::RouteKey& k) noexcept {
  return isSource(k)&&music::MultiRouteHub::validKey(k)&&source.cueUuid==k.cueUuid&&
    source.mode>=0&&source.mode<5&&k.effectKind==kindOffset+static_cast<unsigned>(source.mode)&&source.seed==k.sourceSeed;
}
inline float* control(liquid::Settings& s,unsigned slot) noexcept {
  switch(slot){case 0:return &s.scale;case 1:return &s.turbulence;case 2:return &s.intensity;default:return nullptr;}
}
inline music::RouteKey key(const Identity& source,unsigned slot) {
  if(source.mode<0||source.mode>=5||slot>=labels.size())return {};
  return {std::string(source.cueUuid),0,kindOffset+static_cast<unsigned>(source.mode),slot,source.seed};
}
inline bool bind(const Identity& source,const music::RouteKey& k,music::RouteConfig c) {
  return owns(source,k)&&music::multiRouteHub().bind(k,c);
}
struct Reading {unsigned slot=0;float base=0,live=0;bool manualPriority=false;music::RouteConfig config{};};
// Call ONLY from the live source's refresh cadence, after ordinary owner
// identity and manual oscillator flags have been established. Offline and
// static takes never request envelopes. Passive inspection never alters base.
inline unsigned resolve(const Identity& source,liquid::Settings& settings,
                        std::array<Reading,3>& readings,bool liveDemand) noexcept {
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
  if(!music::chladniSessionEnabled()||!music::multiRouteMode()||source.mode<0||source.mode>=5)return 0;
  const auto defs=music::multiRouteHub().snapshot();unsigned n=0;
  for(unsigned i=0;i<defs->count;++i){const auto& e=defs->entries[i];const auto& k=e.key;
    if(!owns(source,k))continue;
    auto* p=control(settings,k.slot);if(!p)continue;
    const float base=*p;const bool priority=(source.manualMask&(1u<<k.slot))!=0;
    const float envelope=priority?0.f:(liveDemand?music::multiRouteHub().request(*defs,i):music::multiRouteHub().value(*defs,i));
    const float value=music::routeValue(base,envelope,e.config);
    readings[n++]={k.slot,base,value,priority,e.config};
    if(liveDemand)*p=value;
  }return n;
#else
  (void)source;(void)settings;(void)readings;(void)liveDemand;return 0;
#endif
}
} // namespace deckboy::source_music
