// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// The tempo finder (native/core/tempo_detect.hpp) on made-up tracks whose
// tempo and first beat are known: a kick on every beat, a hat on every
// off-beat, a snare on 2 and 4, a held bass note, noise under all of it, and a
// silent lead-in before the first beat. Then the cases that must NOT find a
// tempo: silence and plain noise. And syncSpeed's octave folding.
#include "core/tempo_detect.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace {
int failures = 0;

void check(bool ok, const char* what, double got = 0.0, double want = 0.0) {
  std::printf("  %-64s %s", what, ok ? "ok" : "FAIL");
  if (!ok) std::printf("  (got %.3f, want %.3f)", got, want);
  std::printf("\n");
  if (!ok) ++failures;
}

constexpr int kRate = 11025;
constexpr double kPi = 3.14159265358979323846;

// A track: `seconds` long, beats from `firstBeat` at `bpm`.
std::vector<float> track(double bpm, double seconds, double firstBeat, bool busy, unsigned seed) {
  std::vector<float> out(static_cast<std::size_t>(seconds * kRate), 0.0f);
  std::mt19937 rng(seed);
  // Noise from mt19937's raw output (fixed by the standard), not from a
  // distribution, which each standard library makes its own way: the same
  // track on every compiler. Four uniforms summed are near enough a bell.
  auto noise = [](std::mt19937& r) {
    float sum = 0.0f;
    for (int i = 0; i < 4; ++i) sum += static_cast<float>(r() >> 8) / 16777216.0f - 0.5f;
    return sum * 1.7f;
  };
  const double beat = 60.0 / bpm;
  auto add = [&](double at, double len, auto voice) {
    const std::size_t a = static_cast<std::size_t>(at * kRate);
    const std::size_t n = static_cast<std::size_t>(len * kRate);
    for (std::size_t i = 0; i < n && a + i < out.size(); ++i) out[a + i] += voice(static_cast<double>(i) / kRate);
  };
  int index = 0;
  for (double t = firstBeat; t < seconds; t += beat, ++index) {
    // Kick: a falling sine with a click on top.
    add(t, 0.25, [&](double x) {
      return static_cast<float>(0.8 * std::exp(-x * 18.0) * std::sin(2 * kPi * (55.0 + 90.0 * std::exp(-x * 40.0)) * x));
    });
    if (!busy) continue;
    // Hat on the off-beat, quieter.
    add(t + beat / 2.0, 0.05, [&](double x) {
      return 0.15f * static_cast<float>(std::exp(-x * 80.0)) * noise(rng);
    });
    // Snare on 2 and 4.
    if (index % 2 == 1) {
      add(t, 0.15, [&](double x) {
        return 0.35f * static_cast<float>(std::exp(-x * 30.0)) * noise(rng);
      });
    }
  }
  if (busy) {
    // A held bass note that changes every two bars, and noise under it all.
    for (std::size_t i = 0; i < out.size(); ++i) {
      const double t = static_cast<double>(i) / kRate;
      const int bar = static_cast<int>(t / (beat * 8.0));
      const double f = (bar % 2 == 0) ? 41.2 : 49.0;
      if (t >= firstBeat) out[i] += static_cast<float>(0.25 * std::sin(2 * kPi * f * t));
      out[i] += 0.02f * noise(rng);
    }
  }
  return out;
}

void tempoCase(const char* name, double bpm, double firstBeat, bool busy, double seconds = 90.0,
               deckboy::core::tempo::Options opt = {}) {
  const auto t = track(bpm, seconds, firstBeat, busy, static_cast<unsigned>(bpm * 100));
  const auto e = deckboy::core::tempo::estimate(t.data(), t.size(), kRate, opt);
  char what[160];
  std::snprintf(what, sizeof what, "%s: %.2f BPM found within 0.1", name, bpm);
  check(std::fabs(e.bpm - bpm) <= 0.1, what, e.bpm, bpm);
  std::snprintf(what, sizeof what, "%s: first beat at %.3f s within 25 ms", name, firstBeat);
  // The first beat may be reported a whole beat early or late only if the
  // lead-in is silent: it is not, here, so the phase must be the first beat.
  check(std::fabs(e.firstBeatSeconds - firstBeat) <= 0.025, what, e.firstBeatSeconds, firstBeat);
  std::snprintf(what, sizeof what, "%s: confident (above 0.5)", name);
  check(e.confidence > 0.5, what, e.confidence, 0.5);
}
}  // namespace

