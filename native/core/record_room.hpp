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

// WHO GOES FIRST WHERE THE PROCESSOR DRAWS. On a computer without a graphics card
// Windows draws with a pool of threads that fills every core. MEASURED on GitHub's
// Windows (2027-01-01, four cores, a 640x360 take at 30): Deckboy had 3.6 to 3.9 of
// the four, the encoder none to a third of one, and it is the encoder that cannot be
// late: a picture drawn late is shown twice, one not encoded is gone. So there it goes
// ahead of the drawing while it is behind, and back in line once it has caught up. One
// that does not gain on it in four seconds cannot keep up at all, and would only take
// the show down with it: ten seconds in line before it is tried again.
class EncoderFirst {
 public:
  static constexpr double kTry = 4.0, kRest = 10.0;

  bool update(std::size_t queued, double rate, double now) {
    if (!first_) {
      if (now >= restUntil_ && static_cast<double>(queued) > std::max(2.0, rate * 0.1)) {
        first_ = true;
        since_ = now;
        from_ = queued;
      }
    } else if (queued <= 1) {
      first_ = false;
    } else if (now - since_ >= kTry) {
      if (queued >= from_) {
        first_ = false;
        restUntil_ = now + kRest;
      } else {
        since_ = now;   // gaining: as long again
        from_ = queued;
      }
    }
    return first_;
  }

 private:
  bool first_ = false;
  double since_ = 0.0, restUntil_ = 0.0;
  std::size_t from_ = 0;
};

}  // namespace deckboy::core::record_room
