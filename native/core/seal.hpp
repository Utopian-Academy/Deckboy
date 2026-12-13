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
// It is checked in the desk's spelling (noteSealTKey: arrows u d l r, Enter
// e, letters as themselves); Pocket's buttons are respelled first.
inline constexpr std::size_t kTLength = 11;

inline bool opensT(const std::string& letters) {
  if (letters.size() != kTLength) return false;
  return Sha256::hex(sha256Stretched("deckboy:seal-t-check:v2:" + letters, kRounds)) ==
         "1eae1bb8396db2c2c71bfc392bad7574651ff1c005cc5ef18938f477c4dff1af";
}

inline Sha256::Digest keyT(const std::string& letters) {
  return sha256Stretched("deckboy:seal-t-key:v1:" + letters, kRounds);
}

// Pocket's buttons (a GO, b BACK, c UP, d DOWN, e LEFT, f RIGHT, g BLACK,
// h MENU) in the desk's spelling.
inline std::string deskSpelling(const std::string& pocket) {
  std::string out = pocket;
  for (char& ch : out) {
    switch (ch) {
      case 'c': ch = 'u'; break;
      case 'e': ch = 'l'; break;
      case 'f': ch = 'r'; break;
      case 'h': ch = 'e'; break;
      default: break;
    }
  }
  return out;
}

// Seal L opens on a number typed as a cue number. It is checked as it is
// typed, so it is stretched less.
inline constexpr int kLRounds = 20000;

inline bool opensL(const std::string& digits) {
  if (digits.empty() || digits.size() > 6) return false;
  return Sha256::hex(sha256Stretched("deckboy:seal-l-check:v1:" + digits, kLRounds)) ==
         "517d25403fb84af3d8d4835d0b7f1ed90cb8631979c4b9611c479d11a4f758a0";
}

inline Sha256::Digest keyL(const std::string& digits) {
  return sha256Stretched("deckboy:seal-l-key:v1:" + digits, kRounds);
}

// Seal M opens on four letters typed on the About pages, checked like seal B.
// Pocket presses buttons; notesSpelling turns its four into letters.
inline constexpr std::size_t kMLength = 4;

inline bool opensM(const std::string& letters) {
  if (letters.size() != kMLength) return false;
  return Sha256::hex(sha256Stretched("deckboy:seal-m-check:v1:" + letters, kRounds)) ==
         "b9988c67117d119ccc253871b87865a390b3068bec10b1ec6e272172fbf819a2";
}

inline Sha256::Digest keyM(const std::string& letters) {
  return sha256Stretched("deckboy:seal-m-key:v1:" + letters, kRounds);
}

// Pocket's buttons (a GO, b BACK, c UP, d DOWN, e LEFT, f RIGHT) as seal M's
// letters: as they are, but RIGHT is e.
inline std::string notesSpelling(const std::string& pocket) {
  std::string out = pocket;
  for (char& ch : out) {
    if (ch == 'f') ch = 'e';
    else if (ch == 'e') ch = 'x';   // LEFT spells nothing here
  }
  return out;
}

}  // namespace deckboy::core::seal
