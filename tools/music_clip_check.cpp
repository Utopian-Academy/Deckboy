// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// music_clip_check -- the clip editor's sums (native/core/music_clip.hpp) on
// sounds whose every note is known: a take of struck notes, soft and loud,
// over room noise; where its notes are found, the stretch each one gets, and
// how loud each is to the ear.
//
// Optional: music_clip_check <file.f32 mono 22050 Hz> <onsets in seconds...>
// checks a real take the same way.

#include "core/music_clip.hpp"
#include "core/music_engine.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using namespace deckboy::music;

static int failures = 0;
#define CHECK(cond, ...)                         \
  do {                                           \
    if (!(cond)) {                               \
      std::printf("FAIL %s:%d ", __FILE__, __LINE__); \
      std::printf(__VA_ARGS__);                  \
      std::printf("\n");                         \
      ++failures;                                \
    }                                            \
  } while (0)

// A struck note: a sine that hits at once and dies away.
static void strike(std::vector<float>& m, int rate, double at, double hz, double amp, double decay) {
  const std::size_t a = static_cast<std::size_t>(at * rate);
  for (std::size_t i = a; i < m.size(); ++i) {
    const double t = static_cast<double>(i - a) / rate;
    const double env = std::exp(-t / decay);
    if (env < 1e-4) break;
    m[i] += static_cast<float>(amp * env * std::sin(2.0 * 3.141592653589793 * hz * t));
  }
}

static bool near(const std::vector<double>& got, double want, double tol) {
  for (double g : got) {
    if (std::fabs(g - want) <= tol) return true;
  }
  return false;
}

