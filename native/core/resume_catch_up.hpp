// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// A clip that is taken up again after a restart, put where it should be.
//
// It starts once its file is open, and in a Deckboy that has only just started
// that took a slow Mac two and a half seconds: the clip was that much late from
// there on. So once it is seen to play it is moved to where it should be, and
// once more, by what that took, if it has to.
//
// Its clock runs from the moment it is taken and goes back to the start when the
// first picture or the first sound comes, so it is watched until it has played on
// for six seconds without that. Judged at its first tenth of a second it was on
// time, and then two seconds late: the same Mac, 2027-01-01.
#pragma once

#include <cmath>
#include <cstdint>

namespace deckboy::core {

class ResumeCatchUp {
 public:
  enum class Verdict { Wait, Done, Move };

  // `at`: where it was sent to, at `ms`. `loops`: its length when it goes round,
  // else 0.
  ResumeCatchUp(double at, double speed, double loops, std::uint64_t ms)
    : at_(at), speed_(speed > 0.0 ? speed : 1.0), loops_(loops), sentTo_(at), ms_(ms) {}

  // It plays and is at `is` now. Move: send it to due(), it was late() behind.
  // Done: leave it alone from here on.
  Verdict step(std::uint64_t now, double is, double length) {
    const double passed = static_cast<double>(now - ms_) / 1000.0;
    if (passed > 30.0) return Verdict::Done;
    const double before = seen_;
    const double went = static_cast<double>(now - seenMs_) / 1000.0 * speed_;
    seen_ = is;
    seenMs_ = now;
    if (before < 0.0) {
      evenSince_ = now;
      return Verdict::Wait;
    }
    if (std::abs(is - before - went) > 0.25) {
      // Back to where it waits for its first picture; anywhere else it was moved
      // by hand, or went round.
      if (is < sentTo_ - 0.5 || is > sentTo_ + 1.5) return Verdict::Done;
      evenSince_ = now;
      return Verdict::Wait;
    }
    if (is - before < went * 0.5) evenSince_ = now;   // held
    if (now - evenSince_ < kEvenMs) return Verdict::Wait;
    due_ = at_ + passed * speed_;
    late_ = due_ - is;
    if (late_ < 0.3) return now - evenSince_ > kSettledMs ? Verdict::Done : Verdict::Wait;
    if (moves_ >= 2) return Verdict::Done;
    if (moves_ > 0) due_ += late_;   // what the last move cost, this one will
    if (loops_ > 0.0) due_ = std::fmod(due_, loops_);
    if (due_ > length - 0.5) return Verdict::Done;
    sentTo_ = due_;
    seen_ = -1.0;
    ++moves_;
    return Verdict::Move;
  }
  double due() const { return due_; }
  double late() const { return late_; }

 private:
  static constexpr std::uint64_t kEvenMs = 600;
  static constexpr std::uint64_t kSettledMs = 6000;
  double at_, speed_, loops_;
  double sentTo_;                  // its clock goes back to this while it waits
  std::uint64_t ms_;
  int moves_ = 0;
  double seen_ = -1.0;             // its place when last looked at, at seenMs_
  std::uint64_t seenMs_ = 0;
  std::uint64_t evenSince_ = 0;    // it has played without a stop or a jump since
  double due_ = 0.0, late_ = 0.0;
};

}  // namespace deckboy::core
