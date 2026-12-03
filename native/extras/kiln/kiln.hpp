// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// kiln.hpp -- text kept closed until seal L opens (core/seal.hpp). Its
// implementation, kiln.cpp, is generated; do not edit it.
#pragma once

namespace deckboy::extras::kiln {

bool isOpen();
enum class Text { Label, Found, FoundPocket };
// "" while closed.
const char* text(Text which);

}  // namespace deckboy::extras::kiln