int main(int argc, char** argv) {
  const int rate = 22050;
  // -- a take: eight notes, loud and soft, close and far apart, over noise --
  std::vector<float> m(static_cast<std::size_t>(rate * 6.0), 0.0f);
  std::mt19937 rng(7);
  std::normal_distribution<float> noise(0.0f, 0.002f);
  for (float& v : m) v = noise(rng);
  const double at[8] = {0.30, 0.80, 1.05, 1.90, 2.60, 3.20, 4.10, 5.00};
  const double amp[8] = {0.8, 0.5, 0.6, 0.12, 0.9, 0.08, 0.4, 0.7};
  const double hz[8] = {440, 494, 523, 587, 659, 698, 784, 880};
  for (int i = 0; i < 8; ++i) strike(m, rate, at[i], hz[i], amp[i], 0.18);

  // Found at the middle sensitivity: every note, within 10 ms, nothing else.
  const std::vector<double> on = findOnsets(m, rate, 0.0, 6.0, 0.6);
  for (int i = 0; i < 8; ++i) CHECK(near(on, at[i], 0.010), "note %d at %.3f not found", i, at[i]);
  CHECK(on.size() == 8, "found %zu onsets, want 8", on.size());
  // Less sensitive: the two soft notes (0.12, 0.08) are passed over, the loud ones are not.
  const std::vector<double> hard = findOnsets(m, rate, 0.0, 6.0, 0.0);
  CHECK(near(hard, 0.30, 0.01) && near(hard, 2.60, 0.01), "the loud notes are lost at sensitivity 0");
  CHECK(hard.size() < on.size(), "sensitivity 0 found %zu, as many as 0.6 (%zu)", hard.size(), on.size());
  // A window finds only what is in it.
  const std::vector<double> part = findOnsets(m, rate, 1.5, 3.0, 0.6);
  CHECK(part.size() == 2 && near(part, 1.90, 0.01) && near(part, 2.60, 0.01), "a window found %zu", part.size());
  // Silence finds nothing.
  const std::vector<float> silent(static_cast<std::size_t>(rate), 0.0f);
  CHECK(findOnsets(silent, rate, 0.0, 1.0, 1.0).empty(), "silence has onsets");

  // -- the stretches: in order, apart, each ending before the next hit -------
  const std::vector<SliceSpan> sp = sliceSpans(m, rate, on, 6.0, kMaxInstrumentSeconds);
  CHECK(sp.size() == on.size(), "%zu stretches for %zu onsets", sp.size(), on.size());
  for (std::size_t i = 0; i < sp.size(); ++i) {
    CHECK(sp[i].start < sp[i].hit && sp[i].hit < sp[i].end, "stretch %zu out of order", i);
    CHECK(sp[i].hit - sp[i].start <= 0.0101, "stretch %zu starts %.3f before its hit", i, sp[i].hit - sp[i].start);
    if (i + 1 < sp.size()) CHECK(sp[i].end < sp[i + 1].hit - 0.01, "stretch %zu runs into the next hit", i);
  }
  // A note with room after it ends where it has died away (36 dB, 0.18 s
  // decay: about 0.75 s), not at the next note 0.9 s later.
  CHECK(sp[3].end - sp[3].hit < 0.85 && sp[3].end - sp[3].hit > 0.6, "a long gap's stretch is %.3f s", sp[3].end - sp[3].hit);
  // At most maxLen.
  for (const SliceSpan& s : sliceSpans(m, rate, {0.30}, 6.0, 0.2)) CHECK(s.end - s.start <= 0.2001, "longer than maxLen");

  // -- loudness: a sine at -6 dBFS peak reads about -9 dB (RMS) ------------
  std::vector<float> st(static_cast<std::size_t>(48000) * 2);
  for (std::size_t i = 0; i < st.size() / 2; ++i) st[i * 2] = st[i * 2 + 1] = static_cast<float>(0.5 * std::sin(2.0 * 3.141592653589793 * 1000.0 * i / 48000.0));
  const double l1k = loudnessDb(st, 48000, 0.1, 0.5);
  CHECK(std::fabs(l1k - (-3.0 - 6.0 + 3.0 + 0.6)) < 1.0, "1 kHz at half scale reads %.2f dB", l1k);   // two channels add 3 dB, the curve ~0.7 dB
  // High notes are weighted up, the lowest down.
  std::vector<float> lowS(st.size()), highS(st.size());
  for (std::size_t i = 0; i < st.size() / 2; ++i) {
    lowS[i * 2] = lowS[i * 2 + 1] = static_cast<float>(0.5 * std::sin(2.0 * 3.141592653589793 * 30.0 * i / 48000.0));
    highS[i * 2] = highS[i * 2 + 1] = static_cast<float>(0.5 * std::sin(2.0 * 3.141592653589793 * 5000.0 * i / 48000.0));
  }
  CHECK(loudnessDb(highS, 48000, 0.1, 0.5) > l1k + 2.5, "5 kHz is not heard louder than 1 kHz");
  CHECK(loudnessDb(lowS, 48000, 0.1, 0.5) < l1k - 1.5, "30 Hz is not heard quieter than 1 kHz");
  CHECK(loudnessDb(st, 48000, 5.0, 0.5) == -120.0, "past the end is not silent");

  // -- levels -----------------------------------------------------------------
  CHECK(levelFor(-12.0, -18.0).vol == 32 && levelFor(-12.0, -18.0).amp == 100, "6 dB down is not half volume");
  CHECK(levelFor(-18.0, -18.0).vol == 64, "on target is not full volume");
  CHECK(levelFor(-24.0, -18.0).vol == 64 && levelFor(-24.0, -18.0).amp == 200, "6 dB up is not 200%%");
  CHECK(levelFor(-40.0, -18.0).amp == 200, "a quiet clip goes past 200%%");
  CHECK(levelFor(0.0, -100.0).vol == 1, "a level of 0 would be silence");

  // -- the overview ------------------------------------------------------------
  ClipOverview o;
  o.rate = rate;
  o.mono = m;
  buildPeaks(o);
  CHECK(std::fabs(o.seconds - 6.0) < 0.001, "overview is %.3f s", o.seconds);
  float lo = 0, hi = 0;
  o.range(2.60, 2.62, lo, hi);
  CHECK(hi > 0.8f && lo < -0.8f, "the waveform at a loud hit is %.2f..%.2f", lo, hi);
  o.range(5.9, 5.95, lo, hi);
  CHECK(hi < 0.05f, "the waveform in the noise is %.3f", hi);

  // -- a real take, when given --------------------------------------------------
  if (argc > 2) {
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
    std::vector<float> real(b.size() / 4);
    std::memcpy(real.data(), b.data(), real.size() * 4);
    const std::vector<double> got = findOnsets(real, rate, 0.0, real.size() / static_cast<double>(rate), 0.6);
    std::printf("found:");
    for (double g : got) std::printf(" %.3f", g);
    std::printf("\n");
    for (int i = 2; i < argc; ++i) {
      const double want = std::atof(argv[i]);
      CHECK(near(got, want, 0.02), "the take's onset at %.3f not found", want);
    }
  }

  if (failures) {
    std::printf("music_clip_check: %d failed\n", failures);
    return 1;
  }
  std::printf("music_clip_check: all passed (%zu onsets found in the take)\n", on.size());
  return 0;
}
