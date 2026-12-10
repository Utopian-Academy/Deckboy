// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Deckboy contributors
//
// spoken_countdown.hpp -- the time left on the cue on air, said aloud.
//
// A stage manager or a presenter on headphones hears "thirty ... ten ...
// five, four, three, two, one" as the cue on air runs out, on a sound device
// of its own, so the room never hears it. James, 2026-11-28: the quick ON/OFF
// sits beside the output toggles; the voice is our own tract voice (a lesson
// character, or CUSTOM) or one of the computer's own voices; the setup is
// kept with the MACHINE (the sound device is the computer's, not the show's),
// in <state dir>/spoken-countdown.txt.
//
// This file holds what can be tested without a desk: which number is due,
// the words for a number, and the settings file. The desk side (the stream,
// the toggle, the Settings rows) is app_spoken_countdown.ipp.

#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace deckboy::countdown {

struct Settings {
  bool on = false;
  // A cast name ("DR. PIXEL" ...), "CUSTOM", or "system:<voice id>" for one
  // of the computer's own voices.
  std::string voice = "PROF. VIDEO";
  double pitchHz = 140.0;   // CUSTOM only, 50-400
  double size = 1.0;        // CUSTOM only, 0.8-1.25
  double breath = 0.4;      // CUSTOM only, 0-1
  std::string device;       // empty: the computer's default sound device
  int volume = 80;          // 0-100
  std::vector<int> numbers {30, 20, 10, 5, 4, 3, 2, 1};
};

inline constexpr int kMaxNumber = 999;

// "30, 10, 5 4 3" -> {30, 10, 5, 4, 3}: largest first, no repeats, 1-999.
// Anything that is not a number is skipped; an empty list stays empty.
inline std::vector<int> parseNumbers(const std::string& text) {
  std::vector<int> out;
  std::string digits;
  auto flush = [&] {
    if (digits.empty()) return;
    const long v = std::strtol(digits.c_str(), nullptr, 10);
    digits.clear();
    if (v >= 1 && v <= kMaxNumber) out.push_back(static_cast<int>(v));
  };
  for (char c : text) {
    if (c >= '0' && c <= '9') digits += c;
    else flush();
  }
  flush();
  std::sort(out.begin(), out.end(), std::greater<int>());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

inline std::string numbersText(const std::vector<int>& numbers) {
  std::string s;
  for (int n : numbers) {
    if (!s.empty()) s += ' ';
    s += std::to_string(n);
  }
  return s;
}

// The number due to be said as the time left goes from `before` to `now`
// (seconds, both of the same cue), or none.
//
// A number is said when the time left crosses it: just above it a moment ago,
// at or below it now. Only for an ordinary step of play -- a pause does not
// move, and a seek, a retake or a loop back jumps more than a frame tick ever
// does -- so a seek past "5" does not say it late, and "30" is not said again
// when a loop starts over. Numbers are whole seconds and a step of play is
// under one, so a step crosses at most one of them.
inline std::optional<int> due(double before, double now, const std::vector<int>& numbers) {
  if (!(before > now)) return std::nullopt;        // paused, sought back, or not running
  if (before - now > 1.0) return std::nullopt;     // a jump, not play
  std::optional<int> said;
  for (int n : numbers) {
    if (before > n && now <= n) said = n;
  }
  return said;
}

// The time left to compare the next tick with, after this one. The clock a
// cue plays by can step back a hair (at SPEED 2 on CI's stand-in sound device:
// 2.0 s left crossed, back above it, crossed again 65 ms later, and "two" was
// said twice). A step back that small is the clock, not the operator, so the
// lower value stands. A seek back, a retake or a loop moves further, and the
// count starts again from there.
constexpr double kClockWobbleSeconds = 0.25;

inline double nextBefore(double before, double now) {
  if (before >= 0.0 && now > before && now - before < kClockWobbleSeconds) return before;
  return now;
}

// The words for a number, 1-999, in English: what the tract voice reads.
inline std::string englishWords(int n) {
  static const char* kOnes[] = {"zero", "one", "two", "three", "four", "five", "six", "seven",
                                "eight", "nine", "ten", "eleven", "twelve", "thirteen", "fourteen",
                                "fifteen", "sixteen", "seventeen", "eighteen", "nineteen"};
  static const char* kTens[] = {"", "", "twenty", "thirty", "forty", "fifty", "sixty",
                                "seventy", "eighty", "ninety"};
  if (n < 0 || n > kMaxNumber) return std::to_string(n);
  std::string s;
  if (n >= 100) {
    s = std::string(kOnes[n / 100]) + " hundred";
    n %= 100;
    if (n == 0) return s;
    s += " and ";
  }
  if (n < 20) return s + kOnes[n];
  s += kTens[n / 10];
  if (n % 10) s += std::string(" ") + kOnes[n % 10];
  return s;
}

// ── The settings file: one "key=value" a line ────────────────────────────
inline std::string serialize(const Settings& s) {
  std::ostringstream o;
  o << "on=" << (s.on ? 1 : 0) << "\n"
    << "voice=" << s.voice << "\n"
    << "pitch=" << s.pitchHz << "\n"
    << "size=" << s.size << "\n"
    << "breath=" << s.breath << "\n"
    << "device=" << s.device << "\n"
    << "volume=" << s.volume << "\n"
    << "numbers=" << numbersText(s.numbers) << "\n";
  return o.str();
}

inline Settings parse(const std::string& text) {
  Settings s;
  std::istringstream in(text);
  std::string line;
  auto num = [](const std::string& v, double fallback) {
    char* end = nullptr;
    const double d = std::strtod(v.c_str(), &end);
    return (end && end != v.c_str() && std::isfinite(d)) ? d : fallback;
  };
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
    if (key == "on") s.on = value == "1";
    else if (key == "voice") { if (!value.empty()) s.voice = value; }
    else if (key == "pitch") s.pitchHz = std::clamp(num(value, s.pitchHz), 50.0, 400.0);
    else if (key == "size") s.size = std::clamp(num(value, s.size), 0.8, 1.25);
    else if (key == "breath") s.breath = std::clamp(num(value, s.breath), 0.0, 1.0);
    else if (key == "device") s.device = value;
    else if (key == "volume") s.volume = std::clamp(static_cast<int>(std::lround(num(value, s.volume))), 0, 100);
    else if (key == "numbers") s.numbers = parseNumbers(value);
  }
  return s;
}

