// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// The SYNC line a following Mini or Pocket reads (native/core/follow_sync.hpp),
// without a desk, a network or a window.

#include "core/follow_sync.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
int checks = 0;
void check(bool value, const char* name) {
  ++checks;
  if (!value) throw std::runtime_error(name);
}
}  // namespace

int main() {
  using deckboy::core::follow::SyncLine;
  using deckboy::core::follow::carriedMediaKey;
  using deckboy::core::follow::parseSyncLine;
  try {
    const auto key = carriedMediaKey("10.0.0.1:5050", "C:\\show A\\intro.mp4");
    check(key.size() == 64 && key == carriedMediaKey("10.0.0.1:5050", "C:\\show A\\intro.mp4"),
          "a source gets the same portable key on every fetch");
    check(key != carriedMediaKey("10.0.0.1:5050", "C:\\show B\\intro.mp4"),
          "same-named clips from different folders have separate keys");
    check(key != carriedMediaKey("10.0.0.2:5050", "C:\\show A\\intro.mp4"),
          "same source path on different desks has separate keys");
    check(carriedMediaKey("abc", "d") != carriedMediaKey("ab", "cd"), "desk and path fields have a stable boundary");
    SyncLine s;
    check(parseSyncLine("SYNC deck=1 cue=c7 num=3 state=playing pos=12.5 at=987654321 speed=1.5 "
                        "trans=dissolve/0.8 name=\"Walk in, take 2\" file=\"a b.mp4\"", s),
          "a full line parses");
    check(s.cue == "c7" && s.num == 3 && s.state == "playing", "cue, number and state");
    check(std::fabs(s.pos - 12.5) < 1e-9 && s.at == 987654321ULL, "position and desk time");
    check(std::fabs(s.speed - 1.5) < 1e-9, "speed");
    check(s.transStyle == "dissolve" && std::fabs(s.transSeconds - 0.8) < 1e-9, "transition");
    check(s.name == "Walk in, take 2" && s.file == "a b.mp4", "quoted values keep their spaces");

    SyncLine cut;
    check(parseSyncLine("SYNC cue=c1 at=5 trans=cut", cut) && cut.transStyle == "cut" &&
          cut.transSeconds == 0.0, "a style with no seconds is a cut");

    SyncLine none;
    check(!parseSyncLine("SYNC cue=c1 state=playing pos=1", none), "no desk time: not a line");
    check(!parseSyncLine("STATUS cue=c1 at=5", none), "not a SYNC line");

    SyncLine bad;
    check(!parseSyncLine("SYNC cue=c1 at=5 pos=nan", bad), "a NaN position is refused");
    check(!parseSyncLine("SYNC cue=c1 at=5 speed=inf", bad), "an infinite speed is refused");
    check(!parseSyncLine("SYNC cue=c1 at=5 trans=dissolve/inf", bad), "a fade that never ends is refused");
  } catch (const std::exception& e) {
    std::cerr << "follow sync check failed: " << e.what() << "\n";
    return 1;
  }
  std::cout << "follow sync: " << checks << " checks pass\n";
  return 0;
}
