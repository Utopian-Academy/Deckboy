// SPDX-License-Identifier: GPL-3.0-or-later
// A delayed beat TAKE is a promise about identities, not playlist row numbers.
// The desk resolves these stable identities at the beat, regardless of where
// the operator is looking or how playlists have moved meanwhile.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace deckboy::core {
struct QuantisedTarget {
  std::uint64_t deckKey = 0;
  std::string cueId;
  bool advances = false;
  bool valid() const { return deckKey != 0 && !cueId.empty(); }
};

struct QuantisedTake {
  double due = 0.0;
  std::vector<QuantisedTarget> targets;
  bool pending() const { return !targets.empty(); }

  void clear() { targets.clear(); }
  void begin(double at, QuantisedTarget target) {
    clear();
    due = at;
    if (target.valid()) {
      targets.push_back(std::move(target));
    }
  }
  void append(QuantisedTarget target) {
    if (pending() && target.valid() && !containsDeck(target.deckKey)) {
      targets.push_back(std::move(target));
    }
  }
  bool containsDeck(std::uint64_t key) const {
    return std::any_of(targets.begin(), targets.end(), [key](const auto& t) {
      return t.deckKey == key;
    });
  }
  bool contains(std::uint64_t key, const std::string& cue) const {
    return std::any_of(targets.begin(), targets.end(), [&](const auto& t) {
      return t.deckKey == key && t.cueId == cue;
    });
  }
  void cancelDeck(std::uint64_t key) {
    targets.erase(std::remove_if(targets.begin(), targets.end(), [key](const auto& t) {
      return t.deckKey == key;
    }), targets.end());
  }
  std::vector<QuantisedTarget> consume(double now) {
    if (!pending() || now < due) {
      return {};
    }
    std::vector<QuantisedTarget> ready;
    ready.swap(targets);
    return ready;
  }
};

// Only an exact deck/cue identity match may fire, and a missing/removed target
// never falls back to the next row or current focus. Generic so the same
// resolver is tested without a desk or SDL.
template <class Decks>
std::optional<std::pair<int,int>> resolveQuantisedTarget(const Decks& decks,
                                                          const QuantisedTarget& target) {
  if (!target.valid()) {
    return std::nullopt;
  }
  for (int d = 0; d < static_cast<int>(decks.size()); ++d) {
    const auto& deck = decks[static_cast<std::size_t>(d)];
    if (deck.runtimeKey != target.deckKey) {
      continue;
    }
    for (int c = 0; c < static_cast<int>(deck.cues.size()); ++c) {
      if (deck.cues[static_cast<std::size_t>(c)].id == target.cueId) {
        return std::pair<int,int>{d,c};
      }
    }
    break;
  }
  return std::nullopt;
}
}  // namespace deckboy::core
