// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
//
// core/resume_catch_up.hpp against a pretend clip. Its clock runs from the
// moment it is sent somewhere and goes back there when the first picture comes,
// `opens` seconds later; then it plays.
#include "core/resume_catch_up.hpp"

#include <cmath>
#include <cstdio>
#include <initializer_list>

namespace {

using deckboy::core::ResumeCatchUp;
int failures = 0;

void expect(bool ok, const char* what, double a = 0.0, double b = 0.0) {
  std::printf("  %-66s %s", what, ok ? "ok" : "FAIL");
  if (!ok) std::printf("  (%.2f, %.2f)", a, b);
  std::printf("\n");
  failures += ok ? 0 : 1;
}

struct Clip {
  double sent = 0.0, opens = 0.0;
  double since = 0.0;      // seconds since it was sent
  bool runs = true;        // its clock runs while it waits, or stands still
  double at() const {
    if (since >= opens) return sent + since - opens;
    return runs ? sent + since : sent;
  }
};

struct Result {
  double off = 0.0;        // how far from where it should be, at the end
  int moves = 0;
  double decided = -1.0;   // when it was left alone
};

// `hand`: at that second somebody moves the clip to 100.
Result play(double opens, double seekCosts, bool runs, double seconds = 25.0, double hand = -1.0, double tick = 0.016) {
  Clip clip {40.0, opens, 0.0, runs};
  ResumeCatchUp watch(40.0, 1.0, 0.0, 1000);
  Result result;
  for (double t = 0.0; t < seconds; t += tick) {
    clip.since += t > 0.0 ? tick : 0.0;
    if (hand >= 0.0 && t >= hand) {
      clip = {100.0, 0.0, 0.0, runs};
      hand = -1.0;
    }
    if (result.decided < 0.0) {
      const auto verdict = watch.step(1000 + static_cast<std::uint64_t>(t * 1000.0), clip.at(), 600.0);
      if (verdict == ResumeCatchUp::Verdict::Done) result.decided = t;
      if (verdict == ResumeCatchUp::Verdict::Move) {
        ++result.moves;
        clip = {watch.due(), seekCosts, 0.0, runs};
      }
    }
    result.off = clip.at() - (40.0 + t);
  }
  return result;
}

}  // namespace

int main() {
  for (const bool runs : {true, false}) {
    std::printf("%s\n", runs ? "its clock runs while it waits" : "its clock stands while it waits");
    Result r = play(0.05, 0.05, runs);
    expect(r.moves == 0 && std::abs(r.off) < 0.3, "a file that opens at once: left alone", r.off, r.moves);
    r = play(2.0, 0.1, runs);
    expect(r.moves == 1 && std::abs(r.off) < 0.3, "two seconds to open: moved up once", r.off, r.moves);
    r = play(2.5, 1.0, runs);
    expect(r.moves == 2 && std::abs(r.off) < 0.3, "a move that costs a second: once more, by that", r.off, r.moves);
    r = play(2.5, 1.0, runs, 25.0, -1.0, 0.4);
    expect(r.moves == 2 && std::abs(r.off) < 0.8, "the same with the desk at two frames a second", r.off, r.moves);
    r = play(4.5, 0.2, runs);
    expect(r.moves == 1 && std::abs(r.off) < 0.3, "four and a half seconds to open", r.off, r.moves);
    r = play(0.05, 0.05, runs, 25.0, 3.0);
    expect(r.moves == 0 && r.decided > 2.9 && r.decided < 3.2, "moved by hand while it is watched: theirs", r.decided, r.moves);
  }
  std::printf("%s\n", failures ? "resume catch-up: FAILED" : "resume catch-up: all ok");
  return failures ? 1 : 0;
}
