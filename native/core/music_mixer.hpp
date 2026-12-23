// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// music_mixer.hpp -- WHAT THE TRACKER'S NOTES GO THROUGH ON THE WAY OUT.
//
// Big Tex 2026-12-22: "get the audio side of the tracker working with vsts, and
// more useful. Think like renoise maybe". The engine (core/music_engine.hpp)
// makes each channel's sound; this mixes them:
//
//   channel -> its effects -> its gain --------------------------+->
//                                  +--> send 1-4 -> effects ----+-> master effects -> gain -> limiter
//   channels with nothing of their own -------------------------+
//   the hall (each instrument's REV) ---------------------------+
//
// OLD SONGS SOUND EXACTLY AS THEY DID. A channel with no effects, no gain and
// no send is not a strip at all: the engine adds its voices straight into one
// buffer, in the order it always did, and with no strip, no send and no master
// effect this is the arithmetic the engine had before it, moved here.
// (Compared byte for byte with the engine before the move, 2026-12-22;
// tools/music_mixer_check.cpp holds a plain song to it.)
//
// THE EFFECTS ARE THE CUE'S (core/audio_effects.hpp): the same eight-slot
// chain, the same knobs, and a Plugin slot that is somebody's VST3. This file
// loads nothing and names no plugin format; a plugin is a MixPlugin, and the
// rack hands them over ready to run (platform/music_rack.hpp).
//
// LATENCY. A plugin that looks ahead gives its sound back late. Every other
// path is held back to match, so a kick on channel 1 and a bass on channel 2
// that were together stay together whatever is on either; the whole mix is
// then late by one known amount (latencyFrames), which the picture and the
// rows wait for. A slot switched off keeps its delay, so bypassing one does
// not move the beat.
//
// THREADS. A Rig is everything one arrangement of effects needs, made by the
// desk's thread with its buffers already allocated, and handed over whole; the
// thread that mixes swaps it in between two blocks and hands the old one back
// to be freed. Turning a knob makes a new Rig that takes over the old one's
// echoes and filters.
#pragma once

#include "core/audio_effects.hpp"
#include "core/music_tracker.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace deckboy::music {

// The engine renders in blocks no longer than this.
constexpr int kMixBlock = 256;

// SOMEBODY ELSE'S EFFECT, as the mixer sees it. Opened, configured and freed
// on the desk's thread; run() is the mixing thread's alone.
class MixPlugin {
 public:
  virtual ~MixPlugin() = default;
  // Interleaved stereo in place, all of it (no dry left), at the effects'
  // int16 scale. False: it did not run, and the samples are as they were.
  virtual bool run(double* samples, std::size_t frames) = 0;
  // An instrument: these notes, then a block of what it makes of them, stereo
  // at ±1. False: it made nothing.
  struct Note {
    bool on = false;
    int key = 60;             // MIDI's numbering: middle C is 60
    float velocity = 1.0f;    // 0-1
    float cents = 0.0f;       // off its key
    int offset = 0;           // frames into the block
    int id = 0;               // the same in its on and its off
  };
  virtual bool play(const Note*, std::size_t, float*, std::size_t) { return false; }
  virtual int latencyFrames() const { return 0; }
  // The pattern turns a control: knob 0-3 of an effect's four, or any control
  // of an instrument by its number. Below 0 it goes back to where it was put.
  virtual void automate(int, double) {}
};

struct MixChain {
  std::vector<audiofx::AudioEffect> fx;
  std::vector<std::shared_ptr<MixPlugin>> plugins;   // beside fx: null where there is none to run
};

// A fixed delay of whole frames, allocated once.
struct FrameDelay {
  std::vector<double> line;
  std::size_t at = 0;
  void size(int frames) {
    line.assign(static_cast<std::size_t>(std::max(0, frames)) * 2, 0.0);
    at = 0;
  }
  bool on() const { return !line.empty(); }
  void run(double* s, std::size_t frames) {
    if (line.empty()) return;
    for (std::size_t i = 0; i < frames * 2; i += 2) {
      std::swap(line[at], s[i]);
      std::swap(line[at + 1], s[i + 1]);
      at += 2;
      if (at >= line.size()) at = 0;
    }
  }
};

