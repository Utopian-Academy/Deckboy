// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// music_clip.hpp -- PREPARING CLIPS for the music tracker: the whole of a file
// seen at once, the notes and hits found in it, a stretch for each, and how
// loud each one is to the ear.
//
// Big Tex 2026-12-23: "I'm trying to make sure tracker mode has the ability
// and easy to use interface to edit trim prepare clips etc. ... I'd like the
// ability to do it all in deckboy." Collage's clips were cut by hand outside
// Deckboy: a long take of a player, every stroke found, each one trimmed
// before the next, tuned and brought to the same loudness. This is that
// work, with no window or file of its own: the clip editor
// (app/app_music_clip.ipp) draws it and the tracker's instruments take the
// result.
//
// Everything here works on MONO sound at whatever rate it was read at, and
// every time is seconds from the start of that sound.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace deckboy::music {

// -- THE WHOLE FILE ---------------------------------------------------------
// What the clip editor shows of a file: its sound, mono, at a low rate (enough
// to see and to find hits, and to hear a slice before it is made), the loudest
// and quietest sample in each short step for the waveform, and small pictures
// along it.
struct ClipOverview {
  double seconds = 0.0;
  int rate = 0;
  std::vector<float> mono;
  double peakStep = 0.0;          // seconds a peak covers
  std::vector<float> lo, hi;      // per step
  struct Thumb {
    double t = 0.0;               // seconds into the file
    int w = 0, h = 0;
    std::vector<std::uint8_t> rgba;
  };
  std::vector<Thumb> thumbs;      // sorted by t
  // The picture showing at t: the last one at or before it.
  const Thumb* thumbAt(double t) const {
    if (thumbs.empty()) return nullptr;
    auto it = std::upper_bound(thumbs.begin(), thumbs.end(), t, [](double v, const Thumb& th) { return v < th.t; });
    return it == thumbs.begin() ? &thumbs.front() : &*(it - 1);
  }
  // The waveform between two times, as the lowest and highest sample.
  void range(double a, double b, float& outLo, float& outHi) const {
    outLo = outHi = 0.0f;
    if (lo.empty() || peakStep <= 0.0) return;
    const long n = static_cast<long>(lo.size());
    long i0 = static_cast<long>(std::floor(a / peakStep)), i1 = static_cast<long>(std::ceil(b / peakStep));
    i0 = std::clamp(i0, 0L, n - 1);
    i1 = std::clamp(std::max(i1, i0 + 1), 1L, n);
    float l = 0.0f, h = 0.0f;
    for (long i = i0; i < i1; ++i) {
      l = std::min(l, lo[static_cast<std::size_t>(i)]);
      h = std::max(h, hi[static_cast<std::size_t>(i)]);
    }
    outLo = l;
    outHi = h;
  }
};

// The waveform's steps, from the sound: about 2000 a second for a short file,
// fewer for a long one, so a ten-minute take stays small.
inline void buildPeaks(ClipOverview& o) {
  o.lo.clear();
  o.hi.clear();
  if (o.rate <= 0 || o.mono.empty()) return;
  o.seconds = static_cast<double>(o.mono.size()) / o.rate;
  const std::size_t step = std::max<std::size_t>(1, static_cast<std::size_t>(o.rate * std::max(0.0005, o.seconds / 400000.0)));
  o.peakStep = static_cast<double>(step) / o.rate;
  for (std::size_t i = 0; i < o.mono.size(); i += step) {
    float l = 0.0f, h = 0.0f;
    for (std::size_t j = i; j < std::min(o.mono.size(), i + step); ++j) {
      l = std::min(l, o.mono[j]);
      h = std::max(h, o.mono[j]);
    }
    o.lo.push_back(l);
    o.hi.push_back(h);
  }
}

