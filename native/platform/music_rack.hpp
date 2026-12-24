// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// music_rack.hpp -- THE PLUGINS A TRACKER SONG HAS OPEN.
//
// core/music_mixer.hpp mixes and knows no plugin format; platform/audio_plugin.hpp
// opens VST3s and knows no song. This sits between them: it opens what the
// song's strips ask for, keeps each one open for as long as the song keeps it
// (through a knob turned, an effect moved, a channel's name changed), and hands
// the mixer a Rig with them in it.
//
// Everything but RackPlugin::run is the desk's thread's. Opening a plugin can
// take a second and allocate what it likes, so it happens here, when a show
// is opened or a slot is filled, and never when a cue is taken.
//
// A PLUGIN THAT IS NOT HERE, OR FAILS, is not a silence: its slot passes the
// sound through, the song plays, and state() says what is wrong for the desk
// to show. The song keeps its id and settings either way.
#pragma once

#include "core/music_mixer.hpp"
#include "platform/audio_plugin.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace deckboy::music {

namespace ap = deckboy::platform::audioplugin;

// Which chain: a channel's, a send's, or the master's; or a plugin that is an
// instrument itself (which: 0 for the first), which has no strip of its own.
struct StripRef {
  enum Kind { Channel = 0, Send = 1, Master = 2, Instrument = 3 };
  int kind = Channel;
  int which = 0;
  bool operator==(const StripRef&) const = default;
};

inline Strip* stripAt(Song& song, StripRef ref) {
  if (ref.kind == StripRef::Master) return &song.master;
  if (ref.which < 0 || ref.kind == StripRef::Instrument) return nullptr;
  const std::size_t n = static_cast<std::size_t>(ref.which);
  if (ref.kind == StripRef::Send) return n < song.sends.size() ? &song.sends[n].strip : nullptr;
  return n < song.channels.size() ? &song.channels[n].strip : nullptr;
}

template <typename Each>
inline void forEachStrip(Song& song, Each each) {
  for (int ch = 0; ch < song.channelCount(); ++ch) each(StripRef {StripRef::Channel, ch}, song.channels[static_cast<std::size_t>(ch)].strip);
  for (int s = 0; s < static_cast<int>(song.sends.size()); ++s) each(StripRef {StripRef::Send, s}, song.sends[static_cast<std::size_t>(s)].strip);
  each(StripRef {StripRef::Master, 0}, song.master);
}

// The first four controls the plugin lets a host move: what knobs A to D are.
inline std::vector<ap::PluginParameter> mappedParameters(const ap::AudioPluginInstance& plugin) {
  std::vector<ap::PluginParameter> out;
  for (const auto& p : plugin.parameters()) {
    if (!p.automatable) continue;
    out.push_back(p);
    if (out.size() == 4) break;
  }
  return out;
}

class RackPlugin final : public MixPlugin {
 public:
  static constexpr int kMaxBlock = 2048;
  enum class Out { No, Crashed, TooSlow };

  RackPlugin(std::unique_ptr<ap::AudioPluginInstance> instance, double rate, bool offline)
    : instance_(std::move(instance)), rate_(rate), offline_(offline) {
    // Judged here over half a second, not by the block: the song is mixed a
    // tenth of a second ahead in small pieces, so one late piece is nothing.
    instance_->setBudgeted(false);
    scratch_.assign(static_cast<std::size_t>(kMaxBlock) * 2, 0.0f);
  }

  bool run(double* samples, std::size_t frames) override {
    if (!timed(frames, [&] { return ap::applyPluginSlot(*instance_, 1.0, samples, frames, scratch_, kMaxBlock); })) return false;
    for (std::size_t i = 0; i < frames * 2; ++i) {
      if (!std::isfinite(samples[i])) return false;   // the mixer puts the sound back
    }
    return true;
  }
  bool play(const Note* notes, std::size_t count, float* out, std::size_t frames) override {
    if (frames > static_cast<std::size_t>(kMaxBlock)) return false;
    const bool ran = timed(frames, [&] {
      for (std::size_t i = 0; i < count; ++i) {
        const Note& n = notes[i];
        instance_->noteAt(n.on, n.key, static_cast<double>(n.velocity), static_cast<double>(n.cents), n.offset, n.id);
      }
      std::fill(out, out + frames * 2, 0.0f);
      return instance_->process(out, static_cast<int>(frames));
    });
    if (!ran) return false;
    for (std::size_t i = 0; i < frames * 2; ++i) {
      if (!std::isfinite(out[i])) return false;
    }
    return true;
  }
  int latencyFrames() const override { return instance_->latencyFrames(); }

