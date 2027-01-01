// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
// TEMPO DETECTION: a track's beats per minute and where its first beat falls,
// from its sound alone. SDL-free and allocation-light, so the desk runs it on
// a worker thread and tools/tempo_detect_check.cpp tests it on made-up click
// tracks with known answers.
//
// The method, in four steps:
//   1. ONSETS. The sound is cut into hops of `kHop` samples. Each hop's energy
//      is put on a log scale and the rise from the hop before is kept (a fall
//      is not an onset). A local average is taken away, so a loud chorus does
//      not count as more beats than a quiet verse.
//   2. CANDIDATES. For every tempo from minBpm to maxBpm in quarter steps, the
//      onsets are compared with themselves one, two, three and four beats
//      later (autocorrelation at fractional lags). A real tempo lines up at
//      every multiple; its double lines up only at the even ones, so summing
//      four multiples prefers the real one. A gentle preference for tempos near
//      128 settles the one case the sound cannot: a track at 87 and at 174 has
//      the same beats.
//   3. FINE TEMPO. Around the winner, every tempo in hundredth steps is tried
//      as a comb of beats at every phase, over the whole track; the comb that
//      collects the most onset wins. Over a three-minute track this is good to
//      a few hundredths of a BPM.
//   4. PHASE. The winning comb's phase is the first beat, brought back to the
//      start of the track.
//
// It assumes a steady tempo, which is what DJ software assumes too. A track
// that speeds up gets its average.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace deckboy::core::tempo {

struct Estimate {
  double bpm = 0.0;              // 0 when no steady beat was found
  double firstBeatSeconds = 0.0; // where the first beat falls, from the start
  double confidence = 0.0;       // 0..1: how far the winner stands above the rest
};

struct Options {
  double minBpm = 70.0;
  double maxBpm = 180.0;
  double preferredBpm = 128.0;   // only breaks the tie between a tempo and its double
};

inline constexpr int kHop = 128;

// The onset strength of `mono` (any rate), one value per hop. Exposed for the
// check, which looks at it directly.
inline std::vector<float> onsetEnvelope(const float* mono, std::size_t count) {
  std::vector<float> env;
  if (!mono || count < static_cast<std::size_t>(kHop) * 4) return env;
  const std::size_t hops = count / kHop;
  std::vector<float> energy(hops);
  // A first-difference pre-emphasis keeps a kick's click and a snare's crack
  // in front of a held bass note, which has much more energy and no onset.
  float prev = 0.0f;
  for (std::size_t h = 0; h < hops; ++h) {
    double sum = 0.0;
    double sumHigh = 0.0;
    for (int i = 0; i < kHop; ++i) {
      const float s = mono[h * kHop + static_cast<std::size_t>(i)];
      const float d = s - 0.97f * prev;
      prev = s;
      sum += static_cast<double>(s) * s;
      sumHigh += static_cast<double>(d) * d;
    }
    energy[h] = static_cast<float>(std::log1p(1000.0 * sum / kHop) + std::log1p(1000.0 * sumHigh / kHop));
  }
  env.assign(hops, 0.0f);
  // The first hop rises from silence, so a track that opens on a beat counts it.
  env[0] = energy[0];
  for (std::size_t h = 1; h < hops; ++h) env[h] = std::max(0.0f, energy[h] - energy[h - 1]);
  // Take away a local average (about a third of a second each side).
  const int half = 14;
  std::vector<double> prefix(hops + 1, 0.0);
  for (std::size_t h = 0; h < hops; ++h) prefix[h + 1] = prefix[h] + env[h];
  std::vector<float> out(hops, 0.0f);
  for (std::size_t h = 0; h < hops; ++h) {
    const std::size_t a = h >= static_cast<std::size_t>(half) ? h - half : 0;
    const std::size_t b = std::min(hops, h + half + 1);
    const double mean = (prefix[b] - prefix[a]) / static_cast<double>(b - a);
    out[h] = std::max(0.0f, static_cast<float>(env[h] - mean));
  }
  return out;
}

