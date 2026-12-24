// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// media_encode_run.hpp -- running what core/media_encode.hpp decided.
//
// Everything here blocks, and belongs on a worker thread: ffmpeg and ffprobe
// are run, files are written. The desk's encoder queue and its page
// (app/app_media_convert.ipp, app/app_encoder_page.ipp) call it.
//
// A FILE HAS ITS NAME ONLY ONCE IT IS PROVEN. The encode writes to a hidden
// part-file beside its destination; it is then read back, checked against the
// original (length, frames, size, rate, sound, picture), and renamed to a name
// nobody has. A run that died, an old file left in the folder, or a clip of
// the same name from another folder can no longer pass for the result.
//
// Every ffmpeg here runs at a lower priority than the show.
// ============================================================================

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/media_encode.hpp"

namespace deckboy::encode {

using Progress = std::shared_ptr<std::atomic<double>>;   // 0..1, below 0 while nothing is known
using Cancel = std::shared_ptr<std::atomic<bool>>;

// The rows of one small picture, RGBA.
struct Still {
  int width = 0, height = 0;
  std::vector<std::uint8_t> rgba;
  explicit operator bool() const { return width > 0 && height > 0 && !rgba.empty(); }
};

struct EncodeJob {
  std::string source;
  std::string outputDir;
  std::string stem;              // the result's name, without its extension
  Settings settings;
  std::string stateDir;          // for the HDR table and ffmpeg's log
  std::uint64_t measuredBytes = 0;   // the size a trial measured, for the room on the drive
  // For PLAY SMOOTHLY: what a trial already settled on, and how fast that plays.
  std::optional<Settings> settledOn;
  double plays = 0.0;
  Cancel busy;                   // set while a deck plays: then timings mean nothing
  Cancel crowded;                // set while new clips are still being read: timings wait for it
};

struct EncodeResult {
  bool ok = false;
  bool cancelled = false;
  Phrase reason;          // one plain sentence when it failed
  std::string dest;       // the file (or a picture folder) when it worked
  std::string encoder;    // ffmpeg's name for who made it
  bool thrownAway = false;    // it was made, and the check refused it: reason says what "it" was
  bool cardRefused = false;   // a graphics card was asked first and would not
  Plan plan;
  Facts source, made;
  std::uint64_t bytes = 0;
  double tookSeconds = 0.0;
  double plays = 0.0;         // times real time on this computer; 0 when it was not timed
};

// What a trial found: the frame before and after, and the size and speed of
// short stretches of the clip made with the very same command.
struct Trial {
  bool done = false;
  Phrase problem;
  Facts source;
  Plan plan;
  Still before, after;
  std::uint64_t bytes = 0;       // the whole result's size, measured
  double encodeSeconds = 0.0;    // how long the whole clip will take here
  std::string encoder;
  // How many times faster than real time this computer decodes the original,
  // and the copy; 0 when that was not timed. `settled` is what was asked for,
  // made easier until the copy plays smoothly (deckboy::encode::easier).
  double playsNow = 0.0, playsAfter = 0.0;
  Settings settled;
};

Facts probeFacts(const std::string& path, bool countPackets = false);

// What this computer encodes with. Waits for the graphics card's own test
// (ffmpegHardwareEncoder), which the desk started when it opened.
Machine thisMachine();

// The .cube file for a clip's HDR, made once and kept in stateDir. Empty when
// it cannot be written.
std::string hdrTable(const Facts& facts, const std::string& stateDir);

EncodeResult encodeMedia(const EncodeJob& job, const Progress& progress, const Cancel& cancel);

// `at` is 0..1 of the clip. `detail` keeps every pixel: the middle of the
// picture at its own size, where compression shows, instead of all of it.
// `soFar` hears about it twice on the way (on the calling thread): with the
// picture before, then with the first stretch's picture, size and speed.
// `onlyBefore` stops there: a look at the clip while the queue has the machine.
using TrialSoFar = std::function<void(const Trial&)>;
struct TrialAsk {
  std::string source;
  Settings settings;
  std::string stateDir;
  double at = 0.5;
  bool detail = false;
  int maxWidth = 1280, maxHeight = 720;
  bool onlyBefore = false;
  double playsNow = 0.0;    // the original's speed, when a play test has it
  Cancel busy;              // set while a deck plays: then timings mean nothing
  Cancel crowded;           // set while new clips are still being read: timings wait for it
};
Trial tryEncode(const TrialAsk& ask, const Cancel& cancel, const TrialSoFar& soFar = {});

// How many times faster than real time this computer decodes the clip, on its
// video chip when it has one. 0 when it could not be measured.
double playbackSpeed(const std::string& path, double clipSeconds, const Cancel& cancel);

}  // namespace deckboy::encode