 private:
  // One call into the plugin, with what it cost and whether it survived.
  template <typename Call>
  bool timed(std::size_t frames, Call call) {
    if (out_.load(std::memory_order_relaxed) != Out::No) return false;
    waiting_ = false;   // what set() put in goes with this block
    const auto started = std::chrono::steady_clock::now();
    const bool ran = call();
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    if (instance_->crashed()) {
      out_.store(Out::Crashed, std::memory_order_relaxed);
      return false;
    }
    if (!offline_) {
      spent_ += took;
      made_ += static_cast<double>(frames) / rate_;
      if (made_ >= 0.5 || spent_ >= 0.5) {
        load_.store(static_cast<float>(std::min(1.0, spent_ / made_)), std::memory_order_relaxed);
        // Half the time there is, twice running: it will not catch up.
        slow_ = spent_ > made_ * 0.5 ? slow_ + 1 : 0;
        spent_ = made_ = 0.0;
      }
      if (slow_ >= 2 || took > 1.0) {
        out_.store(Out::TooSlow, std::memory_order_relaxed);
        return false;
      }
    }
    return ran;
  }

 public:
  // A control turned. The plugin hears of it with its next block.
  void set(std::uint32_t id, double value) {
    for (Turned& t : turned_) {
      if (t.id == id) t.base = value;   // where it goes back to
    }
    instance_->setParameter(id, value);
    waiting_ = true;
  }
  // The pattern turns one: what it was is kept, for when the pattern lets go
  // and for what is saved. instrument: any control by number; an effect: A-D.
  void setInstrument(bool yes) { instrument_ = yes; }
  void automate(int control, double value) override {
    const auto& all = instance_->parameters();
    int at = control;
    if (!instrument_) {
      at = -1;
      for (int i = 0, seen = 0; i < static_cast<int>(all.size()); ++i) {
        if (all[static_cast<std::size_t>(i)].automatable && seen++ == control) {
          at = i;
          break;
        }
      }
    }
    if (at < 0 || at >= static_cast<int>(all.size())) return;
    const std::uint32_t id = all[static_cast<std::size_t>(at)].id;
    const auto held = std::find_if(turned_.begin(), turned_.end(), [&](const Turned& t) { return t.id == id; });
    if (value < 0.0) {
      if (held == turned_.end()) return;
      instance_->setParameter(id, held->base);
      waiting_ = true;
      turned_.erase(held);
      return;
    }
    if (held == turned_.end()) turned_.push_back({id, instance_->parameter(id), value});
    else if (std::fabs(held->now - value) < 1e-5 && std::fabs(instance_->parameter(id) - value) < 1e-3) return;
    else held->now = value;
    instance_->setParameter(id, value);
    waiting_ = true;
  }
  // Its settings now. Stopped, no block has carried the last knobs over, so a
  // short silent one does.
  std::string settings() {
    if (!turned_.empty()) {
      // What is saved is what was set by hand, not where the pattern has it.
      const std::vector<Turned> turned = std::exchange(turned_, {});
      for (const Turned& t : turned) instance_->setParameter(t.id, t.base);
      waiting_ = true;
      std::string state = settings();
      for (const Turned& t : turned) instance_->setParameter(t.id, t.now);
      waiting_ = true;
      turned_ = turned;
      return state;
    }
    if (waiting_) {
      std::fill(scratch_.begin(), scratch_.begin() + 128, 0.0f);
      instance_->process(scratch_.data(), 64);
      waiting_ = false;
    }
    return instance_->saveState();
  }

  // What it was given is taken in, and it is asked again how late it is.
  void settle() {
    instance_->settle();
    waiting_ = false;
  }

  Out out() const { return out_.load(std::memory_order_relaxed); }
  // The share of the time there is that it takes, 0-1, over the last half second.
  float load() const { return load_.load(std::memory_order_relaxed); }
  ap::AudioPluginInstance& instance() { return *instance_; }
  const ap::AudioPluginInstance& instance() const { return *instance_; }

