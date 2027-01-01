// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// record_frame_queue.hpp -- every picture once, in order, into a recording.
//
// A recording writes rate x elapsed pictures, counted on its own clock; the
// pictures arrive when the output has drawn them and the card has handed them
// over. Same rate, two clocks, and both jitter by a few milliseconds. With only
// the NEWEST picture kept, two arriving between two writes lost the first one,
// and the write after found nothing new and wrote the second again: one picture
// skipped and another doubled, for no reason but timing. MEASURED beside a
// 4K60 output: 14 doubled and 7 skipped in 390 frames, 30 and 30 with a blur on.
//
// So the pictures wait their turn here, a couple deep. The recording is that
// much further behind the output, and its sound waits with it.
//
// A take starts once its pictures come evenly (SteadyStart): opening an encoder and
// the card's readback holds the loop for a moment, and the take's first pictures were
// the ones it doubled.
//
// Nothing here knows what a picture is, so tools/record_frame_queue_check.cpp
// can run it without a card, a window or a clock.
// ============================================================================

#ifndef DECKBOY_CORE_RECORD_FRAME_QUEUE_HPP
#define DECKBOY_CORE_RECORD_FRAME_QUEUE_HPP

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>

namespace deckboy::core {

template <typename Frame>
class RecordFrameQueue {
 public:
  // How many pictures wait while all is well: two at 50 and 60, where a few
  // milliseconds are a good part of a frame, one at the slower rates.
  static std::size_t cushionFor(double rate) { return rate >= 45.0 ? 2 : 1; }

  void setRate(double rate) {
    cushion_ = cushionFor(rate);
    window_ = std::max(30, static_cast<int>(rate * 2.0));
  }
  std::size_t cushion() const { return cushion_; }
  std::size_t waiting() const { return waiting_.size(); }
  // Enough waiting to start writing.
  bool ready() const { return waiting_.size() > cushion_; }

  // One the output has drawn. Bounded: when nobody is writing (the encoder is
  // still opening, or cannot keep up) the oldest goes, never more than a few
  // pictures of memory.
  void push(Frame frame) {
    waiting_.push_back(std::move(frame));
    if (waiting_.size() > cushion_ + 3) {
      waiting_.pop_front();
      ++skipped_;
    }
  }

  // The next one to write, or nothing when none has come: the caller writes
  // the last one again. That leaves the queue one deeper than it was, so a
  // machine that jitters more than the cushion is doubled once, not for ever.
  std::optional<Frame> next() {
    if (waiting_.empty()) {
      ++repeated_;
      lowest_ = 0;
      return std::nullopt;
    }
    Frame frame = std::move(waiting_.front());
    waiting_.pop_front();
    // An output that runs a hair faster than the recording's clock fills the
    // queue by one picture every so often. It goes back by leaving one out,
    // only once the queue has stood too deep for two seconds running.
    lowest_ = std::min(lowest_, waiting_.size());
    if (++taken_ >= window_) {
      if (lowest_ > cushion_) {
        waiting_.pop_front();
        ++skipped_;
      }
      taken_ = 0;
      lowest_ = static_cast<std::size_t>(-1);
    }
    return frame;
  }

  // Out with what does not belong to the take that is opening (another size,
  // another kind): none of it counts as left out.
  template <typename Fits>
  void keepOnly(Fits fits) {
    waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(), [&](const Frame& f) { return !fits(f); }),
                   waiting_.end());
  }

  // The newest ones a take starts with; what gathered before it is no loss.
  void startWith(std::size_t newest) {
    while (waiting_.size() > newest) waiting_.pop_front();
    forgetCounts();
  }

  void clear() {
    waiting_.clear();
    taken_ = 0;
    lowest_ = static_cast<std::size_t>(-1);
  }

  // Since the take began, for the log.
  std::uint64_t repeated() const { return repeated_; }
  std::uint64_t skipped() const { return skipped_; }
  void forgetCounts() { repeated_ = skipped_ = 0; }

 private:
  std::deque<Frame> waiting_;
  std::size_t cushion_ = 2;
  int window_ = 120;
  int taken_ = 0;
  std::size_t lowest_ = static_cast<std::size_t>(-1);
  std::uint64_t repeated_ = 0;
  std::uint64_t skipped_ = 0;
};

// WHEN A TAKE BEGINS. Once a run of pictures has come, each in its time: a tenth of a
// second of them, three at least.
struct SteadyStart {
  std::uint64_t lastMs = 0;
  int inTime = 0;

  void arrived(std::uint64_t atMs, double rate) {
    const double gap = lastMs != 0 && atMs > lastMs ? static_cast<double>(atMs - lastMs) : 0.0;
    inTime = lastMs != 0 && gap <= 1.6 * 1000.0 / std::max(1.0, rate) ? inTime + 1 : 0;
    lastMs = atMs;
  }
  bool steady(double rate) const { return inTime >= std::max(3, static_cast<int>(rate * 0.1)); }
  void restart() { lastMs = 0; inTime = 0; }
};

