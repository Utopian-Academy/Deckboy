// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.
//
// WHO IS ON THE GRAPHICS CARD. An output Windows composes shares the card with
// every other program on the computer: on a laptop on 2027-01-01, with a
// minimized Terminal on a quarter of the card, a bare full-screen window lost
// five refreshes a second. Deckboy can't close those programs, but it can say
// which one is in the way instead of "missing frames" alone, and that is what
// an operator can act on before doors.
//
// Windows counts the time each program keeps each of the card's engines busy
// (the same numbers as Task Manager's GPU column). Elsewhere this says nothing.
#pragma once

#include <string>
#include <vector>

namespace deckboy::platform {

struct CardUser {
  unsigned long pid = 0;
  std::string program;   // "WindowsTerminal", no path and no window title
  double percent = 0.0;  // of its busiest engine, over the time it was watched
  std::string engine;    // "3D", "Copy", "VideoEncode"...
};

// Watches the card between two calls. Opening it and each look take some
// milliseconds: keep it off the main thread.
class CardWatch {
 public:
  CardWatch();
  ~CardWatch();
  CardWatch(const CardWatch&) = delete;
  CardWatch& operator=(const CardWatch&) = delete;
  bool ok() const { return query_ != nullptr; }
  // What each program used since the last call (or since this was made), the
  // most first. Windows' own compositor is in it as "dwm".
  std::vector<CardUser> sinceLast();

 private:
  void* query_ = nullptr;
  void* counter_ = nullptr;
};

// The program that used the card most over `seconds`, Deckboy and Windows'
// own compositor left out; an empty name where none used `leastPercent`.
// Waits that long: never call it on the main thread.
CardUser busiestOtherProgram(double seconds, double leastPercent);

}  // namespace deckboy::platform
