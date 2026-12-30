// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// The tracker's music mode (core/music_tracker.hpp, core/music_engine.hpp)
// without a device, a window or a file: songs written and read back, and
// played into memory with made-up clips whose every sample is known, so a
// hit that lands a millisecond off its row, a pitch that is not twice the
// speed, or a tile that shows the wrong frame fails here and not on stage.

#include "core/music_engine.hpp"
#include "core/music_live.hpp"
#include "core/music_tracker.hpp"
#include "core/poop_import.hpp"

#include <cmath>
#include <fstream>
#include <iterator>
#include <cstdio>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace deckboy::music;

namespace {
int checks = 0;
int failures = 0;
void check(bool value, const std::string& name, const std::string& info = "") {
  ++checks;
  if (!value) {
    ++failures;
    std::cout << "FAIL  " << name << (info.empty() ? "" : "  (" + info + ")") << "\n";
  }
}

constexpr int kRate = 48000;

// A click: silence, then 3 ms at `level` from `at` seconds, `len` long.
std::shared_ptr<Sound> clickSound(double len, double at, float level = 0.2f) {
  auto s = std::make_shared<Sound>();
  s->rate = kRate;
  s->pcm.assign(static_cast<std::size_t>(len * kRate) * 2, 0.0f);
  const std::size_t i0 = static_cast<std::size_t>(std::lround(at * kRate));
  for (std::size_t i = i0; i < i0 + kRate * 3 / 1000 && i < s->pcm.size() / 2; ++i) {
    s->pcm[i * 2] = level;
    s->pcm[i * 2 + 1] = level;
  }
  return s;
}

// A sine at hz, `len` long.
std::shared_ptr<Sound> sineSound(double len, double hz, float level = 0.1f) {
  auto s = std::make_shared<Sound>();
  s->rate = kRate;
  const std::size_t n = static_cast<std::size_t>(len * kRate);
  s->pcm.resize(n * 2);
  for (std::size_t i = 0; i < n; ++i) {
    const float v = level * static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * hz * static_cast<double>(i) / kRate));
    s->pcm[i * 2] = v;
    s->pcm[i * 2 + 1] = v;
  }
  return s;
}

// A picture of solid colours: `rgb[k]` from `times[k]` on.
std::shared_ptr<Picture> colourPicture(const std::vector<double>& times, const std::vector<std::uint32_t>& rgb) {
  auto p = std::make_shared<Picture>();
  for (std::size_t k = 0; k < times.size(); ++k) {
    Picture::Frame f;
    f.t = times[k];
    f.w = 16;
    f.h = 9;
    f.rgba.resize(16 * 9 * 4);
    for (int i = 0; i < 16 * 9; ++i) {
      f.rgba[static_cast<std::size_t>(i) * 4 + 0] = static_cast<std::uint8_t>((rgb[k] >> 16) & 255);
      f.rgba[static_cast<std::size_t>(i) * 4 + 1] = static_cast<std::uint8_t>((rgb[k] >> 8) & 255);
      f.rgba[static_cast<std::size_t>(i) * 4 + 2] = static_cast<std::uint8_t>(rgb[k] & 255);
      f.rgba[static_cast<std::size_t>(i) * 4 + 3] = 255;
    }
    p->frames.push_back(f);
  }
  return p;
}

Instrument inst(const std::string& name, double len, double hit) {
  Instrument I;
  I.name = name;
  I.video = name + ".wav";
  I.start = 0.0;
  I.end = len;
  I.hit = hit;
  I.loopStart = hit;
  I.loopEnd = len;
  return I;
}

Cell note(int n, int i, int vol = -1, char fx = 0, int param = 0) {
  Cell c;
  c.note = n;
  c.inst = i;
  c.vol = vol;
  if (fx) {
    c.fx = fxIndex(fx);
    c.param = param;
  }
  return c;
}

std::vector<float> renderSeconds(Engine& e, double seconds) {
  const int frames = static_cast<int>(seconds * kRate);
  std::vector<float> out(static_cast<std::size_t>(frames) * 2);
  int at = 0;
  while (at < frames) {
    const int n = std::min(1024, frames - at);
    e.render(out.data() + static_cast<std::size_t>(at) * 2, n);
    at += n;
  }
  return out;
}

// Where the left channel jumps above a threshold, in seconds (dry signal only:
// these songs use no reverb).
std::vector<double> onsets(const std::vector<float>& pcm, float thr = 0.02f, double gap = 0.03) {
  std::vector<double> out;
  double last = -1;
  for (std::size_t i = 0; i < pcm.size() / 2; ++i) {
    if (std::fabs(pcm[i * 2]) > thr) {
      const double t = static_cast<double>(i) / kRate;
      if (last < 0 || t - last > gap) out.push_back(t);
      last = t;
    }
  }
  return out;
}

double peakBetween(const std::vector<float>& pcm, double a, double b) {
  double p = 0;
  for (std::size_t i = static_cast<std::size_t>(a * kRate); i < static_cast<std::size_t>(b * kRate) && i < pcm.size() / 2; ++i) {
    p = std::max(p, static_cast<double>(std::fabs(pcm[i * 2])));
  }
  return p;
}

// Upward zero crossings of the left channel per second, between a and b.
double frequencyBetween(const std::vector<float>& pcm, double a, double b) {
  int crossings = 0;
  double first = -1, lastT = -1;
  for (std::size_t i = static_cast<std::size_t>(a * kRate) + 1; i < static_cast<std::size_t>(b * kRate); ++i) {
    if (pcm[(i - 1) * 2] <= 0 && pcm[i * 2] > 0) {
      const double t = static_cast<double>(i) / kRate;
      if (first < 0) first = t;
      else ++crossings;
      lastT = t;
    }
  }
  return lastT > first ? crossings / (lastT - first) : 0.0;
}