// One strip as it runs: a channel's, a send's or the master's.
struct StripRun {
  bool on = false;          // it has something of its own
  MixChain chain;
  double gain = 1.0;
  bool returnsOnly = false; // a send: its echo and its room without the dry
  std::array<double, kMaxSends> sends {};
  double gainSet = 1.0;     // the two as they were put by hand (turnKnobs)
  std::array<double, kMaxSends> sendsSet {};
  int latency = 0;          // its plugins', together
  FrameDelay wait;          // holds it back to the slowest beside it
  // ---- the mixing thread's ----
  audiofx::AudioEffectState state;
  std::vector<FrameDelay> dry;        // a slot's own sound, as late as its plugin's
  double gainNow = 1.0;
  std::array<double, kMaxSends> sendsNow {};
};

// A knob the pattern turns (KnobLink), found in the arrangement. `late` is by
// how much the sound that reaches the knob is late, so a knob turned on a row
// turns under that row's sound.
struct KnobRun {
  int channel = 0, letter = 0;
  KnobLink link;
  double late = 0.0;
  float base = 0.0f;                  // an effect's knob as it was put by hand
  MixPlugin* plugin = nullptr;        // a plugin's control: the rig holds the plugin
  int control = 0;
};

// Everything one arrangement needs. Made off the mixing thread.
struct Rig {
  std::array<StripRun, kMaxChannels> channels;
  std::vector<StripRun> sends;
  StripRun master;
  FrameDelay busWait;                 // the strips' own sound waits for the sends
  FrameDelay restWait;                // the channels with no strip, and the hall, for both
  int latency = 0;                    // of the whole mix
  bool anything = false;              // false: the plain path, bit for bit
  bool hasPlugins = false;
  std::array<bool, kMaxChannels> stems {};   // the channels the engine renders apart
  std::vector<std::shared_ptr<MixPlugin>> instruments;   // the ones a plugin plays, by instrument
  std::vector<KnobRun> knobs;

  StripRun* strip(const KnobLink& k, int channel) {
    if (k.where == KnobLink::Master) return &master;
    if (k.where == KnobLink::Send) return static_cast<std::size_t>(k.which) < sends.size() ? &sends[static_cast<std::size_t>(k.which)] : nullptr;
    return k.where == KnobLink::Sound ? &channels[static_cast<std::size_t>(channel)] : nullptr;
  }
};

// An effect's amount (0) or one of its knobs a-d (1-4).
inline float& effectKnob(audiofx::AudioEffect& fx, int param) {
  return param == 0 ? fx.amount : param == 1 ? fx.paramA : param == 2 ? fx.paramB : param == 3 ? fx.paramC : fx.paramD;
}

