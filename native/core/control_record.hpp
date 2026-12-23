// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// control_record.hpp -- a control record read from its two channels: which way
// it turns, how fast, how far it has gone, and whether the needle is on it.
//
// A control record (Serato, Traktor, rekordbox, MixVibes) carries one steady
// tone, the same in both channels but a quarter of a wave apart. So the pair
// (left, right) goes round a circle once a wave: the ANGLE says where the
// groove is to a small part of a wave, sample by sample, and the way it goes
// round says which way the record turns. That is all that is used here:
// the record is followed by how far it MOVES (relative), never by the
// position code some of them also carry, so nothing in here knows or needs any
// maker's code.
//
// A real pickup is not perfect: one channel louder, the two not quite a
// quarter apart, a little of one in the other, rumble under it all. The circle
// is then a tilted ellipse, and it is measured and straightened as it plays.
//
// NO TONE has two meanings that must not be mixed up on a stage: a hand holding
// the record still, and a needle lifted off it. A hand always slows the record
// first; a needle leaves at speed. So the last waves before the silence decide.
//
// SDL-free. CTest `control-record` (tools/control_record_check.cpp).
// ============================================================================

#pragma once

#include "core/platter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace deckboy::vinyl {

// The tones in use, by what they are at 33 1/3. (Resolutions and directions
// from xwax's published definitions, read 2026-12-23.)
struct ControlTone {
  std::string_view id;
  double hz;
  bool rightLeads;      // which channel is ahead when the record plays forwards
  std::string_view label;
};
inline constexpr std::array<ControlTone, 4> kControlTones {{
  {"1000", 1000.0, true, "Serato, rekordbox"},
  {"1300", 1300.0, false, "MixVibes"},
  {"2000", 2000.0, true, "Traktor Scratch"},
  {"2500", 2500.0, true, "Traktor Scratch MK2"},
}};
inline const ControlTone& controlToneFromId(std::string_view id) {
  for (const auto& t : kControlTones) if (t.id == id) return t;
  return kControlTones[0];
}
// The one a record turning at 33 1/3 must be, or null: 10% covers a pitch
// fader left off zero, and no more, or 1 kHz at 45 would pass for 1.3.
inline const ControlTone* controlToneNear(double hz) {
  for (const auto& t : kControlTones) if (std::fabs(hz / t.hz - 1.0) < 0.10) return &t;
  return nullptr;
}

class ControlRecord {
 public:
  enum class State {
    Silent,    // nothing has been heard yet
    Turning,   // the tone is there and moving
    Held,      // the record stopped under the needle
    Lifted,    // the needle left it: carry on as it was
  };

  void start(double rate, double toneHz, bool rightLeads) {
    *this = ControlRecord {};
    rate_ = std::max(8000.0, rate);
    hz_ = std::max(100.0, toneHz);
    way_ = rightLeads ? 1.0 : -1.0;
  }
  // The other way round, for a pickup wired left to right.
  void setTone(double toneHz, bool rightLeads) {
    hz_ = std::max(100.0, toneHz);
    way_ = rightLeads ? 1.0 : -1.0;
  }

  // One sample of each channel, -1 to 1.
  void feed(double left, double right) {
    // rumble and the preamp's own offset, below about 20 Hz
    const double a = 1.0 / (0.008 * rate_);
    lowL_ += a * (left - lowL_);
    lowR_ += a * (right - lowR_);
    left -= lowL_;
    right -= lowR_;
    straighten(left, right);
    const double size = std::hypot(left, right);
    peak_ = std::max(size, peak_ * decay_);
    past_[pastAt_] = {position_, steady_};
    pastAt_ = (pastAt_ + 1) % past_.size();
    // The noise under the needle, learned while there is no tone, and what a
    // tone must be to be believed: well above it.
    const double least = std::max(kLeast, floor_ * 5.0);
    // Judged over half a millisecond: one crackle is not a tone, and the hiss
    // of a noisy preamp has spikes that single samples would take for one.
    near_ += (size - near_) / (0.0005 * rate_);
    if (near_ > least) {
      quiet_ = 0;
      // Dying away or not there yet: the angle of what is left is only hiss.
      if (size < near_ * 0.25) return;
      const double angle = std::atan2(right, left);
      if (!haveAngle_) { angle_ = angle; haveAngle_ = true; }
      double turn = angle - angle_;
      if (turn > kPi) turn -= 2.0 * kPi;
      if (turn < -kPi) turn += 2.0 * kPi;
      angle_ = angle;
      const double moved = -way_ * turn / (2.0 * kPi) / hz_;
      waves_ += turn / (2.0 * kPi);
      if (state_ != State::Turning) {
        // Back after a lift: a crackle is not the record. Two milliseconds of
        // tone in a row, and the clip has carried on meanwhile.
        if (state_ == State::Lifted && ++back_ < static_cast<int>(rate_ * 0.002)) {
          position_ += steady_ / rate_;
          return;
        }
        back_ = 0;
        state_ = State::Turning;
      }
      position_ += moved;
      velocity_ += (moved * rate_ - velocity_) / (0.0015 * rate_);
      steady_ += (velocity_ - steady_) / (0.1 * rate_);
      return;
    }
    haveAngle_ = false;
    back_ = 0;
    ++quiet_;
    if (state_ == State::Lifted) {
      position_ += steady_ / rate_;
      learnFloor(size);
      return;
    }
    if (quiet_ <= static_cast<int>(rate_ * 0.003)) return;
    if (state_ == State::Turning) {
      // How fast it was going as the tone went: from 5 to 3 milliseconds before,
      // since the last two are mostly the tone dying away.
      const double ms = rate_ * 0.001;
      const double last = std::fabs(ago(quiet_ + 3.0 * ms).position - ago(quiet_ + 5.0 * ms).position) / 0.002;
      if (last > kLiftSpeed) {
        // As fast as this and then nothing: the needle is off. Go back to
        // before it left, since leaving the groove throws the angle about.
        state_ = State::Lifted;
        const Past& was = past_[pastAt_];
        steady_ = was.steady;
        velocity_ = steady_;
        position_ = was.position + steady_ * static_cast<double>(past_.size()) / rate_;
      } else {
        state_ = State::Held;
        velocity_ = 0.0;
        steady_ = 0.0;
      }
    } else if (state_ == State::Held) {
      velocity_ = 0.0;
    }
    if (state_ != State::Turning) learnFloor(size);
  }

