// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// media_engine_vinyl.ipp -- the live cue as a record under a hand.
// Included by media_engine.cpp.
//
// The decoders play forwards, a tenth of a second of sound ahead of the
// speakers, and start again at every jump: right for a show, useless under a
// hand. So the first time a hand takes hold, the cue moves to a ScratchDeck
// (engine/scratch_deck.hpp): its sound from memory, its picture from a file
// whose every frame stands alone, both read from one place. It stays there
// until the cue goes, so nothing changes hands twice.
//
// THE SOUND CARD IS THE CLOCK here: the audio thread turns the platter sample
// by sample as the card asks, and the picture is fetched for what the
// speakers are playing. On a deck with no sound out the wall clock does it.
// ============================================================================

// The app hands over what it has made ready for the live cue, on every
// change; the same clip twice costs nothing.
void MediaEngine::setVinylClip(const deckboy::engine::ScratchDeck::Clip& clip) {
  if (!scratch_) {
    scratch_ = std::make_unique<deckboy::engine::ScratchDeck>();
  }
  if (scratch_->state() != deckboy::engine::ScratchDeck::State::Empty && scratch_->clip() == clip) {
    return;
  }
  putVinylAway();
  auto want = clip;
  want.format = activeCue_ && cueDecodesAsRgba(*activeCue_) ? FramePixelFormat::RGBA32 : FramePixelFormat::NV12;
  scratch_->load(want);
}

void MediaEngine::clearVinylClip() {
  putVinylAway();
  if (scratch_) scratch_->unload();
}

MediaEngine::VinylReady MediaEngine::vinylReady() const {
  using State = deckboy::engine::ScratchDeck::State;
  if (!scratch_ || !activeCue_ || scratch_->state() == State::Empty) return VinylReady::No;
  const auto& clip = scratch_->clip();
  if (clip.cueId != activeCue_->id) return VinylReady::No;
  if (scratch_->state() == State::Loading) return VinylReady::Loading;
  if (scratch_->state() == State::Failed) return VinylReady::Failed;
  const bool sameRange = std::abs(clip.in - cueInPointSeconds_) < 0.002 && std::abs(clip.out - cueOutPointSeconds_) < 0.002;
  return sameRange && clip.rate == audioRate_ ? VinylReady::Yes : VinylReady::No;
}

std::string MediaEngine::vinylProblem() const { return scratch_ ? scratch_->problem() : std::string(); }

bool MediaEngine::vinylHeld() const { return vinylEngaged_ && scratch_->platter().held(); }

double MediaEngine::vinylSpeed() const {
  if (vinylEngaged_) return scratch_->platter().velocity();
  return state_ == TransportState::Playing ? playbackRate() : 0.0;
}

bool MediaEngine::vinylLoops() const {
  return activeCue_ && resolvedCueEndAction(*activeCue_) == CueEndAction::Loop && !devampRequested_ &&
         (activeCue_->loopCount <= 0 || loopPassesPlayed_ + 1 < activeCue_->loopCount);
}

// A hand on the record. False when there is nothing to hold yet, or the deck
// is dark: a touch must not light a screen that STOP put out.
bool MediaEngine::vinylGrab() {
  if (!vinylEngaged_ && !putOnVinyl()) return false;
  if (state_ == TransportState::Stopped) {
    if (!displayFrame_ && !playedToEnd_) return false;
    state_ = TransportState::Paused;
  }
  scratch_->platter().grab();
  return true;
}

void MediaEngine::vinylMove(double seconds, double interval) {
  if (vinylEngaged_) scratch_->platter().moveBy(seconds, interval);
}

void MediaEngine::vinylRelease() {
  if (vinylEngaged_) scratch_->platter().release();
}

void MediaEngine::vinylNudge(double turns) {
  if (vinylEngaged_ || putOnVinyl()) scratch_->platter().nudge(turns);
}

void MediaEngine::vinylFollow(const std::shared_ptr<deckboy::vinyl::Platter::Lead>& lead) {
  if (lead != vinylLead_) {
    if (vinylLead_ && scratch_) vinylLead_->drop(&scratch_->platter());
    vinylLead_ = lead;
    if (vinylLead_ && vinylEngaged_) vinylLead_->lead(&scratch_->platter());
  }
  if (vinylLead_ && !vinylEngaged_ && state_ == TransportState::Playing) putOnVinyl();
}

