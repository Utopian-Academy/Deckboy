// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

#include "engine/scratch_deck.hpp"

#include "engine/libav_decoder.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace deckboy::engine {

struct ScratchDeck::Pictures {
#if DECKBOY_INPROC_DECODE
  deckboy::libav::VideoPipeline file;
  deckboy::libav::AudioPipeline sound;
#endif
  // The last frames shown. A scratch goes over the same few again and again.
  struct Kept { long long index; std::shared_ptr<const DecodedFrame> frame; };
  std::list<Kept> kept;
  std::size_t keptBytes = 0;
};

namespace {
constexpr std::size_t kKeptBytes = 96u * 1024u * 1024u;   // about thirty 1080p frames
}

ScratchDeck::ScratchDeck() = default;

ScratchDeck::~ScratchDeck() { unload(); }

std::string ScratchDeck::problem() const {
  std::lock_guard<std::mutex> lock(problemMutex_);
  return problem_;
}

void ScratchDeck::joinLoad() {
  stop_.store(true);
#if DECKBOY_INPROC_DECODE
  if (loader_.joinable() && pictures_) {   // a file on a share that has gone must not hold the desk
    pictures_->file.requestStop();
    pictures_->sound.requestStop();
  }
#endif
  if (loader_.joinable()) loader_.join();
  stop_.store(false);
}

void ScratchDeck::unload() {
  stopPictures();
  joinLoad();
  pictures_.reset();
  sound_.clear();
  sound_.shrink_to_fit();
  state_.store(State::Empty, std::memory_order_release);
}

void ScratchDeck::load(const Clip& clip) {
  unload();
  clip_ = clip;
  {
    std::lock_guard<std::mutex> lock(problemMutex_);
    problem_.clear();
  }
  pictures_ = std::make_unique<Pictures>();
  state_.store(State::Loading, std::memory_order_release);
  loader_ = std::thread([this] { loadThread(); });
}

void ScratchDeck::loadThread() {
  auto fail = [&](const char* why) {
    {
      std::lock_guard<std::mutex> lock(problemMutex_);
      problem_ = why;
    }
    state_.store(State::Failed, std::memory_order_release);
  };
#if DECKBOY_INPROC_DECODE
  const double length = clip_.out - clip_.in;
  if (!(length > 0.0)) return fail("the clip has no length");
  if (length > kMaxSeconds) return fail("longer than 20 minutes; trim it to scratch it");
  if (!clip_.pictureFile.empty()) {
    deckboy::libav::VideoOpenParams open;
    open.path = clip_.pictureFile;
    open.format = clip_.format;
    open.randomAccess = true;
    if (!pictures_->file.open(open)) return fail("cannot read the picture");
  }
  if (!clip_.soundFile.empty()) {
    auto& file = pictures_->sound;
    deckboy::libav::AudioOpenParams open;
    open.path = clip_.soundFile;
    open.startSeconds = clip_.in;
    open.sampleRate = clip_.rate;
    open.audioTrack = clip_.audioTrack;
    // A clip without sound opens as nothing, and turns silently.
    if (file.open(open)) {
      const auto want = static_cast<std::size_t>(length * clip_.rate) * 2;
      sound_.resize(want);
      std::size_t have = 0;
      while (have < want && !stop_.load()) {
        const int got = file.read(sound_.data() + have, static_cast<int>(std::min<std::size_t>(want - have, 16384)));
        if (got <= 0) break;
        have += static_cast<std::size_t>(got);
      }
      sound_.resize(have - have % 2);
    }
  }
  if (stop_.load()) return;
  state_.store(State::Ready, std::memory_order_release);
#else
  fail("this build cannot scratch");
#endif
}

void ScratchDeck::startSoundAt(double place, double speed) { voice_.startPlaying(place, clip_.rate, speed); }

void ScratchDeck::renderSound(std::int16_t* out, std::size_t frames) {
  places_.resize(frames);
  platter_.render(places_.data(), frames, clip_.rate);
  voice_.render(sound_.data(), sound_.size() / 2, clip_.rate, places_.data(), frames, platter_.loops(), out);
}

void ScratchDeck::startPictures() {
  if (!pictures_ || clip_.pictureFile.empty() || pictureThread_.joinable()) return;
  pictureStop_.store(false);
  pictureThread_ = std::thread([this] { pictureThread(); });
}

void ScratchDeck::stopPictures() {
  pictureStop_.store(true);
  if (pictureThread_.joinable()) pictureThread_.join();
  std::lock_guard<std::mutex> lock(freshMutex_);
  fresh_.clear();
}