Song oneChannelSong(int rows = 16) {
  Song s;
  s.channels = std::vector<Channel>(1);
  s.patterns.push_back(newPattern(rows, 1));
  return s;
}

// A strict MIDI/VSTi receiver: an OFF for an unknown note ID is ignored,
// as real instruments do. A counter alone would hide OFF-before-ON bugs.
struct StrictKeys final : MixPlugin {
  struct Heard {
    bool on;
    int key, id;
    long frame;
  };
  std::vector<Heard> heard;
  std::set<int> held;
  long at = 0;
  int orphanOff = 0, duplicates = 0;

  bool run(double*, std::size_t) override { return false; }
  bool play(const Note* notes, std::size_t count, float* out, std::size_t frames) override {
    std::size_t k = 0;
    for (std::size_t i = 0; i < frames; ++i) {
      for (; k < count && notes[k].offset <= static_cast<int>(i); ++k) {
        const auto& n = notes[k];
        heard.push_back({n.on, n.key, n.id, at + static_cast<long>(i)});
        if (n.on) {
          if (!held.insert(n.id).second) ++duplicates;
        } else if (!held.erase(n.id)) {
          ++orphanOff;
        }
      }
      out[i * 2] = out[i * 2 + 1] = held.empty() ? 0.0f : 0.2f;
    }
    at += static_cast<long>(frames);
    return true;
  }
};

struct LateNotePlayer {
  Song s = newSong();
  Engine e {kRate};
  explicit LateNotePlayer(int bpm = 125, int channels = 1) {
    s.bpm = bpm;
    s.speed = 6;
    s.channels.resize(channels);
    fitChannels(s);
    Instrument I;
    I.name = "Strict note-id fixture";
    I.video.clear();
    I.plugin = "vst3:/fixture.vst3";
    s.instruments.push_back(I);
    e.setSong(&s);
  }
  void note(int row, int ch, int pitch) {
    s.patterns[0].rows[row][ch].note = pitch;
    s.patterns[0].rows[row][ch].inst = 1;
  }
  void off(int row, int ch) { s.patterns[0].rows[row][ch].note = kKeyOff; }
  std::shared_ptr<StrictKeys> attach() {
    auto keys = std::make_shared<StrictKeys>();
    e.mixer().setRig(makeRig(s, kRate, [&](int kind, int which, int) -> std::shared_ptr<MixPlugin> {
      return kind == 3 && which == 0 ? keys : nullptr;
    }));
    return keys;
  }
  std::vector<float> render(int count) {
    std::vector<float> out(static_cast<std::size_t>(count) * 2);
    e.render(out.data(), count);
    return out;
  }
};

void checkNoteTrace(bool ok, const char* label, const StrictKeys& k) {
  std::string details = "events=" + std::to_string(k.heard.size()) + " held=" +
                        std::to_string(k.held.size()) + " unmatched offs=" + std::to_string(k.orphanOff);
  if (!ok) {
    for (const auto& h : k.heard) {
      details += std::string(h.on ? " ON " : " OFF ") + std::to_string(h.id) + "@" + std::to_string(h.frame);
    }
  }
  check(ok, label, details);
}

bool noteOutputSilent(const std::vector<float>& a) {
  for (float x : a) {
    if (std::abs(x) > 1e-6) return false;
  }
  return true;
}

void checkLatePluginNotes() {
  {
    // The plugin joins well after a valid note ended: its voice remains in
    // picture history, but it is no longer a key that should be held.
    LateNotePlayer p;
    p.note(0, 0, 48);
    p.off(1, 0);
    p.e.play(Engine::Mode::Song);
    p.render(19200);
    auto k = p.attach();
    auto out = p.render(9600);
    checkNoteTrace(k->heard.empty() && k->held.empty() && noteOutputSilent(out),
                   "expired note on a late-loaded instrument", *k);
  }
  {
    // Scheduling ahead followed by an immediate stop cuts the voice at start.
    LateNotePlayer p;
    p.note(0, 0, 48);
    auto k = p.attach();
    p.e.play(Engine::Mode::Song);
    p.e.stop();
    auto out = p.render(14400);
    checkNoteTrace(k->heard.empty() && k->held.empty() && noteOutputSilent(out),
                   "genuinely zero-duration note", *k);
  }
  {
    // At 127 BPM row 1 is at frame 10469.2913. Joining at frame 10469
    // leaves a positive sliver that rounds to the same sample as the ON.
    LateNotePlayer p(127);
    p.note(0, 0, 48);
    p.off(1, 0);
    p.e.play(Engine::Mode::Song);
    p.render(10469);
    auto k = p.attach();
    auto out = p.render(32);
    checkNoteTrace(k->heard.empty() && k->held.empty() && noteOutputSilent(out),
                   "positive sub-sample remainder quantizes to zero", *k);
  }
  {
    // One frame earlier, the residual note is audible and must be preserved.
    LateNotePlayer p(127);
    p.note(0, 0, 48);
    p.off(1, 0);
    p.e.play(Engine::Mode::Song);
    p.render(10468);
    auto k = p.attach();
    auto out = p.render(32);
    checkNoteTrace(k->heard.size() == 2 && k->heard[0].on && !k->heard[1].on &&
                   k->heard[1].frame == k->heard[0].frame + 1 &&
                   k->held.empty() && k->orphanOff == 0 && !noteOutputSilent(out),
                   "one-frame late note retained", *k);
  }
  {
    LateNotePlayer p;
    p.note(0, 0, 48);
    p.off(4, 0);
    p.e.play(Engine::Mode::Song);
    p.render(14400);
    auto k = p.attach();
    auto out = p.render(24000);
    checkNoteTrace(k->heard.size() == 2 && k->heard[0].on && !k->heard[1].on &&
                   k->heard[0].id == k->heard[1].id && k->heard[1].frame > k->heard[0].frame &&
                   k->held.empty() && k->orphanOff == 0 && !noteOutputSilent(out),
                   "late but held note plays and releases", *k);
  }
  {
    // The old key goes UP before the new one goes DOWN on its retrigger row.
    LateNotePlayer p;
    p.note(0, 0, 48);
    p.note(1, 0, 60);
    p.off(2, 0);
    auto k = p.attach();
    p.e.play(Engine::Mode::Song);
    p.render(28800);
    checkNoteTrace(k->heard.size() == 4 && k->heard[0].on && !k->heard[1].on &&
                   k->heard[2].on && !k->heard[3].on && k->heard[1].frame == k->heard[2].frame &&
                   k->heard[0].id == k->heard[1].id && k->heard[2].id == k->heard[3].id &&
                   k->held.empty() && k->orphanOff == 0,
                   "old note off before new note on", *k);
  }
  {
    // The same pitch on two channels has different IDs and independent offs.
    LateNotePlayer p(125, 2);
    p.note(0, 0, 48);
    p.note(0, 1, 48);
    p.off(1, 0);
    p.off(2, 1);
    auto k = p.attach();
    p.e.play(Engine::Mode::Song);
    p.render(28800);
    checkNoteTrace(k->heard.size() == 4 && k->heard[0].on && k->heard[1].on &&
                   !k->heard[2].on && !k->heard[3].on &&
                   k->heard[0].id != k->heard[1].id && k->heard[0].key == k->heard[1].key &&
                   k->held.empty() && k->orphanOff == 0 && k->duplicates == 0,
                   "overlapping same-pitch notes retain note IDs", *k);
  }
}

