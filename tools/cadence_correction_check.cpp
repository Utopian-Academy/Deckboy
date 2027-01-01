// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// A late tick must not cost a picture, a lost refresh must cost exactly one
// (core/cadence_correction.hpp). The ticks here are an output's: paced by a
// screen, now and then late, with what was held up coming after it at once.
//
// The rule as it was until 2026-12-31 (a frame given up at the first tick that
// is off) goes through the same ticks: if THAT comes out clean, they are too
// tame for this to mean anything, and the check fails.
#include "core/cadence_correction.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

struct Count {
  int skips = 0, holds = 0;
  double worst = 0.0;   // frames off the clock, seen at the end of a tick that came in time
};

// A clip at clipFps on a screen of screenHz for `seconds`. Every `lateEvery`th
// tick comes lateMs late; `lostEvery`th refresh never comes at all.
static Count run(double clipFps, double screenHz, double seconds, int lateEvery, double lateMs, int lostEvery, bool now) {
  std::mt19937 random(4711);
  std::uniform_real_distribution<double> wobble(0.0, 1.0);
  deckboy::core::CadenceCorrection rule;
  Count count;
  double ratio = clipFps / screenHz;
  for (int q = 1; q <= 12; ++q) {   // as the scheduler: the nearest simple fraction
    const double p = std::round(ratio * q);
    if (p >= 1.0 && std::abs(p / q - ratio) <= ratio * 0.005) { ratio = p / q; break; }
  }
  double phase = 0.0, free = 0.0;
  bool begun = false;
  const int ticks = static_cast<int>(screenHz * seconds);
  for (int i = 0, refresh = 0; i < ticks; ++i, ++refresh) {
    if (lostEvery > 0 && i % lostEvery == lostEvery - 1) ++refresh;
    const double due = refresh * 1000.0 / screenHz;
    const bool late = lateEvery > 0 && i % lateEvery == lateEvery - 1;
    const double at = std::max(free, due + wobble(random) + (late ? lateMs : 0.0));
    free = at + 2.0;   // the next tick is at least the work of this one away
    const double clock = at * clipFps / 1000.0;
    if (!begun) { phase = clock - ratio; begun = true; }
    phase += ratio;
    const double error = clock - phase;
    const int step = now ? rule.step(error) : error > 0.6 ? 1 : error < -0.6 ? -1 : 0;
    phase += step;
    count.skips += step > 0;
    count.holds += step < 0;
    if (at < due + 1.5) count.worst = std::max(count.worst, std::abs(clock - phase));
  }
  return count;
}

int main() {
  int wrong = 0;
  const auto expect = [&](bool ok, const char* what, const Count& c) {
    std::printf("  %s %s: %d skipped, %d held, at most %.2f frames off\n", ok ? "ok  " : "FAIL", what, c.skips, c.holds, c.worst);
    wrong += !ok;
  };
  const Count before = run(60.0, 60.0, 10.0, 23, 13.0, 0, false);
  expect(before.skips >= 20 && before.holds >= 20, "the rule as it was, a tick in 23 13 ms late", before);
  Count c = run(60.0, 60.0, 10.0, 23, 13.0, 0, true);
  expect(c.skips == 0 && c.holds == 0, "60 on 60, a tick in 23 13 ms late", c);
  c = run(60.0, 60.0, 10.0, 31, 30.0, 0, true);
  expect(c.skips == 0 && c.holds == 0, "60 on 60, a tick in 31 30 ms late", c);
  c = run(60.0, 30.0, 10.0, 17, 20.0, 0, true);
  expect(c.skips == 0 && c.holds == 0, "60 on 30, a tick in 17 20 ms late", c);
  c = run(24.0, 60.0, 10.0, 23, 30.0, 0, true);
  expect(c.skips == 0 && c.holds == 0, "24 on 60, a tick in 23 30 ms late", c);
  // Six refreshes in 600 ticks never came: the clip is six frames ahead by then.
  c = run(60.0, 60.0, 10.0, 0, 0.0, 100, true);
  expect(c.skips >= 5 && c.skips <= 6 && c.holds == 0 && c.worst < 1.3, "a refresh in a hundred lost", c);
  c = run(60.0, 59.94, 100.0, 23, 13.0, 0, true);
  expect(c.skips >= 5 && c.skips <= 7 && c.holds == 0 && c.worst < 1.0, "60 on 59.94 for 100 s", c);
  c = run(59.94, 60.0, 100.0, 23, 13.0, 0, true);
  expect(c.holds >= 5 && c.holds <= 7 && c.skips == 0 && c.worst < 1.0, "59.94 on 60 for 100 s", c);
  std::printf(wrong ? "cadence correction: %d wrong\n" : "cadence correction: all right\n", wrong);
  return wrong ? 1 : 0;
}