// The song's strips and their plugins, ready to run at `rate`. `plugins` is
// asked for each Plugin slot: (kind 0 channel / 1 send / 2 master / 3 an
// instrument, which, slot) -> the instance, or null when this machine cannot run it.
template <typename PluginFor>
inline std::shared_ptr<Rig> makeRig(const Song& song, double rate, PluginFor pluginFor) {
  auto rig = std::make_shared<Rig>();
  const auto fill = [&](StripRun& run, const Strip& strip, int kind, int which) {
    run.chain.fx = strip.fx;
    run.chain.plugins.resize(strip.fx.size());
    run.dry.resize(strip.fx.size());
    run.gain = strip.db <= kStripOffDb ? 0.0 : std::pow(10.0, strip.db / 20.0);
    run.gainNow = run.gain;
    for (std::size_t k = 0; k < strip.fx.size(); ++k) {
      if (strip.fx[k].kind != audiofx::AudioEffectKind::Plugin) continue;
      run.chain.plugins[k] = pluginFor(kind, which, static_cast<int>(k));
      if (!run.chain.plugins[k]) continue;
      const int late = std::max(0, run.chain.plugins[k]->latencyFrames());
      run.latency += late;
      run.dry[k].size(late);
      rig->hasPlugins = true;
    }
    for (int s = 0; s < kMaxSends; ++s) {
      run.sends[static_cast<std::size_t>(s)] = s < static_cast<int>(song.sends.size()) ? strip.sends[static_cast<std::size_t>(s)] / 64.0 : 0.0;
    }
    run.sendsNow = run.sends;
    run.gainSet = run.gain;
    run.sendsSet = run.sends;
    // The delay and reverb lines are made on first use: use them now, on
    // silence, so the mixing thread finds them made.
    if (!run.chain.fx.empty()) {
      std::vector<double> silence(static_cast<std::size_t>(kMixBlock) * 2, 0.0);
      audiofx::AudioEffectContext ctx;
      ctx.sampleRate = rate;
      audiofx::applyAudioEffectStack(silence, run.chain.fx, run.state, ctx);
      run.state.clear();
    }
  };
  int slowestChannel = 0, slowestSend = 0;
  for (int ch = 0; ch < song.channelCount() && ch < kMaxChannels; ++ch) {
    const Strip& strip = song.channels[static_cast<std::size_t>(ch)].strip;
    StripRun& run = rig->channels[static_cast<std::size_t>(ch)];
    fill(run, strip, 0, ch);
    const std::vector<KnobLink>& links = song.channels[static_cast<std::size_t>(ch)].knobs;
    run.on = !strip.fx.empty() || strip.db != 0.0 ||
             std::any_of(run.sends.begin(), run.sends.end(), [](double v) { return v > 0.0; }) ||
             std::any_of(links.begin(), links.end(), [](const KnobLink& k) { return k.where == KnobLink::Sound && k.slot < 0; });
    rig->stems[static_cast<std::size_t>(ch)] = run.on;
    rig->anything = rig->anything || run.on;
    slowestChannel = std::max(slowestChannel, run.latency);
  }
  rig->sends.resize(song.sends.size());
  for (std::size_t s = 0; s < song.sends.size(); ++s) {
    fill(rig->sends[s], song.sends[s].strip, 1, static_cast<int>(s));
    rig->sends[s].sends = {};   // a send does not feed a send
    rig->sends[s].sendsNow = {};
    rig->sends[s].on = true;
    rig->sends[s].returnsOnly = true;
    slowestSend = std::max(slowestSend, rig->sends[s].latency);
  }
  fill(rig->master, song.master, 2, 0);
  rig->master.sends = {};
  rig->master.sendsNow = {};
  rig->master.on = !song.master.fx.empty() || song.master.db != 0.0;
  rig->anything = rig->anything || rig->master.on;
  for (StripRun& run : rig->channels) {
    if (run.on) run.wait.size(slowestChannel - run.latency);
  }
  for (StripRun& run : rig->sends) run.wait.size(slowestSend - run.latency);
  rig->busWait.size(slowestSend);
  rig->restWait.size(slowestChannel + slowestSend);
  rig->latency = slowestChannel + slowestSend + rig->master.latency;
  rig->instruments.resize(song.instruments.size());
  for (std::size_t i = 0; i < song.instruments.size(); ++i) {
    if (song.instruments[i].plugin.empty()) continue;
    rig->instruments[i] = pluginFor(3, static_cast<int>(i), 0);
    rig->hasPlugins = rig->hasPlugins || rig->instruments[i];
  }
  // THE KNOBS THE PATTERN TURNS
  for (int ch = 0; ch < song.channelCount() && ch < kMaxChannels; ++ch) {
    for (const KnobLink& link : song.channels[static_cast<std::size_t>(ch)].knobs) {
      KnobRun k;
      k.channel = ch;
      k.letter = knobLetterIndex(fxIndex(link.letter));
      k.link = link;
      if (link.where == KnobLink::Picture || k.letter < 0) continue;   // the engine's own
      if (link.where == KnobLink::Instrument) {
        const std::size_t n = static_cast<std::size_t>(link.which);
        if (n >= rig->instruments.size() || !rig->instruments[n]) continue;
        k.plugin = rig->instruments[n].get();
        k.control = link.param;
        // its notes are sent early to match, and so is this
        k.late = -k.plugin->latencyFrames() / rate;
        rig->knobs.push_back(k);
        continue;
      }
      StripRun* const run = rig->strip(link, ch);
      if (!run) continue;
      int late = link.where == KnobLink::Sound ? 0 : link.where == KnobLink::Send ? slowestChannel : slowestChannel + slowestSend;
      if (link.slot < 0) {
        late += link.where == KnobLink::Sound ? slowestChannel : link.where == KnobLink::Send ? slowestSend : run->latency;
        if (link.where == KnobLink::Master) rig->anything = true;
      } else {
        const std::size_t slot = static_cast<std::size_t>(link.slot);
        if (slot >= run->chain.fx.size()) continue;
        for (std::size_t before = 0; before < slot; ++before) {
          if (run->chain.plugins[before]) late += run->chain.plugins[before]->latencyFrames();
        }
        k.base = effectKnob(run->chain.fx[slot], link.param);
        if (run->chain.fx[slot].kind == audiofx::AudioEffectKind::Plugin && link.param > 0) {
          k.plugin = run->chain.plugins[slot].get();
          k.control = link.param - 1;
          if (!k.plugin) continue;
        }
      }
      k.late = late / rate;
      rig->knobs.push_back(k);
    }
  }
  return rig;
}