inline bool isSystemVoice(const std::string& voice) { return voice.rfind("system:", 0) == 0; }

// The silence a voice puts before and after a word, cut to 10 ms: the
// computer's voices start "three" 0.12-0.16 s late (Windows' SAPI and OneCore
// voices, measured 2026-11-28), and the number must land on time.
//
// Silence is found in 5 ms windows whose RMS is under 0.0003 (-70 dBFS), not
// by a level a sample must reach: the "th" of "three" and the "f" of "five"
// are breath, RMS 0.0005-0.0037 for 30-60 ms before any sample reaches 0.01.
// A 0.01 floor (the first version of this) cut the start of the word off.
// Those voices' silence is digital zero; the floor only has to beat dither.
inline void trimSilence(std::vector<float>& samples, int rate) {
  const std::size_t win = static_cast<std::size_t>(std::max(1, rate / 200));
  const std::size_t keep = static_cast<std::size_t>(std::max(1, rate / 100));
  auto loud = [&](std::size_t at) {
    const std::size_t end = std::min(samples.size(), at + win);
    double sum = 0.0;
    for (std::size_t i = at; i < end; ++i) sum += static_cast<double>(samples[i]) * samples[i];
    return end > at && std::sqrt(sum / static_cast<double>(end - at)) > 0.0003;
  };
  std::size_t first = 0;
  while (first < samples.size() && !loud(first)) first += win;
  if (first >= samples.size()) return;   // all silence: leave it, the caller decides
  std::size_t last = samples.size();
  while (last > first + win && !loud(last - win)) last -= win;
  const std::size_t from = first > keep ? first - keep : 0;
  const std::size_t to = std::min(samples.size(), last + keep);
  samples = std::vector<float>(samples.begin() + static_cast<std::ptrdiff_t>(from),
                               samples.begin() + static_cast<std::ptrdiff_t>(to));
}

}  // namespace deckboy::countdown
