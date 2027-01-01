// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "engine/isf.hpp"
#include "engine/isf_project_assets.hpp"
#include "core/fs.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = dbfs;
namespace isf = deckboy::isf;
namespace assets = isf::project_assets;

static std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}
static bool write(const fs::path& p, const std::string& content) {
  std::ofstream f(p, std::ios::binary);
  f.write(content.data(), static_cast<std::streamsize>(content.size()));
  return bool(f);
}

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: isf_project_assets_check <new scratch dir> <imported_texture.fs>\n";
    return 2;
  }
  const auto root = fs::u8path(argv[1]);
  const auto fixture = fs::u8path(argv[2]);
  std::error_code ec;
  if (!fs::create_directory(root, ec) || ec) {
    std::cerr << "test scratch directory must not already exist\n";
    return 2;
  }
  unsigned checks = 0, fails = 0;
  auto expect = [&](bool good, const std::string& label) {
    ++checks; fails += !good;
    std::cout << (good ? "ok    " : "FAIL  ") << label << '\n';
  };
  auto createDirs = [&](const fs::path& p) {
    fs::create_directories(p, ec);
    return !ec;
  };
  auto copy = [&](const fs::path& from, const fs::path& into) {
    return createDirs(into.parent_path()) && fs::copy_file(from, into, fs::copy_options::none, ec) && !ec;
  };
  const std::string normal = "pattern://isf:my shader.fs";
  expect(assets::resolve(normal, "unrelated/show.deckboy").path == "my shader.fs" &&
         !assets::resolve(normal, "unrelated/show.deckboy").projectRelative,
         "legacy cwd-relative shader path is not silently reinterpreted");
  const std::string absolute = "pattern://isf:C:/Some Dir/myShader.fs";
  expect(assets::resolve(absolute, "unused").path == "C:/Some Dir/myShader.fs", "legacy Windows path unchanged");
  expect(!assets::resolve("pattern://plinth", "unused").ok(), "non-ISF cue refused");
  for (const auto& invalid : {"../escape.fs", "/absolute.fs", "C:/absolute.fs", "folder/../escape.fs",
                             "folder//file.fs", "folder\\file.fs", "folder/./file.fs", "folder/file.fs/",
                             "folder/AUX.fs", "folder/bad?.fs", "folder/ends. /file.fs"}) {
    expect(assets::cuePathForProjectAsset(invalid).empty() &&
           !assets::resolve("pattern://isf:project://" + std::string(invalid), "unused").ok(),
           "invalid relative name rejected: " + std::string(invalid));
  }

  const auto original = root / "source";
  expect(createDirs(original / "images"), "create isolated original source");
  std::string source = read(fixture);
  const std::string from = "\"PATH\": \"imported_texture.png\"";
  const auto found = source.find(from);
  if (found == std::string::npos) return 3;
  source.replace(found, from.size(), "\"PATH\": \"./images/imported_texture.png\"");
  const auto originalShader = original / "colour card.fs";
  expect(write(originalShader, source) &&
         copy(fixture.parent_path() / "imported_texture.png", original / "images" / "imported_texture.png") &&
         copy(fixture.parent_path() / "imported_sentinel.png", original / "imported_sentinel.png"),
         "create actual nested two-texture shader");
  const auto manifest = assets::inspect(originalShader.string());
  expect(manifest.ok() && manifest.files.size() == 3, "read-only manifest includes shader and both validated textures");
  if (!manifest.ok()) {
    std::cerr << manifest.problem << '\n';
    return 1;
  }
  expect(manifest.files[0].relative == "colour card.fs" &&
         manifest.files[1].relative == "images/imported_texture.png" &&
         manifest.files[2].relative == "imported_sentinel.png",
         "preserve relative image topology; normalize ./ only");
  const auto before = isf::parseShader(read(originalShader), originalShader.string());
  expect(isf::loadImportedImages(*before), "original decode succeeds");
  const auto bundle = root / "bundle";
  const auto rel = std::string("show_media/shaders/colour card/colour card.fs");
  const auto cue = assets::cuePathForProjectAsset(rel);
  expect(cue == "pattern://isf:project://" + rel, "explicit project-relative shader cue has stable nested URI");
  expect(!assets::resolve(cue, "").ok(), "unsaved project has no implicit CWD fallback");
  const auto shaderDir = bundle / "show_media" / "shaders" / "colour card";
  bool copied = true;
  for (const auto& item : manifest.files)
    copied &= copy(fs::u8path(item.source), shaderDir / fs::u8path(item.relative));
  expect(copied && write(bundle / "show.deckboy", cue + "\n"), "fixture stages all manifest files");
  const auto chosen = assets::resolve(cue, (bundle / "show.deckboy").string());
  expect(chosen.ok() && chosen.projectRelative && read(fs::u8path(chosen.path)) == source,
         "new cue resolves against project's folder, not process CWD");
  // Simulate actually carrying the bundle to another machine: original source
  // cannot accidentally mask a missing bundled import, and old folder is gone.
  fs::remove_all(original, ec);
  expect(!ec && !fs::exists(original, ec), "delete fixture originals");
  const auto relocated = root / "relocated show";
  fs::rename(bundle, relocated, ec);
  expect(!ec && !assets::resolve(cue, (bundle / "show.deckboy").string()).ok(),
         "relocation removes old bundle path");
  const auto re = assets::resolve(cue, (relocated / "show.deckboy").string());
  expect(re.ok() && re.path != chosen.path && read(fs::u8path(re.path)) == source,
         "same cue resolves successfully only in relocated folder");
  const auto after = isf::parseShader(read(fs::u8path(re.path)), re.path);
  expect(isf::loadImportedImages(*after) && after->imported.size() == 2 &&
         before->imported.size() == 2 && before->imported[0].rgba == after->imported[0].rgba &&
         before->imported[1].rgba == after->imported[1].rgba,
         "relocated shader decodes exactly identical RGBA including alpha");
  expect(assets::inspect(re.path).ok(), "relocated manifest independently validates");
  expect(!assets::resolve(assets::cuePathForProjectAsset("missing.fs"), (relocated / "show.deckboy").string()).ok(),
         "missing shader fails without fallback");
  expect(!assets::resolve(assets::cuePathForProjectAsset("show_media"), (relocated / "show.deckboy").string()).ok(),
         "directory cannot be a shader");

  // Symlink support may be unavailable on Windows CI without an elevated token.
  const auto outside = root / "outside.fs";
  expect(write(outside, "/*{}*/ void main() {gl_FragColor=vec4(1.);}"), "write outside containment fixture");
  const auto link = relocated / "escape.fs";
  fs::create_symlink(fs::canonical(outside, ec), link, ec);
  if (!ec) {
    expect(!assets::resolve(assets::cuePathForProjectAsset("escape.fs"), (relocated / "show.deckboy").string()).ok(),
           "project shader symlink outside project rejected");
  } else {
    std::cout << "SKIP  symlink creation unavailable on this filesystem\n";
  }
  const auto escapeDir = root / "outside assets";
  if (createDirs(escapeDir)) {
    fs::create_directory_symlink(fs::canonical(escapeDir, ec), relocated / "linked directory", ec);
    if (!ec) {
      fs::create_symlink(fs::canonical(fs::u8path(re.path), ec), escapeDir / "returned.fs", ec);
      if (!ec)
        expect(!assets::resolve(assets::cuePathForProjectAsset("linked directory/returned.fs"), (relocated / "show.deckboy").string()).ok(),
               "shader link returning into project cannot leave its import folder outside");
      else std::cout << "SKIP  nested symlink creation unavailable\n";
    } else std::cout << "SKIP  directory symlink creation unavailable\n";
  }
  const auto badImport = relocated / "broken.fs";
  expect(write(badImport, "/*{\"IMPORTED\":{\"plate\":{\"PATH\":\"absent.png\"}}}*/ void main(){gl_FragColor=vec4(1.);}"),
         "write missing import fixture");
  const auto bad = assets::inspect(badImport.string());
  expect(!bad.ok() && bad.files.empty() && bad.problem.find("plate") != std::string::npos,
         "missing import rejects whole manifest, not partially portable show");
  const auto duplicate = relocated / "duplicate.fs";
  const auto dupImage = relocated / "dup.png";
  expect(copy(fixture.parent_path() / "imported_texture.png", dupImage) &&
         write(duplicate, "/*{\"IMPORTED\":{\"a\":{\"PATH\":\"dup.png\"},\"b\":{\"PATH\":\"./dup.png\"}}}*/ void main(){gl_FragColor=vec4(1.);}"),
         "write duplicate sampler reference fixture");
  const auto dup = assets::inspect(duplicate.string());
  expect(dup.ok() && dup.files.size() == 2, "same file used by multiple samplers copied once");
  const auto invalidHeader = relocated / "invalid.fs";
  expect(write(invalidHeader, "/*{\"IMPORTED\":{\"a\":{\"PATH\":\"../escape.png\"}}}*/ void main(){gl_FragColor=vec4(1.);}"),
         "write escaping imported path fixture");
  expect(!assets::inspect(invalidHeader.string()).ok(), "escaping import refused by existing decoder boundary");
  const auto caseOne = relocated / "lower.png", caseTwo = relocated / "LOWER.png";
  expect(copy(fixture.parent_path() / "imported_texture.png", caseOne), "write first case-sensitive imported file");
  const bool caseDistinct = copy(fixture.parent_path() / "imported_sentinel.png", caseTwo);
  if (caseDistinct) {
    const auto collision = relocated / "collision.fs";
    expect(write(collision, "/*{\"IMPORTED\":{\"a\":{\"PATH\":\"lower.png\"},\"b\":{\"PATH\":\"LOWER.png\"}}}*/ void main(){gl_FragColor=vec4(1.);}"),
           "write case-fold collision fixture");
    const auto collided = assets::inspect(collision.string());
    expect(!collided.ok() && collided.files.empty() && collided.problem.find("collision") != std::string::npos,
           "case-insensitive destination collision refused before copying");
  } else {
    std::cout << "SKIP  filesystem does not allow case-distinct names\n";
  }
  const auto oversized = relocated / "oversized.fs";
  expect(write(oversized, std::string(1024 * 1024 + 1, ' ')) && !assets::inspect(oversized.string()).ok(),
         "manifest refuses oversized shader before reading");
  std::cout << "relocated shader: " << re.path << '\n';
  std::cout << checks - fails << '/' << checks << " checks passed\n";
  return fails ? 1 : 0;
}