void ScratchDeck::pictureThread() {
#if DECKBOY_INPROC_DECODE
  long long shown = -1;
  double fetchTakes = 0.005;
  const double fps = clip_.fps > 0.5 ? clip_.fps : 30.0;
  const double length = clip_.out - clip_.in;
  const auto last = static_cast<long long>(std::max(0.0, std::ceil((clip_.in + length) * fps - 1e-3) - 1.0));
  while (!pictureStop_.load()) {
    // The desk takes a picture once a frame, so one fetched for NOW is up to a
    // frame old when it is seen. It is fetched for when it will be: the next
    // time the desk comes round that this fetch can still make.
    const auto began = std::chrono::steady_clock::now();
    const double every = takenEvery_.load(std::memory_order_relaxed);
    double ahead = 0.0;
    if (every > 0.0) {
      const double since = std::chrono::duration<double>(began.time_since_epoch()).count() - takenAt_.load(std::memory_order_relaxed);
      ahead = every - since;
      while (ahead < fetchTakes && every > 0.001) ahead += every;
      ahead = std::clamp(ahead, 0.0, 0.05);
    }
    const double place = placeIn(ahead);
    const double due = every > 0.0 ? std::chrono::duration<double>(began.time_since_epoch()).count() + ahead : 0.0;
    const long long want = std::clamp(static_cast<long long>(std::floor((clip_.in + place) * fps + 1e-6)), 0LL, last);
    if (want == shown) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      continue;
    }
    std::shared_ptr<const DecodedFrame> picture;
    auto& kept = pictures_->kept;
    const auto hit = std::find_if(kept.begin(), kept.end(), [&](const Pictures::Kept& k) { return k.index == want; });
    if (hit != kept.end()) {
      kept.splice(kept.begin(), kept, hit);
      picture = kept.front().frame;
    } else {
      auto made = std::make_shared<DecodedFrame>();
      const auto from = std::chrono::steady_clock::now();
      // Asked for by its middle, so a time that rounds a hair early is still it.
      if (!pictures_->file.frameAt((static_cast<double>(want) + 0.5) / fps, *made)) {
        shown = want;   // a frame that cannot be read: the one before it stays up
        continue;
      }
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
      if (ms > slowestMs_.load()) slowestMs_.store(ms);
      fetchTakes += (ms / 1000.0 - fetchTakes) * 0.2;
      pictures_->keptBytes += made->pixels.size();
      kept.push_front({want, made});
      while (kept.size() > 2 && pictures_->keptBytes > kKeptBytes) {
        pictures_->keptBytes -= kept.back().frame->pixels.size();
        kept.pop_back();
      }
      picture = std::move(made);
    }
    shown = want;
    auto copy = std::make_unique<DecodedFrame>(*picture);
    std::lock_guard<std::mutex> lock(freshMutex_);
    if (fresh_.size() >= 4) fresh_.pop_front();
    fresh_.push_back({due, std::move(copy)});
  }
#endif
}

double ScratchDeck::heardPlace() const { return placeIn(0.0); }

double ScratchDeck::placeIn(double seconds) const {
  const double length = platter_.length();
  double place = platter_.position() + platter_.velocity() * (seconds - soundAhead_.load(std::memory_order_relaxed));
  if (platter_.loops() && length > 0.0) {
    place = std::fmod(place, length);
    return place < 0.0 ? place + length : place;
  }
  return std::clamp(place, 0.0, length);
}

bool ScratchDeck::takePicture(DecodedFramePtr& out) {
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  const double every = now - takenAt_.exchange(now, std::memory_order_relaxed);
  const double was = takenEvery_.load(std::memory_order_relaxed);
  if (every < 0.1) takenEvery_.store(was > 0.0 ? was + (every - was) * 0.1 : every, std::memory_order_relaxed);
  // The newest that is due by now. One fetched for the time after this one waits
  // for it: taken as soon as it was there, as it was until 2027-01-01, it came
  // a whole frame before its sound (21 ms in a recording at 30 frames a second).
  const double until = now + takenEvery_.load(std::memory_order_relaxed) * 0.5;
  std::lock_guard<std::mutex> lock(freshMutex_);
  bool got = false;
  while (!fresh_.empty() && fresh_.front().due <= until) {
    out = std::move(fresh_.front().picture);
    fresh_.pop_front();
    got = true;
  }
  return got;
}

}  // namespace deckboy::engine
