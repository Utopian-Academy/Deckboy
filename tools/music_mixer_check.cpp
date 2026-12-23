// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// music_mixer_check.cpp -- what a tracker channel goes through on its way out
// (native/core/music_mixer.hpp), and the plugins in it
// (native/platform/music_rack.hpp).
//
//   deckboy-music-mixer-check [folder with DeckboyTestDelay.vst3]
//
// Songs are played into memory and measured: how loud, when, at what pitch.
// With the folder it also loads Deckboy's own test VST3 and makes it crash,
// stall and go missing, because those are the days a show has to live through.

#include "core/music_engine.hpp"
#include "platform/music_rack.hpp"

#include <thread>
#include <chrono>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <new>
#include <string>
#include <vector>

// Counted, so the check can say that mixing a block makes none.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"   // both ends are here
#endif
namespace {
std::atomic<long> gAllocations {0};
}
void* operator new(std::size_t n) {
  gAllocations.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {
using namespace deckboy::music;
namespace afx = deckboy::audiofx;

int checks = 0;
int failures = 0;
void check(bool value, const std::string& name, const std::string& info = "") {
  ++checks;
  if (value) return;
  ++failures;
  std::cerr << "FAIL: " << name << (info.empty() ? "" : "  -- " + info) << "\n";
}
std::string num(double v) {
  char b[32];
  std::snprintf(b, sizeof(b), "%.4f", v);
  return b;
}

std::shared_ptr<Sound> sine(double hz, double seconds, float level) {
  auto s = std::make_shared<Sound>();
  const int n = static_cast<int>(seconds * 48000);
  for (int i = 0; i < n; ++i) {
    const float v = level * static_cast<float>(std::sin(2 * 3.14159265358979323846 * hz * i / 48000.0));
    s->pcm.push_back(v);
    s->pcm.push_back(v);
  }
  return s;
}
std::shared_ptr<Sound> click(float level) {
  auto s = std::make_shared<Sound>();
  s->pcm.assign(4800 * 2, 0.0f);
  for (std::size_t i = 0; i < 96; ++i) s->pcm[i] = level;
  return s;
}

// Two channels, both hit on row 0 and row 32 of one pattern: channel 1 plays
// instrument 1, channel 2 instrument 2. 125 BPM, 6 ticks: a row is 0.12 s.
Song twoChannels() {
  Song s = newSong();
  s.channels.resize(2);
  fitChannels(s);
  for (int k = 0; k < 2; ++k) {
    Instrument I;
    I.name = "I" + std::to_string(k + 1);
    I.video = "x";
    I.end = 1.0;
    s.instruments.push_back(I);
    for (std::size_t r : {std::size_t {0}, std::size_t {32}}) {
      Cell& c = s.patterns[0].rows[r][static_cast<std::size_t>(k)];
      c.note = 48;
      c.inst = k + 1;
    }
  }
  return s;
}

using Plugins = std::shared_ptr<MixPlugin> (*)(int, int, int);
std::shared_ptr<MixPlugin> none(int, int, int) { return nullptr; }

struct Player {
  Song song;
  Engine e {48000};
  std::vector<float> pcm;
  Player(const Song& s, std::shared_ptr<Sound> one, std::shared_ptr<Sound> two) : song(s) {
    e.setSong(&song);
    e.setMedia(1, InstrumentMedia {std::move(one), nullptr});
    e.setMedia(2, InstrumentMedia {std::move(two), nullptr});
  }
  template <typename P>
  void rig(P plugins) {
    e.mixer().setRig(makeRig(song, 48000.0, plugins));
  }
  void render(double seconds) {
    const int n = static_cast<int>(seconds * 48000);
    const std::size_t at = pcm.size();
    pcm.resize(at + static_cast<std::size_t>(n) * 2);
    e.render(pcm.data() + at, n);
  }
};

double peak(const std::vector<float>& pcm, double a, double b) {
  double p = 0;
  for (std::size_t i = static_cast<std::size_t>(a * 48000) * 2; i < std::min(pcm.size(), static_cast<std::size_t>(b * 48000) * 2); ++i) {
    p = std::max(p, static_cast<double>(std::fabs(pcm[i])));
  }
  return p;
}
// The first sample past a level, in frames; -1 without one.
long firstPast(const std::vector<float>& pcm, float level, std::size_t from = 0) {
  for (std::size_t i = from; i * 2 < pcm.size(); ++i) {
    if (std::fabs(pcm[i * 2]) > level) return static_cast<long>(i);
  }
  return -1;
}
double maxDiff(const std::vector<float>& a, const std::vector<float>& b, std::size_t shift = 0) {
  double d = 0;
  for (std::size_t i = 0; i < a.size() && i + shift * 2 < b.size(); ++i) d = std::max(d, static_cast<double>(std::fabs(a[i] - b[i + shift * 2])));
  return d;
}

// Somebody else's effect that only takes its time.
struct Late final : MixPlugin {
  FrameDelay d;
  int frames;
  explicit Late(int n) : frames(n) { d.size(n); }
  bool run(double* s, std::size_t n) override {
    d.run(s, n);
    return true;
  }
  int latencyFrames() const override { return frames; }
};
struct Broken final : MixPlugin {
  bool run(double* s, std::size_t) override {
    s[0] = NAN;
    return false;
  }
};

// Somebody else's instrument, written down: every key it was given and on
// which frame, and a steady 0.2 for as long as one is down.
struct Keys final : MixPlugin {
  struct Heard {
    bool on;
    int key;
    float velocity;
    long frame;
    int id;
  };
  std::vector<Heard> heard;
  long at = 0;
  int down = 0, late = 0;
  FrameDelay d;
  explicit Keys(int latency = 0) : late(latency) { d.size(latency); }
  bool run(double*, std::size_t) override { return false; }
  int latencyFrames() const override { return late; }
  bool play(const Note* notes, std::size_t count, float* out, std::size_t frames) override {
    std::vector<double> made(frames * 2);
    std::size_t k = 0;
    for (std::size_t i = 0; i < frames; ++i) {
      for (; k < count && notes[k].offset <= static_cast<int>(i); ++k) {
        heard.push_back({notes[k].on, notes[k].key, notes[k].velocity, at + static_cast<long>(i), notes[k].id});
        down += notes[k].on ? 1 : -1;
      }
      made[i * 2] = made[i * 2 + 1] = down > 0 ? 0.2 : 0.0;
    }
    d.run(made.data(), frames);
    for (std::size_t i = 0; i < frames * 2; ++i) out[i] = static_cast<float>(made[i]);
    at += static_cast<long>(frames);
    return true;
  }
};

afx::AudioEffect fxOf(afx::AudioEffectKind kind) { return afx::audioEffectDefaults(kind); }
afx::AudioEffect pluginFx(const std::string& id) {
  afx::AudioEffect fx = fxOf(afx::AudioEffectKind::Plugin);
  fx.pluginId = id;
  fx.amount = 1.0f;
  return fx;
}
}  // namespace

// A LIVE RACK OPENS ITS PLUGINS ON THREADS OF THEIR OWN (PluginOpener): the
// first build plays without one that is still opening, as the desk's show
// does, and a later build takes it in. The desk builds again when one is
// ready; this does the same, waiting at most ten seconds.
std::shared_ptr<deckboy::music::Rig> settled(deckboy::music::PluginRack& rack, deckboy::music::Song& song) {
  auto rig = rack.build(song);
  for (int i = 0; i < 1000 && rack.waiting(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    rig = rack.build(song);
  }
  return rig;
}

int main(int argc, char** argv) {
  const Song base = twoChannels();

  // ------------------------------------------------------------------ the text
  {
    check(formatSong(base).find("MIX") == std::string::npos, "a song with no mix is written without a MIX section");
    Song s = base;
    s.channels[0].strip.db = -6.0;
    s.channels[0].strip.sends[1] = 0x20;
    afx::AudioEffect delay = fxOf(afx::AudioEffectKind::Delay);
    delay.bypassed = true;
    s.channels[1].strip.fx = {fxOf(afx::AudioEffectKind::Compressor), delay};
    afx::AudioEffect plugin = pluginFx("vst3:C:\\VST3\\Odd; name=1|2:3.vst3");
    plugin.pluginState = std::string("a\0b;=%\n", 7);
    s.sends = {SendTrack {"Echo", {}}, SendTrack {"Room; big", {}}};
    s.sends[1].strip.fx = {plugin};
    s.master.db = 1.5;
    check(checkSong(s).empty(), "a mixed song is sound", checkSong(s));
    const ParseResult back = parseSong(formatSong(s));
    check(back.ok(), "a mixed song reads back", back.errors.empty() ? "" : back.errors[0]);
    check(back.song == s, "a mixed song reads back the same, a plugin's settings included");
    const auto bad = [&](const std::string& line) { return !parseSong(formatSong(base) + "\n=== MIX ===\n" + line + "\n").ok(); };
    check(!bad("CH 1;gain=-3.0"), "a mix section may come after the patterns");
    check(bad("CH 3;gain=-3.0"), "a channel the song has not got is refused");
    check(bad("CH 1;gain=99"), "a gain past +12 dB is refused");
    check(bad("CH 1;gain=loud"), "a gain that is not a number is refused");
    check(bad("CH 1;s1=41"), "a send past 40 is refused");
    check(bad("SEND 2;name=Echo"), "send 2 without send 1 is refused");
    check(bad("CH 1;gain=1\nCH 1;gain=2"), "a channel written twice is refused");
    check(bad("BUS 1;gain=1"), "a strip that is not one is refused");
  }

  // ----------------------------------------------------- nothing on, and flat
  Player plain(base, sine(440, 1.0, 0.1f), sine(3000, 1.0, 0.1f));
  plain.e.play(Engine::Mode::Song);
  plain.render(1.5);
  {
    Player same(base, sine(440, 1.0, 0.1f), sine(3000, 1.0, 0.1f));
    same.rig(none);
    same.e.play(Engine::Mode::Song);
    same.render(1.5);
    check(same.pcm == plain.pcm, "a rig with nothing in it changes no sample");
    Song s = base;
    s.channels[0].strip.fx = {fxOf(afx::AudioEffectKind::LowPass)};
    s.channels[0].strip.fx[0].bypassed = true;
    Player flat(s, sine(440, 1.0, 0.1f), sine(3000, 1.0, 0.1f));
    flat.rig(none);
    flat.e.play(Engine::Mode::Song);
    flat.render(1.5);
    check(maxDiff(plain.pcm, flat.pcm) < 1e-5, "a channel mixed apart with its effects off sounds the same", num(maxDiff(plain.pcm, flat.pcm)));
  }

  // --------------------------------------------------------- gain and effects
  const auto render = [&](const Song& s, auto plugins, std::shared_ptr<Sound> one, std::shared_ptr<Sound> two, double seconds) {
    Player p(s, std::move(one), std::move(two));
    p.rig(plugins);
    p.e.play(Engine::Mode::Song);
    p.render(seconds);
    return p.pcm;
  };
  const auto quiet = sine(440, 1.0, 0.0f);
  {
    const double full = peak(render(base, none, sine(440, 1.0, 0.2f), quiet, 1.0), 0.3, 0.9);
    Song s = base;
    s.channels[0].strip.db = -6.0;
    const double half = peak(render(s, none, sine(440, 1.0, 0.2f), quiet, 1.0), 0.3, 0.9);
    check(std::fabs(20 * std::log10(half / full) + 6.0) < 0.05, "a channel at -6 dB is 6 dB down", num(20 * std::log10(half / full)));
    s.channels[0].strip.db = kStripOffDb;
    check(peak(render(s, none, sine(440, 1.0, 0.2f), quiet, 1.0), 0.0, 1.0) == 0.0, "a fader at the bottom is silence");
    s = base;
    s.master.db = -12.0;
    const double low = peak(render(s, none, sine(440, 1.0, 0.2f), quiet, 1.0), 0.3, 0.9);
    check(std::fabs(20 * std::log10(low / full) + 12.0) < 0.05, "the master's gain moves the whole mix", num(20 * std::log10(low / full)));
    // A low pass at its lowest, on one channel: that channel's 3 kHz goes,
    // the other channel's stays.
    s = base;
    afx::AudioEffect lp = fxOf(afx::AudioEffectKind::LowPass);
    lp.amount = 1.0f;
    lp.paramA = 0.0f;
    s.channels[0].strip.fx = {lp};
    const double cut = peak(render(s, none, sine(3000, 1.0, 0.2f), quiet, 1.0), 0.3, 0.9);
    const double kept = peak(render(s, none, quiet, sine(3000, 1.0, 0.2f), 1.0), 0.3, 0.9);
    check(cut < full * 0.05, "an effect on channel 1 treats channel 1", num(cut));
    check(std::fabs(kept - full) < full * 0.02, "and leaves channel 2 alone", num(kept / full));
  }

  // ------------------------------------------------------------------- a send
  {
    Song s = base;
    s.sends = {SendTrack {"Echo", {}}};
    afx::AudioEffect echo = fxOf(afx::AudioEffectKind::Delay);
    echo.amount = 1.0f;
    s.sends[0].strip.fx = {echo};
    s.channels[0].strip.sends[0] = 0x40;
    const auto fed = render(s, none, click(0.3f), quiet, 2.0);
    const auto unfed = render(s, none, quiet, click(0.3f), 2.0);
    const long hit = firstPast(fed, 0.02f);
    const double after = static_cast<double>(hit) / 48000.0 + 0.02;
    check(peak(fed, after, 2.0) > 0.02, "a channel that feeds the echo is heard again", num(peak(fed, after, 2.0)));
    const auto dry = render(base, none, click(0.3f), quiet, 0.2);
    check(std::fabs(peak(fed, 0.0, 0.2) - peak(dry, 0.0, 0.2)) < 1e-4, "the send adds its echo and no second copy of the dry",
          num(peak(fed, 0.0, 0.2) / peak(dry, 0.0, 0.2)));
    check(peak(unfed, after, 2.0) < 1e-4, "one that does not is not", num(peak(unfed, after, 2.0)));
  }

  // ------------------------------------------------- a plugin that looks ahead
  {
    Song s = base;
    s.channels[0].strip.fx = {pluginFx("fake")};
    const auto late = [](int kind, int, int) -> std::shared_ptr<MixPlugin> { return kind == 0 ? std::make_shared<Late>(1000) : nullptr; };
    // Both clicks land on one sample, 1000 late: twice as high as one.
    const auto dry = render(base, none, click(0.1f), click(0.1f), 0.5);
    const auto wet = render(s, late, click(0.1f), click(0.1f), 0.5);
    check(maxDiff(dry, wet, 1000) < 1e-5, "two channels stay together when one has a plugin 1000 samples late", num(maxDiff(dry, wet, 1000)));
    s.channels[0].strip.fx[0].bypassed = true;
    check(maxDiff(dry, render(s, late, click(0.1f), click(0.1f), 0.5), 1000) < 1e-5, "and when that plugin is bypassed");
    s.channels[0].strip.fx[0].bypassed = false;
    s.channels[0].strip.fx[0].amount = 0.5f;
    check(maxDiff(dry, render(s, late, click(0.1f), click(0.1f), 0.5), 1000) < 1e-5, "half of it is a blend, not two sounds 1000 samples apart");
    // On a send, with the hall and a master plugin as well.
    s = base;
    s.instruments[1].reverb = 0x20;
    const auto hallDry = render(s, none, click(0.1f), click(0.1f), 0.5);
    s.sends = {SendTrack {"Late", {}}};
    s.sends[0].strip.fx = {pluginFx("fake")};
    s.master.fx = {pluginFx("fake")};
    const auto both = [](int kind, int, int) -> std::shared_ptr<MixPlugin> { return std::make_shared<Late>(kind == 1 ? 700 : 300); };
    check(maxDiff(hallDry, render(s, both, click(0.1f), click(0.1f), 0.5), 1000) < 1e-5, "a late send and a late master hold everything back together");
    Player p(s, click(0.1f), click(0.1f));
    p.rig(both);
    p.render(0.1);
    check(std::fabs(p.e.latencySeconds() - 1000 / 48000.0) < 1e-9, "the engine says how late its sound is", num(p.e.latencySeconds() * 48000));
  }

  // ------------------------------------------------------- turned while it plays
  {
    Song s = base;
    afx::AudioEffect echo = fxOf(afx::AudioEffectKind::Delay);
    echo.amount = 1.0f;
    echo.paramB = 0.6f;
    s.channels[0].strip.fx = {echo};
    Player p(s, click(0.3f), quiet);
    p.rig(none);
    p.e.play(Engine::Mode::Song);
    p.render(0.35);
    p.song.channels[0].strip.db = -1.0;
    p.rig(none);
    p.render(1.0);
    check(peak(p.pcm, 0.4, 1.3) > 0.01, "a knob turned does not cut the echo it is turning", num(peak(p.pcm, 0.4, 1.3)));
    // A fader thrown from top to bottom under a steady tone is a ramp.
    Player f(base, sine(100, 1.0, 0.5f), quiet);
    f.song.channels[0].strip.db = -0.1;
    f.rig(none);
    f.e.play(Engine::Mode::Song);
    f.render(0.5);
    f.song.channels[0].strip.db = kStripOffDb;
    f.rig(none);
    f.render(0.2);
    double step = 0;
    for (std::size_t i = 24000 * 2 - 200; i + 2 < f.pcm.size(); ++i) step = std::max(step, static_cast<double>(std::fabs(f.pcm[i + 2] - f.pcm[i])));
    check(step < 0.02, "a fader thrown is a ramp, not a click", num(step));
    check(peak(f.pcm, 0.55, 0.7) == 0.0, "and it gets there");
    // Cut dead: no echo of the last song in the next.
    p.e.kill();
    p.pcm.clear();
    p.render(1.0);
    check(peak(p.pcm, 0.0, 1.0) == 0.0, "a song cut dead leaves no echo behind");
  }

  // ------------------------------------------- a plugin that hands back nonsense
  {
    Song s = base;
    s.channels[0].strip.fx = {pluginFx("fake")};
    const auto broken = [](int, int, int) -> std::shared_ptr<MixPlugin> { return std::make_shared<Broken>(); };
    check(maxDiff(plain.pcm, render(s, broken, sine(440, 1.0, 0.1f), sine(3000, 1.0, 0.1f), 1.5)) < 1e-5, "a plugin that fails leaves the sound as it was");
  }

  // ------------------------------------------------------------ no allocation
  {
    Song s = base;
    s.sends = {SendTrack {"Echo", {}}, SendTrack {"Room", {}}};
    s.sends[0].strip.fx = {fxOf(afx::AudioEffectKind::Delay)};
    s.sends[1].strip.fx = {fxOf(afx::AudioEffectKind::Reverb)};
    s.channels[0].strip.fx = {fxOf(afx::AudioEffectKind::Compressor), fxOf(afx::AudioEffectKind::Eq), pluginFx("fake")};
    s.channels[0].strip.sends = {0x20, 0x20, 0, 0};
    s.master.fx = {fxOf(afx::AudioEffectKind::Compressor)};
    Mixer m(48000);
    m.setRig(makeRig(s, 48000.0, [](int, int, int) -> std::shared_ptr<MixPlugin> { return std::make_shared<Late>(500); }));
    m.adopt();
    Stems stems;
    std::vector<float> out(kMixBlock * 2);
    const auto block = [&](int n) {
      stems.begin(n);
      stems.channel[0][0] = 0.5f;
      m.adopt();
      m.mix(stems, out.data(), 0.0);
    };
    for (int i = 0; i < 4; ++i) block(kMixBlock);
    const long before = gAllocations.load();
    for (int i = 0; i < 400; ++i) block(i % 7 ? kMixBlock : 100);
    const long made = gAllocations.load() - before;
    check(made == 0, "mixing a block allocates nothing", std::to_string(made));
  }

  // ---------------------------------------------- the rack, with a real VST3
  if (argc > 1) {
#if defined(_WIN32)
    _putenv_s("DECKBOY_VST3_PATH", argv[1]);
#else
    setenv("DECKBOY_VST3_PATH", argv[1], 1);
#endif
    std::string id;
    for (const auto& d : ap::scanAudioPlugins()) {
      if (d.id.find("DeckboyTestDelay") != std::string::npos) id = d.id;
    }
    check(!id.empty(), "the test plugin is found", argv[1]);
    const auto withPlugin = [&](float level, float crash, float stall) {
      Song s = base;
      s.channels[0].strip.fx = {pluginFx(id)};
      s.channels[0].strip.fx[0].paramA = level;
      s.channels[0].strip.fx[0].paramB = crash;
      s.channels[0].strip.fx[0].paramC = stall;
      return s;
    };
    const double full = peak(render(base, none, sine(440, 1.0, 0.2f), quiet, 1.0), 0.3, 0.9);
    if (!id.empty()) {
      // THE SHOW DOES NOT WAIT for a plugin to open: the build comes straight
      // back, the slot says it is loading, and a later build has it running.
      PluginRack fresh(48000.0, false);
      Song first = withPlugin(0.25f, 0, 0);
      const auto t0 = std::chrono::steady_clock::now();
      fresh.build(first);
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      const auto now = fresh.state(StripRef {StripRef::Channel, 0}, 0);
      check(ms < 50.0 && (now == PluginRack::State::Loading || now == PluginRack::State::Running),
            "the show does not wait for a plugin to open", num(ms) + " ms");
      settled(fresh, first);
      // A knob nobody has set is where the plugin has it; one that was, stays.
      Song chosen = withPlugin(0.25f, 0, 0);
      for (float* knob : {&chosen.channels[0].strip.fx[0].paramB, &chosen.channels[0].strip.fx[0].paramC, &chosen.channels[0].strip.fx[0].paramD}) *knob = afx::kPluginKnobUnset;
      const Song kept = parseSong(formatSong(chosen)).song;
      check(afx::pluginKnobUnset(kept.channels[0].strip.fx[0].paramB), "a knob nobody has set is that in the show file too", num(kept.channels[0].strip.fx[0].paramB));
      PluginRack unset(48000.0, false);
      settled(unset, chosen);
      const auto& knobs = chosen.channels[0].strip.fx[0];
      check(knobs.paramA == 0.25f && knobs.paramB == 0.0f && knobs.paramD == 0.0f, "and takes the plugin's own once it has opened", num(knobs.paramA) + " " + num(knobs.paramB));
      // A RENDER waits, and gives one up that never opens.
      PluginRack made(48000.0, true);
      std::string late;
      made.buildWaiting(chosen, 10.0, [&](const std::string& which) { late = which; });
      check(made.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::Running && late.empty(), "a render waits for its plugins", late);
      made.reopen(StripRef {StripRef::Channel, 0}, 0);
      made.buildWaiting(chosen, -1.0, [&](const std::string& which) { late = which; });
      check(made.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::Running || (late == id && made.takeMissing().size() == 1),
            "and not longer than it is told to", late);
      check(fresh.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::Running, "and a later build has it running");
    }
    if (!id.empty()) {
      PluginRack rack(48000.0, false);
      Player p(withPlugin(0.25f, 0, 0), sine(440, 1.0, 0.2f), quiet);
      p.e.mixer().setRig(settled(rack, p.song));
      const StripRef one {StripRef::Channel, 0};
      check(rack.state(one, 0) == PluginRack::State::Running, "the plugin runs in the rack");
      p.e.play(Engine::Mode::Song);
      p.render(1.0);
      check(std::fabs(20 * std::log10(peak(p.pcm, 0.4, 0.9) / full) + 12.04) < 0.1, "a VST3 on a channel does its work", num(peak(p.pcm, 0.4, 0.9) / full));
      check(std::fabs(p.e.latencySeconds() - 0.05) < 1e-9, "its look-ahead is known", num(p.e.latencySeconds()));
      // A look-ahead is a setting: turned, the others wait for it anew.
      p.song.channels[0].strip.fx[0].paramD = 1.0f;
      p.e.mixer().setRig(settled(rack, p.song));
      p.render(0.05);
      check(rack.latencyMoved(), "a plugin says that its look-ahead was turned");
      p.e.mixer().setRig(settled(rack, p.song));
      p.render(0.05);
      check(std::fabs(p.e.latencySeconds() - 0.1) < 1e-9 && !rack.latencyMoved(), "and the song knows it is later now", num(p.e.latencySeconds()));
      {
        PluginRack opened(48000.0, true);
        rack.capture(p.song);
        Song kept = p.song;
        check(settled(opened, kept)->latency == 4800, "opened with that setting, it is that late from the start");
      }
      p.song.channels[0].strip.fx[0].paramD = 0.0f;
      // Moved along the chain, and to another strip: the same one, still open.
      const auto was = rack.plugin(one, 0);
      p.song.channels[0].strip.fx.insert(p.song.channels[0].strip.fx.begin(), fxOf(afx::AudioEffectKind::HighPass));
      settled(rack, p.song);
      check(rack.plugin(one, 1) == was, "a plugin moved along its chain stays open");
      p.song.sends = {SendTrack {"S", {}}};
      p.song.sends[0].strip.fx = {p.song.channels[0].strip.fx[1]};
      p.song.channels[0].strip.fx.pop_back();
      settled(rack, p.song);
      check(rack.plugin(StripRef {StripRef::Send, 0}, 0) == was, "and one moved to a send");
      rack.capture(p.song);
      check(p.song.sends[0].strip.fx[0].pluginState.rfind("DBT1", 0) == 0, "its settings go into the song");
      check(parseSong(formatSong(p.song)).song == p.song, "and come back from the show file");
    }
    if (!id.empty()) {
      // IT CRASHES, in the middle of the song.
      PluginRack rack(48000.0, false);
      Player p(withPlugin(1.0f, 0, 0), sine(440, 1.0, 0.2f), quiet);
      p.e.mixer().setRig(settled(rack, p.song));
      p.e.play(Engine::Mode::Song);
      p.render(0.5);
      p.song.channels[0].strip.fx[0].paramB = 1.0f;
      p.e.mixer().setRig(settled(rack, p.song));
      p.render(0.5);
      check(rack.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::Crashed, "a plugin that crashes is out");
      check(std::fabs(peak(p.pcm, 0.7, 0.95) - full) < full * 0.05, "and the song goes on without it", num(peak(p.pcm, 0.7, 0.95) / full));
      const auto failed = rack.takeFailed();
      check(failed.size() == 1 && failed[0].first.find("Delay") != std::string::npos, "the desk is told which", failed.empty() ? "nothing" : failed[0].first);
      check(rack.takeFailed().empty(), "once");
      settled(rack, p.song);
      check(rack.takeFailed().empty(), "and not again when a knob is turned");
      p.song.channels[0].strip.fx[0].paramB = 0.0f;
      rack.reopen(StripRef {StripRef::Channel, 0}, 0);
      settled(rack, p.song);
      check(rack.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::Running, "it can be put back");
    }
    if (!id.empty()) {
      // IT IS FAR TOO SLOW: 40 ms over every block.
      PluginRack rack(48000.0, false);
      Player p(withPlugin(1.0f, 0, 1.0f), sine(440, 1.0, 0.2f), quiet);
      p.e.mixer().setRig(settled(rack, p.song));
      p.e.play(Engine::Mode::Song);
      for (int i = 0; i < 40 && rack.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::Running; ++i) p.render(0.02);
      check(rack.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::TooSlow, "a plugin that cannot keep up is out");
      // ... but a render to a file waits for it.
      PluginRack offline(48000.0, true);
      Song s = withPlugin(0.25f, 0, 1.0f);
      Player r(s, sine(440, 1.0, 0.2f), quiet);
      r.e.mixer().setRig(settled(offline, r.song));
      r.e.play(Engine::Mode::Song);
      r.render(0.3);
      check(offline.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::Running &&
              std::fabs(20 * std::log10(peak(r.pcm, 0.2, 0.3) / full) + 12.04) < 0.1,
            "a render waits for a slow plugin", num(peak(r.pcm, 0.2, 0.3) / full));
    }
    {
      // IT IS NOT HERE.
      PluginRack rack(48000.0, false);
      Song s = base;
      s.channels[0].strip.fx = {pluginFx("vst3:/nowhere/Lost.vst3")};
      Player p(s, sine(440, 1.0, 0.1f), sine(3000, 1.0, 0.1f));
      p.e.mixer().setRig(settled(rack, p.song));
      p.e.play(Engine::Mode::Song);
      p.render(1.5);
      check(rack.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::Missing, "a plugin that is not here is missing");
      check(maxDiff(plain.pcm, p.pcm) < 1e-5, "and the song plays as if the slot were empty");
      check(rack.takeMissing() == std::vector<std::string> {"vst3:/nowhere/Lost.vst3"}, "the desk is told which one is missing");
      rack.capture(p.song);
      check(p.song == s, "the song keeps the slot as it was");
    }
  }

  // ------------------------------------------------ an instrument a plugin plays
  {
    Song s = base;
    s.instruments[0].video.clear();
    s.instruments[0].plugin = "vst3:/some/Synth.vst3";
    s.instruments[0].pluginState = "A;b=1%\x01";
    check(checkSong(s).empty(), "an instrument with a plugin and no file is sound", checkSong(s));
    const ParseResult back = parseSong(formatSong(s));
    check(back.ok() && back.song == s, "it reads back the same, its settings included", back.errors.empty() ? "" : back.errors[0]);
    check(formatSong(base).find("plugin") == std::string::npos, "a song without one says nothing of plugins");

    // Row 0 a note at half volume, row 8 its key-off, row 32 two notes in a row.
    s.instruments[0].pluginState.clear();
    s.patterns[0].rows[0][0].vol = 0x20;
    s.patterns[0].rows[8][0].note = kKeyOff;
    s.patterns[0].rows[36][0] = s.patterns[0].rows[32][0];
    s.patterns[0].rows[36][0].note = 60;
    const auto played = [&](std::shared_ptr<Keys> keys, double seconds, auto between) {
      auto p = std::make_unique<Player>(s, sine(440, 1.0, 0.2f), click(0.1f));
      p->rig([&](int kind, int which, int) -> std::shared_ptr<MixPlugin> { return kind == 3 && which == 0 ? keys : nullptr; });
      p->e.play(Engine::Mode::Song);
      p->render(seconds);
      between(*p);
      return p;
    };
    const auto nothing = [](Player&) {};
    auto keys = std::make_shared<Keys>();
    auto p = played(keys, 5.0, nothing);
    const auto& h = keys->heard;
    check(h.size() == 6 || h.size() == 5, "five or six keys in five seconds", std::to_string(h.size()));
    // Channel 2 clicks on row 0 as well: that is where the key must go down.
    Player clicks(base, click(0.0f), click(0.1f));
    clicks.e.play(Engine::Mode::Song);
    clicks.render(1.0);
    const long row0 = firstPast(clicks.pcm, 0.01f);
    if (h.size() >= 5) {
      check(h[0].on && std::labs(firstPast(p->pcm, 0.01f) - row0) <= 1, "its key goes down on the row, to the frame", std::to_string(firstPast(p->pcm, 0.01f)) + " and " + std::to_string(row0));
      check(h[0].key == 60 && std::fabs(h[0].velocity - 0.5f) < 0.01f, "C-4 is middle C, half volume half velocity", std::to_string(h[0].key) + " " + num(h[0].velocity));
      check(!h[1].on && h[1].id == h[0].id && std::labs(h[1].frame - h[0].frame - 8 * 5760) <= 1, "a key-off lets it go on its row", std::to_string(h[1].frame - h[0].frame));
      check(h[2].on && !h[3].on && h[4].on && h[3].frame == h[4].frame && h[3].id == h[2].id && h[4].key == 72,
            "a new note on the channel lets the old one go first");
    }
    check(std::fabs(peak(p->pcm, 0.3, 0.8) - 0.2 * 0.55) < 0.002, "it is heard through the channel, struck and not turned down twice", num(peak(p->pcm, 0.3, 0.8)));

    s.channels[0].strip.db = -20.0;
    keys = std::make_shared<Keys>();
    p = played(keys, 0.8, nothing);
    check(std::fabs(peak(p->pcm, 0.3, 0.8) - 0.02 * 0.55) < 0.0005, "and through the channel's fader", num(peak(p->pcm, 0.3, 0.8)));
    s.channels[0].strip.db = 0.0;

    keys = std::make_shared<Keys>();
    p = played(keys, 0.5, [](Player& q) { q.e.setMuted(0, true); q.render(0.3); });
    check(peak(p->pcm, 0.6, 0.8) < 1e-6 && keys->down == 1, "a muted channel is silent while the plugin plays on", num(peak(p->pcm, 0.6, 0.8)));

    keys = std::make_shared<Keys>();
    p = played(keys, 0.5, [](Player& q) { q.e.stop(); q.render(0.1); });
    check(keys->down == 0, "stopping the song lets its key go", std::to_string(keys->down));
    keys = std::make_shared<Keys>();
    p = played(keys, 0.5, [](Player& q) { q.e.kill(); q.render(0.1); });
    check(keys->down == 0, "and so does cutting it dead", std::to_string(keys->down));

    auto prompt = std::make_shared<Keys>(), tardy = std::make_shared<Keys>(1000);
    const auto a = played(prompt, 1.5, nothing), b = played(tardy, 1.5, nothing);
    check(maxDiff(a->pcm, b->pcm) < 1e-6, "one that answers 1000 samples late is played as much early", num(maxDiff(a->pcm, b->pcm)));

    // The picture: its own sound for the tile, seen on the row it is heard.
    const DrawList list = a->e.drawList(0.3, 108, 192);
    check(!list.tiles.empty() && !list.tiles[0].bars.empty(), "its tile draws the sound it makes");
  }
  if (argc > 1) {
    // A real one: Deckboy's own test synth, one sine a key.
    std::string id;
    for (const auto& d : deckboy::platform::audioplugin::scanAudioPlugins()) {
      if (d.id.find("DeckboyTestSynth") != std::string::npos) id = d.id;
    }
    check(!id.empty(), "the test synth is found");
    if (!id.empty()) {
      Song s = base;
      s.instruments[0].video.clear();
      s.instruments[0].plugin = id;
      PluginRack rack(48000.0, false);
      Player p(s, nullptr, click(0.0f));
      p.e.mixer().setRig(settled(rack, p.song));
      p.e.play(Engine::Mode::Song);
      p.render(1.0);
      int crossings = 0;
      for (std::size_t i = 24000; i < 48000; ++i) crossings += p.pcm[i * 2 - 2] <= 0.0f && p.pcm[i * 2] > 0.0f;
      check(std::abs(crossings - 131) <= 2, "it sings C-4 at 261.6 Hz", std::to_string(crossings * 2) + " Hz");
      check(rack.state(StripRef {StripRef::Instrument, 0}, 0) == PluginRack::State::Running, "the rack knows it");
      check(rack.plugin(StripRef {StripRef::Instrument, 0}, 0)->instance().descriptor().isInstrument, "it says it is an instrument");
      rack.capture(p.song);
      check(!p.song.instruments[0].pluginState.empty(), "its settings go into the song");
    }
  }

  // ---------------------------------------------------- knobs the pattern turns
  {
    const auto link = [](Song& song, int ch, char letter, const char* target) {
      KnobLink k;
      check(parseKnobTarget(target, k), std::string("the knob ") + target + " is one");
      check(knobTarget(k) == target, std::string("and is written ") + target, knobTarget(k));
      setKnob(song.channels[static_cast<std::size_t>(ch)], letter, &k);
    };
    const auto turn = [](Song& song, int row, int ch, char letter, int value) {
      Cell& c = song.patterns[0].rows[static_cast<std::size_t>(row)][static_cast<std::size_t>(ch)];
      c.fx = fxIndex(letter);
      c.param = value;
    };
    const auto played = [&](const Song& song, auto plugins, double seconds) {
      auto p = std::make_unique<Player>(song, sine(440, 4.0, 0.1f), sine(3000, 4.0, 0.1f));
      p->song.instruments[0].end = p->song.instruments[1].end = 4.0;
      p->rig(plugins);
      p->e.play(Engine::Mode::Song);
      p->render(seconds);
      return p;
    };
    // Row 0 is heard at 0.1 s and a row lasts 0.12 s.
    const auto at = [](int row) { return 0.1 + row * 0.12; };
    const auto db = [](double a, double b) { return 20.0 * std::log10(std::max(1e-9, a) / std::max(1e-9, b)); };

    for (const char* bad : {"fx9.a", "fx1.e", "pic7.a", "pic1.g", "send5", "s5.gain", "master.send1", "inst00.1", "volume", ""}) {
      KnobLink k;
      check(!parseKnobTarget(bad, k), std::string("the knob '") + bad + "' is refused");
    }

    Song s = base;
    s.channels[1].strip.db = -60.0;   // only channel 1 is heard
    link(s, 0, 'J', "gain");
    link(s, 1, 'M', "master.fx1.amount");
    link(s, 1, 'Z', "inst02.3");
    link(s, 0, 'N', "pic2.c");
    link(s, 0, 'U', "send3");
    link(s, 0, 'V', "s1.fx2.d");
    check(knobAt(s.channels[0], 'J') && !knobAt(s.channels[0], 'M'), "a letter is its channel's own");
    const ParseResult back = parseSong(formatSong(s));
    check(back.ok() && back.song == s, "the letters read back the same", back.errors.empty() ? "" : back.errors[0]);
    check(!parseSong(formatSong(base) + "\n=== MIX ===\nCH 1;knobs=K:gain\n").ok(), "a letter that is not one of the eight is refused");
    check(formatSong(base).find("knobs") == std::string::npos, "a song without them does not say so");

    // the fader: 40 is 6 dB down, 00 is off, 80 is as it was
    turn(s, 8, 0, 'J', 0x40);
    turn(s, 16, 0, 'J', 0x00);
    turn(s, 24, 0, 'J', 0x80);
    s.patterns[0].rows[32][0] = Cell {};
    auto p = played(s, none, 4.0);
    const double before = peak(p->pcm, at(4), at(7));
    check(std::fabs(db(peak(p->pcm, at(9), at(15)), before) + 6.02) < 0.1, "J40 turns the fader 6 dB down",
          num(db(peak(p->pcm, at(9), at(15)), before)));
    check(peak(p->pcm, at(17), at(23)) < 1e-5, "J00 turns it off");
    check(std::fabs(db(peak(p->pcm, at(25), at(30)), before)) < 0.1, "J80 is 0 dB");
    check(p->e.knobValue(0, 0, p->e.now()) > 0.5 && p->e.knobValue(0, 1, p->e.now()) < 0.0, "the engine says where a letter stands");
    p->e.stop();
    check(p->e.knobValue(0, 0, p->e.now()) < 0.0, "stopped, the pattern lets go of it");

    // an effect's knob, found where it is, and put back afterwards
    Song f = base;
    f.channels[1].strip.db = -60.0;
    f.channels[0].strip.fx = {fxOf(afx::AudioEffectKind::HighPass)};
    f.channels[0].strip.fx[0].amount = 0.0f;
    f.channels[0].strip.fx[0].paramA = 1.0f;
    link(f, 0, 'W', "fx1.amount");
    turn(f, 8, 0, 'W', 0xFF);
    turn(f, 16, 0, 'W', 0x00);
    p = played(f, none, 2.6);
    check(db(peak(p->pcm, at(10), at(15)), peak(p->pcm, at(4), at(7))) < -12.0, "WFF opens a high pass over a 440 Hz tone",
          num(db(peak(p->pcm, at(10), at(15)), peak(p->pcm, at(4), at(7)))));
    check(std::fabs(db(peak(p->pcm, at(18), at(20)), peak(p->pcm, at(4), at(7)))) < 0.5, "and W00 shuts it");

    // started in the middle: the knob stands where it was left
    Song m = s;
    m.patterns.push_back(newPattern(16, 2));
    m.patterns[1].rows[0][0].note = 48;
    m.patterns[1].rows[0][0].inst = 1;
    m.order = {0, 1};
    turn(m, 24, 0, 'J', 0x40);
    {
      Player q(m, sine(440, 4.0, 0.1f), sine(3000, 4.0, 0.1f));
      q.rig(none);
      q.e.play(Engine::Mode::Song, 1);
      q.render(1.5);
      check(std::fabs(q.e.knobValue(0, 0, q.e.now()) - 0x40 / 255.0) < 1e-6, "started at position 01, J is where pattern 00 left it",
            num(q.e.knobValue(0, 0, q.e.now())));
    }

    // a plugin's control: told on the block of its row, and given back
    struct Told final : MixPlugin {
      std::vector<std::pair<int, double>> all;
      bool run(double*, std::size_t) override { return true; }
      void automate(int c, double v) override { all.emplace_back(c, v); }
    };
    auto told = std::make_shared<Told>();
    Song v = base;
    v.channels[0].strip.fx = {pluginFx("x")};
    link(v, 0, 'Y', "fx1.b");
    turn(v, 4, 0, 'Y', 0xFF);
    p = played(v, [&](int kind, int, int) -> std::shared_ptr<MixPlugin> { return kind == 0 ? told : nullptr; }, 1.0);
    check(!told->all.empty() && told->all.back().first == 1 && told->all.back().second > 0.999, "Y turns a plugin's second knob");
    p->e.stop();
    check(!told->all.empty() && told->all.back().second < 0.0, "and lets go of it when the song stops");

    // the glide: from one value to the next without a jump
    Song g = s;
    turn(g, 8, 0, 'J', 0x80);
    turn(g, 9, 0, 'J', 0x00);
    p = played(g, none, 1.0);
    double jump = 0;
    // (rows are heard 0.1 s on; the last render reached row 7)
    p->render(0.6);
    for (std::size_t i = static_cast<std::size_t>(at(8) * 48000) * 2; i + 2 < p->pcm.size(); i += 2) jump = std::max(jump, static_cast<double>(std::fabs(p->pcm[i + 2] - p->pcm[i])));
    check(jump < 0.02, "a fader shut on a row does not click", num(jump));

    // the picture: the same letter on a tile's effect, seen in the draw list
    Song t = base;
    deckboy::effects::CueEffect mosaic;
    mosaic.kind = deckboy::effects::CueEffectKind::Mosaic;
    mosaic.amount = 0.25f;
    t.channels[0].picture = {mosaic};
    link(t, 0, 'N', "pic1.amount");
    turn(t, 4, 0, 'N', 0xFF);
    p = played(t, none, 1.0);
    const auto amount = [&](double when) {
      const DrawList L = p->e.drawList(when, 90, 160);
      for (const TileDraw& D : L.tiles) {
        if (D.channel == 0 && D.effects) return static_cast<double>((*D.effects)[0].amount);
      }
      return -1.0;
    };
    check(std::fabs(amount(at(3)) - 0.25) < 1e-6 && std::fabs(amount(at(5)) - 1.0) < 1e-6, "N turns a picture effect on the row that is seen",
          num(amount(at(3))) + " " + num(amount(at(5))));

    // effects moved and taken out, and a send that goes: the letters follow
    Song k = base;
    k.channels[0].strip.fx = {fxOf(afx::AudioEffectKind::Delay), fxOf(afx::AudioEffectKind::HighPass)};
    k.sends = {SendTrack {"A", {}}, SendTrack {"B", {}}};
    link(k, 0, 'J', "fx1.a");
    link(k, 0, 'M', "fx2.b");
    link(k, 1, 'J', "fx1.a");
    link(k, 1, 'M', "send2");
    link(k, 1, 'N', "s2.gain");
    moveKnobs(k, 0, KnobLink::Sound, 0, {1, 0});
    check(knobTarget(*knobAt(k.channels[0], 'J')) == "fx2.a" && knobTarget(*knobAt(k.channels[0], 'M')) == "fx1.b", "two effects swapped, their letters go with them");
    check(knobTarget(*knobAt(k.channels[1], 'J')) == "fx1.a", "and another channel's stay");
    moveKnobs(k, 0, KnobLink::Sound, 0, {-1, 0});
    check(!knobAt(k.channels[0], 'M') && knobTarget(*knobAt(k.channels[0], 'J')) == "fx1.a", "an effect taken out takes its letter");
    moveKnobs(k, 0, KnobLink::Send, 0, {-1, 0}, false);
    check(knobTarget(*knobAt(k.channels[1], 'M')) == "send1" && knobTarget(*knobAt(k.channels[1], 'N')) == "s1.gain", "a send gone, the next one's letters follow it");
  }
  if (argc > 1) {
    // the real test synth: its level turned by the pattern, and saved as it was set
    Song s = base;
    s.instruments[0].plugin = std::string("vst3:") + argv[1] + "/DeckboyTestSynth.vst3";
    s.instruments[0].video.clear();
    KnobLink k;
    parseKnobTarget("inst01.1", k);
    setKnob(s.channels[0], 'J', &k);
    s.patterns[0].rows[4][0].fx = fxIndex('J');
    s.patterns[0].rows[4][0].param = 0x40;
    s.channels[1].strip.db = -60.0;
    Player p(s, nullptr, sine(3000, 1.0, 0.1f));
    PluginRack rack(48000.0, true);
    p.e.mixer().setRig(settled(rack, p.song));
    rack.capture(p.song);
    const std::string set = p.song.instruments[0].pluginState;
    p.e.play(Engine::Mode::Song);
    p.render(1.2);
    const double full = peak(p.pcm, 0.3, 0.55), low = peak(p.pcm, 0.7, 1.1);
    check(full > 0.01 && low < full * 0.35 && low > full * 0.15, "J40 turns a real plugin's level to a quarter", num(full) + " -> " + num(low));
    rack.capture(p.song);
    check(p.song.instruments[0].pluginState == set, "and what is saved is what was set by hand");
    p.e.stop();
    check(rack.plugin(StripRef {StripRef::Instrument, 0}, 0)->instance().parameter(rack.plugin(StripRef {StripRef::Instrument, 0}, 0)->instance().parameters()[0].id) > 0.99,
          "stopped, its knob is back");
  }

  std::cout << "music mixer: " << (checks - failures) << "/" << checks << " checks pass" << std::endl;
  return failures == 0 ? 0 : 1;
}
