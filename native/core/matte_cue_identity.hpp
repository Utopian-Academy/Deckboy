// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/types.hpp"
#include "engine/isf_project_assets.hpp"
#include "engine/matte_asset.hpp"

namespace deckboy::matte_wipe {
// The settings clipboard survives opening another show. Never attach the
// old immutable pixels to a URI which resolves to a different show folder.
// Copying an unavailable external asset is an explicit refusal, not a
// silent substitution of the built-in field.
inline bool canPasteCueMatte(const Cue& source,const std::string& destinationProject) {
  if (source.matteWipe.path.empty()) { return true; }
  if (!source.matteAsset || !source.matteAsset->ok()) { return false; }
  if (source.matteWipe.path.rfind("project://",0)!=0) {
    return !source.matteProjectBinding && isf::project_assets::sameLocalAssetPath(source.matteAsset->path,source.matteWipe.path);
  }
  const auto& from=source.matteProjectBinding;
  if (!from || !from->ok() || from->cuePath!=isf::cuePathFor(source.matteWipe.path) ||
      !isf::project_assets::sameLocalAssetPath(from->path,source.matteAsset->path)) { return false; }
  const auto into=isf::project_assets::bindMatte(source.matteWipe.path,destinationProject);
  return into && into->ok() && into->projectFolder==from->projectFolder && into->path==from->path;
}
// Used by settings paste AND reset; identity of the target cue is untouched.
inline void copyCueMatte(Cue& target,const Cue& source) {
  target.matteWipe=source.matteWipe;
  target.matteAsset=source.matteAsset;
  target.matteProjectBinding=source.matteProjectBinding;
  if (target.matteWipe.path.empty()) {
    target.matteAsset.reset();
    target.matteProjectBinding.reset();
  }
}
} // namespace deckboy::matte_wipe
