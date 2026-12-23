// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// platter.hpp -- a deck as a record on a platter: where the needle is, sample
// by sample, while a motor turns it, a hand holds it or a hand moves it.
//
// Platter says WHERE (seconds into the clip, for every sample of a block).
// VinylSound turns those places into sound: the clip read at any speed, both
// ways, from memory. The picture is read from the same place
// (engine/scratch_deck.hpp), so the two cannot part.
//
// SDL-free. CTest `vinyl` (tools/vinyl_check.cpp) holds the numbers.
// ============================================================================

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace deckboy::vinyl {

constexpr double kPi = 3.14159265358979323846;
// One turn of a 33 1/3 record, in seconds of sound.
constexpr double kSecondsPerTurn = 1.8;

class Platter {
 public:
  // ── any thread ────────────────────────────────────────────────────────────
  void load(double position, double length, bool loop) {
    std::lock_guard<std::mutex> lock(mutex_);
    length_ = std::max(0.0, length);
    loop_ = loop;
    pos_ = clampPos(position);
    target_ = goal_ = pos_;
    vel_ = 0.0;
    bend_ = 0.0;
    held_ = false;
  }
  void setLoop(bool loop) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (loop_ == loop) return;
    const double back = wrap(pos_) - pos_;   // under a hand it can be laps away
    pos_ += back;
    target_ += back;
    goal_ += back;
    loop_ = loop;
  }
  void setMotor(bool on) { std::lock_guard<std::mutex> lock(mutex_); motor_ = on; }
  void setSpeed(double speed) { std::lock_guard<std::mutex> lock(mutex_); speed_ = std::clamp(speed, 0.0, 10.0); }
  // Straight to `speed_`, for a deck that was already playing when the
  // platter took over: no spin-up is heard.
  void startAtSpeed() { std::lock_guard<std::mutex> lock(mutex_); vel_ = motor_ ? speed_ : 0.0; }

  // A hand on the record: it stops turning with the motor and follows the hand.
  void grab() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (held_) return;
    held_ = true;
    target_ = goal_ = pos_;
    bend_ = 0.0;
  }
  // The hand moved the record by `seconds` of sound (forwards is positive).
  // `interval` is the time since the hand's last report: the slower the
  // reports, the more they are smoothed, so a 60 Hz mouse does not buzz.
  void moveBy(double seconds, double interval) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!held_ || !std::isfinite(seconds)) return;
    goal_ += seconds;
    if (!loop_) goal_ = std::clamp(goal_, 0.0, length_);   // at either end the hand slips
    if (interval > 0.0 && interval < 0.1) {
      smooth_ += (std::clamp(interval * 0.5, 0.002, 0.010) - smooth_) * 0.25;
      reach_ = std::clamp(interval, 0.001, 0.05);
    }
    // The record is drawn along to where the hand has got to over the time
    // the hand took, rather than jumping there.
    slew_ = (goal_ - target_) / reach_;
  }
  void release() {
    std::lock_guard<std::mutex> lock(mutex_);
    held_ = false;
  }
  // The edge of the platter brushed: faster or slower for a moment, still
  // turning. `turns` is how far the edge was pushed.
  void nudge(double turns) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!held_ && std::isfinite(turns)) bend_ = std::clamp(bend_ + turns * 4.0, -0.5, 0.5);
  }
  // ── a control record (core/control_record.hpp) in place of the motor ──────
  // The clip goes where the record goes, by how far it MOVES, from wherever
  // the clip is. A hand on the screen still wins while it is there, and with
  // the motor off (PAUSE) the record turns freely and moves nothing.
  void follow(bool on) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (following_ == on) return;
    following_ = on;
    behind_ = eased_ = 0.0;
    record_ = steadyRecord_ = on ? vel_ : 0.0;
    busy_ = 1.0;
    unheard_ = 0.0;
  }
  bool follows() const { std::lock_guard<std::mutex> lock(mutex_); return following_; }
  // The input's thread, a block at a time: how far the record went since the
  // last call (seconds) and how fast it goes now (1 is 33 1/3 forwards).
  void recordMoved(double seconds, double speed) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!following_ || !std::isfinite(seconds) || !std::isfinite(speed)) return;
    if (held_ || !motor_) { unheard_ = 0.0; return; }
    behind_ += seconds * speed_;
    record_ = speed * speed_;
    unheard_ = 0.0;
  }
  void jump(double position) {
    std::lock_guard<std::mutex> lock(mutex_);
    pos_ = clampPos(position);
    target_ = goal_ = pos_;
    behind_ = 0.0;
  }

  bool loops() const { std::lock_guard<std::mutex> lock(mutex_); return loop_; }
  bool held() const { std::lock_guard<std::mutex> lock(mutex_); return held_; }
  // Where the needle is now, inside the clip.
  double position() const { std::lock_guard<std::mutex> lock(mutex_); return wrap(pos_); }
  double velocity() const { std::lock_guard<std::mutex> lock(mutex_); return vel_; }
  // Times the motor has carried a looped clip round.
  std::uint64_t laps() const { std::lock_guard<std::mutex> lock(mutex_); return laps_; }
  double length() const { std::lock_guard<std::mutex> lock(mutex_); return length_; }
  // The motor has carried it to the end (never while a hand is on it).
  bool atEnd() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return !loop_ && !held_ && motor_ && length_ > 0.0 && pos_ >= length_ - 1e-3;
  }

  // What a control record's input hands its movement to: whichever platter is
  // on it now, or none. The input's thread calls moved(); the deck puts its
  // platter on and takes it off, and neither waits for the other's life to end.
  class Lead {
   public:
    void moved(double seconds, double speed) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (platter_) platter_->recordMoved(seconds, speed);
    }
    void lead(Platter* platter) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (platter_ == platter) return;
      if (platter_) platter_->follow(false);
      platter_ = platter;
      if (platter_) platter_->follow(true);
    }
    // Off it, if it is still the one led: on a crossfade the next cue's
    // platter has the record before the last one's is put away.
    void drop(Platter* platter) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!platter || platter_ != platter) return;
      platter_->follow(false);
      platter_ = nullptr;
    }
   private:
    std::mutex mutex_;
    Platter* platter_ = nullptr;
  };

  // ── the audio thread ──────────────────────────────────────────────────────
  // The place of each of the next `count` samples, `rate` of them a second.
  void render(double* places, std::size_t count, double rate) {
    std::lock_guard<std::mutex> lock(mutex_);
    const double dt = 1.0 / rate;
    // The hand is followed by a critically damped spring: no overshoot, and
    // the steps of its reports are gone.
    const double w = 1.0 / std::max(0.001, smooth_);
    const double pull = dt / kSlipSeconds, brake = dt / kBrakeSeconds;
    const double bendFade = std::exp(-dt / 0.12);
    for (std::size_t i = 0; i < count; ++i) {
      if (held_) {
        if (target_ != goal_) {
          const double left = goal_ - target_;
          const double move = slew_ * dt;
          target_ = std::fabs(move) >= std::fabs(left) || move * left <= 0.0 ? goal_ : target_ + move;
        }
        const double accel = w * w * (target_ - pos_) - 2.0 * w * vel_;
        vel_ += accel * dt;
        behind_ = 0.0;
      } else if (following_ && motor_) {
        // Its SPEED is used at once and its place caught up with gently: the
        // blocks come when the input's thread gets to run, a millisecond early
        // or late, and chasing each one would make a steady record warble.
        // Gently means about a second while it turns steadily, and
        // twenty milliseconds while a hand is at work on it.
        steadyRecord_ += (record_ - steadyRecord_) * dt / 0.05;
        const double change = std::fabs(record_ - steadyRecord_);
        busy_ = std::max(std::min(1.0, change / 0.08), busy_ - dt / 0.25);
        // The input gone quiet altogether (a cable, a card): on as it was.
        unheard_ += dt;
        if (unheard_ < 0.1) behind_ -= vel_ * dt;
        else behind_ = eased_ = 0.0;
        eased_ += (behind_ - eased_) * dt / 0.05;
        double want = 0.0;
        if (std::fabs(record_) < 0.002) {   // stopped: to its place, and silence there
          want = std::fabs(behind_) < 0.0002 ? 0.0 : behind_ / 0.02;
        } else {
          const double speed = record_ + (steadyRecord_ - record_) * (1.0 - busy_);
          want = speed + eased_ / 1.0 * (1.0 - busy_) + behind_ / 0.02 * busy_;
        }
        vel_ += (want - vel_) * std::min(1.0, dt / 0.001);
      } else {
        const double want = motor_ ? speed_ * (1.0 + bend_) : 0.0;
        // A record on a slipmat is dragged at a steady rate, however far off
        // the platter's speed it is: let go gently it catches up at once, and
        // thrown backwards it spins on before it turns round.
        vel_ += std::clamp(want - vel_, -(motor_ ? pull : brake), motor_ ? pull : brake);
        bend_ = std::fabs(bend_) < 1e-4 ? 0.0 : bend_ * bendFade;
      }
      pos_ += vel_ * dt;
      if (!loop_) {
        if (pos_ < 0.0) { pos_ = 0.0; vel_ = std::max(0.0, vel_); }
        if (pos_ > length_) { pos_ = length_; vel_ = std::min(0.0, vel_); }
        // Past either end the record turns on alone; turned back, it is at once in the clip.
        if (following_ && (pos_ <= 0.0 || pos_ >= length_)) behind_ = std::clamp(behind_, -0.02, 0.02);
      } else if (!held_ && length_ > 0.0 && (pos_ >= length_ || pos_ < 0.0)) {
        if (pos_ >= length_ && vel_ > 0.0) ++laps_;
        pos_ = wrap(pos_);
        target_ = goal_ = pos_;
      }
      // PLAYING STRAIGHT, land on whole samples: at exactly 1x a place that
      // falls between two samples would be interpolated for ever, and lose a
      // little treble for it. Half a sample at most, taken over many.
      if (!held_ && vel_ == 1.0) {
        const double at = pos_ * rate;
        pos_ += std::clamp((std::round(at) - at) * 0.002, -0.0005, 0.0005) * dt;
        if (std::fabs(std::round(at) - at) < 1e-3) pos_ = std::round(pos_ * rate) * dt;
      }
      places[i] = wrap(pos_);
    }
  }

 private:
  static constexpr double kSlipSeconds = 0.10;    // from still to 1x, let go
  static constexpr double kBrakeSeconds = 0.18;   // PAUSE: from 1x to still

  double clampPos(double p) const {
    if (!std::isfinite(p)) return 0.0;
    return loop_ && length_ > 0.0 ? wrap(p) : std::clamp(p, 0.0, length_);
  }
  double wrap(double p) const {
    if (!loop_ || length_ <= 0.0) return p;
    p = std::fmod(p, length_);
    return p < 0.0 ? p + length_ : p;
  }

  mutable std::mutex mutex_;
  double length_ = 0.0;
  bool loop_ = false;
  bool motor_ = false;
  double speed_ = 1.0;
  double pos_ = 0.0;      // while a hand is on a looped clip, not wrapped
  double vel_ = 0.0;      // seconds of clip a second
  bool held_ = false;
  double goal_ = 0.0;     // where the hand has the record
  double target_ = 0.0;   // on its way there
  double slew_ = 0.0;
  double reach_ = 0.016;  // the time between the hand's reports
  double smooth_ = 0.008; // the spring's time, from the same
  double bend_ = 0.0;
  bool following_ = false;
  double behind_ = 0.0;        // how far the clip is behind the record
  double eased_ = 0.0;         // the same, with the comings and goings of blocks smoothed out
  double record_ = 0.0;        // the record's speed, as last heard
  double steadyRecord_ = 0.0;  // and over the last twentieth of a second
  double unheard_ = 0.0;       // seconds since the record was last heard from
  double busy_ = 1.0;          // 1 while a hand is at work, 0 on a steady record
  std::uint64_t laps_ = 0;
};