// -- FINDING THE NOTES ------------------------------------------------------
// Where each note or hit starts, between `from` and `to`. An onset is a jump
// in loudness over 10 ms steps that stands out from the steps around it;
// `sensitivity` 0-1 says how much it must stand out (1 finds the softest).
// Two onsets closer than `minGap` keep the stronger. Each is placed on the
// first sample over 30% of the peak just after the jump, as detectHit does,
// so a note's hit lands on its row.
inline std::vector<double> findOnsets(const std::vector<float>& mono, int rate, double from, double to,
                                      double sensitivity, double minGap = 0.08) {
  std::vector<double> out;
  if (rate <= 0 || mono.empty()) return out;
  const std::size_t n = mono.size();
  const std::size_t i0 = static_cast<std::size_t>(std::clamp(from, 0.0, static_cast<double>(n) / rate) * rate);
  const std::size_t i1 = std::min(n, static_cast<std::size_t>(std::max(0.0, to) * rate));
  if (i1 <= i0) return out;
  const std::size_t win = static_cast<std::size_t>(std::max(1, rate / 100));
  std::vector<double> e;
  for (std::size_t i = i0; i + win <= i1; i += win) {
    double s = 0.0;
    for (std::size_t j = i; j < i + win; ++j) s += static_cast<double>(mono[j]) * mono[j];
    e.push_back(std::sqrt(s / static_cast<double>(win)));
  }
  if (e.size() < 4) return out;
  double peakE = 0.0;
  for (double v : e) peakE = std::max(peakE, v);
  if (peakE <= 0.0) return out;
  // The rise: how much louder than the steps just before, on a log scale, so
  // a soft note after silence counts as much as a loud one after a loud one.
  std::vector<double> f(e.size(), 0.0);
  const double floorE = peakE * 0.003;
  for (std::size_t k = 1; k < e.size(); ++k) {
    const double before = std::max(e[k - 1], k > 2 ? (e[k - 2] + e[k - 3]) / 2.0 : 0.0);
    f[k] = std::max(0.0, std::log((e[k] + floorE) / (before + floorE)));
  }
  const double s = std::clamp(sensitivity, 0.0, 1.0);
  const double need = 1.6 - 1.3 * s;                     // a jump of e^need, 5x at 0 to 1.35x at 1
  const double quiet = peakE * (0.12 - 0.115 * s);       // and not lost in the room's noise
  const long R = 25;                                     // the 0.25 s either side
  std::vector<std::size_t> picks;
  for (std::size_t k = 1; k + 1 < e.size(); ++k) {
    if (f[k] <= 0.0 || f[k] < f[k - 1] || f[k] < f[k + 1]) continue;
    double sum = 0.0;
    long cnt = 0;
    for (long j = static_cast<long>(k) - R; j <= static_cast<long>(k) + R; ++j) {
      if (j < 0 || j >= static_cast<long>(f.size()) || j == static_cast<long>(k)) continue;
      sum += f[static_cast<std::size_t>(j)];
      ++cnt;
    }
    const double around = cnt ? sum / cnt : 0.0;
    // the step at the jump or just after it must be loud enough
    const double level = std::max(e[k], k + 1 < e.size() ? e[k + 1] : 0.0);
    if (f[k] < need * 0.5 + around * 2.0 || f[k] < need * 0.35 || level < quiet) continue;
    picks.push_back(k);
  }
  // Too close together: the stronger one stays.
  const std::size_t gap = static_cast<std::size_t>(std::max(1.0, minGap * 100.0));
  std::vector<std::size_t> kept;
  for (std::size_t k : picks) {
    if (!kept.empty() && k - kept.back() < gap) {
      if (f[k] > f[kept.back()]) kept.back() = k;
      continue;
    }
    kept.push_back(k);
  }
  for (std::size_t k : kept) {
    const std::size_t a = i0 + (k > 0 ? k - 1 : 0) * win, b = std::min(i1, i0 + (k + 2) * win);
    float pk = 0.0f;
    for (std::size_t j = a; j < b; ++j) pk = std::max(pk, std::fabs(mono[j]));
    std::size_t at = i0 + k * win;
    for (std::size_t j = a; j < b; ++j) {
      if (std::fabs(mono[j]) > pk * 0.3f) {
        at = j;
        break;
      }
    }
    out.push_back(static_cast<double>(at) / rate);
  }
  return out;
}

// One prepared stretch: from a little before the hit to the end of its sound,
// stopped before the next note starts.
struct SliceSpan {
  double start = 0.0;
  double hit = 0.0;
  double end = 0.0;
};

