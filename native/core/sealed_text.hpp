// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// sealed_text.hpp -- a table of strings kept encrypted in the program until
// its key is known (core/seal.hpp).
//
// A generated file defines the pieces: the text buffer (zeros until opened),
// each string's offset, the sealed bytes, their nonce and a check. Every
// pointer into the buffer is valid from the start, so code may hold one
// before the table opens; it reads as "" until then.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "core/sha256.hpp"

namespace deckboy::core::sealed {

struct Table {
  char* text;                  // size bytes, zeros until opened
  const std::uint8_t* bytes;   // the sealed form of the same size
  std::size_t size;
  const std::uint8_t* nonce;   // 8 bytes
  const char* check;           // hex SHA-256 of the opened text
  bool opened = false;

  bool open(const Sha256::Digest& key) {
    if (opened) return true;
    std::string plain(reinterpret_cast<const char*>(bytes), size);
    sha256Keystream(key, nonce, 8, reinterpret_cast<std::uint8_t*>(plain.data()), plain.size());
    if (Sha256::hex(Sha256::of(plain)) != check) return false;
    std::memcpy(text, plain.data(), size);
    opened = true;
    return true;
  }
};

}  // namespace deckboy::core::sealed
