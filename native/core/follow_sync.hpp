// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// follow_sync.hpp — the desk's SYNC line, as a follower reads it.
//
// A desk streams its focused deck to whatever follows it (Mini, Pocket):
//   SYNC deck= cue=<id> num= state= pos= at=<desk ns> speed= trans=<style>/<s> name="<cue name>"
// Mini and Pocket each carried their own copy of this parser, and the copies
// drifted: Mini dropped a line whose numbers were not finite, Pocket did not.
// One copy now, so a fix to it reaches both.
// ============================================================================

#pragma once

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include "core/sha256.hpp"

namespace deckboy::core::follow {

// The desk identity and complete source path, not the display basename,
// identify a carried media file. Include an unambiguous boundary between
// the two fields and use a stable digest across launches and platforms.
inline std::string carriedMediaKey(const std::string& desk, const std::string& source) {
  return Sha256::hex(Sha256::of(std::to_string(desk.size()) + ":" + desk + source));
}

// recv() may report a complete goodbye and EOF in one poll. Dispatch the
// queued complete lines in wire order BEFORE reporting a closed socket,
// otherwise a deliberate SYNC END looks like a failed leading desk. Partial
// lines are not commands. If a line handler closes the connection itself,
// stop and let that handler own the disconnect.
template <class OnLine, class OnClosed>
bool finishRead(std::string& buffer, const char* closedWhy,
                OnLine&& onLine, OnClosed&& onClosed) {
  std::size_t eol;
  while ((eol = buffer.find('\n')) != std::string::npos) {
    std::string line = buffer.substr(0, eol);
    buffer.erase(0, eol + 1);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!onLine(line)) return false;
  }
  if (closedWhy) {
    onClosed(closedWhy);
    return false;
  }
  return true;
}

struct SyncLine {
  std::string cue = "-", file, name, state = "stopped", transStyle = "crossfade";
  int num = 0;
  double pos = 0.0, speed = 1.0, transSeconds = 0.5;
  std::uint64_t at = 0;
};

// One TIME probe: how far the desk's clock is from ours, and the round trip
// it took to learn it (the shortest round trip gives the truest offset).
struct ClockSample {
  std::int64_t offset;
  std::uint64_t rtt;
};

// False for anything that is not a SYNC line, a line with no desk time, and
// a line whose position, speed or fade is not a finite number: an "inf" fade
// would load the cue with a fade that never ends, and an "inf" speed would
// send the playhead to the cue's end.
inline bool parseSyncLine(const std::string& line, SyncLine& out) {
  if (line.rfind("SYNC ", 0) != 0) return false;
  // key=value pairs; a value in quotes may hold spaces (file=, name=).
  const std::string body = line.substr(5);
  std::size_t at = 0;
  while (at < body.size()) {
    while (at < body.size() && body[at] == ' ') ++at;
    const std::size_t eq = body.find('=', at);
    if (eq == std::string::npos) break;
    const std::string k = body.substr(at, eq - at);
    std::string v;
    if (eq + 1 < body.size() && body[eq + 1] == '"') {
      const std::size_t close = body.find('"', eq + 2);
      v = body.substr(eq + 2, (close == std::string::npos ? body.size() : close) - eq - 2);
      at = close == std::string::npos ? body.size() : close + 1;
    } else {
      const std::size_t sp = body.find(' ', eq + 1);
      v = body.substr(eq + 1, (sp == std::string::npos ? body.size() : sp) - eq - 1);
      at = sp == std::string::npos ? body.size() : sp + 1;
    }
    if (k == "cue") out.cue = v;
    else if (k == "file") out.file = v;
    else if (k == "name") out.name = v;
    else if (k == "num") out.num = std::atoi(v.c_str());
    else if (k == "state") out.state = v;
    else if (k == "pos") out.pos = std::atof(v.c_str());
    else if (k == "at") out.at = std::strtoull(v.c_str(), nullptr, 10);
    else if (k == "speed") out.speed = std::atof(v.c_str());
    else if (k == "trans") {
      const std::size_t slash = v.find('/');
      out.transStyle = v.substr(0, slash);
      out.transSeconds = slash == std::string::npos ? 0.0 : std::atof(v.c_str() + slash + 1);
    }
  }
  return out.at != 0 && std::isfinite(out.pos) && std::isfinite(out.speed) &&
         std::isfinite(out.transSeconds);
}

}  // namespace deckboy::core::follow