// One block of the engine's sound, before it is mixed.
struct Stems {
  int frames = 0;
  bool reset = false;                 // the song was cut dead: forget every tail
  std::vector<float> straight;        // channels with no strip, added together
  std::vector<float> hall;            // every instrument's REV
  std::array<std::vector<float>, kMaxChannels> channel;   // a channel with a strip
  void begin(int n) {
    frames = n;
    const std::size_t size = static_cast<std::size_t>(n) * 2;
    straight.assign(size, 0.0f);
    hall.assign(size, 0.0f);
    for (auto& c : channel) c.assign(size, 0.0f);
  }
};

class Mixer {
 public:
  explicit Mixer(int rate = 48000) : rate_(std::max(8000, rate)), rig_(std::make_shared<Rig>()) {
    resetHall();
    bus_.reserve(static_cast<std::size_t>(kMixBlock) * 2);
    work_.reserve(static_cast<std::size_t>(kMixBlock) * 2);
    for (auto& s : sendBus_) s.reserve(static_cast<std::size_t>(kMixBlock) * 2);
  }

  // ---- the desk's thread ----
  // A new arrangement: it plays from the next block.
  void setRig(std::shared_ptr<Rig> rig) {
    std::vector<std::shared_ptr<Rig>> gone;   // freed here, outside the lock
    std::lock_guard<std::mutex> lock(handover_);
    if (next_) gone.push_back(std::move(next_));
    next_ = std::move(rig);
    gone.insert(gone.end(), std::make_move_iterator(retired_.begin()), std::make_move_iterator(retired_.end()));
    retired_.clear();
    pending_.store(true, std::memory_order_release);
  }
  // Free what the mixing thread has finished with. Call now and then: a
  // plugin taken off a channel closes here, on the thread that opened it.
  void collect() {
    std::vector<std::shared_ptr<Rig>> gone;
    std::lock_guard<std::mutex> lock(handover_);
    gone.swap(retired_);
  }
  // What the mix came to last, for the meters: a peak that falls 24 dB a
  // second. Strips 0-9 the channels, 10-13 the sends, 14 the master.
  static constexpr int kMeters = kMaxChannels + kMaxSends + 1;
  float meter(int strip) const {
    return strip >= 0 && strip < kMeters ? meters_[static_cast<std::size_t>(strip)].load(std::memory_order_relaxed) : 0.0f;
  }
  int latencyFrames() const { return latency_.load(std::memory_order_relaxed); }
  // Effects still sounding after the notes stopped: an echo, a reverb's tail.
  bool ringing() const { return ringing_.load(std::memory_order_relaxed); }

  // ---- the mixing thread ----
  // The arrangement in force: call before the engine renders the block's
  // stems, so the two agree on which channels are apart.
  const Rig& adopt() {
    if (pending_.load(std::memory_order_acquire)) {
      std::unique_lock<std::mutex> lock(handover_, std::try_to_lock);
      if (lock.owns_lock() && next_) {
        inherit(*rig_, *next_);
        retired_.push_back(std::move(rig_));
        rig_ = std::move(next_);
        next_.reset();
        pending_.store(false, std::memory_order_relaxed);
        latency_.store(rig_->latency, std::memory_order_relaxed);
      }
    }
    return *rig_;
  }

  // How loud a channel is that has no strip of its own: the engine has it.
  void noteChannel(int ch, float peak, int frames) { setMeter(ch, peak, static_cast<std::size_t>(frames)); }

