// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// record_input.hpp -- the sound card input that a control record comes in by.
//
// One for each turntable. Two may be on the same card, a pair of channels
// each, or on a card of their own: some DJ interfaces show up as one input of
// four channels and some as two of two. So an input is opened at the card's
// own width and rate; asked for two channels of four, SDL would mix the two
// records together. A thread reads it a few milliseconds at a time, follows
// the record (core/control_record.hpp) and hands on how far it moved. The desk
// reads the levels and the scope from here.
// ============================================================================

#pragma once

#include "core/control_record.hpp"

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace deckboy::engine {

class RecordInput {
 public:
  struct Wiring {
    int firstChannel = 0;        // from 0: the left one of the pair
    double hz = 1000.0;
    bool rightLeads = true;
    bool operator==(const Wiring&) const = default;
  };
  // What the desk shows of the record.
  struct Reading {
    vinyl::ControlRecord::State state = vinyl::ControlRecord::State::Silent;
    double speed = 0.0;             // 1 is 33 1/3 forwards
    double level = 0.0;             // 0 to about 1.4
    double roundness = 0.0;         // 0 a line, 1 a circle
    double tone = 0.0;              // the tone's pitch over the last half second, Hz; negative when the right channel leads
    std::uint64_t toneWindows = 0;  // half seconds measured so far
  };
  // The input's thread: seconds the record moved, and its speed.
  using Moved = std::function<void(double seconds, double speed)>;

  RecordInput() = default;
  ~RecordInput() { close(); }
  RecordInput(const RecordInput&) = delete;
  RecordInput& operator=(const RecordInput&) = delete;

  bool open(SDL_AudioDeviceID device, const Wiring& wiring, Moved moved, std::string* why);
  void close();
  bool running() const { return thread_.joinable() && !lost_.load(std::memory_order_relaxed); }
  int channels() const { return channels_; }
  int rate() const { return rate_; }
  // Which tone and channels, while it runs.
  void setWiring(const Wiring& wiring);

  Reading reading() const;
  // The last few turns of the circle, left and right, oldest first.
  static constexpr std::size_t kScope = 1024;
  void scope(std::vector<float>& leftRight) const;

 private:
  void run();

  SDL_AudioStream* stream_ = nullptr;
  int channels_ = 2, rate_ = 48000;
  Moved moved_;
  std::thread thread_;
  std::atomic<bool> stop_ {false};
  std::atomic<bool> lost_ {false};       // the card went away

  mutable std::mutex mutex_;             // everything below
  Wiring wiring_;
  bool rewired_ = true;
  vinyl::ControlRecord record_;
  Reading reading_;
  std::vector<float> scope_;
  std::size_t scopeAt_ = 0;
  double wavesThen_ = 0.0;
  int since_ = 0;
};

}  // namespace deckboy::engine