bool MediaEngine::putOnVinyl() {
  if (vinylReady() != VinylReady::Yes || state_ == TransportState::Stopped) {
    if (vinylReady() != VinylReady::Yes || (!displayFrame_ && !playedToEnd_)) return false;
  }
  const double at = position();
  const bool playing = state_ == TransportState::Playing;
  // What the speakers have played goes to a recording, and what they had still
  // to play does not: it is dropped here, and stopping the decoders would hand
  // it on as if it had been heard (a tenth of a second of it, MEASURED, which
  // put a take's sound late until its clock had caught up).
  tapPlayedAudio({});
  const bool muted = audioTapMuted_.exchange(true);
  stopDecoderThreads();
  audioTapMuted_.store(muted);
  dropQueuedAudio();
  audioFramesQueued_.store(0, std::memory_order_relaxed);
  {
    std::lock_guard<std::mutex> lock(tapMutex_);
    tapFifo_.clear();
    tapEmittedFrames_ = 0;
  }
  audioPrimePending_ = false;
  videoPrimePending_ = false;
  vinylEngaged_ = true;
  applyTapeRatio();
  const double speed = playbackSpeed_ * tapeSpeed_;
  auto& platter = scratch_->platter();
  platter.load(at, duration_, vinylLoops());
  platter.setSpeed(speed);
  platter.setMotor(playing);
  if (playing) platter.startAtSpeed();
  if (vinylLead_) vinylLead_->lead(&platter);
  scratch_->startSoundAt(at, playing ? speed : 0.0);
  scratch_->startPictures();
  vinylLapsSeen_ = platter.laps();
  currentPosition_ = pausedPosition_ = at;
  audioThread_ = std::thread([this] { vinylAudioThread(); });
  setOutputPaused(false);
  return true;
}

// Back to the ordinary decoders, where the record is.
void MediaEngine::putVinylAway() {
  if (!vinylEngaged_) return;
  const double at = position();
  const TransportState was = state_;
  if (displayFrame_) {
    heldFrame_ = std::move(displayFrame_);   // on screen until the decoder has its first
    heldFrameSince_ = std::chrono::steady_clock::now();
    tbarHeld_ = false;
  }
  stopDecoderThreads();
  vinylEngaged_ = false;
  seek(at);
  state_ = was;
}

// Everything already on its way to the speakers, dropped: a hand must be
// heard now, not after the last of what the decoder had queued.
void MediaEngine::dropQueuedAudio() {
  std::lock_guard<std::mutex> lock(audioStreamMutex_);
  if (!sdlTornDown()) {
    if (audioStream_) SDL_ClearAudioStream(audioStream_);
    for (auto& slot : extraAudioStreams_) {
      if (SDL_AudioStream* extra = slot.load(std::memory_order_relaxed)) SDL_ClearAudioStream(extra);
    }
    if (SDL_AudioStream* monitor = monitorStream_.load(std::memory_order_relaxed)) SDL_ClearAudioStream(monitor);
    if (externalSink_.clear) externalSink_.clear();
  }
  pendingSinkAudio_.clear();
  audioDelayFifo_.clear();
  audioDelayHeldFrames_.store(0, std::memory_order_relaxed);
}

