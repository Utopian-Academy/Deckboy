// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once

#include <string>
#include <vector>

namespace deckboy::isf::project_assets {

// Read-only prototype for future portable bundle integration. The extra
// project:// marker deliberately does not reinterpret legacy relative paths.
// The relative name is literal UTF-8, with '/' separators, never URL-decoded.
std::string cuePathForProjectAsset(const std::string& relative);

struct Resolution {
  std::string path;
  std::string problem;
  bool projectRelative = false;
  bool ok() const { return problem.empty() && !path.empty(); }
};

// Legacy shader paths are returned unchanged. New explicitly project-relative
// paths must resolve to a regular file contained in the project's directory.
// This is a preflight/path-boundary check, not a mechanism for concurrent
// filesystem mutation or a general shader sandbox.
Resolution resolve(const std::string& cuePath, const std::string& projectFile);

struct File {
  std::string relative; // preserve names relative to the shader's own folder
  std::string source;   // actual bounded, validated regular source file
};

struct Manifest {
  std::vector<File> files; // shader first, then its unique imported images
  std::string problem;
  bool ok() const { return problem.empty() && !files.empty(); }
};

// Read-only manifest: validate the bounded source and imported PNG/JPEG using
// the production ISF parser/decoder. Copying is NOT performed here. A future
// exporter must validate its staged copy before publishing a project; this
// manifest alone is not a transactional snapshot of a changing filesystem.
Manifest inspect(const std::string& shaderFile);

} // namespace deckboy::isf::project_assets