 private:
  std::unique_ptr<ap::AudioPluginInstance> instance_;
  double rate_;
  bool offline_;
  std::vector<float> scratch_;
  double spent_ = 0.0, made_ = 0.0;
  int slow_ = 0;
  bool waiting_ = false;
  struct Turned {
    std::uint32_t id = 0;
    double base = 0.0, now = 0.0;
  };
  std::vector<Turned> turned_;
  bool instrument_ = false;
  std::atomic<Out> out_ {Out::No};
  std::atomic<float> load_ {0.0f};
};

class PluginRack {
 public:
  // Loading: being opened on a thread of its own (ap::PluginOpener); the song
  // plays on without it until it is ready.
  enum class State { Empty, Running, Missing, Crashed, TooSlow, Loading };

  PluginRack(double rate, bool offline) : rate_(rate), offline_(offline) {}

  // The song's strips as a Rig, its plugins opened. Slots keep the plugin they
  // have; one that moved along its chain, or to another strip, takes its
  // plugin with it.
  std::shared_ptr<Rig> build(Song& song) {
    std::vector<Entry> next;
    forEachStrip(song, [&](StripRef ref, Strip& strip) {
      for (int k = 0; k < static_cast<int>(strip.fx.size()); ++k) {
        const auto& fx = strip.fx[static_cast<std::size_t>(k)];
        if (fx.kind == audiofx::AudioEffectKind::Plugin && !fx.pluginId.empty()) next.push_back(Entry {ref, k, fx.pluginId, nullptr, {}});
      }
    });
    for (int i = 0; i < static_cast<int>(song.instruments.size()); ++i) {
      const std::string& id = song.instruments[static_cast<std::size_t>(i)].plugin;
      if (!id.empty()) next.push_back(Entry {StripRef {StripRef::Instrument, i}, 0, id, nullptr, {}});
    }
    const auto take = [&](auto same) {
      for (Entry& want : next) {
        if (want.claimed) continue;
        for (Entry& have : entries_) {
          if (have.claimed || have.id != want.id || !same(have, want)) continue;
          want.plugin = have.plugin;
          want.settings = have.settings;
          want.told = have.told;
          want.loading = have.loading;
          want.claimed = have.claimed = true;
          break;
        }
      }
    };
    take([](const Entry& a, const Entry& b) { return a.ref == b.ref && a.slot == b.slot; });
    take([](const Entry& a, const Entry& b) { return a.ref == b.ref; });
    // an effect stays an effect: the same plugin can be an instrument elsewhere
    take([](const Entry& a, const Entry& b) { return (a.ref.kind == StripRef::Instrument) == (b.ref.kind == StripRef::Instrument); });
    for (Entry& e : next) {
      const bool instrument = e.ref.kind == StripRef::Instrument;
      audiofx::AudioEffect* fx = instrument ? nullptr : &stripAt(song, e.ref)->fx[static_cast<std::size_t>(e.slot)];
      const std::string& kept = instrument ? song.instruments[static_cast<std::size_t>(e.ref.which)].pluginState : fx->pluginState;
      bool given = false;   // just opened
      if (!e.claimed || (!e.plugin && e.loading)) {
        // THE SHOW DOES NOT WAIT. Opened on a thread of its own; this build
        // plays without it, and the build after it is ready takes it. A RENDER
        // does wait, on its own thread and not for ever (buildWaiting).
        auto& opener = ap::PluginOpener::get();
        std::unique_ptr<ap::AudioPluginInstance> instance = opener.take(e.id, rate_, RackPlugin::kMaxBlock);
        if (!instance) {
          const auto status = opener.request(e.id, rate_, RackPlugin::kMaxBlock);
          if (status == ap::PluginOpener::Status::Ready) instance = opener.take(e.id, rate_, RackPlugin::kMaxBlock);
          // Taken by another since: it is opened again at the next build.
          e.loading = status == ap::PluginOpener::Status::Opening || (status == ap::PluginOpener::Status::Ready && !instance);
        }
        if (instance && offline_) {
          instance->setBudgeted(false);
          if (!instance->setOffline()) {
            // The render's plugin refused both modes (or failed to activate).
            // Do not include it in the rig or its latency; report it below.
            instance.reset();
            e.loading = false;
          }
        }
        if (instance) {
          e.plugin = std::make_shared<RackPlugin>(std::move(instance), rate_, offline_);
          e.plugin->setInstrument(instrument);
          e.loading = false;
          given = true;
        } else if (!e.loading) {
          newlyMissing_.push_back(e.id);
        }
      }
      e.claimed = false;
      // The song's settings when they are not the ones it was last given: it
      // was just opened, or an undo or the wire put others in the song.
      if (e.plugin && e.settings != kept) {
        if (!kept.empty()) e.plugin->instance().loadState(kept);
        e.settings = kept;
        given = true;
      }
      if (e.plugin && fx) pushKnobs(*e.plugin, *fx, kept.empty());
      if (e.plugin && given) e.plugin->settle();   // how late it is depends on them
    }
    entries_ = std::move(next);
    for (Entry& e : entries_) e.latency = e.plugin ? e.plugin->latencyFrames() : 0;
    return makeRig(song, rate_, [this](int kind, int which, int slot) -> std::shared_ptr<MixPlugin> {
      const Entry* e = find(StripRef {kind, which}, slot);
      return e ? e->plugin : nullptr;
    });
  }

