// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// The DJ decks' mix (native/core/dj_mix.hpp): the crossfader's laws for
// sound, and the isolator on sine waves at 60 Hz, 1 kHz and 8 kHz: flat when
// every band is at 0 dB, each band killed on its own, a band boosted, and
// nothing touched at all before a band is first moved.
#include "core/dj_mix.hpp"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {
int failures = 0;
constexpr double kRate = 48000.0;

void check(bool ok, const char* what, double got = 0.0) {
  std::printf("  %-64s %s", what, ok ? "ok" : "FAIL");
  if (!ok) std::printf("  (got %.3f)", got);
  std::printf("\n");
  if (!ok) ++failures;
}

// The level, in dB, of a sine at `hz` after the isolator at the given gains,
// measured over the second half second (after the filters and the glide settle).
double levelDb(double hz, double lowDb, double midDb, double highDb, int channels = 2) {
  deckboy::core::djmix::Isolator iso;
  iso.setGains(lowDb, midDb, highDb);
  const std::size_t frames = static_cast<std::size_t>(kRate);
  std::vector<float> buf(frames * static_cast<std::size_t>(channels));
  for (std::size_t f = 0; f < frames; ++f)
    for (int c = 0; c < channels; ++c)
      buf[f * static_cast<std::size_t>(channels) + static_cast<std::size_t>(c)] =
        static_cast<float>(0.5 * std::sin(2.0 * 3.14159265358979323846 * hz * static_cast<double>(f) / kRate));
  // In blocks, as the engine hands them over.
  for (std::size_t at = 0; at < frames; at += 1024) {
    const std::size_t n = std::min<std::size_t>(1024, frames - at);
    iso.process(buf.data() + at * static_cast<std::size_t>(channels), n, channels, kRate);
  }
  double sum = 0.0;
  std::size_t count = 0;
  for (std::size_t f = frames / 2; f < frames; ++f) {
    const double v = buf[f * static_cast<std::size_t>(channels) + static_cast<std::size_t>(channels - 1)];
    sum += v * v;
    ++count;
  }
  const double rms = std::sqrt(sum / static_cast<double>(count));
  return 20.0 * std::log10(std::max(rms, 1e-12) / (0.5 / std::sqrt(2.0)));
}
}  // namespace