// ── the sound at those places ───────────────────────────────────────────────
//
// A 32-tap windowed sinc, read between its phases. Going faster than the clip
// was recorded, sound above half the new rate has nowhere to go and would fold
// back as whistles, so the filter closes as the speed rises.
class VinylSound {
 public:
  VinylSound() {
    for (std::size_t b = 0; b < kCutoffs.size(); ++b) buildBank(banks_[b], kCutoffs[b]);
  }

  // `pcm`: interleaved stereo, `frames` of them at `rate`. `places`: seconds.
  void render(const std::int16_t* pcm, std::size_t frames, double rate, const double* places,
              std::size_t count, bool loop, std::int16_t* out) {
    for (std::size_t i = 0; i < count; ++i) {
      const double at = places[i] * rate;
      double step = at - last_;
      if (loop && std::fabs(step) > static_cast<double>(frames) * 0.5) {
        step -= std::copysign(static_cast<double>(frames), step);
      }
      const bool jumped = primed_ && std::fabs(step) > 64.0;
      if (!primed_ || jumped) step = primed_ ? step_ : 0.0;   // a jump is not a speed
      primed_ = true;
      last_ = at;
      step_ += (step - step_) * 0.05;
      const double speed = std::fabs(step_);
      // A STOPPED RECORD IS SILENT, not a held sample: that is a steady push
      // on the speaker. Real grooves fade as they slow, too.
      const double level = std::min(1.0, speed / 0.04);
      level_ += (level - level_) * 0.02;
      if (level_ < 1e-4 || frames == 0) {
        put(&out[i * 2], 0.0, 0.0, jumped);
        continue;
      }
      const double whole = std::floor(at);
      const double frac = at - whole;
      const auto base = static_cast<std::ptrdiff_t>(whole);
      if (frac == 0.0 && speed > 0.999 && speed < 1.001 && level_ > 0.9999) {
        const std::ptrdiff_t k = index(base, frames, loop);   // the clip's own samples
        put(&out[i * 2], k < 0 ? 0.0 : pcm[k * 2], k < 0 ? 0.0 : pcm[k * 2 + 1], jumped);
        continue;
      }
      std::size_t b = 0;
      while (b + 1 < kCutoffs.size() && speed * kCutoffs[b] > 1.02) ++b;
      const double phase = frac * kPhases;
      const auto p0 = std::min<std::size_t>(static_cast<std::size_t>(phase), kPhases - 1);
      const double mix = phase - static_cast<double>(p0);
      const float* h0 = &banks_[b][p0 * kTaps];
      const float* h1 = h0 + kTaps;
      double left = 0.0, right = 0.0;
      for (int t = 0; t < kTaps; ++t) {
        const std::ptrdiff_t k = index(base - kTaps / 2 + 1 + t, frames, loop);
        if (k < 0) continue;
        const double h = h0[t] + (h1[t] - h0[t]) * mix;
        left += h * pcm[k * 2];
        right += h * pcm[k * 2 + 1];
      }
      put(&out[i * 2], left * level_, right * level_, jumped);
    }
  }

