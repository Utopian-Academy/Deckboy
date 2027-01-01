// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
// THE DJ DECKS' MIX: the crossfader's law for sound, and a three-band isolator
// EQ for each deck. SDL-free; tools/dj_mix_check.cpp tests both on sine waves.
//
// THE CROSSFADER ON SOUND. VJ mode's crossfader always mixed the picture
// only. Its sound now follows one of three laws:
//   OFF     both decks at full, whatever the fader says (every show before this)
//   SMOOTH  equal power: cos and sin of the fader, so the middle is -3 dB each
//           and the loudness stays even across the move
//   CUT     a scratch curve: both at full over most of the throw, and the far
//           deck drops to silence in the last tenth, for cuts and tricks
//
// THE ISOLATOR. Three bands split at 250 Hz and 2.5 kHz by fourth-order
// Linkwitz-Riley crossovers, each with its own gain, from KILL (silence) to
// +6 dB. A Linkwitz-Riley low and high pass sum to an all-pass, so with every
// band at 0 dB the level is exactly what went in at every frequency; the low
// band also passes through the 2.5 kHz pair's all-pass so the three stay in
// phase where they meet. A band can be killed outright, which a shelf EQ
// cannot do, and that is what a DJ mixer's isolator is for.
//
// It is idle until a band is first moved: until then nothing touches the
// sound, not even its phase. Once moved it runs until the deck's engine is
// rebuilt, so bringing a band back to 0 dB does not click.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>

namespace deckboy::core::djmix {

enum class Curve { Off = 0, Smooth = 1, Cut = 2 };

inline const char* curveName(Curve c) {
  switch (c) {
    case Curve::Smooth: return "smooth";
    case Curve::Cut: return "cut";
    default: return "off";
  }
}

inline Curve curveFromName(const std::string& s) {
  if (s == "smooth" || s == "SMOOTH") return Curve::Smooth;
  if (s == "cut" || s == "CUT") return Curve::Cut;
  return Curve::Off;
}

// The gain of deck A (side 0) or deck B (side 1) at fader position `mix`
// (0 all A, 1 all B).
inline double crossfadeGain(Curve curve, double mix, int side) {
  mix = std::clamp(mix, 0.0, 1.0);
  const double x = side == 0 ? mix : 1.0 - mix;   // how far the fader has moved AWAY from this side
  switch (curve) {
    case Curve::Smooth:
      return std::cos(x * 1.57079632679489661923);
    case Curve::Cut:
      // Full until the last tenth, then down to silence along a quarter sine.
      if (x <= 0.9) return 1.0;
      return std::cos((x - 0.9) / 0.1 * 1.57079632679489661923);
    default:
      return 1.0;
  }
}

// dB to gain, with KILL (at or below kKillDb) as silence.
inline constexpr double kKillDb = -40.0;
inline constexpr double kMaxDb = 6.0;
inline double bandGain(double db) {
  if (db <= kKillDb + 1e-9) return 0.0;
  return std::pow(10.0, std::min(db, kMaxDb) / 20.0);
}

// One second-order Butterworth section (RBJ), direct form I.
struct Biquad {
  double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
  double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  void set(bool highPass, double hz, double rate) {
    const double w = 2.0 * 3.14159265358979323846 * hz / rate;
    const double c = std::cos(w), s = std::sin(w);
    const double alpha = s / (2.0 * 0.70710678118654752440);
    const double a0 = 1.0 + alpha;
    if (highPass) {
      b0 = (1.0 + c) / 2.0 / a0;
      b1 = -(1.0 + c) / a0;
      b2 = b0;
    } else {
      b0 = (1.0 - c) / 2.0 / a0;
      b1 = (1.0 - c) / a0;
      b2 = b0;
    }
    a1 = -2.0 * c / a0;
    a2 = (1.0 - alpha) / a0;
  }
  double run(double x) {
    const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1;
    x1 = x;
    y2 = y1;
    y1 = y;
    return y;
  }
};

// A fourth-order Linkwitz-Riley filter: two identical Butterworth sections.
struct LR4 {
  Biquad a, b;
  void set(bool highPass, double hz, double rate) {
    a.set(highPass, hz, rate);
    b.set(highPass, hz, rate);
  }
  double run(double x) { return b.run(a.run(x)); }
};

inline constexpr double kLowSplitHz = 250.0;
inline constexpr double kHighSplitHz = 2500.0;
inline constexpr int kMaxChannels = 24;   // as many as a cue can have (kMaxCueAudioSources; the engine asserts it)

class Isolator {
 public:
  // Gains in dB; they take effect from the next sample, gliding over about
  // five milliseconds so a moved knob does not click.
  void setGains(double lowDb, double midDb, double highDb) {
    target_ = {bandGain(lowDb), bandGain(midDb), bandGain(highDb)};
    if (!engaged_ && (lowDb != 0.0 || midDb != 0.0 || highDb != 0.0)) engaged_ = true;
  }
  bool engaged() const { return engaged_; }

  // `samples` interleaved, `channels` of them, at `rate`. Does nothing until a
  // band has first been moved.
  template <typename Sample>
  void process(Sample* samples, std::size_t frames, int channels, double rate) {
    if (!engaged_ || channels <= 0 || rate <= 0.0) return;
    const std::size_t stride = static_cast<std::size_t>(channels);
    channels = std::min(channels, kMaxChannels);   // past that, the rest pass through
    if (rate != rate_) configure(rate);
    const double glide = 1.0 - std::exp(-1.0 / (0.005 * rate));
    for (std::size_t f = 0; f < frames; ++f) {
      for (int b = 0; b < 3; ++b) gain_[b] += (target_[b] - gain_[b]) * glide;
      for (int c = 0; c < channels; ++c) {
        Band& s = state_[static_cast<std::size_t>(c)];
        const double x = static_cast<double>(samples[f * stride + static_cast<std::size_t>(c)]);
        const double low = s.lowLp.run(x);
        const double rest = s.lowHp.run(x);
        const double mid = s.highLp.run(rest);
        const double high = s.highHp.run(rest);
        // The low band through the upper pair's all-pass (its low plus its
        // high), so all three meet in phase.
        const double lowAligned = s.alignLp.run(low) + s.alignHp.run(low);
        samples[f * stride + static_cast<std::size_t>(c)] =
          static_cast<Sample>(gain_[0] * lowAligned + gain_[1] * mid + gain_[2] * high);
      }
    }
  }

 private:
  struct Band {
    LR4 lowLp, lowHp, highLp, highHp, alignLp, alignHp;
  };
  void configure(double rate) {
    rate_ = rate;
    for (Band& s : state_) {
      s = Band {};
      s.lowLp.set(false, kLowSplitHz, rate);
      s.lowHp.set(true, kLowSplitHz, rate);
      s.highLp.set(false, kHighSplitHz, rate);
      s.highHp.set(true, kHighSplitHz, rate);
      s.alignLp.set(false, kHighSplitHz, rate);
      s.alignHp.set(true, kHighSplitHz, rate);
    }
  }
  bool engaged_ = false;
  double rate_ = 0.0;
  std::array<double, 3> target_ {1.0, 1.0, 1.0};
  std::array<double, 3> gain_ {1.0, 1.0, 1.0};
  std::array<Band, kMaxChannels> state_ {};
};

}  // namespace deckboy::core::djmix
