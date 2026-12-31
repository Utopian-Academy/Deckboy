// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// WHAT AN OUTSIDE TRIGGER MAY MAKE THE DESK DO.
//
// ATEM bridge packets and NDI metadata carry words chosen by whoever sent
// them, and neither has a password. So this is a short list of what a trigger
// is for (transport, and moving about the playlist), checked on the command
// that would really run: "DECK 2 <command>" is judged on <command>.
#include "operator_lock.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace deckboy::integration {

inline bool commandAllowed(std::string_view upperCommand) {
  std::vector<std::string_view> words;
  for (std::size_t at = 0; at < upperCommand.size();) {
    const std::size_t from = upperCommand.find_first_not_of(" \t", at);
    if (from == std::string_view::npos) break;
    at = std::min(upperCommand.find_first_of(" \t", from), upperCommand.size());
    words.push_back(upperCommand.substr(from, at - from));
  }
  for (const unsigned char c : upperCommand) {
    if ((c < 0x20 && c != '\t') || c == 0x7f) return false;   // one line, one command
  }
  std::size_t verb = 0;
  if (!words.empty() && words[0] == "DECK") {
    if (words.size() < 2 || !operator_lock::digits(words[1])) return false;
    if (words.size() == 2) return true;                     // DECK 2: focus it
    verb = 2;
  }
  static constexpr std::array<std::string_view, 24> kAllowed {{
    "TAKE", "GO", "PLAY", "PAUSE", "STOP", "TOGGLE", "NEXT", "PREV", "PREVIOUS", "SKIP", "SKIPBACK",
    "RERACK", "LOOP", "FADE", "SELECT", "GOTO", "FIND", "JUMP", "STATUS",
    "CLEAR", "STANDBY", "SEEK", "VOLUME", "CROSSFADE"
  }};
  // DECK inside DECK is nobody's trigger: refused with every other verb.
  return verb < words.size() &&
         std::find(kAllowed.begin(), kAllowed.end(), words[verb]) != kAllowed.end();
}

}  // namespace deckboy::integration
