// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

#include "engine/record_input.hpp"

#include <algorithm>
#include <cmath>

namespace deckboy::engine {

bool RecordInput::open(SDL_AudioDeviceID device, const Wiring& wiring, Moved moved, std::string* why) {
  close();
  // Its own width and rate. Float, so a quiet cartridge keeps its detail.
  SDL_AudioSpec own {};
  int frames = 0;
  SDL_AudioSpec want {};
  want.format = SDL_AUDIO_F32;
  want.channels = 2;
  want.freq = 48000;
  if (SDL_GetAudioDeviceFormat(device, &own, &frames)) {
    want.channels = std::clamp(own.channels, 2, 8);
    want.freq = std::clamp(own.freq, 44100, 96000);
  }
  // Small blocks: everything held here is delay under the hand. The hint is
  // read as the device opens, and put back for whatever opens next.
  const char* before = SDL_GetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES);
  const std::string saved = before ? before : "";
  SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, want.freq > 50000 ? "256" : "128");
  stream_ = SDL_OpenAudioDeviceStream(device, &want, nullptr, nullptr);
  if (saved.empty()) SDL_ResetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES);
  else SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, saved.c_str());
  if (!stream_) {
    if (why) *why = SDL_GetError();
    return false;
  }
  channels_ = want.channels;
  rate_ = want.freq;
  moved_ = std::move(moved);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    wiring_ = wiring;
    rewired_ = true;
    reading_ = {};
    scope_.assign(kScope * 2, 0.0f);
    scopeAt_ = 0;
  }
  stop_.store(false);
  lost_.store(false);
  SDL_ResumeAudioStreamDevice(stream_);
  thread_ = std::thread([this] { run(); });
  return true;
}

void RecordInput::close() {
  stop_.store(true);
  if (thread_.joinable()) thread_.join();
  if (stream_) SDL_DestroyAudioStream(stream_);
  stream_ = nullptr;
}

void RecordInput::setWiring(const Wiring& wiring) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (wiring_ == wiring) return;
  wiring_ = wiring;
  rewired_ = true;
}

RecordInput::Reading RecordInput::reading() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return reading_;
}

void RecordInput::scope(std::vector<float>& leftRight) const {
  leftRight.clear();
  std::lock_guard<std::mutex> lock(mutex_);
  if (scope_.empty()) return;
  const auto oldest = scope_.begin() + static_cast<std::ptrdiff_t>(scopeAt_ * 2);
  leftRight.insert(leftRight.end(), oldest, scope_.end());
  leftRight.insert(leftRight.end(), scope_.begin(), oldest);
}

void RecordInput::run() {
  SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
  std::vector<float> block(static_cast<std::size_t>(channels_) * 1024);
  const int bytesPerFrame = channels_ * static_cast<int>(sizeof(float));
  while (!stop_.load(std::memory_order_relaxed)) {
    const int got = SDL_GetAudioStreamData(stream_, block.data(), static_cast<int>(block.size() * sizeof(float)));
    if (got < 0) {
      lost_.store(true);
      break;
    }
    const int frames = got / bytesPerFrame;
    if (frames == 0) {
      SDL_Delay(1);
      continue;
    }
    double seconds = 0.0, speed = 0.0;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (rewired_) {
        record_.start(rate_, wiring_.hz, wiring_.rightLeads);
        rewired_ = false;
        wavesThen_ = 0.0;
        since_ = 0;
      }
      const int left = wiring_.firstChannel;
      if (left < 0 || left + 1 >= channels_) {
        reading_.state = vinyl::ControlRecord::State::Silent;
        continue;
      }
      const double was = record_.position();
      for (int i = 0; i < frames; ++i) {
        const float l = block[static_cast<std::size_t>(i * channels_ + left)];
        const float r = block[static_cast<std::size_t>(i * channels_ + left + 1)];
        record_.feed(l, r);
        scope_[scopeAt_ * 2] = l;
        scope_[scopeAt_ * 2 + 1] = r;
        scopeAt_ = (scopeAt_ + 1) % kScope;
      }
      seconds = record_.position() - was;
      speed = record_.velocity();
      reading_.state = record_.state();
      reading_.speed = speed;
      reading_.level = record_.level();
      reading_.roundness = record_.roundness();
      since_ += frames;
      if (since_ >= rate_ / 2) {
        ++reading_.toneWindows;
        reading_.tone = (record_.waves() - wavesThen_) * rate_ / since_;
        wavesThen_ = record_.waves();
        since_ = 0;
      }
    }
    if (moved_) moved_(seconds, speed);
  }
}

}  // namespace deckboy::engine
