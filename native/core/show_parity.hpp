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
  std::uintmax_t size = 0;
  fs::file_time_type written{};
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
  return {deckboy::core::Sha256::hex(sha.digest()), "", {}, bytesBefore, timeBefore};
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
// The real loader repairs missing/duplicate IDs and drops some records. An
// ordinary open should keep doing that; a backup proof must not mistake those
// repairs for identical saved content. This reads the raw audit from the same
// parse, not a second hand-maintained positional record parser.
inline void verifySavedCueRecords(const deckboy::showfile::SavedShowAudit& audit,
                                  const Project& project, const std::string& side, Report& r) {
  std::multiset<std::string> savedIds, loadedIds;
  std::set<std::string> seen;
  for (std::size_t i = 0; i < audit.cues.size(); ++i) {
    const auto& cue = audit.cues[i];
    const std::string where = side + " saved cue record " + std::to_string(i + 1);
    savedIds.insert(cue.id);
    if (deckboy::core::utils::trim(cue.id).empty() || !seen.insert(cue.id).second) {
      r.unverified(where + " missing or duplicate raw stable cue ID (before loader repair)");
    }
    if (cue.deckIndex < -1 || cue.deckIndex >= kMaxDecks) {
      r.unverified(where + " invalid saved playlist index (before loader repair)");
    }
    if (!cue.retained) {
      r.unverified(where + " was discarded by the show reader (check its saved path/kind)");
    }
  }
  for (const auto& deck : project.decks) {
    for (const auto& cue : deck.cues) loadedIds.insert(cue.id);
  }
  for (const auto& step : project.trackerSteps) loadedIds.insert(step.id);
  if (savedIds.size() != loadedIds.size()) {
    r.unverified(side + " raw saved cue count differs from loaded cue count (" +
      std::to_string(savedIds.size()) + " vs " + std::to_string(loadedIds.size()) + ")");
  }
  if (savedIds != loadedIds) {
    r.unverified(side + " raw cue identities differ from loaded identities (loader repair/discard)");
  }
}
using MediaLocations = std::map<fs::path, std::string>;
// A backup must never depend on any primary media file, even under another
// cue or name. Compare unique resolved paths across both shows, not only
// corresponding cue rows. Canonical matches are immediate; the bytes of a
// stable underlying file must hash alike, so only same-digest path groups
// need portable filesystem::equivalent (also detects hardlinks). Recheck
// metadata for all successfully read files, so changing media cannot be
// silently omitted from the digest groups. Same-show reuse is legitimate.
inline void verifyIndependentMedia(const std::map<fs::path, Hash>& ac,
                                   const std::map<fs::path, Hash>& bc,
                                   const MediaLocations& aLocations,
                                   const MediaLocations& bLocations, Report& r) {
  std::map<std::string, std::vector<fs::path>> backupsByDigest;
  const auto stillStable = [&](const fs::path& path, const Hash& hash, const std::string& where) {
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size != hash.size) {
      r.unverified(where + " media size changed or could not be checked after hashing");
      return;
    }
    const auto time = fs::last_write_time(path, ec);
    if (ec || time != hash.written) {
      r.unverified(where + " media time changed or could not be checked after hashing");
    }
  };
  for (const auto& [path, hash] : bc) {
    if (!hash.error.empty()) continue;
    const auto where = bLocations.find(path);
    if (where == bLocations.end()) continue;
    stillStable(path, hash, "backup " + where->second);
    backupsByDigest[hash.digest].push_back(path);
  }
  for (const auto& [path, hash] : ac) {
    if (!hash.error.empty()) continue;
    const auto primary = aLocations.find(path);
    if (primary == aLocations.end()) continue;
    stillStable(path, hash, "primary " + primary->second);
    auto compareReference = [&](const fs::path& other) {
      const auto backup = bLocations.find(other);
      if (backup == bLocations.end()) return;
      const std::string location = "primary " + primary->second + "; backup " + backup->second;
      std::error_code sameFileError;
      if (path == other || fs::equivalent(path, other, sameFileError)) {
        r.unverified(location + " resolve to the same underlying media file (not independent copies)");
      } else if (sameFileError) {
        r.unverified(location + " cannot verify files are separate");
      }
    };
    // Exact canonical alias must be flagged even if the file changed between
    // the two reads and therefore no longer belongs to the same hash group.
    if (bc.find(path) != bc.end()) compareReference(path);
    const auto group = backupsByDigest.find(hash.digest);
    if (group != backupsByDigest.end()) {
      for (const auto& other : group->second) {
        if (other != path) compareReference(other);
      }
    }
  }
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
  deckboy::showfile::SavedShowAudit aAudit, bAudit;
  try {
    a = deckboy::showfile::loadAudited(primary.string(), aAudit);
    b = deckboy::showfile::loadAudited(backup.string(), bAudit);
  } catch (const std::exception&) {
    r.unverified("show reader could not decode a saved show"); return r;
  }
  if (!a.loadedCleanly || !b.loadedCleanly) {
    r.unverified("a show did not load cleanly, no parity claim"); return r;
  }
  verifySavedCueRecords(aAudit, a, "primary", r);
  verifySavedCueRecords(bAudit, b, "backup", r);
  if (a.decks.size() != b.decks.size()) r.difference("deck count differs");
  std::map<fs::path, Hash> ac, bc;
  MediaLocations aLocations, bLocations;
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
      if (p.error.empty()) aLocations.emplace(p.resolvedPath, where);
      if (q.error.empty()) bLocations.emplace(q.resolvedPath, where);
      if (!p.error.empty() || !q.error.empty()) {
        r.unverified(where + " primary=" + (p.error.empty() ? "readable" : p.error) +
                     "; backup=" + (q.error.empty() ? "readable" : q.error));
      } else if (p.digest != q.digest) {
        r.difference(where + " primary-media SHA-256 differs");
      } else {
        ++r.matchedFiles;
        if (x.datamoshEnabled || y.datamoshEnabled || x.playDirection != 0 || y.playDirection != 0)
          r.unverified(where + " a prepared datamosh/reverse/bounce copy may be the actual playback file");
        // Replace only proven equal primary-media paths in our in-memory
        // copies, so differing mount roots don't imply show configuration drift.
        x.path = y.path = "sha256://" + p.digest;
      }
    }
  };
  for (std::size_t d = 0; d < std::min(a.decks.size(), b.decks.size()); ++d)
    compareCues(a.decks[d].cues, b.decks[d].cues, "deck " + std::to_string(d+1));
  compareCues(a.trackerSteps, b.trackerSteps, "tracker");
  verifyIndependentMedia(ac, bc, aLocations, bLocations, r);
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
