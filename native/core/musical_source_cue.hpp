// SPDX-License-Identifier: GPL-3.0-or-later
// Owner adapter for the typed source routing core. Runtime state is never saved.
#pragma once
#include "core/numeric_params.hpp"
#include "core/musical_source_routes.hpp"
namespace deckboy::source_music {
inline unsigned cueManualMask(const Cue& cue) noexcept {
  static constexpr std::array<deckboy::params::NumericParam,3> slots={
    deckboy::params::NumericParam::LiquidScale,deckboy::params::NumericParam::LiquidTurbulence,
    deckboy::params::NumericParam::LiquidIntensity};
  unsigned mask=0;
  for(unsigned i=0;i<slots.size();++i){const auto it=cue.paramLfo.find(static_cast<int>(slots[i]));
    if(it!=cue.paramLfo.end()&&it->second.on)mask|=1u<<i;}
  return mask;
}
inline Identity cueIdentity(const Cue& cue) {
  if(cue.kind!=CueKind::Pattern||cue.id.empty())return {};
  return identity(cue.id,stripPatternMotionSuffix(normalizePatternTypeId(cue.path)),cue.liquid,cueManualMask(cue));
}
} // namespace deckboy::source_music
