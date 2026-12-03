// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// vat.hpp -- a source kept closed until its seal opens (core/seal.hpp, seal
// T). Its implementation, vat.cpp, is generated; do not edit it.
#pragma once

#include <cstdint>
#include <vector>

namespace deckboy::extras::vat {

// The picture at `cellPx` pixels a cell (1: the small one) for `seconds` of
// wall-clock time, sized width x height. False while closed.
bool frame(double seconds, int cellPx, std::vector<std::uint8_t>& rgba, int& width, int& height);
int columns();   // cells across
int rows();      // cells down
bool isOpen();

enum class Text { Name, SmallName, CueName, Opened, Clock };
// "" while closed.
const char* text(Text which);

}  // namespace deckboy::extras::vat
