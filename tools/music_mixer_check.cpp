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
      PluginRack rack(48000.0, false);
      Player p(withPlugin(0.25f, 0, 0), sine(440, 1.0, 0.2f), quiet);
      p.e.mixer().setRig(rack.build(p.song));
      const StripRef one {StripRef::Channel, 0};
      check(rack.state(one, 0) == PluginRack::State::Running, "the plugin runs in the rack");
      p.e.play(Engine::Mode::Song);
      p.render(1.0);
      check(std::fabs(20 * std::log10(peak(p.pcm, 0.4, 0.9) / full) + 12.04) < 0.1, "a VST3 on a channel does its work", num(peak(p.pcm, 0.4, 0.9) / full));
      check(std::fabs(p.e.latencySeconds() - 0.05) < 1e-9, "its look-ahead is known", num(p.e.latencySeconds()));
      // A look-ahead is a setting: turned, the others wait for it anew.
      p.song.channels[0].strip.fx[0].paramD = 1.0f;
      p.e.mixer().setRig(rack.build(p.song));
      p.render(0.05);
      check(rack.latencyMoved(), "a plugin says that its look-ahead was turned");
      p.e.mixer().setRig(rack.build(p.song));
      p.render(0.05);
      check(std::fabs(p.e.latencySeconds() - 0.1) < 1e-9 && !rack.latencyMoved(), "and the song knows it is later now", num(p.e.latencySeconds()));
      {
        PluginRack opened(48000.0, true);
        rack.capture(p.song);
        Song kept = p.song;
        check(opened.build(kept)->latency == 4800, "opened with that setting, it is that late from the start");
      }
      p.song.channels[0].strip.fx[0].paramD = 0.0f;
      // Moved along the chain, and to another strip: the same one, still open.
      const auto was = rack.plugin(one, 0);
      p.song.channels[0].strip.fx.insert(p.song.channels[0].strip.fx.begin(), fxOf(afx::AudioEffectKind::HighPass));
      rack.build(p.song);
      check(rack.plugin(one, 1) == was, "a plugin moved along its chain stays open");
      p.song.sends = {SendTrack {"S", {}}};
      p.song.sends[0].strip.fx = {p.song.channels[0].strip.fx[1]};
      p.song.channels[0].strip.fx.pop_back();
      rack.build(p.song);
      check(rack.plugin(StripRef {StripRef::Send, 0}, 0) == was, "and one moved to a send");
      rack.capture(p.song);
      check(p.song.sends[0].strip.fx[0].pluginState.rfind("DBT1", 0) == 0, "its settings go into the song");
      check(parseSong(formatSong(p.song)).song == p.song, "and come back from the show file");
    }
    if (!id.empty()) {
      // IT CRASHES, in the middle of the song.
      PluginRack rack(48000.0, false);
      Player p(withPlugin(1.0f, 0, 0), sine(440, 1.0, 0.2f), quiet);
      p.e.mixer().setRig(rack.build(p.song));
      p.e.play(Engine::Mode::Song);
      p.render(0.5);
      p.song.channels[0].strip.fx[0].paramB = 1.0f;
      p.e.mixer().setRig(rack.build(p.song));
      p.render(0.5);
      check(rack.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::Crashed, "a plugin that crashes is out");
      check(std::fabs(peak(p.pcm, 0.7, 0.95) - full) < full * 0.05, "and the song goes on without it", num(peak(p.pcm, 0.7, 0.95) / full));
      const auto failed = rack.takeFailed();
      check(failed.size() == 1 && failed[0].first.find("Delay") != std::string::npos, "the desk is told which", failed.empty() ? "nothing" : failed[0].first);
      check(rack.takeFailed().empty(), "once");
      rack.build(p.song);
      check(rack.takeFailed().empty(), "and not again when a knob is turned");
      p.song.channels[0].strip.fx[0].paramB = 0.0f;
      rack.reopen(StripRef {StripRef::Channel, 0}, 0);
      rack.build(p.song);
      check(rack.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::Running, "it can be put back");
    }
    if (!id.empty()) {
      // IT IS FAR TOO SLOW: 40 ms over every block.
      PluginRack rack(48000.0, false);
      Player p(withPlugin(1.0f, 0, 1.0f), sine(440, 1.0, 0.2f), quiet);
      p.e.mixer().setRig(rack.build(p.song));
      p.e.play(Engine::Mode::Song);
      for (int i = 0; i < 40 && rack.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::Running; ++i) p.render(0.02);
      check(rack.state(StripRef {StripRef::Channel, 0}, 0) == PluginRack::State::TooSlow, "a plugin that cannot keep up is out");
      // ... but a render to a file waits for it.
      PluginRack offline(48000.0, true);
      Song s = withPlugin(0.25f, 0, 1.0f);
      Player r(s, sine(440, 1.0, 0.2f), quiet);
      r.e.mixer().setRig(offline.build(r.song));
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
      p.e.mixer().setRig(rack.build(p.song));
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
      p.e.mixer().setRig(rack.build(p.song));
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

  std::cout << "music mixer: " << (checks - failures) << "/" << checks << " checks pass" << std::endl;
  return failures == 0 ? 0 : 1;
}