void MediaEngine::vinylAudioThread() {
  deckboyReleaseSdlStateAtThreadExit();
  SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
  constexpr std::size_t kBlock = 128;
  const double rate = static_cast<double>(audioRate_);
  // The card takes this many at a time; the queue must hold that and a
  // little, and no more, since all of it is delay under the hand.
  int deviceFrames = 512;
  bool toDevice = false;
  {
    std::lock_guard<std::mutex> lock(audioStreamMutex_);
    toDevice = audioStream_ != nullptr || static_cast<bool>(externalSink_.write);
    SDL_AudioSpec spec {};
    int frames = 0;
    if (audioStream_ && !externalSink_.write &&
        SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(audioStream_), &spec, &frames) && frames > 0) {
      deviceFrames = static_cast<int>(std::ceil(frames * rate / std::max(1, spec.freq)));
    }
  }
  int spare = 256;                       // grows if the card ever runs dry
  std::uint64_t gapsSeen = audioUnderruns_.load(std::memory_order_relaxed);
  std::vector<std::int16_t> block;
  auto last = std::chrono::steady_clock::now();
  double owed = 0.0;                     // samples the wall clock says are due (no card, or a dead one)
  int lastQueued = -1;
  auto drained = last;                   // when the card was last seen taking sound
  while (!decoderStop_.load()) {
    const int queued = toDevice ? queuedAudioBytes() / std::max(1, audioStreamBytesPerFrame()) : 0;
    const auto now = std::chrono::steady_clock::now();
    owed = std::min(owed + std::chrono::duration<double>(now - last).count() * rate, rate * 0.1);
    last = now;
    if (queued < lastQueued || queued == 0) drained = now;
    lastQueued = queued;
    const bool dead = !toDevice || now - drained > std::chrono::milliseconds(400);
    if (dead ? owed < static_cast<double>(kBlock) : queued >= deviceFrames + spare) {
      deckboyDelay(1);
      continue;
    }
    const std::uint64_t gaps = audioUnderruns_.load(std::memory_order_relaxed);
    if (gaps != gapsSeen) {
      gapsSeen = gaps;
      spare = std::min(spare + 256, 4096);
    }
    owed = std::max(0.0, owed - static_cast<double>(kBlock));
    block.resize(kBlock * 2);
    double place = scratch_->platter().position();
    scratch_->renderSound(block.data(), kBlock);
    // A plugin in the cue's chain that looks ahead holds the sound back by that
    // much more, and the picture waits for it, as it does off the platter.
    const int late = audioChainLatencyFrames_.load(std::memory_order_relaxed);
    scratch_->setSoundAhead(dead ? 0.0 : (queued + late + static_cast<double>(kBlock)) / rate);
    if (!dead) {
      applyGainAndQueueAudio(block, place, 2);
      lastQueued = -1;                   // it has just grown: not a card that stopped
    }
  }
}

// update()'s part while the cue is on the platter.
void MediaEngine::updateVinyl() {
  auto& platter = scratch_->platter();
  platter.setSpeed(playbackSpeed_ * tapeSpeed_);
  const bool held = platter.held();
  const bool playing = state_ == TransportState::Playing;
  audioUnderrunWatch_.store(audioStream_ != nullptr && !mainDeviceMuted_.load(std::memory_order_relaxed) &&
                              audioFramesQueued_.load(std::memory_order_relaxed) >= 4800,
                            std::memory_order_relaxed);
  if (const std::uint64_t laps = platter.laps(); laps != vinylLapsSeen_) {
    loopPassesPlayed_ += static_cast<int>(laps - vinylLapsSeen_);
    vinylLapsSeen_ = laps;
    suppressFadeInForCurrentCue_ = true;
    suppressVisualFadeOutForCurrentCue_ = true;
    syncAudioFadeParams();
    nextPausePointIdx_ = 0;
  }
  platter.setLoop(vinylLoops());

  const double before = currentPosition_;
  currentPosition_ = std::clamp(scratch_->heardPlace(), 0.0, duration_);
  if (!playing) pausedPosition_ = currentPosition_;
  playbackStartPosition_ = currentPosition_;
  playbackClockStart_ = std::chrono::steady_clock::now();
  avJumpExpected_ = true;
  if (held || currentPosition_ < duration_ - 0.02) playedToEnd_ = false;

  deckboy::engine::DecodedFramePtr picture;
  if (scratch_->takePicture(picture)) {
    displayFrame_ = std::move(*picture);
    displayFrame_->index = kVinylFrameBase + ++vinylFrames_;
    if (liveRgbaBridge_.load()) bridgeFrameToRgba(*displayFrame_);
    releaseHeldFrameIfTransitionDone();
    if (shouldMeasureMediaFps()) recordMediaFrameAdvance(displayFrame_->index);
    publishPictureStats(*displayFrame_);
  }
  if (displayFrame_ && (displayFrame_->index != lastUploadedFrameIndex_ || (!texture_ && !displayFrame_->isGpu()))) {
    uploadFrame(*displayFrame_);
    lastUploadedFrameIndex_ = displayFrame_->index;
  }

  // Pause points are for playing, not for a hand going over them.
  if (held || currentPosition_ < before) {
    nextPausePointIdx_ = 0;
    while (nextPausePointIdx_ < pausePoints_.size() && pausePoints_[nextPausePointIdx_] <= currentPosition_) {
      ++nextPausePointIdx_;
    }
  } else if (playing && nextPausePointIdx_ < pausePoints_.size() && currentPosition_ >= pausePoints_[nextPausePointIdx_]) {
    ++nextPausePointIdx_;
    pause();
    return;
  }
  if (playing && platter.atEnd()) {
    handlePlaybackEnd();
    if (vinylEngaged_) {
      platter.setMotor(state_ == TransportState::Playing);
      setOutputPaused(false);            // still a record: it can be pulled back
    }
  }
}