  // Turn the knobs the pattern turns, for the `frames` from songSeconds on:
  // before the engine asks the plugins that are instruments for their block.
  // `at` says where a channel's letter stands at a time, 0-1, or below 0 when
  // the pattern has not touched it.
  template <typename At>
  void turnKnobs(int frames, double songSeconds, At at) {
    Rig& rig = *rig_;
    if (rig.knobs.empty()) return;
    const double end = songSeconds + static_cast<double>(frames) / rate_;
    // Everything where it was put, then what the pattern says: of two letters
    // on one knob, the one that says something has it.
    for (KnobRun& k : rig.knobs) {
      StripRun* const run = rig.strip(k.link, k.channel);
      if (!run || k.plugin) continue;
      if (k.link.slot >= 0) effectKnob(run->chain.fx[static_cast<std::size_t>(k.link.slot)], k.link.param) = k.base;
      else if (k.link.param == 0) run->gain = run->gainSet;
      else run->sends[static_cast<std::size_t>(k.link.param - 1)] = run->sendsSet[static_cast<std::size_t>(k.link.param - 1)];
    }
    for (KnobRun& k : rig.knobs) {
      StripRun* const run = rig.strip(k.link, k.channel);
      const double v = at(k.channel, k.letter, end - k.late);
      if (k.plugin) {
        if (v >= 0.0 || !sameControlTurned(rig, k, end, at)) k.plugin->automate(k.control, v);
      } else if (run && v >= 0.0) {
        if (k.link.slot >= 0) effectKnob(run->chain.fx[static_cast<std::size_t>(k.link.slot)], k.link.param) = static_cast<float>(v);
        else if (k.link.param == 0) run->gain = knobGain(v);
        else run->sends[static_cast<std::size_t>(k.link.param - 1)] = v;
      }
    }
  }
  // The song stopped: a plugin's controls go back now, since nothing may ask
  // for another block. The rest go back with the next one.
  void letKnobsGo() {
    for (KnobRun& k : rig_->knobs) {
      if (k.plugin) k.plugin->automate(k.control, -1.0);
    }
  }

  // The block's stems into `out` (stereo, ±1), through everything.
  void mix(const Stems& stems, float* out, double songSeconds) {
    Rig& rig = *rig_;
    const int frames = stems.frames;
    const std::size_t size = static_cast<std::size_t>(frames) * 2;
    if (stems.reset) forget(rig);
    if (!rig.anything) {
      for (int k = 0; k < frames; ++k) {
        float wl = 0.0f, wr = 0.0f;
        hallFrame(stems.hall.data(), k, wl, wr);
        const std::size_t i = static_cast<std::size_t>(k) * 2;
        limit((stems.straight[i] + wl * 1.4f) * 0.55, (stems.straight[i + 1] + wr * 1.4f) * 0.55, out + i);
      }
      masterMeter(out, frames);
      ringing_.store(false, std::memory_order_relaxed);
      return;
    }
    bus_.assign(size, 0.0);
    for (std::size_t s = 0; s < rig.sends.size(); ++s) sendBus_[s].assign(size, 0.0);
    // THE CHANNELS
    for (int ch = 0; ch < kMaxChannels; ++ch) {
      StripRun& run = rig.channels[static_cast<std::size_t>(ch)];
      if (!run.on) continue;
      const std::vector<float>& in = stems.channel[static_cast<std::size_t>(ch)];
      work_.resize(size);
      for (std::size_t i = 0; i < size; ++i) work_[i] = static_cast<double>(in[i]) * audiofx::detail::kFullScale;
      runChain(run, songSeconds);
      run.wait.run(work_.data(), static_cast<std::size_t>(frames));
      const double gainStep = (run.gain - run.gainNow) / frames;
      std::array<double, kMaxSends> sendStep {};
      for (std::size_t s = 0; s < rig.sends.size(); ++s) sendStep[s] = (run.sends[s] - run.sendsNow[s]) / frames;
      for (int i = 0; i < frames; ++i) {
        run.gainNow += gainStep;
        const std::size_t k = static_cast<std::size_t>(i) * 2;
        const double l = work_[k] * run.gainNow / audiofx::detail::kFullScale;
        const double r = work_[k + 1] * run.gainNow / audiofx::detail::kFullScale;
        work_[k] = l;
        work_[k + 1] = r;
        bus_[k] += l;
        bus_[k + 1] += r;
        for (std::size_t s = 0; s < rig.sends.size(); ++s) {
          run.sendsNow[s] += sendStep[s];
          sendBus_[s][k] += l * run.sendsNow[s];
          sendBus_[s][k + 1] += r * run.sendsNow[s];
        }
      }
      run.gainNow = run.gain;
      for (std::size_t s = 0; s < rig.sends.size(); ++s) run.sendsNow[s] = run.sends[s];
      noteLevel(ch, work_);
    }
    // THE SENDS, onto the bus the strips' own sound waits on.
    rig.busWait.run(bus_.data(), static_cast<std::size_t>(frames));
    for (std::size_t s = 0; s < rig.sends.size(); ++s) {
      StripRun& run = rig.sends[s];
      work_.resize(size);
      for (std::size_t i = 0; i < size; ++i) work_[i] = sendBus_[s][i] * audiofx::detail::kFullScale;
      runChain(run, songSeconds);
      run.wait.run(work_.data(), static_cast<std::size_t>(frames));
      const double step = (run.gain - run.gainNow) / frames;
      for (int i = 0; i < frames; ++i) {
        run.gainNow += step;
        const std::size_t k = static_cast<std::size_t>(i) * 2;
        work_[k] *= run.gainNow / audiofx::detail::kFullScale;
        work_[k + 1] *= run.gainNow / audiofx::detail::kFullScale;
        bus_[k] += work_[k];
        bus_[k + 1] += work_[k + 1];
      }
      run.gainNow = run.gain;
      noteLevel(kMaxChannels + static_cast<int>(s), work_);
    }
    // WHAT HAS NO STRIP, and the hall, held back as long as all that.
    work_.resize(size);
    for (int k = 0; k < frames; ++k) {
      float wl = 0.0f, wr = 0.0f;
      hallFrame(stems.hall.data(), k, wl, wr);
      const std::size_t i = static_cast<std::size_t>(k) * 2;
      work_[i] = static_cast<double>(stems.straight[i]) + wl * 1.4;
      work_[i + 1] = static_cast<double>(stems.straight[i + 1]) + wr * 1.4;
    }
    rig.restWait.run(work_.data(), static_cast<std::size_t>(frames));
    // THE MASTER
    for (std::size_t i = 0; i < size; ++i) work_[i] = (work_[i] + bus_[i]) * 0.55 * audiofx::detail::kFullScale;
    runChain(rig.master, songSeconds);
    const double step = (rig.master.gain - rig.master.gainNow) / frames;
    for (int k = 0; k < frames; ++k) {
      rig.master.gainNow += step;
      const double g = rig.master.gainNow / audiofx::detail::kFullScale;
      const std::size_t i = static_cast<std::size_t>(k) * 2;
      limit(work_[i] * g, work_[i + 1] * g, out + i);
    }
    rig.master.gainNow = rig.master.gain;
    masterMeter(out, frames);
    float peak = 0.0f;
    for (std::size_t i = 0; i < size; ++i) peak = std::max(peak, std::fabs(out[i]));
    quiet_ = peak > 1e-4f ? 0.0 : quiet_ + static_cast<double>(frames) / rate_;
    ringing_.store(quiet_ < 0.5, std::memory_order_relaxed);
  }