  // A plugin whose look-ahead was turned is stopped and started, as the format
  // has it. True when one is late by another amount now: the rig has to be
  // built again, or its strip is out of step with the others. On the thread
  // that mixes, between blocks.
  bool latencyMoved() {
    bool moved = false;
    for (const Entry& e : entries_) {
      if (!e.plugin || e.plugin->out() != RackPlugin::Out::No) continue;
      const int was = e.latency;
      if (e.plugin->instance().latencyMoved()) e.plugin->settle();
      moved |= e.plugin->latencyFrames() != was;
    }
    return moved;
  }

  // Controls were turned in ones that nobody hears yet.
  void settle() {
    for (const Entry& e : entries_) {
      if (e.plugin && e.plugin->out() == RackPlugin::Out::No) e.plugin->settle();
    }
  }

  // build(), and then again until every plugin is in it: a RENDER's, on a
  // thread that nothing waits for. One that has been opening for longer than
  // `limit` seconds is given up, and told to `late`; the song is made without
  // it, and takeMissing() names it with the ones that are not here.
  std::shared_ptr<Rig> buildWaiting(Song& song, double limit, const std::function<void(const std::string&)>& late) {
    for (;;) {
      std::shared_ptr<Rig> rig = build(song);
      while (waiting() && !opened()) {
        for (Entry& e : entries_) {
          if (e.plugin || !e.loading || ap::PluginOpener::get().openingSeconds(e.id, rate_, RackPlugin::kMaxBlock) <= limit) continue;
          e.loading = false;   // and it is not asked for again: the slot is claimed
          newlyMissing_.push_back(e.id);
          if (late) late(e.id);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
      if (!waiting()) return rig;
    }
  }

  // Forget which plugins were not found, so they are looked for again.
  void retryMissing() {
    for (const Entry& e : entries_) {
      if (!e.plugin && !e.loading) ap::PluginOpener::get().forget(e.id, rate_, RackPlugin::kMaxBlock);
    }
    std::erase_if(entries_, [](const Entry& e) { return !e.plugin && !e.loading; });
  }

  // A plugin is still being opened: the caller builds again when one is ready.
  bool waiting() const {
    for (const Entry& e : entries_) {
      if (!e.plugin && e.loading) return true;
    }
    return false;
  }

  // One of those has finished opening, or failed to: a build takes it in.
  bool opened() const {
    for (const Entry& e : entries_) {
      if (!e.plugin && e.loading && ap::PluginOpener::get().status(e.id, rate_, RackPlugin::kMaxBlock) != ap::PluginOpener::Status::Opening) return true;
    }
    return false;
  }

  // Put a plugin that crashed or was too slow back: a fresh one next build.
  // One that would not open is tried again too.
  void reopen(StripRef ref, int slot) {
    if (const Entry* e = find(ref, slot); e && !e->plugin && !e->loading) ap::PluginOpener::get().forget(e->id, rate_, RackPlugin::kMaxBlock);
    std::erase_if(entries_, [&](const Entry& e) { return e.ref == ref && e.slot == slot; });
  }

  State state(StripRef ref, int slot) const {
    const Entry* e = find(ref, slot);
    if (!e) return State::Empty;
    if (!e->plugin) return e->loading ? State::Loading : State::Missing;
    switch (e->plugin->out()) {
      case RackPlugin::Out::Crashed: return State::Crashed;
      case RackPlugin::Out::TooSlow: return State::TooSlow;
      default: return State::Running;
    }
  }
  std::shared_ptr<RackPlugin> plugin(StripRef ref, int slot) const {
    const Entry* e = find(ref, slot);
    return e ? e->plugin : nullptr;
  }
  std::vector<std::string> takeMissing() { return std::exchange(newlyMissing_, {}); }
  // Plugins that have gone out since the last time this was asked.
  std::vector<std::pair<std::string, State>> takeFailed() {
    std::vector<std::pair<std::string, State>> out;
    for (Entry& e : entries_) {
      const State s = state(e.ref, e.slot);
      if (e.told || (s != State::Crashed && s != State::TooSlow)) continue;
      e.told = true;
      out.emplace_back(e.plugin->instance().descriptor().name, s);
    }
    return out;
  }

  // What each plugin is set to now, into the song: before it is saved, and
  // before anything that closes and opens them.
  void capture(Song& song) {
    for (Entry& e : entries_) {
      if (!e.plugin || e.plugin->out() != RackPlugin::Out::No) continue;
      if (e.ref.kind == StripRef::Instrument) {
        if (e.ref.which >= static_cast<int>(song.instruments.size())) continue;
        Instrument& I = song.instruments[static_cast<std::size_t>(e.ref.which)];
        if (I.plugin != e.id) continue;
        if (std::string state = e.plugin->settings(); !state.empty()) e.settings = I.pluginState = std::move(state);
        continue;
      }
      Strip* strip = stripAt(song, e.ref);
      if (!strip || e.slot >= static_cast<int>(strip->fx.size())) continue;
      audiofx::AudioEffect& fx = strip->fx[static_cast<std::size_t>(e.slot)];
      if (fx.pluginId != e.id) continue;
      if (std::string state = e.plugin->settings(); !state.empty()) e.settings = fx.pluginState = std::move(state);
    }
  }

  bool empty() const { return entries_.empty(); }
  void clear() { entries_.clear(); }

 private:
  struct Entry {
    StripRef ref;
    int slot = 0;
    std::string id;
    std::shared_ptr<RackPlugin> plugin;   // null: not on this machine
    std::string settings;                 // the state it was last given, or gave
    int latency = 0;                      // as the rig in use has it
    bool claimed = false;
    bool told = false;
    bool loading = false;                 // being opened (ap::PluginOpener)
  };
  const Entry* find(StripRef ref, int slot) const {
    for (const Entry& e : entries_) {
      if (e.ref == ref && e.slot == slot) return &e;
    }
    return nullptr;
  }
  // The slot's four knobs into the plugin; and where nobody has set one yet,
  // the other way: the slot shows where the plugin has it. fresh: it was
  // opened with no settings of its own, so that is its default.
  static void pushKnobs(RackPlugin& plugin, audiofx::AudioEffect& fx, bool fresh) {
    float* const knobs[4] = {&fx.paramA, &fx.paramB, &fx.paramC, &fx.paramD};
    int k = 0;
    for (const auto& p : mappedParameters(plugin.instance())) {
      float& knob = *knobs[k++];
      if (audiofx::pluginKnobUnset(knob)) {
        knob = static_cast<float>(std::clamp(fresh ? p.defaultValue : plugin.instance().parameter(p.id), 0.0, 1.0));
      }
      const double want = static_cast<double>(knob);
      if (std::fabs(plugin.instance().parameter(p.id) - want) > 1e-6) plugin.set(p.id, want);
    }
    for (; k < 4; ++k) {
      if (audiofx::pluginKnobUnset(*knobs[k])) *knobs[k] = 0.5f;   // it has fewer than four
    }
  }

  double rate_;
  bool offline_;
  std::vector<Entry> entries_;
  std::vector<std::string> newlyMissing_;
};

}  // namespace deckboy::music
