// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
#include "core/fs.hpp"
#include <string>
struct Project;

namespace deckboy::isf::project_assets {
// True for an ISF cue or an external matte, irrespective of whether its
// bytes are currently available. Use before any export I/O.
bool hasExternalShaderAssets(const Project& project);

// A private, newly-created sibling asset directory belonging to ONE bundle
// file. Stage all shaders and selected matte images before publishing the
// cloned project; never overwrite an existing asset tree or the live show.
// If staging or the caller's atomic show save fails, remove only this new
// directory. No network I/O, no work on the live render path.
class BundleStage {
public:
  BundleStage(std::string sourceProject,std::string destinationProject);
  BundleStage(const BundleStage&)=delete;
  BundleStage& operator=(const BundleStage&)=delete;
  ~BundleStage();
  bool stage(Project& clonedProject,std::string& problem);
  void commit() noexcept { committed_=true; }
  unsigned groups() const noexcept { return groups_; }
  std::size_t bytes() const noexcept { return bytes_; }
private:
  void rollback() noexcept;
  std::string sourceProject_, destinationProject_;
  dbfs::path ownedDirectory_;
  bool attempted_=false,committed_=false;
  unsigned groups_=0;
  std::size_t bytes_=0;
};
} // namespace deckboy::isf::project_assets