namespace detail {
inline double at(const std::vector<float>& v, double x) {
  if (x < 0.0) return 0.0;
  const std::size_t i = static_cast<std::size_t>(x);
  if (i + 1 >= v.size()) return 0.0;
  const double f = x - static_cast<double>(i);
  return v[i] * (1.0 - f) + v[i + 1] * f;
}

// Autocorrelation of the envelope at a fractional lag, per frame compared.
inline double autocorr(const std::vector<float>& v, double lag) {
  const std::size_t n = v.size();
  const std::size_t limit = lag + 2.0 < static_cast<double>(n) ? n - static_cast<std::size_t>(lag) - 2 : 0;
  if (limit < 16) return 0.0;
  double sum = 0.0;
  for (std::size_t t = 0; t < limit; ++t) sum += v[t] * at(v, static_cast<double>(t) + lag);
  return sum / static_cast<double>(limit);
}

// The most onset a comb of beats at `period` frames collects, and at what phase.
inline double bestComb(const std::vector<float>& v, double period, double& phaseOut) {
  double best = -1.0;
  // Phases within one period only: a phase a whole period on is the same
  // comb missing its first beat, which an average over beats would favour.
  for (int p = 0; p < static_cast<int>(std::ceil(period)); ++p) {
    for (int sub = 0; sub < 2; ++sub) {
      const double phase = p + sub * 0.5;
      if (phase >= period) break;
      double sum = 0.0;
      int beats = 0;
      for (double x = phase; x + 1.0 < static_cast<double>(v.size()); x += period) {
        // A beat that lands a hop early or late still counts, a little less.
        sum += at(v, x) + 0.5 * (at(v, x - 1.0) + at(v, x + 1.0));
        ++beats;
      }
      if (beats > 0) sum /= beats;
      if (sum > best) {
        best = sum;
        phaseOut = phase;
      }
    }
  }
  return best;
}
}  // namespace detail

inline Estimate estimate(const float* mono, std::size_t count, int sampleRate, const Options& opt = {}) {
  Estimate result;
  if (sampleRate <= 0) return result;
  const std::vector<float> env = onsetEnvelope(mono, count);
  const double fps = static_cast<double>(sampleRate) / kHop;
  // Under about eight seconds there are too few beats to tell one tempo from another.
  if (env.size() < static_cast<std::size_t>(fps * 8.0)) return result;
  double total = 0.0;
  for (float e : env) total += e;
  if (total <= 1e-6) return result;   // silence

  // 2. CANDIDATES, quarter-BPM steps.
  double bestScore = -1.0, bestBpm = 0.0, sumScore = 0.0;
  int candidates = 0;
  std::vector<double> scores;
  for (double bpm = opt.minBpm; bpm <= opt.maxBpm + 1e-9; bpm += 0.25) {
    const double lag = 60.0 * fps / bpm;
    double s = 0.0;
    for (int k = 1; k <= 4; ++k) s += detail::autocorr(env, lag * k) / k;
    const double octaves = std::log2(bpm / opt.preferredBpm);
    s *= std::exp(-0.5 * octaves * octaves / (1.2 * 1.2));
    scores.push_back(s);
    sumScore += s;
    ++candidates;
    if (s > bestScore) {
      bestScore = s;
      bestBpm = bpm;
    }
  }
  if (bestScore <= 0.0 || candidates == 0) return result;

  // 2b. THE FAMILY. Autocorrelation cannot always tell a tempo from its
  // half, its double, or the 2:3 and 3:4 relations a triplet feel or a
  // syncopated bass line make. A comb can: at the real tempo every tooth lands
  // on a beat; at 1.5x or 2/3 of it, every other tooth lands between beats. So
  // each relative in range is tried as a comb, with the same gentle preference.
  auto prior = [&](double bpm) {
    const double octaves = std::log2(bpm / opt.preferredBpm);
    return std::exp(-0.5 * octaves * octaves / (1.2 * 1.2));
  };
  {
    double familyBest = -1.0, familyBpm = bestBpm;
    for (double r : {1.0, 2.0, 0.5, 1.5, 2.0 / 3.0, 4.0 / 3.0, 0.75}) {
      const double cand = bestBpm * r;
      if (cand < opt.minBpm - 0.5 || cand > opt.maxBpm + 0.5) continue;
      // The best comb close to the candidate, at quarter-BPM steps. (Not
      // "near": windows.h defines it as nothing.)
      double closest = -1.0, nearBpm = cand;
      for (double b = cand - 1.0; b <= cand + 1.0 + 1e-9; b += 0.25) {
        double ph = 0.0;
        const double c = detail::bestComb(env, 60.0 * fps / b, ph);
        if (c > closest) {
          closest = c;
          nearBpm = b;
        }
      }
      const double score = closest * prior(nearBpm);
      if (score > familyBest) {
        familyBest = score;
        familyBpm = nearBpm;
      }
    }
    bestBpm = familyBpm;
  }

  // 3. FINE TEMPO, hundredth steps within a BPM each side.
  double fineBpm = bestBpm, finePhase = 0.0, fineScore = -1.0;
  for (double bpm = bestBpm - 1.0; bpm <= bestBpm + 1.0 + 1e-9; bpm += 0.01) {
    if (bpm < opt.minBpm - 1.0 || bpm > opt.maxBpm + 1.0) continue;
    double phase = 0.0;
    const double s = detail::bestComb(env, 60.0 * fps / bpm, phase);
    if (s > fineScore) {
      fineScore = s;
      fineBpm = bpm;
      finePhase = phase;
    }
  }

  // Confidence: the winner against the median candidate. A click track is near
  // 1 and steady music above 0.9; plain noise stays under 0.3, and speech or a
  // film's sound with no beat around 0.45 (measured 2026-12-22), so under a
  // half is no tempo at all.
  std::vector<double> sorted = scores;
  std::nth_element(sorted.begin(), sorted.begin() + static_cast<long>(sorted.size() / 2), sorted.end());
  const double median = sorted[sorted.size() / 2];
  result.confidence = std::clamp(1.0 - median / bestScore, 0.0, 1.0);
  if (result.confidence < 0.5) return Estimate {0.0, 0.0, result.confidence};

  result.bpm = std::round(fineBpm * 100.0) / 100.0;
  // 4. PHASE. The comb's phase is a beat; the FIRST beat is the first one on
  // that comb where the music has started (a silent or beatless lead-in has
  // grid positions with nothing on them).
  const double period = 60.0 * fps / fineBpm;
  std::vector<double> onBeats;
  for (double x = finePhase; x + 1.0 < static_cast<double>(env.size()); x += period) {
    onBeats.push_back(std::max({detail::at(env, x), detail::at(env, x - 1.0), detail::at(env, x + 1.0)}));
  }
  std::vector<double> sortedBeats = onBeats;
  std::nth_element(sortedBeats.begin(), sortedBeats.begin() + static_cast<long>(sortedBeats.size() / 2), sortedBeats.end());
  const double typical = sortedBeats.empty() ? 0.0 : sortedBeats[sortedBeats.size() / 2];
  double first = finePhase;
  for (std::size_t i = 0; i < onBeats.size(); ++i) {
    if (onBeats[i] >= 0.3 * typical) {
      first = finePhase + period * static_cast<double>(i);
      break;
    }
  }
  result.firstBeatSeconds = std::max(0.0, first / fps);
  return result;
}

