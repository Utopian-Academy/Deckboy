// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace deckboy::isf { struct Shader; }
namespace deckboy::matte_wipe {
struct Asset {
  std::string path;
  std::string problem;
  // Top-first straight RGBA8 for a still, or an immutable compiled ISF field.
  int width=0,height=0;
  std::vector<std::uint8_t> rgba;
  std::shared_ptr<const isf::Shader> shader;
  std::size_t bytes=0;
  bool ok() const { return problem.empty() && (shader || (!rgba.empty() && width>0 && height>0)); }
};
// Bounded local preflight, not called from the render path. File path is
// already resolved by the operator/project. Keep failures as diagnostics.
std::shared_ptr<const Asset> loadAsset(const std::string& path);
} // namespace deckboy::matte_wipe