 private:
  template <typename At>
  static bool sameControlTurned(const Rig& rig, const KnobRun& k, double end, At at) {
    for (const KnobRun& o : rig.knobs) {
      if (&o != &k && o.plugin == k.plugin && o.control == k.control && at(o.channel, o.letter, end - o.late) >= 0.0) return true;
    }
    return false;
  }
  // The echoes and filters of a chain that is the same shape carry over, so
  // turning a knob does not cut the tail it is turning.
  static bool sameShape(const StripRun& a, const StripRun& b) {
    if (a.chain.fx.size() != b.chain.fx.size() || a.chain.plugins != b.chain.plugins) return false;
    for (std::size_t k = 0; k < a.chain.fx.size(); ++k) {
      if (a.chain.fx[k].kind != b.chain.fx[k].kind) return false;
    }
    return true;
  }
  static void inherit(StripRun& from, StripRun& to) {
    if (sameShape(from, to)) {
      std::swap(from.state, to.state);
      std::swap(from.dry, to.dry);
    }
    to.gainNow = from.gainNow;   // a fader moved is a ramp, not a step
    to.sendsNow = from.sendsNow;
    if (from.wait.line.size() == to.wait.line.size()) std::swap(from.wait, to.wait);
  }
  static void inherit(Rig& from, Rig& to) {
    for (std::size_t ch = 0; ch < to.channels.size(); ++ch) inherit(from.channels[ch], to.channels[ch]);
    for (std::size_t s = 0; s < to.sends.size() && s < from.sends.size(); ++s) inherit(from.sends[s], to.sends[s]);
    inherit(from.master, to.master);
    if (from.busWait.line.size() == to.busWait.line.size()) std::swap(from.busWait, to.busWait);
    if (from.restWait.line.size() == to.restWait.line.size()) std::swap(from.restWait, to.restWait);
  }

