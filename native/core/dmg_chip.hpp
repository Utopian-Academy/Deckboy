// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// dmg_chip.hpp -- a tiny Game Boy (DMG-01) style tracker for the desk's richer
// UI sounds and the boot jingle, as samples. Honors the original chip's
// constraints: two pulse channels locked to the four hardware duty cycles, a
// 15-bit LFSR noise voice, and 4-bit (16-step) volume envelopes. Channels get
// the NR51-style stereo placement (PU1 leans right, PU2 leans left) so chords
// shimmer a little instead of sitting mono. Pure: the desk queues what it
// makes on its interface sound; anything else may play it too.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace deckboy::dmg {

struct Note {
  int channel;      // 0 = pulse 1, 1 = pulse 2, 2 = noise, 3 = wave
  double freq;      // pulse/wave: pitch Hz; noise: LFSR step rate Hz
  int startMs;
  int durMs;
  double duty;      // pulse only: 0.125 / 0.25 / 0.5 / 0.75
  int vol;          // 0..15, DMG envelope start volume
  int table = 0;    // wave only: which wavetable (kWaveTables)
  double slideSemitones = 0.0;   // wave only: glide over the note
};

// THE WAVE CHANNEL'S TABLES: 32 steps of 4 bits, the DMG's wave RAM. Drawn
// from the harmonic levels measured in the reference James chose for the
// robot DJs ("Dubble Bath (DIY Remix)", 2026-11-07): 1 is the high voice
// (smooth, fundamental and second harmonic), 2 the low voice (strongest at
// the 4th and 5th harmonics, a vowel colour).
inline constexpr int kWaveTables[3][32] = {
  {8, 10, 12, 13, 14, 15, 15, 15, 14, 13, 12, 10, 8, 7, 5, 3, 2, 1, 0, 0, 0, 1, 2, 3, 5, 7, 8, 8, 8, 8, 8, 8},
  {7, 13, 15, 15, 15, 15, 14, 12, 10, 9, 7, 6, 6, 5, 6, 7, 7, 8, 9, 10, 9, 9, 8, 6, 5, 3, 1, 0, 0, 0, 0, 2},
  {8, 15, 14, 9, 6, 5, 6, 8, 9, 9, 8, 8, 8, 7, 7, 7, 8, 8, 8, 8, 7, 7, 7, 6, 6, 7, 9, 10, 9, 6, 1, 0},
};

// The notes as interleaved 16-bit stereo at `rate`, scaled by `level`.
inline std::vector<std::int16_t> render(const std::vector<Note>& notes, float level, int rate) {
  int totalMs = 0;
  for (const Note& n : notes) {
    totalMs = std::max(totalMs, n.startMs + n.durMs);
  }
  totalMs += 30;  // release tail
  const int totalSamples = totalMs * rate / 1000;
  std::vector<float> mixL(totalSamples, 0.0f), mixR(totalSamples, 0.0f);

  for (const Note& n : notes) {
    int start = n.startMs * rate / 1000;
    int len = std::max(1, n.durMs * rate / 1000);
    float gainL = 0.85f, gainR = 0.85f;
    if (n.channel == 0) { gainL = 0.70f; gainR = 1.0f; }
    if (n.channel == 1) { gainL = 1.0f;  gainR = 0.70f; }
    double phase = 0.0;
    std::uint16_t lfsr = 0x7FFF;
    double lfsrAcc = 0.0;
    double noiseOut = 1.0;
    for (int i = 0; i < len && start + i < totalSamples; ++i) {
      double t = static_cast<double>(i) / len;
      // 4-bit envelope: quick attack, then step down through the DMG's
      // 16 volume levels — the quantized fade IS the retro character.
      double env = (i < 32) ? i / 32.0 : (1.0 - t);
      int envSteps = static_cast<int>(env * n.vol);
      double amp = static_cast<double>(envSteps) / 15.0;
      double sample;
      if (n.channel == 3) {
        // The wave channel: no 4-bit fade, just a clipped gate -- the
        // chopped syllables are the point.
        const double f = n.freq * std::pow(2.0, n.slideSemitones * t / 12.0);
        phase += f / rate;
        phase -= std::floor(phase);
        const int step = std::clamp(static_cast<int>(phase * 32.0), 0, 31);
        sample = kWaveTables[std::clamp(n.table, 0, 2)][step] / 7.5 - 1.0;
        const double gate = std::min({1.0, i / (0.004 * rate), (len - i) / (0.008 * rate)});
        amp = gate * n.vol / 15.0;
      } else if (n.channel == 2) {
        lfsrAcc += n.freq / rate;
        while (lfsrAcc >= 1.0) {
          lfsrAcc -= 1.0;
          std::uint16_t bit = ((lfsr ^ (lfsr >> 1)) & 1);
          lfsr = static_cast<std::uint16_t>((lfsr >> 1) | (bit << 14));
          noiseOut = (lfsr & 1) ? 1.0 : -1.0;
        }
        sample = noiseOut;
      } else {
        phase += n.freq / rate;
        phase -= std::floor(phase);
        sample = (phase < n.duty) ? 1.0 : -1.0;
      }
      mixL[start + i] += static_cast<float>(sample * amp * gainL);
      mixR[start + i] += static_cast<float>(sample * amp * gainR);
    }
  }

  std::vector<std::int16_t> pcm(static_cast<size_t>(totalSamples) * 2u);
  for (int i = 0; i < totalSamples; ++i) {
    float l = std::clamp(mixL[i] * level, -1.0f, 1.0f);
    float r = std::clamp(mixR[i] * level, -1.0f, 1.0f);
    pcm[static_cast<size_t>(i) * 2u] = static_cast<std::int16_t>(std::lround(l * 32767.0f));
    pcm[static_cast<size_t>(i) * 2u + 1u] = static_cast<std::int16_t>(std::lround(r * 32767.0f));
  }
  return pcm;
}