int main() {
  using namespace deckboy::core::djmix;
  std::printf("dj mix\n");

  check(crossfadeGain(Curve::Off, 1.0, 0) == 1.0 && crossfadeGain(Curve::Off, 0.0, 1) == 1.0,
        "off: both decks at full wherever the fader is");
  check(std::fabs(crossfadeGain(Curve::Smooth, 0.5, 0) - std::sqrt(0.5)) < 1e-9 &&
          std::fabs(crossfadeGain(Curve::Smooth, 0.5, 1) - std::sqrt(0.5)) < 1e-9,
        "smooth: -3 dB each in the middle", crossfadeGain(Curve::Smooth, 0.5, 0));
  {
    bool even = true;
    for (double m = 0.0; m <= 1.0001; m += 0.05) {
      const double a = crossfadeGain(Curve::Smooth, m, 0), b = crossfadeGain(Curve::Smooth, m, 1);
      if (std::fabs(a * a + b * b - 1.0) > 1e-9) even = false;
    }
    check(even, "smooth: the power stays even across the whole throw");
  }
  check(crossfadeGain(Curve::Smooth, 0.0, 1) < 1e-9 && crossfadeGain(Curve::Smooth, 1.0, 0) < 1e-9,
        "smooth: the far deck is silent at each end");
  check(crossfadeGain(Curve::Cut, 0.5, 0) == 1.0 && crossfadeGain(Curve::Cut, 0.85, 0) == 1.0,
        "cut: both at full through most of the throw");
  check(crossfadeGain(Curve::Cut, 1.0, 0) < 1e-9 && crossfadeGain(Curve::Cut, 0.0, 1) < 1e-9,
        "cut: the far deck is silent at each end");
  check(curveFromName("smooth") == Curve::Smooth && curveFromName("CUT") == Curve::Cut &&
          curveFromName("anything") == Curve::Off,
        "curve names read back");

  for (double hz : {60.0, 1000.0, 8000.0}) {
    char what[96];
    const double flat = levelDb(hz, 0.0, 0.0, 0.0);
    std::snprintf(what, sizeof what, "untouched: %g Hz passes as it came", hz);
    check(std::fabs(flat) < 0.01, what, flat);
  }
  {
    // Engaged and brought back to flat: every frequency at 0 dB within 0.1.
    bool flat = true;
    double worst = 0.0;
    for (double hz : {40.0, 120.0, 250.0, 500.0, 1000.0, 2500.0, 5000.0, 12000.0}) {
      Isolator iso;
      iso.setGains(-10.0, 0.0, 0.0);
      iso.setGains(0.0, 0.0, 0.0);
      std::vector<float> buf(48000 * 2);
      for (std::size_t f = 0; f < 48000; ++f)
        buf[f * 2] = buf[f * 2 + 1] =
          static_cast<float>(0.5 * std::sin(2.0 * 3.14159265358979323846 * hz * static_cast<double>(f) / kRate));
      iso.process(buf.data(), 48000, 2, kRate);
      double sum = 0.0;
      for (std::size_t f = 24000; f < 48000; ++f) sum += static_cast<double>(buf[f * 2]) * buf[f * 2];
      const double db = 20.0 * std::log10(std::sqrt(sum / 24000.0) / (0.5 / std::sqrt(2.0)));
      worst = std::max(worst, std::fabs(db));
      if (std::fabs(db) > 0.1) flat = false;
    }
    check(flat, "engaged and back at 0 dB: flat from 40 Hz to 12 kHz", worst);
  }
  check(levelDb(60.0, kKillDb, 0.0, 0.0) < -30.0, "bass KILL: 60 Hz gone", levelDb(60.0, kKillDb, 0.0, 0.0));
  check(std::fabs(levelDb(1000.0, kKillDb, 0.0, 0.0)) < 1.0, "bass KILL: 1 kHz stays", levelDb(1000.0, kKillDb, 0.0, 0.0));
  check(std::fabs(levelDb(8000.0, kKillDb, 0.0, 0.0)) < 1.0, "bass KILL: 8 kHz stays", levelDb(8000.0, kKillDb, 0.0, 0.0));
  check(levelDb(1000.0, 0.0, kKillDb, 0.0) < -25.0, "mid KILL: 1 kHz gone", levelDb(1000.0, 0.0, kKillDb, 0.0));
  check(std::fabs(levelDb(60.0, 0.0, kKillDb, 0.0)) < 1.0, "mid KILL: 60 Hz stays", levelDb(60.0, 0.0, kKillDb, 0.0));
  check(levelDb(8000.0, 0.0, 0.0, kKillDb) < -30.0, "treble KILL: 8 kHz gone", levelDb(8000.0, 0.0, 0.0, kKillDb));
  check(std::fabs(levelDb(60.0, 0.0, 0.0, kKillDb)) < 1.0, "treble KILL: 60 Hz stays", levelDb(60.0, 0.0, 0.0, kKillDb));
  check(std::fabs(levelDb(60.0, 6.0, 0.0, 0.0) - 6.0) < 0.5, "bass +6 dB: 60 Hz up 6 dB", levelDb(60.0, 6.0, 0.0, 0.0));
  check(std::fabs(levelDb(8000.0, 0.0, 0.0, -6.0) + 6.0) < 0.5, "treble -6 dB: 8 kHz down 6 dB", levelDb(8000.0, 0.0, 0.0, -6.0));
  check(levelDb(60.0, kKillDb, 0.0, 0.0, 6) < -30.0, "six channels: the last one is filtered too", levelDb(60.0, kKillDb, 0.0, 0.0, 6));
  check(levelDb(60.0, kKillDb, 0.0, 0.0, 24) < -30.0, "twenty-four channels: the last one is filtered too", levelDb(60.0, kKillDb, 0.0, 0.0, 24));

  std::printf("%s\n", failures == 0 ? "all dj mix checks pass" : "DJ MIX CHECKS FAILED");
  return failures == 0 ? 0 : 1;
}
