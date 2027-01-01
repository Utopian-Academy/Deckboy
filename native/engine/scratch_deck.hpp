// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// scratch_deck.hpp -- a clip on a platter: its sound in memory, its picture
// one frame at a time from a file whose every frame stands alone, both read
// from the one place the Platter (core/platter.hpp) says the needle is.
//
// MediaEngine owns one per deck and hands its cue over to it when a hand
// takes hold (MediaEngine::engageVinyl). Threads: load() works on its own;
// renderSound() is the deck's audio thread; pictures are fetched on a third,
// so neither a slow disk nor a big frame holds up the sound or the desk.
// ============================================================================

#pragma once

#include "core/platter.hpp"
#include "core/types.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <list>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace deckboy::engine {

using DecodedFramePtr = std::unique_ptr<DecodedFrame>;

class ScratchDeck {
 public:
  struct Clip {
    std::string cueId;         // whose it is
    std::string pictureFile;   // empty: sound only
    std::string soundFile;     // empty: picture only
    int audioTrack = 0;
    int rate = 48000;          // the deck's own sample rate
    double in = 0.0;           // the part of the clip on the record, in seconds
    double out = 0.0;
    double fps = 30.0;
    FramePixelFormat format = FramePixelFormat::NV12;
    // Not the format: a look added later is met by converting the frame.
    bool operator==(const Clip& o) const {
      return cueId == o.cueId && pictureFile == o.pictureFile && soundFile == o.soundFile && audioTrack == o.audioTrack &&
             rate == o.rate && in == o.in && out == o.out && fps == o.fps;
    }
  };
  enum class State { Empty, Loading, Ready, Failed };

  // Sound longer than this is not held in memory (11.5 MB a minute).
  static constexpr double kMaxSeconds = 20.0 * 60.0;

  ScratchDeck();
  ~ScratchDeck();
  ScratchDeck(const ScratchDeck&) = delete;
  ScratchDeck& operator=(const ScratchDeck&) = delete;

  void load(const Clip& clip);
  void unload();
  State state() const { return state_.load(std::memory_order_acquire); }
  const Clip& clip() const { return clip_; }
  std::string problem() const;

  vinyl::Platter& platter() { return platter_; }
  const vinyl::Platter& platter() const { return platter_; }

  // From here on pictures are fetched as the platter moves.
  void startPictures();
  void stopPictures();
  // How far the sound handed out is ahead of the speakers: the picture is
  // read that far behind the needle, so the two are seen and heard together.
  void setSoundAhead(double seconds) { soundAhead_.store(seconds, std::memory_order_relaxed); }

  // The deck's audio thread: the next `frames` of interleaved stereo.
  void renderSound(std::int16_t* out, std::size_t frames);
  void startSoundAt(double place, double speed);

  // Where the clip is for someone listening: the needle, less what is still
  // on its way to the speakers.
  double heardPlace() const;
  // And where it will be a moment from now, as it is going.
  double placeIn(double seconds) const;

  // The newest picture, if there is one since the last call.
  bool takePicture(DecodedFramePtr& out);
  // For tests and the bug report: the slowest fetch since the last call, ms.
  double takeSlowestFetchMs() { return slowestMs_.exchange(0.0); }

 private:
  void loadThread();
  void pictureThread();
  void joinLoad();

  Clip clip_;
  std::atomic<State> state_ {State::Empty};
  std::atomic<bool> stop_ {false};
  std::thread loader_;
  mutable std::mutex problemMutex_;
  std::string problem_;

  std::vector<std::int16_t> sound_;   // written by the loader, read once Ready
  vinyl::Platter platter_;
  vinyl::VinylSound voice_;
  std::vector<double> places_;

  struct Pictures;                    // the open file (libav stays in the .cpp)
  std::unique_ptr<Pictures> pictures_;
  std::thread pictureThread_;
  std::atomic<bool> pictureStop_ {false};
  std::atomic<double> soundAhead_ {0.0};
  std::atomic<double> takenAt_ {0.0};      // when the desk last asked for a picture
  std::atomic<double> takenEvery_ {0.0};   // and how often it does
  std::mutex freshMutex_;
  struct Fresh {
    double due;                            // the desk's round it was fetched for (steady clock, s)
    DecodedFramePtr picture;
  };
  std::deque<Fresh> fresh_;
  std::atomic<double> slowestMs_ {0.0};
};

}  // namespace deckboy::engine