  // work_ through one strip's effects. The host the effects call back for a
  // Plugin slot keeps the dry side as late as the plugin's, so half a
  // look-ahead EQ is a blend and not a comb filter.
  struct Host final : audiofx::AudioEffectHost {
    StripRun* run = nullptr;
    std::vector<double>* dry = nullptr;
    bool processPluginSlot(std::size_t index, const audiofx::AudioEffect& fx, double* samples, std::size_t frames) override {
      return slot(index, samples, frames, std::clamp(static_cast<double>(fx.amount), 0.0, 1.0));
    }
    bool slot(std::size_t index, double* samples, std::size_t frames, double wet) {
      const auto& plugin = run->chain.plugins[index];
      if (!plugin) return false;
      const std::size_t n = frames * 2;
      dry->resize(n);
      std::copy(samples, samples + n, dry->begin());
      run->dry[index].run(dry->data(), frames);
      if (wet > 0.0 && plugin->run(samples, frames)) {
        if (wet < 1.0) {
          for (std::size_t i = 0; i < n; ++i) samples[i] = (*dry)[i] * (1.0 - wet) + samples[i] * wet;
        }
        return true;
      }
      std::copy(dry->begin(), dry->end(), samples);
      return false;
    }
  };

  void runChain(StripRun& run, double songSeconds) {
    if (run.chain.fx.empty()) return;
    const std::size_t frames = work_.size() / 2;
    host_.run = &run;
    host_.dry = &dry_;
    // A plugin slot that is off still takes its time (see LATENCY above); the
    // effects skip it, so its delay is run here, in its place in the order.
    bool offLate = false;
    for (std::size_t k = 0; k < run.chain.fx.size(); ++k) {
      offLate = offLate || (run.dry[k].on() && (run.chain.fx[k].bypassed || run.chain.fx[k].amount <= 0.0f));
    }
    audiofx::AudioEffectContext ctx;
    ctx.sampleRate = rate_;
    ctx.position = songSeconds;
    ctx.returnsOnly = run.returnsOnly;
    ctx.host = &host_;
    if (!offLate) {
      audiofx::applyAudioEffectStack(work_, run.chain.fx, run.state, ctx);
    } else {
      // Order does not matter to a pure delay in a chain of time-invariant
      // effects, and a slot that is off is only a delay: run them first.
      for (std::size_t k = 0; k < run.chain.fx.size(); ++k) {
        if (run.dry[k].on() && (run.chain.fx[k].bypassed || run.chain.fx[k].amount <= 0.0f)) host_.slot(k, work_.data(), frames, 0.0);
      }
      audiofx::applyAudioEffectStack(work_, run.chain.fx, run.state, ctx);
    }
    // A number that is not one never leaves the strip it was made in: that
    // strip goes silent for the block and starts clean.
    for (double v : work_) {
      if (std::isfinite(v)) continue;
      std::fill(work_.begin(), work_.end(), 0.0);
      run.state.clear();
      break;
    }
  }

  void noteLevel(int strip, const std::vector<double>& s) {
    double peak = 0.0;
    for (double v : s) peak = std::max(peak, std::fabs(v));
    setMeter(strip, peak, s.size() / 2);
  }
  void setMeter(int strip, double peak, std::size_t frames) {
    auto& m = meters_[static_cast<std::size_t>(strip)];
    const double held = m.load(std::memory_order_relaxed) * std::pow(10.0, -24.0 / 20.0 * static_cast<double>(frames) / rate_);
    m.store(static_cast<float>(std::max(peak, held)), std::memory_order_relaxed);
  }

  void forget(Rig& rig) {
    const auto clear = [](StripRun& run) {
      run.state.clear();
      for (FrameDelay& d : run.dry) std::fill(d.line.begin(), d.line.end(), 0.0);
      std::fill(run.wait.line.begin(), run.wait.line.end(), 0.0);
    };
    for (StripRun& run : rig.channels) clear(run);
    for (StripRun& run : rig.sends) clear(run);
    clear(rig.master);
    std::fill(rig.busWait.line.begin(), rig.busWait.line.end(), 0.0);
    std::fill(rig.restWait.line.begin(), rig.restWait.line.end(), 0.0);
    resetHall();
  }

  // ---- the hall: a Freeverb-style room, shared by every instrument's REV ----
  struct Comb {
    std::vector<float> buf;
    std::size_t i = 0;
    float store = 0;
  };
  struct Allpass {
    std::vector<float> buf;
    std::size_t i = 0;
  };

