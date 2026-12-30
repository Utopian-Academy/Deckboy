// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// music_live.hpp -- THE ONE SONG THAT PLAYS NOW, and who is listening.
//
// The tracker's music mode has one engine (core/music_engine.hpp) and two
// places its sound can go:
//   * the DESK: its own audio stream, for writing the song (never the
//     programme's, never a deck's);
//   * a DECK carrying the "tracker" source: the song as a cue, so it goes
//     wherever that deck goes -- outputs, the multiview, a recording, a
//     stream -- with the deck's fader, fades and routing.
// One clock cannot be pulled by two listeners, so a deck wins: while a deck
// has pulled sound in the last moment, the desk's stream is left alone, and
// the picture follows the deck's sound. A song the deck started stops when
// the deck stops pulling (the cue was taken off), so a STOP on the playlist
// never leaves the music running on the desk's speakers.
//
// The picture is drawn at the time the sound is AT, not the time it was
// rendered: each pull says how much the listener still had queued, and the
// time between pulls is carried on the wall clock.
#pragma once

#include "core/music_engine.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace deckboy::music {

class Live {
 public:
  static Live& get() {
    static Live live;
    return live;
  }

  std::mutex& mutex() { return mutex_; }
  Engine& engine() { return engine_; }
  const Engine& engine() const { return engine_; }

  enum class Sink { None, Desk, Deck };

  // A deck takes the song: it plays from the top unless it already plays.
  // Call with the mutex held.
  void deckTook(std::uint64_t wallMs) {
    lastDeckPullMs_ = wallMs;
    if (!engine_.playing()) {
      engine_.play(Engine::Mode::Song);
      startedByDeck_ = engine_.playing();
      // No song in the engine yet (the desk had not used the music mode
      // since the show opened): the desk starts it on its next frame.
      deckWantsStart_ = !engine_.playing();
    }
  }

  // The deck still carries the song, with sound queued from before. Mutex held.
  void deckStillListening(std::uint64_t wallMs) { lastDeckPullMs_ = wallMs; }

  // Sound for a deck: `frames` stereo frames at the engine's rate. queued:
  // seconds the deck still has queued ahead of this. Mutex held.
  void pullForDeck(float* out, int frames, double queuedSeconds, std::uint64_t wallMs) {
    deckSeen_.pulls.fetch_add(1, std::memory_order_relaxed);
    // The audio pull advances the same engine clock. If the next tick
    // becomes silent again, do not replay time from an older silent epoch.
    if (frames > 0) silentWallMs_ = 0;
    engine_.render(out, frames);
    lastDeckPullMs_ = wallMs;
    markHeard(Sink::Deck, queuedSeconds + static_cast<double>(frames) / engine_.rate(), wallMs);
  }

  // Sound for the desk's own stream. Mutex held.
  void pullForDesk(float* out, int frames, double queuedSeconds, std::uint64_t wallMs) {
    if (frames > 0) silentWallMs_ = 0;
    engine_.render(out, frames);
    markHeard(Sink::Desk, queuedSeconds + static_cast<double>(frames) / engine_.rate(), wallMs);
  }

  // No sound to play it on (no device for the desk, or a deck with none or
  // with the cue's sound off): the song still moves, on the wall clock, so
  // the picture plays and the rows go by. Mutex held.
  void advanceSilently(std::uint64_t wallMs, Sink sink = Sink::Desk) {
    if (silentWallMs_ == 0 || wallMs < silentWallMs_ || wallMs - silentWallMs_ > 500) silentWallMs_ = wallMs;
    const int frames = static_cast<int>((wallMs - silentWallMs_) * static_cast<std::uint64_t>(engine_.rate()) / 1000u);
    if (frames <= 0) return;
    silentWallMs_ += static_cast<std::uint64_t>(frames) * 1000u / static_cast<std::uint64_t>(engine_.rate());
    scratch_.resize(static_cast<std::size_t>(frames) * 2u);
    engine_.render(scratch_.data(), frames);
    markHeard(sink, 0.0, wallMs);
  }

  // A deck has pulled sound within the last moment.
  bool deckListening(std::uint64_t wallMs) const { return lastDeckPullMs_ > 0 && wallMs - lastDeckPullMs_ < 300; }
  bool startedByDeck() const { return startedByDeck_; }
  void clearStartedByDeck() { startedByDeck_ = false; }
  Sink lastSink() const { return sink_; }

  // Where the sound coming out of the speakers is, on the engine's clock:
  // what was rendered, less what was still queued, plus the wall time since.
  double heardTime(std::uint64_t wallMs, double latency = 0.02) const {
    if (sink_ == Sink::None) return engine_.now();
    const double since = std::max(0.0, static_cast<double>(wallMs - heardWallMs_) / 1000.0);
    return std::min(engine_.now(), heardRendered_ - heardQueued_ - engine_.latencySeconds() + since - latency);
  }

  // The picture's shape on a deck: 0 = 9:16 as PoopTracker's video (letter-
  // or pillarboxed), 1 = the output's own shape. The show's, set by the desk.
  void setShape(int shape) { shape_ = shape; }
  int shape() const { return shape_; }

  // The deck stopped listening: a song it started stops too.
  void service(std::uint64_t wallMs) {
    if (deckWantsStart_) {
      deckWantsStart_ = false;
      if (deckListening(wallMs) && !engine_.playing()) {
        engine_.play(Engine::Mode::Song);
        startedByDeck_ = engine_.playing();
      }
    }
    if (startedByDeck_ && !deckListening(wallMs)) {
      if (engine_.playing()) engine_.stop();
      startedByDeck_ = false;
    }
  }

 private:
  Live() = default;
  void markHeard(Sink s, double queuedAfter, std::uint64_t wallMs) {
    sink_ = s;
    heardRendered_ = engine_.now();
    heardQueued_ = queuedAfter;
    heardWallMs_ = wallMs;
  }

  std::mutex mutex_;
  Engine engine_ {48000};
  std::uint64_t lastDeckPullMs_ = 0;
  bool startedByDeck_ = false;
  std::uint64_t silentWallMs_ = 0;
  std::vector<float> scratch_;
  bool deckWantsStart_ = false;

 public:
  // WHAT THE DECK PATH SAW, for MUSIC's status line: whether a deck carrying
  // the source got as far as asking for sound, and why not when it did not.
  // Written by a deck's own update without the mutex, hence atomics.
  struct DeckSeen {
    std::atomic<std::uint64_t> asks {0};    // queueTrackerMusic entered
    std::atomic<std::uint64_t> pulls {0};   // sound pulled for the deck
    std::atomic<int> flags {0};             // 1 a picture, 2 an audio stream, 4 the cue's sound on
    std::atomic<int> lateUs {0};            // how long the picture waits for the cue's plugins
  };
  DeckSeen& deckSeen() { return deckSeen_; }

 private:
  DeckSeen deckSeen_;
  Sink sink_ = Sink::None;
  double heardRendered_ = 0.0;
  double heardQueued_ = 0.0;
  std::uint64_t heardWallMs_ = 0;
  int shape_ = 0;
};

}  // namespace deckboy::music
