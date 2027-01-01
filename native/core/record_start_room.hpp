// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// How many pictures may wait for a recording's encoder.
//
// Eight, once it runs: an encoder that cannot keep up should say so, not fall
// seconds behind with nobody the wiser. But it is a program that has to start,
// and until it has it takes next to nothing. MEASURED on GitHub's Windows
// (2027-01-01, ProRes, 640x360 at 30): full 0.33 s after RECORD, two or three
// pictures taken in the next 1.2 s, then never behind again. With eight the
// rest were thrown away and others written twice to make up the count: 46 and
// 45 of 360, all of them in the take's first two seconds. At 60 fps eight is an
// eighth of a second.
//
// So while it starts they wait, up to three seconds of them or as much memory
// as `budget` allows. It has started once it has taken five seconds of pictures
// and has nearly caught up; from then on it is eight again. Half a second was too
// soon: one that read its first 24 well and only then stood still for 1.5 s lost
// as many as before (tools/check_recording_cadence.py --slow-encoder).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace deckboy::core {

class RecordStartRoom {
 public:
  static constexpr std::size_t kRunning = 8;
  static constexpr double kSeconds = 3.0;
  static constexpr double kProvenSeconds = 5.0;

  // A sixteenth of the machine's memory, between a quarter and one gigabyte.
  static std::size_t budget(int systemRamMb) {
    const int mb = std::clamp(systemRamMb / 16, 256, 1024);
    return static_cast<std::size_t>(mb) << 20;
  }
  static std::size_t whileStarting(std::size_t frameBytes, double rate, std::size_t budget) {
    const auto bySeconds = static_cast<std::size_t>(std::max(1.0, rate) * kSeconds);
    const std::size_t byMemory = frameBytes > 0 ? budget / frameBytes : bySeconds;
    return std::max(kRunning, std::min(bySeconds, byMemory));
  }

  // `taken`: pictures the encoder has read so far; `queued`: waiting for it now.
  std::size_t room(std::uint64_t taken, std::size_t queued, std::size_t frameBytes, double rate, std::size_t budget) {
    if (starting_ && static_cast<double>(taken) >= std::max(1.0, rate) * kProvenSeconds && queued <= 2) starting_ = false;
    return starting_ ? whileStarting(frameBytes, rate, budget) : kRunning;
  }
  bool starting() const { return starting_; }

 private:
  bool starting_ = true;
};

}  // namespace deckboy::core
