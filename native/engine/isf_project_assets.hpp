// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once

#include "isf_path.hpp"
#include "core/fs.hpp"
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace deckboy::isf { struct Shader; }
namespace deckboy::isf::project_assets {

// Read-only prototype for future portable bundle integration. The extra
// project:// marker deliberately does not reinterpret legacy relative paths.
// The relative name is literal UTF-8, with '/' separators, never URL-decoded.

struct Resolution {
  std::string path;
  std::string cuePath;
  std::string projectFolder; // canonical context, not serialized
  std::string problem;
  bool projectRelative = false;
  bool ok() const { return problem.empty() && !path.empty(); }
};

// Legacy shader paths are returned unchanged. New explicitly project-relative
// paths must resolve to a regular file contained in the project's directory.
// This is a preflight/path-boundary check, not a mechanism for concurrent
// filesystem mutation or a general shader sandbox.


namespace detail {
inline constexpr const char* kProjectPrefix = "project://";

inline std::string asciiFold(std::string name) {
  for (char& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return name;
}

inline bool relativeName(const std::string& name) {
  if (name.empty() || name.size() > 1024 || name.front() == '/' || name.back() == '/' ||
      name.find('\\') != std::string::npos || name.find(':') != std::string::npos ||
      name.find('\0') != std::string::npos) return false;
  std::istringstream parts(name);
  std::string component;
  while (std::getline(parts, component, '/')) {
    if (component == "." || component == ".." || component.empty() ||
        component.back() == '.' || component.back() == ' ') return false;
    for (unsigned char c : component)
      if (c < 32 || c == 127 || c == '<' || c == '>' || c == '"' ||
          c == '|' || c == '?' || c == '*') return false;
    const auto stem = asciiFold(component.substr(0, component.find('.')));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
        (stem.size() == 4 && (stem.rfind("com", 0) == 0 || stem.rfind("lpt", 0) == 0) &&
         stem[3] >= '1' && stem[3] <= '9')) return false;
  }
  return true;
}

inline bool below(const dbfs::path& root, const dbfs::path& path) {
  auto r = root.begin(), p = path.begin();
  for (; r != root.end() && p != path.end() && *r == *p; ++r, ++p) {}
  return r == root.end() && p != path.end();
}
} // namespace detail

// Compare lexical asset identities, not raw separator spellings. Keep the
// lexical containing directory (ISF imports use it) and never accept an
// unrelated symlink/hardlink merely because its target happens to be the
// same. Alternative relative/case spellings must name the same actual file
// AND parent on this filesystem; case-folding alone proves nothing.
inline bool sameLocalAssetPath(const std::string& a, const std::string& b) {
  if (a.empty() || b.empty()) return false;
  if (a == b) return true;
  namespace fs = dbfs;
  try {
    auto left = fs::u8path(a), right = fs::u8path(b);
    left.make_preferred();
    right.make_preferred();
    if (left == right) return true;
    std::error_code ec;
    const auto absLeft = fs::absolute(left, ec);
    if (ec) return false;
    const auto absRight = fs::absolute(right, ec);
    if (ec) return false;
    const auto normalLeft = absLeft.lexically_normal();
    const auto normalRight = absRight.lexically_normal();
    if (normalLeft != normalRight &&
        detail::asciiFold(normalLeft.generic_string()) != detail::asciiFold(normalRight.generic_string()))
      return false;
    if (!fs::equivalent(left, right, ec) || ec) return false;
    const auto leftParent = left.parent_path();
    const auto rightParent = right.parent_path();
    return fs::equivalent(leftParent.empty() ? fs::path(".") : leftParent,
                          rightParent.empty() ? fs::path(".") : rightParent, ec) && !ec;
  } catch (const std::exception&) { return false; }
}

inline std::string cuePathForProjectAsset(const std::string& relative) {
  return detail::relativeName(relative) ? cuePathFor(std::string(detail::kProjectPrefix) + relative) : std::string();
}

inline Resolution resolve(const std::string& cuePath, const std::string& projectFile) {
  Resolution out;
  out.path = pathFromCuePath(cuePath);
  out.cuePath = cuePath;
  if (out.path.empty()) { out.problem = "cue has no shader path"; return out; }
  if (out.path.rfind(detail::kProjectPrefix, 0) != 0) return out;
  out.projectRelative = true;
  const std::string relative = out.path.substr(std::char_traits<char>::length(detail::kProjectPrefix));
  out.path.clear();
  if (projectFile.empty()) {
    out.problem = "invalid project-relative shader path";
    return out;
  }
  namespace fs = dbfs;
  try {
    std::error_code ec;
    const auto parent = fs::u8path(projectFile).parent_path();
    const auto folder = fs::canonical(parent.empty() ? fs::path(".") : parent, ec);
    if (ec) { out.problem = "cannot resolve project folder"; return out; }
    out.projectFolder = folder.string();
    if (!detail::relativeName(relative)) {
      out.problem = "invalid project-relative shader path";
      return out;
    }
    auto lexical = folder / fs::u8path(relative);
    lexical.make_preferred();
    // The lexical parent's canonical directory is also the scope for imported
    // textures. A link chain that returns the file itself into the project
    // must not leave its asset directory outside it.
    const auto assetFolder = fs::canonical(lexical.parent_path(), ec);
    if (ec || (assetFolder != folder && !detail::below(folder, assetFolder))) {
      out.problem = "project shader's asset folder is outside project folder";
      return out;
    }
    const auto target = fs::canonical(lexical, ec);
    if (ec || !detail::below(folder, target) || !fs::is_regular_file(target, ec) || ec) {
      out.problem = "project shader is missing or outside project folder";
      return out;
    }
    // Preserve the shader's lexical filename: relative imports are scoped to
    // its containing directory even when the shader itself is a local link.
    out.path = lexical.string();
  } catch (const std::exception&) {
    out.problem = "cannot resolve project-relative shader";
  }
  return out;
}

// A matte serializes the raw URI, not a pattern:// token. Bind it to the
// same explicit project boundary, including failure diagnostics.
inline std::shared_ptr<const Resolution> bindMatte(const std::string& path,const std::string& projectFile) {
  if(path.rfind(detail::kProjectPrefix,0)!=0) { return {}; }
  return std::make_shared<const Resolution>(resolve(cuePathFor(path),projectFile));
}

inline bool isProjectRelative(const std::string& cuePath) {
  return pathFromCuePath(cuePath).rfind(detail::kProjectPrefix, 0) == 0;
}

// Runtime binding belongs to the exact serialized URI. A caller must never
// accidentally reuse a path resolved for a different cue URI.
inline std::string boundPath(const std::string& cuePath, const std::shared_ptr<const Resolution>& binding) {
  const auto raw = pathFromCuePath(cuePath);
  if (raw.rfind(detail::kProjectPrefix, 0) != 0) return raw;
  return binding && binding->cuePath == cuePath && binding->ok() ? binding->path : std::string();
}

// Load the same physical shader for inspector, engine and other consumers.
// Invalid or absent project bindings must give a reason, never fall back.
std::shared_ptr<const Shader> loadBoundShader(const std::string& cuePath,
                                             const std::shared_ptr<const Resolution>& binding);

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