int main() {
  using namespace deckboy::core::tempo;
  std::printf("tempo detection\n");
  tempoCase("kicks only, 120", 120.0, 0.0, false);
  tempoCase("full beat, 128", 128.0, 0.437, true);
  tempoCase("full beat, 100", 100.0, 1.25, true);
  // A kick on every beat at 174 with the snare on every other one is also a
  // track at 87: the sound alone cannot say which. The default range calls
  // it 87, as most DJ software does; a range that starts above 87 calls it 174.
  {
    const auto t = track(174.0, 90.0, 0.2, true, 17400);
    const auto e = estimate(t.data(), t.size(), kRate);
    check(std::fabs(e.bpm - 174.0) <= 0.1 || std::fabs(e.bpm - 87.0) <= 0.05,
          "full beat, 174: found as 174 or as its half, 87", e.bpm, 87.0);
  }
  tempoCase("full beat, 174 in a 100-200 range", 174.0, 0.2, true, 90.0, Options {100.0, 200.0, 140.0});
  tempoCase("full beat, 93.5", 93.5, 0.61, true);
  tempoCase("full beat, 140, 30 s", 140.0, 0.05, true, 30.0);

  {
    std::vector<float> silence(kRate * 30, 0.0f);
    const auto e = estimate(silence.data(), silence.size(), kRate);
    check(e.bpm == 0.0, "silence: no tempo", e.bpm, 0.0);
  }
  // Plain noise, forty different ones. Made with mt19937's raw output, which
  // the standard fixes, not a distribution, which each library makes its own
  // way: MSVC's normal_distribution once gave a noise this check passed on
  // Linux a tempo.
  {
    int found = 0;
    double worst = 0.0;
    for (unsigned seed = 1; seed <= 40; ++seed) {
      std::mt19937 rng(seed);
      std::vector<float> hiss(kRate * 30);
      for (float& s : hiss) s = 0.6f * (static_cast<float>(rng() >> 8) / 16777216.0f - 0.5f);
      const auto e = estimate(hiss.data(), hiss.size(), kRate);
      if (e.bpm != 0.0) ++found;
      worst = std::max(worst, e.confidence);
    }
    check(found == 0, "plain noise, forty kinds: no tempo in any", found, 0.0);
  }
  {
    const auto t = track(128.0, 5.0, 0.0, true, 1);
    const auto e = estimate(t.data(), t.size(), kRate);
    check(e.bpm == 0.0, "five seconds: too short to say", e.bpm, 0.0);
  }

  check(std::fabs(syncSpeed(126.0, 128.0) - 128.0 / 126.0) < 1e-9, "sync 126 to 128 plays 1.6% faster", syncSpeed(126.0, 128.0), 128.0 / 126.0);
  check(std::fabs(syncSpeed(87.0, 174.0) - 1.0) < 1e-9, "sync 87 to 174 plays at normal speed", syncSpeed(87.0, 174.0), 1.0);
  check(std::fabs(syncSpeed(140.0, 70.0) - 1.0) < 1e-9, "sync 140 to 70 plays at normal speed", syncSpeed(140.0, 70.0), 1.0);
  check(syncSpeed(0.0, 128.0) == 1.0, "no tempo found: normal speed", syncSpeed(0.0, 128.0), 1.0);

  // Beat-aligned starts: 120 BPM (half a second a beat), first beat at 0.25 s.
  {
    auto same = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    double v = beatAlignedStart(0.25, 120.0, 0.0, 30.0, 0);
    check(same(v, 0.25), "from the top, on the bar line: its first beat", v, 0.25);
    v = beatAlignedStart(0.25, 120.0, 0.0, 30.0, 2);
    check(same(v, 1.25), "on the desk's third beat: its own third beat", v, 1.25);
    v = beatAlignedStart(0.25, 120.0, 3.0, 30.0, 0);
    check(same(v, 1.25), "in point at 3 s: the next bar line after it, 4.25 s", v, 1.25);
    v = beatAlignedStart(0.25, 120.0, 3.0, 30.0, 1);
    check(same(v, 1.75), "in point at 3 s, beat 2: 4.75 s", v, 1.75);
    v = beatAlignedStart(2.0, 120.0, 0.5, 30.0, 0);
    check(same(v, 1.5), "in point before the first beat: the first beat", v, 1.5);
    v = beatAlignedStart(0.25, 120.0, 0.0, 30.0, 0, 0.02);
    check(same(v, 0.27), "a take 20 ms late starts 20 ms further on", v, 0.27);
    v = beatAlignedStart(0.25, 120.0, 0.0, 1.0, 3);
    check(v < 0.0, "no such beat before the out point: not aligned", v, -1.0);
    v = beatAlignedStart(0.25, 0.0, 0.0, 30.0, 0);
    check(v < 0.0, "no tempo: not aligned", v, -1.0);
    v = beatAlignedStart(0.25, 120.0, 0.0, 30.0, 6);
    check(same(v, 1.25), "beat 6 of the bar counts as 2 (the third)", v, 1.25);
  }

  std::printf("%s\n", failures == 0 ? "all tempo checks pass" : "TEMPO CHECKS FAILED");
  return failures == 0 ? 0 : 1;
}
