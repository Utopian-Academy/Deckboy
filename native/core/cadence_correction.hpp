// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// When the picture's schedule is put right against its clock, a whole frame at
// a time (MediaEngine::update, the cadence scheduler).
//
// One late tick is not a lost picture. An output has up to four pictures
// queued, so a tick that came 12 ms late is followed by one that comes early
// and the screen never knows; skipping a frame for the first and holding one
// for the second put two faults on it where there was none. Diver measured 16
// skips and 12 holds in six seconds of 4K60 while recording, on a screen that
// was given every picture in time (2026-12-31). So the clock has to have been
// off for as many ticks as that queue is deep before a frame is given up.
#pragma once

namespace deckboy::core {

class CadenceCorrection {
 public:
  static constexpr double kReach = 0.6;   // frames the schedule may be off by
  static constexpr int kTicks = 4;        // and for how many ticks beyond it

  // `error`: how many frames the clock is ahead of the schedule. +1 to skip a
  // frame now, -1 to hold one, 0 to leave it alone.
  int step(double error) {
    const int side = error > kReach ? 1 : error < -kReach ? -1 : 0;
    if (side == 0 || side != side_) {
      side_ = side;
      ticks_ = side != 0 ? 1 : 0;
      return 0;
    }
    if (ticks_ < kTicks) ++ticks_;
    return ticks_ >= kTicks ? side : 0;
  }
  void reset() { side_ = 0; ticks_ = 0; }

 private:
  int side_ = 0;
  int ticks_ = 0;
};

}  // namespace deckboy::core
