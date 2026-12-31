// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.
#pragma once

namespace deckboy::cardpicture {

// Deckboy --card-check [software] [views]: 0 when the card makes a clip's
// pictures and they are right (card_picture_check.cpp).
int runCheck(bool software, bool views);

}  // namespace deckboy::cardpicture
