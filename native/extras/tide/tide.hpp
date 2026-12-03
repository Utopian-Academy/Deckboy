// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// tide.hpp -- lines kept scrambled in the program until they are wanted. Its
// implementation, tide.cpp, is generated; do not edit it.
#pragma once

namespace deckboy::extras::tide {

void open();
bool isOpen();
int count();
const char* line(int i);    // "" while closed
const char* punch(int i);   // nullptr: none
const char* notice();       // "" while closed

}  // namespace deckboy::extras::tide