  void resetHall() {
    static const int combTune[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    static const int apTune[4] = {556, 441, 341, 225};
    const double k = rate_ / 44100.0;
    for (int s = 0; s < 2; ++s) {
      for (int i = 0; i < 8; ++i) {
        combs_[static_cast<std::size_t>(s)][static_cast<std::size_t>(i)].buf.assign(
          static_cast<std::size_t>((combTune[i] + s * 23) * k), 0.0f);
        combs_[static_cast<std::size_t>(s)][static_cast<std::size_t>(i)].i = 0;
        combs_[static_cast<std::size_t>(s)][static_cast<std::size_t>(i)].store = 0.0f;
      }
      for (int i = 0; i < 4; ++i) {
        allpasses_[static_cast<std::size_t>(s)][static_cast<std::size_t>(i)].buf.assign(
          static_cast<std::size_t>((apTune[i] + s * 23) * k), 0.0f);
        allpasses_[static_cast<std::size_t>(s)][static_cast<std::size_t>(i)].i = 0;
      }
    }
    preDelay_.assign(static_cast<std::size_t>(rate_ * 0.02) * 2 + 2, 0.0f);
    preIdx_ = 0;
  }

  float reverbChannel(int s, float in) {
    // a dark hall: long feedback, heavy damping
    const float feedback = 0.89f, damp = 0.45f;
    float out = 0.0f;
    for (Comb& c : combs_[static_cast<std::size_t>(s)]) {
      float& b = c.buf[c.i];
      const float y = b;
      c.store = y * (1.0f - damp) + c.store * damp;
      b = in + c.store * feedback;
      if (++c.i >= c.buf.size()) c.i = 0;
      out += y;
    }
    for (Allpass& a : allpasses_[static_cast<std::size_t>(s)]) {
      float& b = a.buf[a.i];
      const float bo = b;
      const float y = -out + bo;
      b = out + bo * 0.5f;
      if (++a.i >= a.buf.size()) a.i = 0;
      out = y;
    }
    return out;
  }

  void masterMeter(const float* out, int frames) {
    double peak = 0.0;
    for (int i = 0; i < frames * 2; ++i) peak = std::max(peak, static_cast<double>(std::fabs(out[i])));
    setMeter(kMeters - 1, peak, static_cast<std::size_t>(frames));
  }

  // The hall's next frame, after a short pre-delay.
  void hallFrame(const float* send, int k, float& wl, float& wr) {
    const float inL = preDelay_[preIdx_ * 2], inR = preDelay_[preIdx_ * 2 + 1];
    preDelay_[preIdx_ * 2] = send[static_cast<std::size_t>(k) * 2];
    preDelay_[preIdx_ * 2 + 1] = send[static_cast<std::size_t>(k) * 2 + 1];
    if (++preIdx_ >= preDelay_.size() / 2) preIdx_ = 0;
    const float mono = (inL + inR) * 0.5f * 0.015f;
    wl = reverbChannel(0, mono + inL * 0.015f);
    wr = reverbChannel(1, mono + inR * 0.015f);
  }

  // a limiter: -6 dB threshold, 12:1, 3 ms attack, 150 ms release
  void limit(double L, double R, float* out) {
    const double peak = std::max(std::fabs(L), std::fabs(R));
    const double coef = peak > limEnv_ ? 1.0 - std::exp(-1.0 / (0.003 * rate_)) : 1.0 - std::exp(-1.0 / (0.15 * rate_));
    limEnv_ += (peak - limEnv_) * coef;
    const double thr = 0.501;   // -6 dBFS
    double gain = 1.0;
    if (limEnv_ > thr) {
      const double overDb = 20.0 * std::log10(limEnv_ / thr);
      gain = std::pow(10.0, -(overDb - overDb / 12.0) / 20.0);
    }
    out[0] = static_cast<float>(std::clamp(L * gain, -1.0, 1.0));
    out[1] = static_cast<float>(std::clamp(R * gain, -1.0, 1.0));
  }

  int rate_;
  std::shared_ptr<Rig> rig_;
  Host host_;
  std::vector<double> work_, bus_, dry_;
  std::array<std::vector<double>, kMaxSends> sendBus_;
  double quiet_ = 0.0;
  std::array<std::array<Comb, 8>, 2> combs_;
  std::array<std::array<Allpass, 4>, 2> allpasses_;
  std::vector<float> preDelay_;
  std::size_t preIdx_ = 0;
  double limEnv_ = 0.0;
  std::array<std::atomic<float>, kMeters> meters_ {};
  std::atomic<int> latency_ {0};
  std::atomic<bool> ringing_ {false};
  std::mutex handover_;
  std::atomic<bool> pending_ {false};
  std::shared_ptr<Rig> next_;
  std::vector<std::shared_ptr<Rig>> retired_;
};

}  // namespace deckboy::music