  State state() const { return state_; }
  // Seconds of record since start(), forwards positive. It only ever moves by
  // what the record did; a needle put down elsewhere does not move it.
  double position() const { return position_; }
  // 1 is 33 1/3 forwards.
  double velocity() const { return velocity_; }
  double level() const { return peak_; }        // 0 to about 1.4 (both channels at full)
  double noise() const { return floor_; }
  // Waves gone round since start(), by the ear's own way round (right ahead is
  // negative): what SET UP counts to learn the tone and the direction.
  double waves() const { return waves_; }
  // How round the circle is once straightened, 0 (a line) to 1.
  double roundness() const { return round_; }

 private:
  static constexpr double kLeast = 0.012;       // about -38 dBFS
  static constexpr double kLiftSpeed = 0.45;    // slower than this at the end is a hand

  struct Past { double position = 0.0; double steady = 0.0; };
  const Past& ago(double samples) const {
    const auto back = std::min(static_cast<std::size_t>(samples), past_.size() - 1);
    return past_[(pastAt_ + past_.size() - 1 - back) % past_.size()];
  }

  void learnFloor(double size) { floor_ += (std::min(size, 0.1) - floor_) / (0.5 * rate_); }

  // The ellipse back to a circle: how loud each channel is and how much of one
  // is in step with the other, over the last second or so of tone.
  void straighten(double& left, double& right) {
    if (left * left + right * right > 4.0 * kLeast * kLeast && std::fabs(velocity_) > 0.3) {
      const double b = std::max(1.0 / (1.0 * rate_), 1.0 / (rate_ * 0.05 + heard_));
      heard_ += 1.0;
      ll_ += b * (left * left - ll_);
      rr_ += b * (right * right - rr_);
      lr_ += b * (left * right - lr_);
      if (++sinceFit_ >= 480 && heard_ > rate_ * 0.25 && ll_ > 0.0 && rr_ > 0.0) {
        sinceFit_ = 0;
        const double inStep = std::clamp(lr_ / std::sqrt(ll_ * rr_), -0.9, 0.9);
        round_ = std::sqrt(1.0 - inStep * inStep) * std::sqrt(std::min(ll_, rr_) / std::max(ll_, rr_));
        // A wire off, or both inputs the same: that is no circle to mend.
        if (std::fabs(inStep) < 0.7 && std::min(ll_, rr_) > 0.02 * std::max(ll_, rr_)) {
          const double louder = std::sqrt(ll_ / rr_);
          gainTo_ = louder / std::sqrt(1.0 - inStep * inStep);
          leakTo_ = lr_ / ll_;
        }
      }
    }
    // eased, so that the angle never steps
    gain_ += (gainTo_ - gain_) / (0.02 * rate_);
    leak_ += (leakTo_ - leak_) / (0.02 * rate_);
    right = (right - leak_ * left) * gain_;
  }

  double rate_ = 48000.0, hz_ = 1000.0, way_ = 1.0;
  double decay_ = 0.9998;
  double lowL_ = 0.0, lowR_ = 0.0;
  double ll_ = 0.0, rr_ = 0.0, lr_ = 0.0, heard_ = 0.0, round_ = 0.0;
  double gain_ = 1.0, gainTo_ = 1.0, leak_ = 0.0, leakTo_ = 0.0;
  int sinceFit_ = 0;
  double peak_ = 0.0, floor_ = 0.0, near_ = 0.0;
  double angle_ = 0.0;
  bool haveAngle_ = false;
  double waves_ = 0.0;
  State state_ = State::Silent;
  double position_ = 0.0, velocity_ = 0.0, steady_ = 0.0;
  int quiet_ = 0, back_ = 0;
  std::array<Past, 1440> past_ {};      // 30 ms at 48 kHz
  std::size_t pastAt_ = 0;
};

}  // namespace deckboy::vinyl
