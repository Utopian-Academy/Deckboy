// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
#pragma once

// SCHEDULED STARTS AND A CLOCK THAT JUMPS (the 2026-12-17 audit). A
// scheduled cue fires when the wall clock crosses its time of day. The wall
// clock is not steady: Windows' time sync steps it, daylight saving moves it an
// hour each way, and a machine that slept wakes hours later. The schedule used
// to read any backward step as midnight and re-arm the whole day -- so in the
// hour that repeats when daylight saving ends, a cue at 1:30 fired TWICE, and a
// cue could fire again a second after a time sync -- and a jump forward fired
// every cue it skipped, one take after another in one tick.
//
// scheduleTick decides, from the DATE as well as the time:
//   - a new day re-arms the day (and a cue at 00:00:00 fires: the window
//     opens just before it);
//   - the same day stepping back re-arms nothing (logged by the caller);
//   - a jump forward of more than kScheduleJumpSeconds is a JUMP: the caller
//     takes only each playlist's latest cue that came due, never a backlog.
// SDL-free and pure, so smoke can drive it with any clock.

namespace deckboy::schedule {

inline constexpr double kScheduleJumpSeconds = 300.0;

// Days since 1970-01-01 for a civil date (H. Hinnant's days_from_civil).
inline long long daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const long long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<long long>(doe) - 719468;
}

struct ScheduleClock {
  long long day = -1;
  double seconds = -1.0;   // -1: not yet read (arm from now, never from the past)
};

struct ScheduleTick {
  bool rearm = false;        // a new day: clear every fired latch
  bool steppedBack = false;  // the clock went back within the day; nothing re-armed
  bool jumped = false;       // forward by more than kScheduleJumpSeconds
  double stepSeconds = 0.0;  // how far it moved, for the log
  // A cue fires when from < its time <= to.
  double from = 0.0, to = 0.0;
};

inline ScheduleTick scheduleTick(ScheduleClock& clock, long long day, double seconds) {
  ScheduleTick t;
  t.from = t.to = seconds;
  if (clock.seconds < 0.0) {           // the first look: arm from now
    clock.day = day;
    clock.seconds = seconds;
    return t;
  }
  if (day != clock.day) {
    t.rearm = true;
    if (day == clock.day + 1) {
      // Midnight, or a sleep that crossed it: open from just before 00:00:00.
      t.from = -1e-6;
      t.stepSeconds = (86400.0 - clock.seconds) + seconds;
      t.jumped = t.stepSeconds > kScheduleJumpSeconds;
    } else {
      // Days skipped, or the date set back: no backlog at all.
      t.stepSeconds = static_cast<double>(day - clock.day) * 86400.0 + (seconds - clock.seconds);
    }
  } else if (seconds < clock.seconds) {
    t.steppedBack = true;
    t.stepSeconds = seconds - clock.seconds;
  } else {
    t.from = clock.seconds;
    t.stepSeconds = seconds - clock.seconds;
    t.jumped = t.stepSeconds > kScheduleJumpSeconds;
  }
  clock.day = day;
  clock.seconds = seconds;
  return t;
}

}  // namespace deckboy::schedule
