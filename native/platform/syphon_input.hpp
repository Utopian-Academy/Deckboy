// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.
// ============================================================================
// syphon_input.hpp — receive a Syphon server natively (macOS).
//
// The Mac half of a Syphon/Spout source cue. The same shape as SpoutInput
// (spout_input.hpp), so the engine treats the two alike: BGRA frames from a
// thread of the receiver's own, a server chosen by name, or whatever is
// serving when no name is given.
//
// A Syphon server shares its frames as an IOSurface. Syphon's client classes
// (built from Syphon-Framework's own sources, see CMakeLists.txt) say when a
// new frame has arrived and hand back that surface; this locks it for reading
// and passes the rows on. No OpenGL and no Metal device are needed for that.
//
// Servers are found through SyphonServerDirectory, which hears the servers'
// announcements as distributed notifications on the MAIN run loop -- SDL's
// event pump keeps it turning. So start() and discoverServers() must be
// called on the main thread the first time; the engine does.
//
// Used by: MediaEngine, for Syphon/Spout source cues on macOS
// (DECKBOY_HAS_SYPHON_INPUT).
// ============================================================================
#ifndef DECKBOY_PLATFORM_SYPHON_INPUT_HPP
#define DECKBOY_PLATFORM_SYPHON_INPUT_HPP

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace deckboy::platform::video {

class SyphonInput {
 public:
  SyphonInput();
  ~SyphonInput();

  SyphonInput(const SyphonInput&) = delete;
  SyphonInput& operator=(const SyphonInput&) = delete;

  // BGRA, top-down; `stride` is the row length in bytes (an IOSurface's rows
  // are often padded). Called on Syphon's own thread.
  using FrameCallback =
    std::function<void(const std::uint8_t* bgra, int width, int height, int stride)>;
  void onFrame(FrameCallback cb);

  // An empty name takes the first server, which is what a receiver with
  // nothing chosen should do. Otherwise the name is matched exactly against
  // "App - Server" (as discoverServers spells it), the server's own name, or
  // the app's name, in that order. A server that is not there yet, or goes
  // away, is waited for and taken when it appears.
  bool start(const std::string& serverName);
  void stop();
  bool running() const { return running_.load(std::memory_order_acquire); }

  // Why there is no picture, in words an operator can act on.
  std::string lastError() const;

  // Is Syphon receive possible in this build at all?
  static bool available(std::string* whyNot = nullptr);

  // Servers advertising right now, as "App - Server" (or just the app's name
  // when the server has none).
  static std::vector<std::string> discoverServers();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::atomic<bool> running_{false};
};

}  // namespace deckboy::platform::video

#endif  // DECKBOY_PLATFORM_SYPHON_INPUT_HPP