// A stretch for each onset. It starts 10 ms before the hit (the wind-up of a
// stroke, and room for the attack), ends 15 ms before the next onset, and no
// later than where its sound has fallen 36 dB below its own peak (a short
// fade after that is kept), nor `maxLen` after its start. Stretches shorter
// than 30 ms are left out.
inline std::vector<SliceSpan> sliceSpans(const std::vector<float>& mono, int rate, const std::vector<double>& onsets,
                                         double to, double maxLen) {
  std::vector<SliceSpan> out;
  if (rate <= 0 || mono.empty()) return out;
  const double total = static_cast<double>(mono.size()) / rate;
  to = std::min(to, total);
  for (std::size_t i = 0; i < onsets.size(); ++i) {
    SliceSpan sp;
    sp.hit = onsets[i];
    sp.start = std::max(i ? onsets[i - 1] : 0.0, sp.hit - 0.010);
    double end = i + 1 < onsets.size() ? onsets[i + 1] - 0.015 : to;
    end = std::min({end, to, sp.start + maxLen});
    // where its sound dies away
    const std::size_t win = static_cast<std::size_t>(std::max(1, rate / 100));
    const std::size_t a = static_cast<std::size_t>(sp.hit * rate), b = std::min(mono.size(), static_cast<std::size_t>(end * rate));
    double peak = 0.0, lastLoud = sp.hit;
    std::vector<double> e;
    for (std::size_t j = a; j + win <= b; j += win) {
      double s = 0.0;
      for (std::size_t q = j; q < j + win; ++q) s += static_cast<double>(mono[q]) * mono[q];
      e.push_back(std::sqrt(s / static_cast<double>(win)));
      peak = std::max(peak, e.back());
    }
    for (std::size_t k = 0; k < e.size(); ++k) {
      if (e[k] > peak * 0.0158) lastLoud = sp.hit + static_cast<double>(k + 1) * win / rate;
    }
    sp.end = std::min(end, lastLoud + 0.05);
    if (sp.end - sp.start >= 0.03) out.push_back(sp);
  }
  return out;
}

// -- HOW LOUD TO THE EAR ----------------------------------------------------
// The loudness of `len` seconds from `from`, weighted as the ear hears it
// (ITU-R BS.1770's K curve: a high shelf of +4 dB above about 1.7 kHz and a
// cut below about 40 Hz), as RMS in dB. Stereo interleaved. A drum's hit and
// a held note compare fairly when `len` is the first 400 ms after the hit.
inline double loudnessDb(const std::vector<float>& stereo, int rate, double from, double len) {
  if (rate <= 0 || stereo.size() < 4) return -120.0;
  const std::size_t n = stereo.size() / 2;
  const std::size_t a = std::min(n, static_cast<std::size_t>(std::max(0.0, from) * rate));
  const std::size_t b = std::min(n, a + static_cast<std::size_t>(std::max(0.0, len) * rate));
  if (b <= a) return -120.0;
  // the two biquads of BS.1770 at this rate
  struct Bq {
    double b0, b1, b2, a1, a2, z1 = 0, z2 = 0;
    double run(double x) {
      const double y = b0 * x + z1;
      z1 = b1 * x - a1 * y + z2;
      z2 = b2 * x - a2 * y;
      return y;
    }
  };
  constexpr double kPi = 3.14159265358979323846;
  const double fs = rate;
  Bq shelf {0, 0, 0, 0, 0}, high {0, 0, 0, 0, 0};
  {
    const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
    const double K = std::tan(kPi * f0 / fs), Vh = std::pow(10.0, G / 20.0), Vb = std::pow(Vh, 0.4996667741545416);
    const double a0 = 1.0 + K / Q + K * K;
    shelf = Bq {(Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0};
  }
  {
    const double f0 = 38.13547087602444, Q = 0.5003270373238773;
    const double K = std::tan(kPi * f0 / fs);
    const double a0 = 1.0 + K / Q + K * K;
    high = Bq {1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0};
  }
  Bq shelfR = shelf, highR = high;
  double sum = 0.0;
  for (std::size_t i = a; i < b; ++i) {
    const double l = high.run(shelf.run(stereo[i * 2])), r = highR.run(shelfR.run(stereo[i * 2 + 1]));
    sum += l * l + r * r;
  }
  const double ms = sum / static_cast<double>(b - a);
  return ms > 1e-12 ? 10.0 * std::log10(ms) : -120.0;
}

// The volume (00-40) and gain (percent, 100-200) that bring a sound measured
// at `loudDb` at full volume to `targetDb`. Quieter than the target even at
// 200% stays at 200%: louder than that would only add the clip's own noise.
struct LevelFix {
  int vol = 64;
  int amp = 100;
};
inline LevelFix levelFor(double loudDb, double targetDb) {
  LevelFix fx;
  const double gain = std::pow(10.0, (targetDb - loudDb) / 20.0);
  if (gain <= 1.0) {
    fx.vol = std::clamp(static_cast<int>(std::lround(64.0 * gain)), 1, 64);
  } else {
    fx.amp = std::clamp(static_cast<int>(std::lround(100.0 * gain)), 100, 200);
  }
  return fx;
}

}  // namespace deckboy::music
