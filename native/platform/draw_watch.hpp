// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// draw_watch.hpp — notices a drawing call that never comes back.
//
// Deckboy draws the desk and every output on one thread. A clip's decoder that
// hangs in the graphics driver is dealt with elsewhere (libav_decoder.cpp, its
// own thread); when the DRAWING hangs there is no thread left to deal with
// anything, and Windows only resets the card for some hangs. This is the
// thread that is left: the main loop marks what it is about to draw, and if
// one mark stands for longer than any healthy frame could take, `onStuck` runs
// here (App::restartAfterHang starts Deckboy again at its place).
//
// It must never take a healthy show for a stuck one:
//   * only time spent inside a mark counts, so a slow open, a dialog or a long
//     load does not;
//   * time the computer slept, or this process did not run (a debugger, a
//     suspended process), starts the count again;
//   * a main thread that is WORKING is given three times as long;
//   * on Windows the main thread's stack has to be inside Direct3D or a
//     graphics driver. A drawing held up by a dead network drive is not.
// ============================================================================

#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace deckboy::platform {

class DrawWatch {
 public:
  struct Options {
    int limitMs = 10000;        // Windows itself gives a card up to 7 s
    bool wantDriver = true;     // Windows: only a stack inside the driver counts
    bool restart = true;        // false: only say where the loop was held
  };
  // `where` is the mark, `stack` the modules the main thread is in (Windows).
  using Stuck = std::function<void(const std::string& where, double seconds, const std::string& stack)>;

  DrawWatch() = default;
  ~DrawWatch() { stop(); }
  DrawWatch(const DrawWatch&) = delete;
  DrawWatch& operator=(const DrawWatch&) = delete;

  // Call on the thread that draws.
  void start(Options options, Stuck onStuck);
  void stop();

  // What is about to be drawn (a literal; it is only pointed at), and that
  // nothing is. Two stores: cheap enough for every output of every frame.
  void mark(const char* what) {
    what_.store(what, std::memory_order_relaxed);
    serial_.fetch_add(1, std::memory_order_release);
  }
  void clear() { mark(nullptr); }

  // WHERE THE LOOP WAS HELD (Windows). "The desk took 3956 ms" named no
  // culprit on a laptop nobody could look at, so when one turn of the main loop
  // passes a third of a second, and again past a second and a half, its stack
  // goes to the log: the functions, where their names are known, else module
  // and offset. The first dozen of a run.
  void beat() { beat_.fetch_add(1, std::memory_order_release); }

  bool running() const { return thread_.joinable(); }

 private:
  void run();

  Options options_;
  Stuck onStuck_;
  std::atomic<const char*> what_ {nullptr};
  std::atomic<unsigned long long> serial_ {0};
  std::atomic<unsigned long long> beat_ {0};
  std::atomic<bool> stop_ {false};
  std::thread thread_;
  unsigned long long mainThread_ = 0;
};

// Starts this program again with `args` (none of its files or sockets
// inherited) and says whether it could.
bool startAgain(const std::vector<std::string>& args);

// Ends this process at once: no destructors, nothing waited for. For when a
// thread is inside a driver call that will not return.
[[noreturn]] void endNow(int code);

long long thisProcess();
// Until that process is over; false if it still is not after `milliseconds`.
bool waitForProcess(long long pid, int milliseconds);

}  // namespace deckboy::platform
