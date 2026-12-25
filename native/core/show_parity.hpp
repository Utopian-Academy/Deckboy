// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/show_file.hpp"
#include "core/sha256.hpp"
#include "core/fs.hpp"
#include "core/utils.hpp"
#include <array>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace deckboy::show_parity {
namespace fs = dbfs;
struct Hash {
  std::string digest;
  std::string error;
  fs::path resolvedPath{};
};
inline Hash hashFile(const fs::path& path) {
  std::error_code ec;
  if (!fs::is_regular_file(path, ec) || ec) return {"", "missing or not a regular file"};
  const auto bytesBefore = fs::file_size(path, ec);
  if (ec) return {"", "cannot stat file size"};
  const auto timeBefore = fs::last_write_time(path, ec);
  if (ec) return {"", "cannot stat file time"};
  std::ifstream in(path, std::ios::binary);
  if (!in) return {"", "cannot open file"};
  deckboy::core::Sha256 sha;
  std::array<char, 65536> buf{};
  std::uintmax_t scanned = 0;
  while (in) {
    in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const auto n = in.gcount();
    if (n > 0) {
      sha.update(buf.data(), static_cast<std::size_t>(n));
      scanned += static_cast<std::uintmax_t>(n);
      if (scanned > bytesBefore) return {"", "file grew while hashing"};
    }
  }
  if (!in.eof() || in.bad() || scanned != bytesBefore) return {"", "incomplete or changing file"};
  const auto bytesAfter = fs::file_size(path, ec);
  if (ec || bytesBefore != bytesAfter) return {"", "file size changed while hashing"};
  const auto timeAfter = fs::last_write_time(path, ec);
  if (ec || timeBefore != timeAfter) return {"", "file time changed while hashing"};
  return {deckboy::core::Sha256::hex(sha.digest()), ""};
}
inline bool fileCandidate(const Cue& cue) {
  return cue.kind == CueKind::Video || cue.kind == CueKind::Image ||
         cue.kind == CueKind::Audio ||
         (cue.kind == CueKind::Pip && (cue.pipSourceType == "media" ||
          (cue.pipSourceType.empty() && cue.pipTargetCue.empty())));
}
inline bool uri(std::string_view s) {
  return s.find("://") != std::string_view::npos || s.rfind("file:", 0) == 0 ||
         s.rfind("about:", 0) == 0 || s.rfind("data:", 0) == 0;
}
inline Hash mediaHash(const Cue& cue, const fs::path& show,
                      std::map<fs::path, Hash>& cache) {
  // Same whitespace rule and URI exclusion as the desk's media resolver.
  const auto raw = deckboy::core::utils::trim(cue.path);
  if (raw.empty() || uri(raw)) return {"", "no local primary-media path"};
  try {
    fs::path path(raw);
    if (!path.is_absolute()) path = show.parent_path() / path;
    std::error_code ec;
    const auto canonical = fs::weakly_canonical(path, ec);
    if (!ec && !canonical.empty()) path = canonical;
    const auto found = cache.find(path);
    if (found != cache.end()) return found->second;
    auto hash = hashFile(path);
    hash.resolvedPath = path;
    cache.emplace(path, hash);
    return hash;
  } catch (const std::exception&) {
    return {"", "cannot resolve media path"};
  }
}
struct Report {
  int matchedFiles = 0;
  int mismatches = 0;
  int unknown = 0;
  bool configurationMatches = false;
  std::vector<std::string> issues;
  void difference(std::string issue) { ++mismatches; issues.push_back("MISMATCH " + issue); }
  void unverified(std::string issue) { ++unknown; issues.push_back("UNKNOWN " + issue); }
  // Never imply that a partial/unsupported check established full readiness.
  int exitCode() const { return mismatches ? 1 : (unknown || !configurationMatches || !matchedFiles ? 2 : 0); }
};
inline bool readableShow(const fs::path& path) {
  std::error_code ec;
  if (!fs::is_regular_file(path, ec) || ec) return false;
  const auto size = fs::file_size(path, ec);
  return !ec && size > 0;
}
inline Report compare(const fs::path& primary, const fs::path& backup) {
  Report r;
  if (!readableShow(primary) || !readableShow(backup)) {
    r.unverified("a saved show file is missing or unreadable"); return r;
  }
  const auto primaryBefore = hashFile(primary), backupBefore = hashFile(backup);
  if (!primaryBefore.error.empty() || !backupBefore.error.empty()) {
    r.unverified("could not read stable show file snapshots"); return r;
  }
  std::error_code equivalentError;
  if (fs::equivalent(primary, backup, equivalentError))
    r.unverified("primary and backup show point to the same file, not independent copies");
  else if (equivalentError)
    r.unverified("could not verify that the show files are separate");
  Project a, b;
  try {
    a = deckboy::showfile::load(primary.string());
    b = deckboy::showfile::load(backup.string());
  } catch (const std::exception&) {
    r.unverified("show reader could not decode a saved show"); return r;
  }
  if (!a.loadedCleanly || !b.loadedCleanly) {
    r.unverified("a show did not load cleanly, no parity claim"); return r;
  }
  if (a.decks.size() != b.decks.size()) r.difference("deck count differs");
  std::map<fs::path, Hash> ac, bc;
  std::set<std::string> aIds, bIds;
  auto compareCues = [&](std::vector<Cue>& aa, std::vector<Cue>& bb, const std::string& name) {
    if (aa.size() != bb.size()) r.difference(name + " cue count differs");
    const auto count = std::min(aa.size(), bb.size());
    for (std::size_t i = 0; i < count; ++i) {
      Cue& x = aa[i]; Cue& y = bb[i];
      const std::string where = name + " cue " + std::to_string(i+1);
      if (x.id.empty() || y.id.empty() || !aIds.insert(x.id).second || !bIds.insert(y.id).second) {
        r.unverified(where + " missing or duplicate stable cue ID");
      }
      if (x.id != y.id || x.kind != y.kind || x.name != y.name) {
        r.difference(where + " cue identity/order/kind/name differs");
        continue; // never compare the wrong pair by basename
      }
      if (!fileCandidate(x) || !fileCandidate(y)) {
        r.unverified(where + " generated/control/live source (no independent file digest)");
        continue;
      }
      const auto p = mediaHash(x, primary, ac);
      const auto q = mediaHash(y, backup, bc);
      if (!p.error.empty() || !q.error.empty()) {
        r.unverified(where + " primary=" + (p.error.empty() ? "readable" : p.error) +
                     "; backup=" + (q.error.empty() ? "readable" : q.error));
      } else if (p.digest != q.digest) {
        r.difference(where + " primary-media SHA-256 differs");
      } else {
        ++r.matchedFiles;
        if (x.datamoshEnabled || y.datamoshEnabled || x.playDirection != 0 || y.playDirection != 0)
          r.unverified(where + " a prepared datamosh/reverse/bounce copy may be the actual playback file");
        std::error_code sameFileError;
        if (fs::equivalent(p.resolvedPath, q.resolvedPath, sameFileError))
          r.unverified(where + " both paths resolve to the same underlying file");
        else if (sameFileError)
          r.unverified(where + " cannot verify files are separate");
        // Replace only proven equal primary-media paths in our in-memory
        // copies, so differing mount roots don't imply show configuration drift.
        x.path = y.path = "sha256://" + p.digest;
      }
    }
  };
  for (std::size_t d = 0; d < std::min(a.decks.size(), b.decks.size()); ++d)
    compareCues(a.decks[d].cues, b.decks[d].cues, "deck " + std::to_string(d+1));
  compareCues(a.trackerSteps, b.trackerSteps, "tracker");
  // The real writer compares all other saved project configuration, not
  // a hand-maintained subset of positional cue fields. This may legitimately
  // differ by machine (outputs/routing): flag it for review, never copy it.
  r.configurationMatches = deckboy::showfile::serializedProject(a) == deckboy::showfile::serializedProject(b);
  if (!r.configurationMatches) r.unverified("saved configuration differs after verified primary media paths are normalized");
  if (!r.matchedFiles) r.unverified("no primary media bytes were verified");
  const auto primaryAfter = hashFile(primary), backupAfter = hashFile(backup);
  if (!primaryAfter.error.empty() || !backupAfter.error.empty() ||
      primaryAfter.digest != primaryBefore.digest || backupAfter.digest != backupBefore.digest) {
    r.configurationMatches = false;
    r.unverified("a saved show changed during inspection; repeat before the show");
  }
  return r;
}
} // namespace deckboy::show_parity
