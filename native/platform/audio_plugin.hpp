// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// audio_plugin.hpp — Third-party audio plugins, as slots in a cue's chain.
//
// WHAT THIS IS FOR: a cue's audio chain is Deckboy's own fourteen effects and
// eight bends. This lets an operator put THEIR plugins in the same chain -- a
// reverb they already own, the compressor their mix is built around -- without
// leaving the cue deck.
//
// FORMATS. VST3 in everything Deckboy ships, and that is a licensing fact
// rather than a preference: the interface headers this host is built against
// are MIT (see native/extras/vst3-sdk), so a GPL-3 project may carry them
// outright. The FULL VST3 SDK -- which Deckboy does not need and does not
// include -- is the dual-licensed GPLv3-or-proprietary one. They are different
// packages and the distinction is worth keeping straight.
//
// #########################################################################
// ##                                                                     ##
// ##         V S T 2 :   T H E   S W I T C H   W E   L E F T             ##
// ##                                                                     ##
// ##  Steinberg took the VST2 SDK away in 2018 and hands out no new      ##
// ##  licences. Its terms and the GPL do not get on. We think that is a  ##
// ##  daft way to treat twenty years of perfectly good plugins, and we   ##
// ##  are going to respect it anyway, because the alternative is a       ##
// ##  lawyer reading our commit messages.                                ##
// ##                                                                     ##
// ##  So: no Deckboy release is built with VST2, and none will be. No    ##
// ##  part of that SDK is in this repository -- the backend declares the ##
// ##  handful of structs and opcodes it needs and includes none of       ##
// ##  Steinberg's headers.                                               ##
// ##                                                                     ##
// ##  But the switch is right there, unlocked, with the key in it:       ##
// ##                                                                     ##
// ##    -DENABLE_VST2=ON -DVST2_SDK_DIR=/your/own/copy                   ##
// ##                                                                     ##
// ##  Off by default, refuses to configure without a path to an SDK YOU  ##
// ##  hold a licence for. Flip it and the plugins you already own work.  ##
// ##  Flip it and you are the one distributing that build, under your    ##
// ##  own terms -- which, conveniently, is exactly what a licence is.    ##
// ##                                                                     ##
// ##  Flipping it for something you then publish as Deckboy: don't.      ##
// ##  That is the one way to make this everybody's problem.              ##
// ##                                                                     ##
// ##  See native/platform/audio_plugin_vst2.inc and the ENABLE_VST2      ##
// ##  block in CMakeLists.txt.                                           ##
// ##                                                                     ##
// #########################################################################
//
// CLAP is the obvious next format: MIT, one header, and the interface below is
// deliberately format-agnostic so it can be added behind it.
//
// THE AUDIO THREAD IS THE WHOLE DESIGN PROBLEM. Deckboy's own effects are
// written to a rule: no allocation, no locks, bounded work. A plugin is
// somebody else's code and honours no such rule -- it may allocate, take a
// mutex, or spend thirty milliseconds on a buffer, and doing any of that on the
// audio thread is a click in the middle of a show. So every instance here
// carries a time budget and is BYPASSED, loudly, when it overruns; see
// AudioPluginInstance::overran.
//
// Implementation: audio_plugin.cpp
// ============================================================================

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace deckboy::platform::audioplugin {

// What a plugin is, as far as a show file is concerned. `id` is the durable
// reference a cue stores: it survives the plugin moving folders, because it
// carries the format and the plugin's own class id rather than a path alone.
struct PluginDescriptor {
  std::string id;          // "vst3:<class-uid>" -- what a cue stores
  std::string name;        // "Pro-Q 4"
  std::string vendor;      // "FabFilter"
  std::string format;      // "vst3"
  std::string path;        // the bundle or module on disk, for diagnostics
  bool isInstrument = false;   // true = it makes sound, false = it treats it
  std::string category;    // the plugin's own category string, if it gives one
};

// One parameter, as the inspector draws it. Plugins expose hundreds; the rack
// shows them as ordinary Deckboy rows, which is why they are normalised 0-1
// here rather than passed through in whatever units the plugin thinks in.
struct PluginParameter {
  std::uint32_t id = 0;
  std::string name;
  double defaultValue = 0.0;   // normalised 0-1
  bool automatable = true;
};

// A loaded plugin, processing one cue's audio.
//
// Instances are created and destroyed on the MAIN thread and processed on the
// audio thread. Nothing here allocates once processing has started.
class AudioPluginInstance {
 public:
  virtual ~AudioPluginInstance() = default;

  // Interleaved stereo, in place, `frames` sample-frames. Returns false when
  // the plugin has been bypassed for overrunning its budget -- the caller then
  // leaves the audio as it found it.
  virtual bool process(float* interleavedStereo, int frames) = 0;

  virtual const std::vector<PluginParameter>& parameters() const = 0;
  virtual void setParameter(std::uint32_t id, double normalised) = 0;
  virtual double parameter(std::uint32_t id) const = 0;

  // A note for an instrument. Ignored by effects.
  virtual void noteOn(int channel, int key, double velocity) = 0;
  virtual void noteOff(int channel, int key) = 0;
  // A note from a sequencer, for the next process(): at a frame of it, so many
  // cents off its key, with an id that its off gives again (two channels can
  // hold the same key).
  virtual void noteAt(bool on, int key, double velocity, double cents, int offset, int id) {
    (void) cents; (void) offset; (void) id;
    if (on) noteOn(0, key, velocity);
    else noteOff(0, key);
  }

  // The plugin's own state, for saving in the show. Opaque and plugin-defined.
  virtual std::string saveState() const = 0;
  virtual bool loadState(const std::string& state) = 0;

  // True once the plugin has overrun its time budget often enough to be taken
  // out of the chain. The app reports it rather than letting a show click.
  virtual bool overran() const = 0;
  // How many sample-frames its output is behind its input: a plugin that looks
  // ahead reports it, and whoever keeps picture and sound together (or two
  // parallel paths) has to allow for it.
  virtual int latencyFrames() const { return 0; }
  // It is not a constant: a limiter's look-ahead or its oversampling is a
  // setting, and turning it moves the sound. Both on the main thread.
  //
  // settle(): with nobody in process(). What was set since is taken in, the
  // plugin is stopped and started, which is when the format lets the number
  // change, and asked again. For one just opened and given its settings.
  virtual void settle() {}
  // latencyMoved(): safe beside process(). True once after the plugin said its
  // number changed, or answers another one, which latencyFrames() then gives.
  virtual bool latencyMoved() { return false; }
  // It crashed inside a call and is out of the chain for good: the call is
  // guarded, so the show carries on without it. Its object is never deleted,
  // because that would run more of the code that has just failed.
  virtual bool crashed() const { return false; }
  // For a render to a file: no clock to keep up with, so no budget, and the
  // plugin is told so (some do more work then). Before the first process().
  // False: neither the requested mode nor a safe fallback could run.
  virtual bool setOffline() { return true; }
  // False: the caller keeps its own time over many small blocks, where the
  // budget for one block is too short to judge anything by.
  virtual void setBudgeted(bool) {}
  virtual const PluginDescriptor& descriptor() const = 0;
};

// Every plugin this machine has, from the standard folders for the platform.
// Scanning opens each module, so it is slow enough to do once and cache; the
// app calls this off the main thread at startup.
std::vector<PluginDescriptor> scanAudioPlugins();

// The folders scanned, for the diagnostics screen and for "no plugins found"
// to be able to say WHERE it looked.
std::vector<std::string> audioPluginSearchPaths();

// Load one, by the id a cue stored. Null when the plugin is not installed on
// this machine, which is a thing a touring show has to survive: the cue keeps
// its id and its state, and says which plugin is missing.
std::unique_ptr<AudioPluginInstance> openAudioPlugin(const std::string& id,
                                                     double sampleRate,
                                                     int maxBlockFrames);

// False in a build without plugin support, so the UI can say so rather than
// showing an empty list that looks like "you own no plugins".
bool audioPluginsSupported();

// ── OPENING ONE WITHOUT WAITING FOR IT ──────────────────────────────────────
//
// openAudioPlugin is a LoadLibrary, a factory, an initialise and often a
// licence check, all on the caller's thread. On the desk's main thread that
// froze the whole desk: Pigments 6.8 s, ZENOLOGY up to 10 s, and chipsounds
// for over five minutes, waiting on a window of its own nobody could see
// (Windy, 2026-12-23). PluginOpener opens each one on a thread of its own and
// hands the instance over when it is ready, so the caller asks again on a later
// frame instead of waiting. One that never finishes holds only its own thread.
//
// Keyed by id, rate and block: the same key from two callers (the slot that
// reads a plugin's defaults, then the chain that plays it) opens it once, the
// first giving the instance back for the second to take.
class PluginOpener {
 public:
  enum class Status { Idle, Opening, Ready, Failed };
  static PluginOpener& get();

  // Start opening it, unless it is already opening, ready or failed. The status.
  Status request(const std::string& id, double rate, int block);
  Status status(const std::string& id, double rate, int block) const;
  // The opened instance, handed over once; null while opening or failed.
  std::unique_ptr<AudioPluginInstance> take(const std::string& id, double rate, int block);
  // An instance a caller only looked at, for the next caller to take.
  void giveBack(const std::string& id, double rate, int block, std::unique_ptr<AudioPluginInstance> instance);
  // Forget a failure, so the next request tries again (a plugin installed since).
  void forget(const std::string& id, double rate, int block);
  // How long it has been opening, in seconds; 0 when it is not.
  double openingSeconds(const std::string& id, double rate, int block) const;
  // Those that have been opening for longer than this, each said once.
  std::vector<std::string> slowerThan(double seconds);
  // Close the ones that were opened and that nobody has taken since: the slot
  // was given another plugin, or the song it was for is gone. Main thread.
  void closeUnclaimed(double seconds);
  // Bumped every time an open finishes: a caller with nothing to do until one
  // does compares this rather than asking about each id every frame.
  std::uint64_t finished() const;

 private:
  PluginOpener() = default;
  struct Impl;
  Impl& impl() const;
};

// ── PROCESSING ONE SLOT: THE ONLY IMPLEMENTATION ────────────────────────────
//
// Unit conversion, the plugin call, and the dry/wet mix, in one place used by
// BOTH the engine and --plugin-chain-check.
//
// It lives here because the alternative was tried and it shipped a broken
// release. The check had its own copy of this logic, with a comment calling it
// "deliberately duplicated" -- and a check that duplicates the code under test
// cannot detect a fault in the code under test. v0.99.370 drove every plugin
// 32768x too hot and the gate reported zero failures across the whole release,
// because the gate was exercising its own correct copy rather than the
// engine's broken one.
//
// UNITS. Deckboy's chain works in int16-scaled doubles (±32767) -- what the
// gain stage hands the limiter and what the quantiser expects back. Every
// plugin format defines float audio as nominally ±1.0. This is the one place
// that knows both, and there must not be a second.
//
// `samples` is interleaved stereo, processed in place. `scratch` is the
// caller's reusable buffer, so nothing allocates once processing has started.
// Returns false when the plugin declined the block, and then the audio is left
// exactly as it was found.
// `inputPeakOut`, when given, reports the peak of what was HANDED TO the
// plugin, after conversion. That number is the one that names this bug
// directly: it should sit near 1.0 for programme material, and it read 32767
// in the release that shipped broken. The engine passes nullptr; the check
// passes a pointer and asserts on it, because asking what the plugin RECEIVED
// works for every plugin, while asking what it returned depends on whether
// that particular plugin happens to clip.
inline bool applyPluginSlot(AudioPluginInstance& plugin, double amount,
                            double* samples, std::size_t frames,
                            std::vector<float>& scratch, int maxBlockFrames,
                            double* inputPeakOut = nullptr) {
  if (frames == 0) {
    return false;
  }
  constexpr double kPluginFullScale = 32768.0;
  const std::size_t need = frames * 2;
  if (scratch.size() < need) {
    scratch.resize(need);
  }
  for (std::size_t i = 0; i < need; ++i) {
    scratch[i] = static_cast<float>(samples[i] / kPluginFullScale);
  }
  if (inputPeakOut) {
    double peak = 0.0;
    for (std::size_t i = 0; i < need; ++i) {
      const double v = scratch[i] < 0.0f ? -static_cast<double>(scratch[i])
                                         : static_cast<double>(scratch[i]);
      if (v > peak) {
        peak = v;
      }
    }
    *inputPeakOut = peak;
  }
  // SPLIT, never grow: a plugin refuses a block longer than it was set up for,
  // and reconfiguring one mid-cue is not a thing to do to a live show.
  const std::size_t chunk =
    maxBlockFrames > 0 ? static_cast<std::size_t>(maxBlockFrames) : frames;
  for (std::size_t done = 0; done < frames;) {
    const std::size_t take = frames - done < chunk ? frames - done : chunk;
    if (!plugin.process(scratch.data() + done * 2, static_cast<int>(take))) {
      return false;
    }
    done += take;
  }
  const double wet = amount < 0.0 ? 0.0 : (amount > 1.0 ? 1.0 : amount);
  const double dry = 1.0 - wet;
  for (std::size_t i = 0; i < need; ++i) {
    samples[i] = dry * samples[i] +
                 wet * static_cast<double>(scratch[i]) * kPluginFullScale;
  }
  return true;
}

}  // namespace deckboy::platform::audioplugin