// How fast a track at `trackBpm` must play to sit at `targetBpm`, folded by
// octaves so a 87 BPM track syncs to 174 at normal speed rather than at 2x.
inline double syncSpeed(double trackBpm, double targetBpm) {
  if (trackBpm <= 0.0 || targetBpm <= 0.0) return 1.0;
  double ratio = targetBpm / trackBpm;
  while (ratio > 1.5) ratio *= 0.5;
  while (ratio < 0.75) ratio *= 2.0;
  return ratio;
}

// WHERE A BEAT-ALIGNED TAKE STARTS A TRACK, in the file's own seconds past
// its in point, or a negative number when it cannot be aligned.
//
// The take lands on a beat of the desk's clock, `barBeat` of its bar (0 the
// bar line). The track starts on the beat of its own grid that is the same
// beat of its bar -- its first beat counts as beat 1 -- at or after its in
// point, so its bars line up with the desk's. `lateFileSeconds` is how far
// past the boundary the take fired, in file time (the start moves on by as
// much). Not past the out point.
inline double beatAlignedStart(double firstBeatSeconds, double bpm, double inPoint, double outPoint, int barBeat,
                               double lateFileSeconds = 0.0) {
  if (bpm <= 0.0 || firstBeatSeconds < 0.0) return -1.0;
  const double period = 60.0 / bpm;
  const int wantInBar = ((barBeat % 4) + 4) % 4;
  // The first beat of the grid at or after the in point (a beat before the
  // track's first counts back from it).
  double n = std::ceil((inPoint - firstBeatSeconds) / period - 1e-9);
  // Then on to the same beat of the bar as the desk.
  const long long k = static_cast<long long>(n);
  const int inBar = static_cast<int>(((k % 4) + 4) % 4);
  n += static_cast<double>((wantInBar - inBar + 4) % 4);
  const double start = firstBeatSeconds + n * period + std::max(0.0, lateFileSeconds);
  if (start < inPoint - 1e-9) return -1.0;
  if (outPoint > inPoint && start >= outPoint) return -1.0;
  return start - inPoint;
}

}  // namespace deckboy::core::tempo
