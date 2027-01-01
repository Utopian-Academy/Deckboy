// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// How many pictures may wait for a recording's encoder.
//
// It was eight, always: an eighth of a second at 60 fps. An encoder is a program
// among others, and it stands still now and then: while it starts, when the
// machine is busy, when the disk is. MEASURED on GitHub's Windows (2027-01-01,
// ProRes, 640x360 at 30): next to nothing taken for 1.2 s just after RECORD, and
// again later in the take. What did not fit was thrown away and other pictures
// were written twice to make up the count: 46 and 45 of 360. With room while it
// started and eight after that it was 98 and 98 of 356 in another take, all of
// them after: it was 62 behind at most.
//
// So they wait for the whole take, up to three seconds of them or as much memory
// as `budget` allows. One that cannot keep up at all still fills that and then
// says so (the pacer's RECORDING DROPPING FRAMES). STOP lets it finish what waits
// (letTakeFinish in app_output_egress.ipp).
#pragma once

#include <algorithm>
#include <cstddef>

namespace deckboy::core::record_room {

inline constexpr std::size_t kFewest = 8;
inline constexpr double kSeconds = 3.0;

// A sixteenth of the machine's memory, between a quarter and one gigabyte.
inline std::size_t budget(int systemRamMb) {
  const int mb = std::clamp(systemRamMb / 16, 256, 1024);
  return static_cast<std::size_t>(mb) << 20;
}

inline std::size_t pictures(std::size_t frameBytes, double rate, std::size_t budget) {
  const auto bySeconds = static_cast<std::size_t>(std::max(1.0, rate) * kSeconds);
  const std::size_t byMemory = frameBytes > 0 ? budget / frameBytes : bySeconds;
  return std::max(kFewest, std::min(bySeconds, byMemory));
}

}  // namespace deckboy::core::record_room
