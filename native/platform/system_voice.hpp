// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// system_voice.hpp -- the computer's own speech voices, rendered to samples.
//
// The spoken countdown (core/spoken_countdown.hpp) can speak with one of the
// computer's own voices as well as our tract voice (James, 2026-11-28: "Both").
// A system voice speaks real languages; ours reads English. The countdown
// plays the result on a sound device of its own, so a voice must be RENDERED
// to samples here, never played by the OS on whatever device it likes:
//   - Windows: SAPI 5 (ISpVoice speaking into an ISpStream on memory).
//   - macOS: AVSpeechSynthesizer writeUtterance:toBufferCallback: (10.15+).
//   - Linux: espeak-ng (or espeak) run with --stdout, which writes a WAV.
//     speech-dispatcher only ever plays out loud, so it cannot be used.
// Where none of these is present, voices() is empty and the countdown keeps
// to the tract voice.
//
// Both calls may block (a voice list can take a moment; rendering takes about
// as long as a short line); call them from a worker thread.
#pragma once

#include <string>
#include <vector>

namespace deckboy::platform {

struct SystemVoice {
  std::string id;         // stable across runs on this machine; saved in settings
  std::string name;       // what the operator sees ("Microsoft Zira", "Samantha")
  std::string language;   // BCP 47 where the OS says ("en-US", "de-DE"), else ""
};

// Every voice this machine has. Empty when there is no speech here.
std::vector<SystemVoice> systemVoices();

// Speak `text` with voice `id` into mono float samples (-1..1) at `rate` Hz.
// False, with a reason in `why`, if the voice is gone or speech failed.
bool renderSystemVoice(const std::string& id, const std::string& text, int rate,
                       std::vector<float>& samples, std::string& why);

}  // namespace deckboy::platform