  void reset() { primed_ = false; step_ = 0.0; level_ = 0.0; step0_ = step1_ = 0.0; }
  // A deck already playing: the first sample at full level, not faded in.
  void startPlaying(double place, double rate, double speed) {
    primed_ = true;
    last_ = place * rate - speed;
    step_ = speed;
    level_ = std::min(1.0, std::fabs(speed) / 0.04);
  }

 private:
  static constexpr int kTaps = 32;
  static constexpr std::size_t kPhases = 256;
  static constexpr std::array<double, 7> kCutoffs {1.0, 0.75, 0.55, 0.4, 0.28, 0.18, 0.1};

  // A JUMP would be a click: the sound steps from one place's wave to
  // another's. The step is laid over the new sound and dies away in 3 ms.
  void put(std::int16_t* out, double left, double right, bool jumped) {
    if (jumped) {
      step0_ = last0_ - left;
      step1_ = last1_ - right;
    }
    if (step0_ != 0.0 || step1_ != 0.0) {
      left += step0_;
      right += step1_;
      step0_ = std::fabs(step0_) < 0.5 ? 0.0 : step0_ * 0.98;
      step1_ = std::fabs(step1_) < 0.5 ? 0.0 : step1_ * 0.98;
    }
    last0_ = left;
    last1_ = right;
    out[0] = quantise(left);
    out[1] = quantise(right);
  }
  static std::int16_t quantise(double v) {
    return static_cast<std::int16_t>(std::clamp(std::lround(v), -32768L, 32767L));
  }
  static std::ptrdiff_t index(std::ptrdiff_t k, std::size_t frames, bool loop) {
    const auto n = static_cast<std::ptrdiff_t>(frames);
    if (k >= 0 && k < n) return k;
    if (!loop || n == 0) return -1;
    k %= n;
    return k < 0 ? k + n : k;
  }
  static void buildBank(std::vector<float>& bank, double cutoff) {
    // One phase more than there are, so the last blends into the next sample.
    bank.resize((kPhases + 1) * kTaps);
    const double fc = cutoff * 0.96;
    for (std::size_t p = 0; p <= kPhases; ++p) {
      double sum = 0.0;
      std::array<double, kTaps> h {};
      for (int t = 0; t < kTaps; ++t) {
        const double x = static_cast<double>(t - kTaps / 2 + 1) - static_cast<double>(p) / kPhases;
        const double s = std::fabs(x) < 1e-9 ? fc : std::sin(kPi * fc * x) / (kPi * x);
        const double u = std::clamp(x / (kTaps / 2), -1.0, 1.0);
        const double window = 0.42 + 0.5 * std::cos(kPi * u) + 0.08 * std::cos(2.0 * kPi * u);
        h[static_cast<std::size_t>(t)] = s * window;
        sum += h[static_cast<std::size_t>(t)];
      }
      for (int t = 0; t < kTaps; ++t) {
        bank[p * kTaps + static_cast<std::size_t>(t)] = static_cast<float>(h[static_cast<std::size_t>(t)] / sum);
      }
    }
  }

  std::array<std::vector<float>, kCutoffs.size()> banks_;
  bool primed_ = false;
  double last_ = 0.0;
  double step_ = 0.0;
  double level_ = 0.0;
  double last0_ = 0.0, last1_ = 0.0;   // the sample before, and what is left of a jump's step
  double step0_ = 0.0, step1_ = 0.0;
};

}  // namespace deckboy::vinyl
