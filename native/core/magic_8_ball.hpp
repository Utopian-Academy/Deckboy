// SPDX-License-Identifier: GPL-3.0-or-later
// magic_8_ball.hpp -- the Magic 8 Ball's answers (Pocket only).
//
// James 2026-12-05: "make them sassier", then "Approved, build it". Eight
// yes, six maybe, six no, in that order. Each is translated where it is
// drawn (tools/audit_i18n.py reads this table, so a new line without a
// catalogue entry fails the gate).
#pragma once

#include <cstddef>
#include <cstdint>

namespace deckboy::core::eightball {

inline constexpr const char* kAnswers[] = {
    // yes
    "Obviously. GO.",
    "Did you even need to ask? Cue it.",
    "Green light, superstar.",
    "Yes. Try to keep up.",
    "All signs say GO. Even the exit signs.",
    "The show must go on. Unfortunately for you, so must you.",
    "Yes, and you're welcome.",
    "Roll it, darling.",
    // maybe
    "Ask me after you've had coffee.",
    "Hold, please. I'm being fabulous.",
    "That's above my pay grade. Ask the director.",
    "Signal's fuzzy. So is your plan.",
    "Rehearse it and get back to me.",
    "Ugh. Ask again.",
    // no
    "Cut. Just... cut.",
    "Fade to black, and stay there.",
    "Not on my stage.",
    "Don't count on it. Count on timecode.",
    "My sources say no. My sources are everyone.",
    "Strike it. Strike it all.",
};

inline constexpr std::size_t kAnswerCount = sizeof(kAnswers) / sizeof(kAnswers[0]);

// A new answer, never the one just shown (asking again and getting the same
// words reads as the shake not working).
inline std::uint32_t nextPick(std::uint32_t previous, std::uint64_t noise) {
  std::uint64_t x = noise * 0x9E3779B97F4A7C15ull + previous + 1;
  x ^= x >> 31;
  std::uint32_t pick = static_cast<std::uint32_t>(x % (kAnswerCount - 1));
  if (pick >= previous % kAnswerCount) ++pick;
  return pick;
}

// The ball before anyone has shaken it: no die, no words, calm ink. Passed
// as the pick; `since` is then the time since it was taken.
inline constexpr std::uint32_t kNotAsked = 0xFFFFFFFFu;

// The ball's timeline, in seconds since the shake.
inline constexpr double kChurnEnd = 1.1;    // the ball shakes and the liquid churns
inline constexpr double kRiseEnd = 2.2;     // the die floats up into the window
inline constexpr double kWordsEnd = 2.7;    // the words come clear

}  // namespace deckboy::core::eightball
