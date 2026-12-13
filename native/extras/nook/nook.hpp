// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// nook.hpp -- a few things kept closed until seal M opens (core/seal.hpp). Its
// implementation, nook.cpp, is generated; do not edit it.
#pragma once

#include <cstdint>
#include <vector>

namespace deckboy::extras::nook {

bool isOpen();
enum class Text { Title, Play, Stop, Show, Save, Close, Back, Page, Saved, NotSaved, Opening, SavedPhone };
// "" while closed. Page, Saved, NotSaved, SavedPhone are i18n::format templates.
const char* text(Text which);

int count();                    // items; 0 while closed
const char* name(int item);     // "" while closed
double seconds(int item);       // its length
bool chip(int item);            // played by the desk's own chip sound, not from a file
int pages(int item);
const char* fileName(int item); // for saving its document

// Bytes, read from the sealed file on first use (any thread). False when
// closed, missing or damaged.
bool sound(int item, std::vector<std::uint8_t>& out);
bool page(int item, int n, std::vector<std::uint8_t>& out);   // n from 0
bool document(int item, std::vector<std::uint8_t>& out);

}  // namespace deckboy::extras::nook
