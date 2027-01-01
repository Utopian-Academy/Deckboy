// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <string>
#include <vector>

namespace deckboy::display_identity {
enum class State { Match, Ambiguous, Missing, IndexOnly, NoDisplays };
struct Assessment {
  State state = State::NoDisplays;
  int resolvedIndex = -1;
  int matches = 0;
};
// Models the current name-first/index-fallback routing without changing it.
// Names are not unique physical identity and a missing name is not a match.
inline Assessment assess(const std::string& wanted, int savedIndex,
                         const std::vector<std::string>& names) {
  if (names.empty()) return {};
  const int fallback = std::clamp(savedIndex, 0, static_cast<int>(names.size()) - 1);
  if (wanted.empty()) return {State::IndexOnly, fallback, 0};
  int first = -1, count = 0;
  for (int i = 0; i < static_cast<int>(names.size()); ++i) {
    if (names[static_cast<std::size_t>(i)] == wanted) {
      if (first < 0) first = i;
      ++count;
    }
  }
  if (!count) return {State::Missing, fallback, 0};
  if (count == 1) return {State::Match, first, 1};
  const int route = names[static_cast<std::size_t>(fallback)] == wanted ? fallback : first;
  return {State::Ambiguous, route, count};
}
inline const char* token(State s) {
  switch (s) {
    case State::Match: return "UNIQUE_NAME";
    case State::Ambiguous: return "AMBIGUOUS_NAME";
    case State::Missing: return "NAME_MISSING";
    case State::IndexOnly: return "INDEX_ONLY";
    case State::NoDisplays: return "NO_DISPLAYS";
  }
  return "UNKNOWN";
}
} // namespace deckboy::display_identity