// The desktop calls this same entry point for tracker keyboard audition and
// Play/Play from start. A plugin-only instrument has no decoded sample.
void checkPluginPreviewNotes() {
  {
    LateNotePlayer p;
    auto k = p.attach();
    p.e.previewNote(1, 0, 48);
    auto out = p.render(2400);
    checkNoteTrace(k->heard.size() == 1 && k->heard[0].on && k->heard[0].key == 60 &&
                   k->held.size() == 1 && !noteOutputSilent(out),
                   "plugin-only instrument auditions without a media record", *k);
    p.e.previewRelease(0);
    p.render(4800);
    checkNoteTrace(k->heard.size() == 2 && !k->heard[1].on &&
                   k->heard[1].id == k->heard[0].id && k->held.empty() && k->orphanOff == 0,
                   "plugin-only audition releases the same note ID", *k);
  }
  {
    // App::musicMediaFor returns an empty record if the plugin has no clip.
    LateNotePlayer p;
    p.e.setMedia(1, InstrumentMedia {});
    auto k = p.attach();
    p.e.previewNote(1, 0, 48, true);
    auto out = p.render(2400);
    checkNoteTrace(k->heard.size() == 1 && k->heard[0].on &&
                   k->held.size() == 1 && !noteOutputSilent(out),
                   "plugin-only Play from start auditions with empty media", *k);
    p.e.previewRelease(0);
    p.render(4800);
  }
  {
    // A plugin's optional video is not needed for its sound.
    LateNotePlayer p;
    p.s.instruments[0].video = "fixture-pending.mp4";
    p.e.setMedia(1, InstrumentMedia {});
    auto k = p.attach();
    p.e.previewNote(1, 0, 48);
    auto out = p.render(2400);
    checkNoteTrace(k->heard.size() == 1 && k->held.size() == 1 && !noteOutputSilent(out),
                   "VSTi auditions while its optional video is still being read", *k);
    p.e.previewRelease(0);
    p.render(4800);
  }
  {
    // Press the audition key while the plugin opens, then attach while held.
    LateNotePlayer p;
    p.e.previewNote(1, 0, 48);
    p.render(4800);
    auto k = p.attach();
    auto out = p.render(2400);
    p.e.previewRelease(0);
    p.render(4800);
    checkNoteTrace(k->heard.size() == 2 && k->heard[0].on && !k->heard[1].on &&
                   k->heard[0].id == k->heard[1].id && k->held.empty() &&
                   k->orphanOff == 0 && !noteOutputSilent(out),
                   "held audition plays when an instrument becomes available", *k);
  }
  {
    LateNotePlayer p;
    p.e.previewNote(1, 0, 48);
    p.render(2400);
    p.e.previewRelease(0);
    p.render(4800);
    auto k = p.attach();
    auto out = p.render(2400);
    checkNoteTrace(k->heard.empty() && k->held.empty() && noteOutputSilent(out),
                   "released audition is not replayed when a plugin joins late", *k);
  }
  {
    LateNotePlayer p;
    auto k = p.attach();
    p.e.previewNote(1, 0, 48);
    p.render(2400);
    p.e.previewNote(1, 0, 60);
    p.render(2400);
    p.e.previewRelease(0);
    p.render(4800);
    checkNoteTrace(k->heard.size() == 4 && k->heard[0].on && !k->heard[1].on &&
                   k->heard[2].on && !k->heard[3].on &&
                   k->heard[0].id == k->heard[1].id && k->heard[2].id == k->heard[3].id &&
                   k->heard[1].frame == k->heard[2].frame &&
                   k->held.empty() && k->orphanOff == 0,
                   "plugin keyboard retrigger releases old ID before the new one", *k);
  }
  {
    LateNotePlayer p;
    auto k = p.attach();
    p.e.previewNote(1, 0, 48);
    p.e.previewRelease(0);
    auto out = p.render(2400);
    checkNoteTrace(k->heard.empty() && k->held.empty() && noteOutputSilent(out),
                   "zero-duration keyboard tap does not strand a VSTi note", *k);
  }
  {
    LateNotePlayer p;
    p.s.instruments[0].plugin.clear();
    p.s.instruments[0].video = "fixture-pending.mp4";
    p.e.previewNote(1, 0, 48);
    check(p.e.activeVoices() == 0 && noteOutputSilent(p.render(2400)),
          "ordinary sample preview still waits for a media record");
    p.e.setMedia(1, InstrumentMedia {});
    p.e.previewNote(1, 0, 48);
    check(p.e.activeVoices() == 0 && noteOutputSilent(p.render(2400)),
          "ordinary sample preview still waits for decoded audio");
  }
  {
    LateNotePlayer p;
    p.s.instruments[0].plugin.clear();
    p.s.instruments[0].video = "fixture-decoded.mp4";
    auto sound = std::make_shared<Sound>();
    sound->rate = kRate;
    sound->pcm.assign(static_cast<std::size_t>(kRate) * 2, 0.1f);
    p.e.setMedia(1, InstrumentMedia {sound, nullptr});
    p.e.previewNote(1, 0, 48);
    check(!noteOutputSilent(p.render(2400)), "decoded ordinary sample auditions as before");
    p.e.previewRelease(0);
    auto out = p.render(4800);
    check(peakBetween(out, 0.04, 0.09) < 1e-6, "ordinary sample preview still releases");
  }
}

}  // namespace