// WHICH OF AN OUTPUT'S PICTURES A SINK TAKES. The output draws at its own
// rate, the sink runs at another, and the loop only looks once a picture.
//
// A RUNNING DEADLINE, not "long enough since the last one": that took the
// first look AFTER the interval, and a 25 fps stream off a 60 Hz output went
// out at 20 (MEASURED). And the picture NEAREST the deadline, not the first
// one after it, or jitter takes one twice and leaves out the next.
struct EgressCadence {
  double dueMs = 0.0;
  double lastLookMs = 0.0;
  double lookGapMs = 0.0;   // how far apart this output's pictures are, smoothed
  int looks = 0;
  std::uint64_t clipPicture = 0;   // the clip's picture at the last look...
  double clipChangedMs = 0.0;      // ...when it came...
  double clipGapMs = 0.0;          // ...and how far apart they come, smoothed
  int clipChanges = 0;
  // What the file has to show for it, beside the queue's own counts: pictures of
  // the clip the output never showed (it was late, or it caught up with the clock),
  // and ones taken a second time because the output still showed them.
  std::uint64_t neverShown = 0, shownAgain = 0;
  std::uint64_t takenPicture = 0;

  // `recording`: its pictures go through a RecordFrameQueue, so it can have
  // every one of an output that draws no faster than it writes, whenever they
  // come, and its deadline leans towards the pictures themselves, so it never
  // sits halfway between two of them and picks by jitter.
  //
  // `picture`: which of its pictures the clip on top shows now; 0 when there is
  // no clip, or its rate is not the recording's.
  // A 24, 25 or 50 fps clip does not divide a 60 Hz output: its pictures stand
  // for two refreshes, then three, and no evenly spaced look at them meets each
  // one once. So a recording at the clip's own rate takes each picture as it
  // arrives. (That is the usual recording: its rate follows the clip's.)
  bool take(double nowMs, double intervalMs, bool haveOne, bool recording, std::uint64_t picture = 0) {
    const bool taken = choose(nowMs, intervalMs, haveOne, recording, picture);
    if (!taken) return false;
    if (picture != 0 && takenPicture != 0) {
      // A loop or a jump starts the numbers elsewhere: that is no loss.
      // A clip that stands still is no loss either.
      if (picture == takenPicture) shownAgain += nowMs - clipChangedMs < intervalMs * 4.0 ? 1 : 0;
      else if (picture > takenPicture && picture - takenPicture <= 30) neverShown += picture - takenPicture - 1;
    }
    takenPicture = picture;
    return true;
  }
  void forgetCounts() { neverShown = shownAgain = 0; }

 private:
  bool choose(double nowMs, double intervalMs, bool haveOne, bool recording, std::uint64_t picture) {
    if (lastLookMs > 0.0) {
      const double gap = std::clamp(nowMs - lastLookMs, 0.0, 250.0);
      looks = std::min(looks + 1, 40);
      lookGapMs += (gap - lookGapMs) / looks;
    }
    lastLookMs = nowMs;
    const bool arrived = picture != 0 && picture != clipPicture;
    if (arrived) {
      const double gap = nowMs - clipChangedMs;
      if (clipPicture == 0 || gap > intervalMs * 4.0) {
        clipChanges = 0;   // the first, or the first after a pause
        clipGapMs = intervalMs;
      } else {
        clipGapMs += (gap - clipGapMs) * 0.1;
        ++clipChanges;
      }
      clipChangedMs = nowMs;
    }
    clipPicture = picture;
    const bool followsClip = recording && picture != 0 &&
                             (clipChanges < 12 || std::abs(clipGapMs - intervalMs) < intervalMs * 0.1);
    if (recording && lookGapMs > intervalMs * (followsClip ? 0.97 : 0.9)) {
      dueMs = nowMs + intervalMs;
      return true;
    }
    if (followsClip && haveOne) {
      // None for an interval and three quarters: the clip is held or paused,
      // and what is drawn over it still moves. Then by the deadline, below.
      if (arrived) {
        dueMs = nowMs + intervalMs;
        return true;
      }
      if (nowMs < clipChangedMs + intervalMs * 1.75) return false;
    }
    // Nearer to the deadline than the next picture will be: half the gap
    // between two of the OUTPUT's pictures. Half of its own interval was the
    // edge itself for a 30 fps recording of a 60 Hz output, where every other
    // picture sits right on it, and jitter chose.
    const double reachMs = (lookGapMs > 0.0 ? std::min(lookGapMs, intervalMs) : intervalMs) * 0.5;
    if (haveOne && dueMs > 0.0 && nowMs < dueMs - reachMs) return false;
    if (dueMs <= 0.0) {
      dueMs = nowMs + intervalMs;
      return true;
    }
    const double late = nowMs - dueMs;
    // Late by more than a whole interval (a stall): on to the next deadline
    // that is still ahead, without firing a burst to catch up.
    dueMs += late < intervalMs ? intervalMs + (recording ? late * 0.1 : 0.0)
                               : (std::floor(late / intervalMs) + 1.0) * intervalMs;
    return true;
  }
};

}  // namespace deckboy::core

#endif  // DECKBOY_CORE_RECORD_FRAME_QUEUE_HPP
