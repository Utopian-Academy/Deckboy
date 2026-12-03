// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// seal.hpp -- things the desk keeps closed until someone opens them.
//
// The source holds only a STRETCHED hash of how a seal opens
// (sha256Stretched, so every guess costs real time), and the key to what it
// holds is derived from the same answer, so neither can be read from the
// repo or the install.

#pragma once

#include <string>

#include "core/sha256.hpp"

namespace deckboy::core::seal {

inline constexpr int kRounds = 200000;

// Seal B opens on seven letters: the desk's About page types them, Pocket
// spells them with its shell's buttons (letterOfButton).
inline constexpr std::size_t kBLength = 7;

inline bool opensB(const std::string& letters) {
  if (letters.size() != kBLength) return false;
  return Sha256::hex(sha256Stretched("deckboy:seal-b-check:v1:" + letters, kRounds)) ==
         "9a29014c642de332156d92746ef55475fbe253c555120666bd8a6e096b5440e0";
}

inline Sha256::Digest keyB(const std::string& letters) {
  return sha256Stretched("deckboy:seal-b-key:v1:" + letters, kRounds);
}

// Seal T opens on eleven keys, on the About pages only: a hashed sequence
// cannot be recognised part-way, so it is typed where keys do nothing else.
// The desk spells arrows and letters (letterOfKey), Pocket its buttons.
inline constexpr std::size_t kTLength = 11;

inline bool opensT(const std::string& letters) {
  if (letters.size() != kTLength) return false;
  const std::string h = Sha256::hex(sha256Stretched("deckboy:seal-t-check:v1:" + letters, kRounds));
  return h == "e818a5f7988888e2f89d962f9b37c72f57531d9d15e880b196dc12be0fe69e78" ||
         h == "612e9314515ca3d52b7d7cf5e226c005f22eb412b00ca4c3fae73511348cc352";
}

}  // namespace deckboy::core::seal
