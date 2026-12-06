// SPDX-License-Identifier: GPL-3.0-or-later
// sampler.hpp -- the SAMPLER: a playlist as pads, PATTERNS of pad taps that
// loop on the beat, and pattern rows in the show's SONG. SDL-free, so the
// desk can run the same thing later (James 2026-12-05: "Pocket + desk
// later"); Pocket draws it and takes the cues.
//
// The approved board (2026-12-05): 16 pads to a bank, banks A-D; each pad
// ONE (plays once, then what was on air comes back), LOOP (loops until it is
// tapped again) or HOLD (plays while held); a tap lands on the next beat; a
// PATTERN is 1, 2, 4 or 8 bars of beats, each beat a cue to take or nothing
// (what is on air carries on); recorded live (snapped to the beat) or set
// as a grid; 16 patterns to a playlist; cue to cue is a CUT.
//
// A pattern names CUE IDS, not pad numbers, so reordering the playlist does
// not scramble what was recorded; a cue that has gone is a rest.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace deckboy::sampler {

constexpr int kPadsPerBank = 16;
constexpr int kBanks = 4;
constexpr int kPatterns = 16;
constexpr int kBeatsPerBar = 4;

enum class PadMode { One, Loop, Hold };

inline const char* padModeLabel(PadMode m) {
  switch (m) {
    case PadMode::Loop: return "LOOP";
    case PadMode::Hold: return "HOLD";
    default: return "ONE";
  }
}
inline char padModeCode(PadMode m) { return m == PadMode::Loop ? 'L' : m == PadMode::Hold ? 'H' : 'O'; }
inline PadMode padModeFromCode(char c) { return c == 'L' ? PadMode::Loop : c == 'H' ? PadMode::Hold : PadMode::One; }
inline PadMode nextPadMode(PadMode m) { return m == PadMode::One ? PadMode::Loop : m == PadMode::Loop ? PadMode::Hold : PadMode::One; }

inline bool validBars(int bars) { return bars == 1 || bars == 2 || bars == 4 || bars == 8; }

struct Pattern {
  int bars = 2;
  std::vector<std::string> steps;   // one per beat: a cue id, or "" (a rest)
  int beats() const { return bars * kBeatsPerBar; }
  void fit() { steps.resize(static_cast<std::size_t>(beats())); }
  bool empty() const {
    for (const auto& s : steps) if (!s.empty()) return false;
    return true;
  }
};

// One playlist's sampler: how each pad plays, and its patterns.
struct DeckSampler {
  std::map<std::string, PadMode> modes;   // by cue id; absent = ONE
  std::array<Pattern, kPatterns> patterns {};
  PadMode modeFor(const std::string& cueId) const {
    const auto it = modes.find(cueId);
    return it == modes.end() ? PadMode::One : it->second;
  }
  bool empty() const {
    if (!modes.empty()) return false;
    for (const auto& p : patterns) if (!p.empty()) return false;
    return true;
  }
};

// ── Timing ──────────────────────────────────────────────────────────────────

// Where a tap at `beat` lands: the next whole beat, the next bar, or now.
// `quantiseBeats` 0 = off, 1 = beat, 4 = bar.
inline double landingBeat(double beat, int quantiseBeats) {
  if (quantiseBeats <= 0) return beat;
  const double q = static_cast<double>(quantiseBeats);
  return std::ceil(beat / q - 1e-9) * q;
}

// The step of a looping pattern that starts at `startBeat` playing at `beat`.
inline int stepAt(const Pattern& p, double startBeat, double beat) {
  const int n = std::max(1, p.beats());
  const long long k = static_cast<long long>(std::floor(beat - startBeat + 1e-9));
  return static_cast<int>(((k % n) + n) % n);
}

// RECORD: a tap at `beat` into a pattern that started at `startBeat`, snapped
// to the NEAREST beat (a tap just before the beat belongs to it).
inline int recordStep(const Pattern& p, double startBeat, double beat) {
  const int n = std::max(1, p.beats());
  const long long k = static_cast<long long>(std::floor(beat - startBeat + 0.5));
  return static_cast<int>(((k % n) + n) % n);
}

// The whole beats crossed going from `before` to `now` (each fires once).
inline std::vector<long long> beatsCrossed(double before, double now) {
  std::vector<long long> out;
  if (!(now > before)) return out;
  long long b = static_cast<long long>(std::floor(before)) + 1;
  const long long last = static_cast<long long>(std::floor(now));
  for (; b <= last && out.size() < 64; ++b) out.push_back(b);   // a stalled frame never fires a flood
  return out;
}

// ── The show file ───────────────────────────────────────────────────────────
// deck_pads    <deck>  <id>=O|L|H;<id>=...
// deck_pattern <deck>  <slot 1-16>  <bars>  <id or -> ,<id or -> ...

inline std::string encodeModes(const DeckSampler& s) {
  std::string out;
  for (const auto& [id, m] : s.modes) {
    if (m == PadMode::One || id.empty()) continue;
    if (!out.empty()) out += ';';
    out += id + '=' + padModeCode(m);
  }
  return out;
}

inline void decodeModes(DeckSampler& s, const std::string& text) {
  s.modes.clear();
  std::stringstream in(text);
  std::string item;
  while (std::getline(in, item, ';')) {
    const std::size_t eq = item.rfind('=');
    if (eq == std::string::npos || eq == 0 || eq + 1 >= item.size()) continue;
    s.modes[item.substr(0, eq)] = padModeFromCode(item[eq + 1]);
  }
}

inline std::string encodeSteps(const Pattern& p) {
  std::string out;
  for (std::size_t i = 0; i < p.steps.size(); ++i) {
    if (i) out += ',';
    out += p.steps[i].empty() ? std::string("-") : p.steps[i];
  }
  return out;
}

inline void decodePattern(Pattern& p, int bars, const std::string& steps) {
  p.bars = validBars(bars) ? bars : 2;
  p.steps.clear();
  std::stringstream in(steps);
  std::string item;
  while (std::getline(in, item, ',')) p.steps.push_back(item == "-" ? std::string() : item);
  p.fit();
}

}  // namespace deckboy::sampler