int main(int argc, char** argv) {
  // ---------------------------------------------------------------- notes
  check(noteName(48) == "C-4", "note 48 is C-4");
  check(noteName(kKeyOff) == "===", "key-off is ===");
  check(parseNote("c#3") == 37, "C#3 parses");
  check(parseNote("H-4") == -1, "H-4 is not a note");
  check(fxIndex('A') == 10 && fxLetter(28) == 'S', "effect letters number as FT2's");
  check(fxAllowed(fxIndex('S')) && !fxAllowed(fxIndex('7')), "7xx (tremolo) is not an effect here");

  // --------------------------------------------------------------- format
  {
    Song s = newSong();
    s.title = "Round trip";
    s.bpm = 140;
    s.channels[1].name = "Snares; mostly";
    s.channels[2].pan = 0x20;
    Instrument k = inst("Kick", 0.5, 0.012);
    k.fine = -12;
    k.reverb = 0x10;
    k.a = EnvTime {3, false};
    k.r = EnvTime {800, true};
    k.loop = LoopMode::PingPong;
    k.loopStart = 0.1;
    k.loopEnd = 0.4;
    k.amp = {AmpStep {150, 150}, AmpStep {100, 0}};
    k.focus = {FocusKey {0.0, 0.25, 0.5}, FocusKey {0.4, 0.75, 0.5}};
    k.tags = {"kick", "big-room"};
    k.source = "https://example.com/v?x=1;y=2";
    k.video = "/shows/clips/kick 1.mp4";
    s.instruments.push_back(k);
    s.instruments.push_back(inst("Snare", 1.0, 0.0));
    s.patterns[0].rows[0][0] = note(48, 1, 0x30, 'S', 0x40);
    s.patterns[0].rows[4][1] = note(kKeyOff, 0);
    s.patterns[0].rows[8][2] = note(60, 2, -1, 'G', 0x21);
    s.patterns.push_back(newPattern(32, 4));
    s.patterns[1].rows[31][3] = note(-1, 0, -1, 'F', 0x90);
    s.order = {0, 1, 0};
    check(checkSong(s).empty(), "the made-up song is sound", checkSong(s));
    const std::string text = formatSong(s);
    const ParseResult back = parseSong(text);
    check(back.ok(), "a written song reads back", back.errors.empty() ? "" : back.errors[0]);
    const Song& b = back.song;
    check(b.title == s.title && b.bpm == 140 && b.order == s.order, "header round trip");
    check(b.channels.size() == 4 && b.channels[1].name == "Snares; mostly" && b.channels[2].pan == 0x20, "channels round trip");
    check(b.instruments.size() == 2, "instruments round trip");
    if (b.instruments.size() == 2) {
      const Instrument& K = b.instruments[0];
      check(K.fine == -12 && K.reverb == 0x10 && K.a == EnvTime {3, false} && K.r == EnvTime {800, true},
            "instrument numbers round trip");
      check(K.loop == LoopMode::PingPong && std::fabs(K.loopStart - 0.1) < 1e-9 && std::fabs(K.loopEnd - 0.4) < 1e-9, "loop round trip");
      check(K.amp.size() == 2 && K.amp[1].a == 100 && K.amp[1].b == 0, "amp round trip");
      check(K.focus.size() == 2 && std::fabs(K.focus[1].x - 0.75) < 1e-9, "focus round trip");
      check(K.tags == std::vector<std::string> {"kick", "big-room"}, "tags round trip");
      check(K.source == k.source && K.video == k.video, "source and video (with ; and spaces) round trip", K.source);
    }
    check(b.patterns.size() == 2 && b.patterns[1].rows.size() == 32, "patterns round trip");
    if (b.patterns.size() == 2) {
      check(b.patterns[0].rows[0][0] == s.patterns[0].rows[0][0], "a cell with an effect round trips");
      check(b.patterns[0].rows[4][1].note == kKeyOff, "a key-off round trips");
      check(b.patterns[1].rows[31][3] == s.patterns[1].rows[31][3], "Fxx round trips");
    }
    check(formatSong(b) == text, "written twice, the same text");
  }

  // A .poop song as PoopTracker writes it: song.txt plus patterns/NN.txt.
  {
    const std::string songTxt =
      "POOPTRACKER SONG 1\ntitle=Demo\nbpm=125\nspeed=6\nrowsPerBeat=4\nchannels=2\norder=00 00\n\n=== CHANNELS ===\n"
      "1;name=;pan=80\n2;name=Hats;pan=C0\n\n=== INSTRUMENT 01 ===\n"
      "TURD1;name=Kick;video=videos/01.mp4;start=0.000;end=0.400;hit=0.010;base=C-4;vol=40;rev=00;a=0t;d=0t;s=1;r=5t;loop=1;ls=0.010;le=0.400;av=0\n";
    std::map<int, std::pair<std::string, std::string>> pats;
    pats[0] = {"patterns/00.txt", "00 | C-4 01 .. ... | ... .. .. ...\n01 | ... .. .. ... | === .. .. ...\n"};
    const ParseResult r = parseSong(songTxt, "song.txt", pats);
    check(r.ok(), "a PoopTracker song reads", r.errors.empty() ? "" : r.errors[0]);
    check(r.song.channels.size() == 2 && r.song.channels[1].pan == 0xC0, "its channels");
    check(!r.song.instruments.empty() && r.song.instruments[0].s == 64, "old sustain '1' reads as 40");
    check(!r.song.instruments.empty() && r.song.instruments[0].loop == LoopMode::Forward, "old loop '1' reads as forward");
    check(r.song.patterns.size() == 1 && r.song.patterns[0].rows.size() == 2, "its pattern file");
  }

  // Files never guess.
  {
    const auto errs = [](const std::string& t) { return parseSong(t).errors; };
    const std::string head = "POOPTRACKER SONG 1\ntitle=\nbpm=125\nspeed=6\nrowsPerBeat=4\nchannels=1\norder=00\n";
    check(!errs("POOPTRACKER SONG 2\n").empty() && errs("POOPTRACKER SONG 2\n")[0].find("not supported") != std::string::npos,
          "a newer format version is named");
    check(!errs(head + "tempo=3\n=== PATTERN 00 ===\n00 | ... .. .. ...\n").empty(), "an unknown field is refused");
    const auto e = errs(head + "=== PATTERN 00 ===\n00 | H-4 01 .. ...\n");
    check(!e.empty() && e[0].find("song.txt:9") != std::string::npos && e[0].find("H-4") != std::string::npos,
          "a bad note is refused with its line", e.empty() ? "" : e[0]);
    check(!errs(head + "=== PATTERN 00 ===\n00 | C-4 01 .. ...\n").empty(), "an instrument that does not exist is refused");
    check(!errs(head + "=== PATTERN 00 ===\n00 | ... .. .. 7A0\n").empty(), "an effect that does not exist is refused");
    check(!errs(head + "=== PATTERN 00 ===\n00 | ... .. .. E50\n").empty(), "E5x is refused (only E9x ECx EDx)");
    Instrument I;
    std::string why;
    check(!parseInstrument("TURD1;name=x;start=0;end=1;hit=0;base=C-4;a=4", I, why) && why.find("unit") != std::string::npos,
          "an envelope time without its unit is refused", why);
    check(!parseInstrument("TURD1;name=x;start=0;end=9;hit=0;base=C-4", I, why) && why.find("8 seconds") != std::string::npos,
          "an instrument longer than 8 seconds is refused", why);
    check(!parseInstrument("TURD1;name=x;start=0;end=1;hit=0.5;base=C-4;loop=forward;ls=0.2;le=0.8", I, why),
          "a loop before the hit is refused", why);
    check(tagsFrom("#Snare #hit, crash snare") == std::vector<std::string> {"snare", "hit", "crash"}, "tags as people type them");
  }

  // ----------------------------------------------------------------- tiles
  {
    int cols = 0, rows = 0;
    tileGrid(3, cols, rows);
    check(cols == 1 && rows == 3, "three channels stack in one column");
    tileGrid(5, cols, rows);
    check(cols == 2 && rows == 3, "five channels make two columns");
    const CellSpan g00 = spanCells(3, 0x00, 2, 3);
    check(g00.c0 == 0 && g00.r0 == 0 && g00.c1 == 2 && g00.r1 == 3, "G00 is the whole screen");
    const CellSpan g21 = spanCells(0, 0x21, 2, 3);
    check(g21.c0 == 0 && g21.c1 == 2 && g21.r0 == 0 && g21.r1 == 1, "G21 covers two columns and one row");
  }

  // ------------------------------------------------- the pre-roll and rows
  // One click per note, 0.05 s into a 0.3 s clip whose hit is set there: the
  // click must come out exactly on each note's row.
  {
    Song s = oneChannelSong(16);
    s.instruments.push_back(inst("Click", 0.3, 0.05));
    for (int r : {0, 4, 8, 12}) s.patterns[0].rows[static_cast<std::size_t>(r)][0] = note(48, 1);
    Engine e(kRate);
    e.setSong(&s);
    e.setMedia(1, InstrumentMedia {clickSound(0.3, 0.05), nullptr});
    e.play(Engine::Mode::Song);
    const auto out = renderSeconds(e, 2.4);
    const auto on = onsets(out);
    const double rowSec = 6 * 2.5 / 125.0;   // 0.12
    const double first = 0.1 + 0.05 * 1.2;   // play() waits for the longest pre-roll
    bool ok = on.size() >= 4;
    std::string info = "onsets:";
    for (double t : on) info += " " + std::to_string(t);
    for (std::size_t k = 0; ok && k < 4; ++k) {
      if (std::fabs(on[k] - (first + 4 * rowSec * static_cast<double>(k))) > 0.0005) ok = false;
    }
    check(ok, "each hit lands on its row (pre-roll)", info);
    Engine::RowAt at;
    check(e.rowAt(first + 12 * rowSec + 0.001, at) && at.row == 12, "the row heard is the row scheduled", std::to_string(at.row));
  }

  // ------------------------------------------------------------- the pitch
  {
    Song s = oneChannelSong(8);
    s.instruments.push_back(inst("Sine", 2.0, 0.0));
    s.patterns[0].rows[0][0] = note(60, 1);   // C-5: twelve up
    Engine e(kRate);
    e.setSong(&s);
    e.setMedia(1, InstrumentMedia {sineSound(2.0, 440.0), nullptr});
    e.play(Engine::Mode::Song);
    const auto out = renderSeconds(e, 0.6);
    const double hz = frequencyBetween(out, 0.2, 0.5);
    check(std::fabs(hz - 880.0) < 4.0, "twelve semitones up plays twice as fast", std::to_string(hz));
  }

  // ---------------------------------------------- volume, cut, key-off, mute
  {
    Song s = oneChannelSong(16);
    Instrument I = inst("Sine", 4.0, 0.0);
    I.r = EnvTime {0, true};
    s.instruments.push_back(I);
    s.patterns[0].rows[0][0] = note(48, 1);
    s.patterns[0].rows[4][0] = note(48, 1, 0x20);
    s.patterns[0].rows[8][0] = note(48, 1, -1, 'E', 0xC2);   // cut at tick 2
    s.patterns[0].rows[12][0] = note(48, 1);
    s.patterns[0].rows[14][0] = note(kKeyOff, 0);
    Engine e(kRate);
    e.setSong(&s);
    e.setMedia(1, InstrumentMedia {sineSound(4.0, 220.0), nullptr});
    e.play(Engine::Mode::Song);
    const auto out = renderSeconds(e, 2.2);
    const double row = 0.12, t0 = 0.1;
    const double full = peakBetween(out, t0 + 0.02, t0 + row * 4 - 0.02);
    const double half = peakBetween(out, t0 + row * 4 + 0.02, t0 + row * 8 - 0.02);
    check(full > 0.01 && std::fabs(half / full - 0.5) < 0.02, "volume 20 is half of 40", std::to_string(half / full));
    const double afterCut = peakBetween(out, t0 + row * 8 + 3 * 0.02 + 0.02, t0 + row * 12 - 0.01);
    check(afterCut < 0.002, "ECx cuts the note at its tick", std::to_string(afterCut));
    const double afterOff = peakBetween(out, t0 + row * 14 + 0.02, t0 + row * 16 - 0.01);
    check(afterOff < 0.002, "a key-off with R 0ms silences the note", std::to_string(afterOff));

    Engine m(kRate);
    m.setSong(&s);
    m.setMedia(1, InstrumentMedia {sineSound(4.0, 220.0), nullptr});
    m.setMuted(0, true);
    m.play(Engine::Mode::Song);
    const auto muted = renderSeconds(m, 0.5);
    check(peakBetween(muted, 0.15, 0.5) < 1e-4, "a muted channel is silent");
  }

  // --------------------------------------------------- retrigger and speed
  {
    Song s = oneChannelSong(8);
    s.instruments.push_back(inst("Click", 0.3, 0.0));
    s.patterns[0].rows[0][0] = note(48, 1, -1, 'E', 0x92);   // every 2 ticks: ticks 0 2 4
    s.patterns[0].rows[2][0] = note(48, 1, -1, 'F', 0x03);   // speed 3 from here
    s.patterns[0].rows[3][0] = note(48, 1);
    Engine e(kRate);
    e.setSong(&s);
    e.setMedia(1, InstrumentMedia {clickSound(0.3, 0.0), nullptr});
    e.play(Engine::Mode::Song);
    const auto on = onsets(renderSeconds(e, 1.0), 0.02f, 0.005);
    const double tick = 2.5 / 125.0;
    bool ok = on.size() >= 5;
    std::string info;
    for (double t : on) info += std::to_string(t) + " ";
    if (ok) {
      ok = std::fabs(on[0] - 0.1) < 0.001 && std::fabs(on[1] - (0.1 + 2 * tick)) < 0.001 && std::fabs(on[2] - (0.1 + 4 * tick)) < 0.001;
      const double row2 = 0.1 + 12 * tick, row3 = row2 + 3 * tick;   // speed 3 from row 2
      ok = ok && std::fabs(on[3] - row2) < 0.001 && std::fabs(on[4] - row3) < 0.001;
    }
    check(ok, "E92 retriggers every 2 ticks, F03 sets the speed", info);
  }

  // --------------------------------------------------- jump and break, order
  {
    Song s;
    s.channels = std::vector<Channel>(1);
    s.patterns = {newPattern(4, 1), newPattern(4, 1), newPattern(4, 1)};
    s.order = {0, 1, 2};
    s.patterns[0].rows[1][0] = note(-1, 0, -1, 'D', 0x02);   // break to row 2 of the next
    s.patterns[1].rows[3][0] = note(-1, 0, -1, 'B', 0x00);   // back to the start
    s.patterns[0].rows[0][0] = note(-1, 0, -1, 'F', 0xA0);   // the first pattern sets BPM 160
    Engine e(kRate);
    e.setSong(&s);
    e.play(Engine::Mode::Song);
    renderSeconds(e, 1.2);
    // order 0 rows 0 1, order 1 rows 2 3, order 0 rows 0 1 ... at BPM 160
    Engine::RowAt a, b, c;
    const double row = 6 * 2.5 / 160.0, t0 = 0.1;
    e.rowAt(t0 + row * 1 + 0.001, a);
    e.rowAt(t0 + row * 2 + 0.001, b);
    e.rowAt(t0 + row * 4 + 0.001, c);
    check(a.order == 0 && a.row == 1 && b.order == 1 && b.row == 2 && c.order == 0 && c.row == 0,
          "D02 breaks to row 2 of the next position, B00 jumps back",
          std::to_string(b.order) + "/" + std::to_string(b.row) + " " + std::to_string(c.order) + "/" + std::to_string(c.row));
    s.patterns[0].rows[0][0] = note(-1, 0, -1, 'F', 0xA0);
    s.patterns[1].rows[3][0] = Cell {};
    s.patterns[2].rows[0][0] = note(-1, 0, -1, 'F', 0x02);
    Engine late(kRate);
    late.setSong(&s);
    late.play(Engine::Mode::Song, 1);
    check(late.currentBpm() == 160, "starting at position 1 keeps the BPM set before it", std::to_string(late.currentBpm()));
    renderSeconds(late, 1.0);
    check(late.currentSpeed() == 2, "...and plays on to the next position's Fxx", std::to_string(late.currentSpeed()));
  }

  // --------------------------------------------------------- the picture
  {
    Song s;
    s.channels = std::vector<Channel>(2);
    s.patterns.push_back(newPattern(16, 2));
    s.instruments.push_back(inst("Colours", 1.0, 0.0));
    s.patterns[0].rows[0][0] = note(48, 1);
    s.patterns[0].rows[0][1] = note(48, 1, 0x10);   // a quarter volume: half as bright
    s.patterns[0].rows[8][1] = note(48, 1, -1, 'G', 0x00);
    Engine e(kRate);
    e.setSong(&s);
    e.setMedia(1, InstrumentMedia {sineSound(1.0, 100.0, 0.01f), colourPicture({0.0, 0.5}, {0xFF0000, 0x00FF00})});
    e.play(Engine::Mode::Song);
    renderSeconds(e, 1.3);
    const int W = 90, H = 160;
    std::vector<std::uint8_t> px(W * H * 4);
    const auto at = [&](int x, int y, int c) { return px[static_cast<std::size_t>((y * W + x) * 4 + c)]; };
    e.compose(0.1 + 0.2, px.data(), W, H, W * 4, ComposeOptions {false, true, 0});
    check(at(45, 40, 0) > 240 && at(45, 40, 1) < 10, "channel 1's tile shows the clip's first frame", std::to_string(at(45, 40, 0)));
    check(std::abs(at(45, 120, 0) - 128) < 4, "channel 2 at volume 10 is half as bright", std::to_string(at(45, 120, 0)));
    e.compose(0.1 + 0.7, px.data(), W, H, W * 4, ComposeOptions {false, true, 0});
    check(at(45, 40, 1) > 240 && at(45, 40, 0) < 10, "...and the frame its sound is at", std::to_string(at(45, 40, 1)));
    const double gTime = 0.1 + 8 * 0.12 + 0.05;
    e.compose(gTime, px.data(), W, H, W * 4, ComposeOptions {false, true, 0});
    check(at(45, 40, 0) > 100 || at(45, 40, 1) > 100, "G00 grows channel 2's tile over channel 1's");
    const auto tl = e.tiles(gTime, W, H);
    check(tl.size() == 2 && tl.back().ch == 1 && tl.back().w == W && tl.back().h == H, "...a grown tile is drawn last, full screen");
    e.setMuted(0, true);
    e.compose(0.1 + 0.2, px.data(), W, H, W * 4, ComposeOptions {false, true, 0});
    check(at(45, 40, 0) < 80, "a muted channel's tile goes dark", std::to_string(at(45, 40, 0)));
  }

  // ------------------------------------------- ping-pong loop and offsets
  {
    Song s = oneChannelSong(16);
    Instrument I = inst("Ramp", 1.0, 0.0);
    I.loop = LoopMode::PingPong;
    I.loopStart = 0.2;
    I.loopEnd = 0.6;
    s.instruments.push_back(I);
    s.patterns[0].rows[0][0] = note(48, 1);
    // a ramp: each sample's value is its time, so the output reads the position
    auto ramp = std::make_shared<Sound>();
    ramp->rate = kRate;
    for (int i = 0; i < kRate; ++i) {
      ramp->pcm.push_back(static_cast<float>(i) / kRate * 0.2f);
      ramp->pcm.push_back(static_cast<float>(i) / kRate * 0.2f);
    }
    Engine e(kRate);
    e.setSong(&s);
    e.setMedia(1, InstrumentMedia {ramp, nullptr});
    e.play(Engine::Mode::Song);
    const auto out = renderSeconds(e, 1.2);
    // 0.8 s after the hit: forward to 0.6, then back 0.2 -> position 0.4
    const std::size_t i = static_cast<std::size_t>((0.1 + 0.8) * kRate);
    const double pos = out[i * 2] / 0.55 / 0.2;
    check(std::fabs(pos - 0.4) < 0.01, "ping-pong turns back at the loop end", std::to_string(pos));
  }

  // ---------------------------------------------------------- helpers
  {
    int b = 0, f = 0;
    check(tuneFor(440.0, b, f) && b == 57 && f == 0, "A-4 is 440 Hz");
    int rows = 0;
    check(fitFor(0.96, 125, 6, rows, b, f) && rows == 8 && b == 48 && f == 0, "a 0.96 s loop fits 8 rows at C-4",
          std::to_string(rows) + " " + std::to_string(b));
    std::vector<float> pcm(48000 * 2, 0.0f);
    for (std::size_t k = 24000; k < 26000; ++k) pcm[k * 2] = pcm[k * 2 + 1] = 0.5f;
    check(std::fabs(detectHit(pcm, kRate) - 0.5) < 0.002, "the hit is found", std::to_string(detectHit(pcm, kRate)));
    auto sine = sineSound(1.0, 220.0);
    const double hz = detectPitch(sine->pcm, kRate);
    check(std::fabs(hz - 220.0) < 1.0, "the pitch of a sine is found", std::to_string(hz));
  }

  // ---------------------------------------------------------- .poop files
  {
    const std::string songTxt =
      "POOPTRACKER SONG 1\ntitle=Zip\nbpm=125\nspeed=6\nrowsPerBeat=4\nchannels=1\norder=00\n\n=== CHANNELS ===\n1;name=;pan=80\n\n"
      "=== INSTRUMENT 01 ===\nTURD1;name=Kick;video=videos/01.mp4;start=0.000;end=0.400;hit=0.010;base=C-4\n";
    const std::string pat = "00 | C-4 01 .. ...\n";
    const std::vector<std::uint8_t> video {1, 2, 3, 4, 5};
    const auto bytes = [](const std::string& t) { return std::vector<std::uint8_t>(t.begin(), t.end()); };
    const auto zip = writeStoredZip({{"song.txt", bytes(songTxt)}, {"patterns/00.txt", bytes(pat)}, {"videos/01.mp4", video}});
    const PoopImport imp = importPoop(zip);
    check(imp.parsed.ok(), "a .poop opens", imp.parsed.errors.empty() ? "" : imp.parsed.errors[0]);
    check(imp.videos.count(1) && imp.videos.at(1).second == video, "...with its instrument's video");
    check(imp.parsed.song.patterns.size() == 1 && imp.parsed.song.patterns[0].rows[0][0].note == 48, "...and its pattern");
    auto damaged = zip;
    damaged[60] ^= 0xFF;   // inside song.txt's bytes
    check(!importPoop(damaged).parsed.errors.empty(), "a damaged .poop is refused (CRC)");
    const auto folder = writeStoredZip({{"Song/song.txt", bytes(songTxt)}, {"Song/patterns/00.txt", bytes(pat)}, {"Song/videos/01.mp4", video}});
    check(importPoop(folder).parsed.ok(), "a zip of the song's folder opens too");
  }

  // ------------------------------------------- the live engine and its song
  {
    // The deck's engine renders from its own copy: the editor's song can
    // change (even grow its vectors) with no lock, and the engine sees it only
    // when the desk hands it over.
    Engine e(48000);
    Song edited = newSong();
    edited.title = "One";
    e.adoptSong(edited);
    edited.title = "Two";
    edited.patterns.push_back(newPattern(32, edited.channelCount()));
    check(e.song() && e.song()->title == "One" && e.song()->patterns.size() == 1,
          "the engine keeps its own copy of the song");
    e.adoptSong(edited);
    check(e.song()->title == "Two" && e.song()->patterns.size() == 2, "...and takes the edit when handed it");

    // A deck that takes the source before the desk has handed the engine a
    // song: the song starts as soon as it has one, while the deck listens.
    auto& live = Live::get();
    std::lock_guard<std::mutex> lock(live.mutex());
    live.engine().setSong(nullptr);
    live.engine().stop();
    live.deckTook(1000);
    check(!live.engine().playing(), "no song yet: nothing plays");
    Song s = newSong();
    s.patterns[0].rows[0][0] = Cell {48, 0, -1, -1, 0};
    live.engine().adoptSong(s);
    live.service(1100);
    check(live.engine().playing() && live.startedByDeck(), "the deck's song starts once the engine has one");
    live.service(2000);
    check(!live.engine().playing(), "...and stops when the deck stops listening");

    // Silent playback, a real pull, then silent again at the same wall
    // time. The engine has already rendered the audio interval: the old
    // silent anchor must not render that interval a second time.
    auto& le = live.engine();
    le.play(Engine::Mode::Pattern);
    std::vector<float> block(4800 * 2);
    const auto at = [&](double before, double delta, const char* label) {
      check(std::abs((le.now() - before) - delta) < 1e-9, label,
            std::to_string(le.now() - before));
    };
    double before = le.now();
    live.advanceSilently(3000);
    at(before, 0, "new silent clock anchors");
    live.advanceSilently(3100);
    at(before, 0.1, "silent clock advances 100ms exactly");
    before = le.now();
    live.pullForDesk(block.data(), 4800, 0.0, 3200);
    at(before, 0.1, "desk audio advances 100ms exactly");
    before = le.now();
    live.advanceSilently(3200);
    at(before, 0, "desk audio to silent handoff does not double advance");
    live.advanceSilently(3220);
    at(before, 0.02, "after desk handoff, silent interval is exactly 20ms");
    before = le.now();
    live.pullForDeck(block.data(), 4800, 0.0, 3300);
    at(before, 0.1, "deck audio advances 100ms exactly");
    before = le.now();
    live.advanceSilently(3300, Live::Sink::Deck);
    at(before, 0, "deck audio to silent handoff does not double advance");
    live.advanceSilently(3317, Live::Sink::Deck);
    at(before, 0.017, "after deck handoff, silent interval is exactly 17ms");
    before = le.now();
    live.advanceSilently(3317);
    at(before, 0, "two silent listeners at one tick do not double pull");
    live.pullForDesk(block.data(), 0, 0.0, 3317);
    live.advanceSilently(3327);
    at(before, 0.01, "zero-frame audio pull does not reset silent clock");
    before = le.now();
    live.advanceSilently(4000);
    at(before, 0, "old idle reset remains bounded");
    live.advanceSilently(4010);
    at(before, 0.01, "silent clock advances after idle reset");
    le.stop();
  }

  // ------------------------------------------------- the demo song that ships
  // data/demos/tracker-demo.poop, made by tools/build_tracker_demo.py: CMake
  // passes its path. It must open, every instrument must have its clip, and
  // the song must be sound.
  // The demo songs that ship (data/demos/*.poop), one an argument.
  for (int arg = 1; arg < argc; ++arg) {
    std::ifstream in(argv[arg], std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    check(!bytes.empty(), "the demo song is there", argv[arg]);
    const PoopImport demo = importPoop(bytes);
    check(demo.parsed.ok(), "the demo song opens", demo.parsed.errors.empty() ? "" : demo.parsed.errors[0]);
    check(demo.videos.size() == demo.parsed.song.instruments.size() && !demo.videos.empty(),
          "...with every instrument's clip");
    check(checkSong(demo.parsed.song).empty(), "...and is a sound song", checkSong(demo.parsed.song));
  }

  checkLatePluginNotes();
  checkPluginPreviewNotes();

  std::cout << (checks - failures) << " of " << checks << " music tracker checks passed\n";
  return failures == 0 ? 0 : 1;
}