// The boot jingle -- Coltrane changes on a DMG: key centers falling by major
// thirds with V7 links (B maj7 -> D7 -> G maj7 -> Bb7 -> Eb maj7), the Giant
// Steps harmonic engine under an original melody (1-2-3-5 digital patterns on
// the majors, 9 -> b7 sighs on the dominants). PU1 melody on the thin 25%
// duty, PU2 roots on the fat 50%, noise swings hats. ~214 BPM, swung eighth
// pairs of 170 + 110 ms; each chord holds two beats (560 ms). Played at 0.11.
inline std::vector<Note> startupJingle() {
  return {
    // PU1 melody (duty 25%)
    {0, 493.88, 0,    170, 0.25, 11},  // B4    B△7: 1-2-3-5 up
    {0, 554.37, 170,  110, 0.25, 10},  // C#5
    {0, 622.25, 280,  170, 0.25, 11},  // D#5
    {0, 739.99, 450,  110, 0.25, 10},  // F#5
    {0, 659.26, 560,  280, 0.25, 11},  // E5    D7: 9 →
    {0, 523.25, 840,  280, 0.25, 10},  // C5        ♭7 sigh
    {0, 783.99, 1120, 170, 0.25, 11},  // G5    G△7: 1-2-3-5, octave up
    {0, 880.00, 1290, 110, 0.25, 10},  // A5
    {0, 987.77, 1400, 170, 0.25, 11},  // B5
    {0, 1174.66, 1570, 110, 0.25, 11}, // D6
    {0, 1046.50, 1680, 280, 0.25, 11}, // C6    B♭7: 9 →
    {0, 830.61,  1960, 280, 0.25, 10}, // A♭5       ♭7 sigh
    // E♭△7 lands: sparkle arp up the tonic, then a held 7th
    {0, 622.25, 2240, 90,  0.25, 10},  // E♭5
    {0, 783.99, 2330, 90,  0.25, 10},  // G5
    {0, 932.33, 2420, 90,  0.25, 11},  // B♭5
    {0, 1174.66, 2510, 90, 0.25, 11},  // D6
    {0, 1244.51, 2600, 420, 0.25, 12}, // E♭6 held
    // PU2 roots walking the major-third cycle (duty 50%)
    {1, 123.47, 0,    150, 0.50, 8},   // B2
    {1, 146.83, 560,  150, 0.50, 7},   // D3
    {1, 196.00, 1120, 150, 0.50, 8},   // G3
    {1, 116.54, 1680, 150, 0.50, 7},   // B♭2
    {1, 155.56, 2240, 160, 0.50, 8},   // E♭3
    {1, 196.00, 2600, 420, 0.50, 7},   // G3 under the held E♭6
    // Noise swung hats: accent each chord, off-tick between
    {2, 12000, 0,    45, 0.5, 6},
    {2, 9000,  280,  25, 0.5, 3},
    {2, 12000, 560,  45, 0.5, 5},
    {2, 9000,  840,  25, 0.5, 3},
    {2, 12000, 1120, 45, 0.5, 6},
    {2, 9000,  1400, 25, 0.5, 3},
    {2, 12000, 1680, 45, 0.5, 5},
    {2, 9000,  1960, 25, 0.5, 3},
    {2, 12000, 2240, 45, 0.5, 6},
    {2, 14000, 2600, 130, 0.5, 7},     // little crash with the final chord
  };
}

}  // namespace deckboy::dmg
