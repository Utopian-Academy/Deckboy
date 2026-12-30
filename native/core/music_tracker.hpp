// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// music_tracker.hpp -- THE TRACKER'S MUSIC MODE: the song, its patterns and
// its instruments, and the plain text they are written in. SDL-free, no audio
// and no picture: the engine that plays it is core/music_engine.hpp.
//
// James 2026-12-21, after reading PoopTracker (github.com/miratcan/pooptracker,
// WTFPL): "I'd like deckboy's tracker to be both? (two modes?)" -- "the ability
// to trigger videos at parity with pooptracker" -- "Music would be nice too" --
// "Would it work as a normal tracker with audio as well?". So the tracker has
// a second mode, a FastTracker 2 style tracker whose samples are clips: every
// note plays a video (or a sound file) at the note's speed.
//
// THE FILE FORMAT IS POOPTRACKER'S, so a .poop song opens here as it was
// written there (core/poop_import.hpp): the song header and channels
// ("POOPTRACKER SONG 1"), one TURD1 line per instrument, and pattern rows
// "NN | C-4 01 40 ... | ...". Two additions, both supersets that PoopTracker
// itself would refuse but nothing of its own uses:
//   * "=== PATTERN NN ===" sections, so a whole song is one block of text
//     inside the .deckboy show rather than a zip of files;
//   * FT2's 0xy arpeggio, 1xx/2xx portamento up/down, Bxx position jump,
//     Cxx set volume and Dxx pattern break, kept because a "normal tracker"
//     is expected to have them.
// Files never guess: a value that does not make sense is refused with the
// line and what is allowed, the same rule PoopTracker keeps.
#pragma once

#include "core/audio_effects.hpp"
#include "core/cue_effects_text.hpp"
#include "core/finite_number.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace deckboy::music {

constexpr int kMaxChannels = 10;
constexpr int kMaxRows = 256;
constexpr int kMaxPatterns = 256;
constexpr int kMaxOrder = 256;
constexpr int kMaxInstruments = 255;
constexpr int kNoNote = -1;
constexpr int kKeyOff = 97;       // FT2's key-off, "==="
constexpr int kTopNote = 95;      // B-7
constexpr double kMaxInstrumentSeconds = 8.0;
constexpr int kEnvMaxTicks = 999;
constexpr int kEnvMaxMs = 30000;
constexpr int kMaxAmp = 200;
constexpr int kMaxAmpSteps = 100;
constexpr int kMaxFocusKeys = 1000;
constexpr int kMaxTags = 16;
constexpr int kMaxTag = 24;
constexpr std::size_t kMaxSource = 500;
constexpr int kMaxSends = 4;
constexpr int kMaxStripFx = 8;          // a chain is as long as a cue's
constexpr int kMaxPictureFx = 6;    // picture effects on one channel
constexpr double kStripOffDb = -60.0;   // a fader at the bottom is off
constexpr double kStripTopDb = 12.0;

// Effect letters as FT2 numbers them: the index into this string is the
// effect's number, so 'A' is 10 and 'S' is 28.
inline constexpr const char* kFxChars = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
// The letters a channel can hand to a knob (KnobLink, below): those no other
// effect here and no FT2 effect has.
inline constexpr const char* kKnobLetters = "JMNUVWYZ";
constexpr int kKnobLetterCount = 8;
// PoopTracker's own (3 4 8 9 A E F S I G) and FT2's 0 1 2 B C D; then the knobs'.
inline constexpr const char* kFxAllowed = "012345689ABCDEFSIGJMNUVWYZ";

inline int fxIndex(char letter) {
  const char u = static_cast<char>(std::toupper(static_cast<unsigned char>(letter)));
  for (int i = 0; kFxChars[i]; ++i) {
    if (kFxChars[i] == u) return i;
  }
  return -1;
}
inline char fxLetter(int index) { return index >= 0 && index < 36 ? kFxChars[index] : '?'; }
inline bool fxAllowed(int index) {
  if (index < 0 || index >= 36) return false;
  for (const char* p = kFxAllowed; *p; ++p) {
    if (*p == kFxChars[index]) return true;
  }
  return false;
}
// The effects that change only the picture are drawn in their own colour.
inline bool fxIsVideo(int index) { return index == fxIndex('S') || index == fxIndex('I') || index == fxIndex('G'); }
// Which of the eight knob letters an effect is, or -1.
inline int knobLetterIndex(int fx) {
  for (int k = 0; k < kKnobLetterCount; ++k) {
    if (fx >= 0 && fx == fxIndex(kKnobLetters[k])) return k;
  }
  return -1;
}

// -- NOTES -------------------------------------------------------------------
inline const char* const kNoteNames[12] = {"C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"};

inline std::string noteName(int n) {
  if (n == kNoNote || n < 0) return "...";
  if (n == kKeyOff) return "===";
  if (n > kTopNote) return "???";
  std::string name(kNoteNames[n % 12]);
  name += std::to_string(n / 12);
  return name;
}

// "C-4", "C#4", "===" / "OFF" -> note; -1 when it is not one.
inline int parseNote(const std::string& text) {
  std::string s;
  for (char c : text) {
    if (!std::isspace(static_cast<unsigned char>(c))) s += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  }
  if (s == "===" || s == "OFF") return kKeyOff;
  if (s.size() != 3) return -1;
  for (int k = 0; k < 12; ++k) {
    if (s[0] == kNoteNames[k][0] && s[1] == kNoteNames[k][1] && s[2] >= '0' && s[2] <= '7') {
      return k + 12 * (s[2] - '0');
    }
  }
  return -1;
}

inline std::string hex2(int n) {
  char b[8];
  std::snprintf(b, sizeof(b), "%02X", std::clamp(n, 0, 255));
  return b;
}

// -- THE DATA ----------------------------------------------------------------

// One cell: note, instrument (1-based, 0 = none), volume (00-40, -1 = none),
// effect (index into kFxChars, -1 = none) and its parameter.
struct Cell {
  int note = kNoNote;
  int inst = 0;
  int vol = -1;
  int fx = -1;
  int param = 0;
  bool empty() const { return note == kNoNote && inst == 0 && vol == -1 && fx == -1 && param == 0; }
  bool operator==(const Cell& o) const {
    return note == o.note && inst == o.inst && vol == o.vol && fx == o.fx && param == o.param;
  }
};

struct Pattern {
  std::vector<std::vector<Cell>> rows;   // rows x channels
  bool operator==(const Pattern&) const = default;
};

// WHAT A CHANNEL, A SEND OR THE MASTER GOES THROUGH (core/music_mixer.hpp):
// a chain of the cue's audio effects, then a fader, then how much of it each
// send gets (00-40, after the fader). As made it is nothing at all, and a
// channel with nothing here is mixed exactly as it was before there were any.
struct Strip {
  std::vector<audiofx::AudioEffect> fx;
  double db = 0.0;
  std::array<int, kMaxSends> sends {};
  bool operator==(const Strip&) const = default;
  bool plain() const { return *this == Strip {}; }
};

// A send track: one echo or one room that any channel can feed.
struct SendTrack {
  std::string name;
  Strip strip;
  bool operator==(const SendTrack&) const = default;
};

// A KNOB THE PATTERN TURNS. A channel gives one of its eight letters to a
// knob, and from then on that letter in its effect column, with 00-FF, sets the
// knob on that row: Z80 is half way. The knob is usually one of the channel's
// own; it can be a send's, the master's or a plugin instrument's too. The song
// keeps where the knob was put by hand, and goes back to it when it stops.
struct KnobLink {
  enum Where { Sound = 0, Send = 1, Master = 2, Instrument = 3, Picture = 4 };   // 0-3 as StripRef's kinds
  char letter = 'J';
  int where = Sound;
  int which = 0;     // the send or the instrument, from 0; else 0
  int slot = -1;     // the effect in its chain, from 0; -1 the strip itself
  int param = 0;     // of an effect: 0 its amount, 1-6 its knobs a-f. Of a strip: 0 its gain,
                     // 1-4 what that send gets. Of an instrument: the plugin's control, from 0
  bool operator==(const KnobLink&) const = default;
  bool sameKnob(const KnobLink& o) const { return where == o.where && which == o.which && slot == o.slot && param == o.param; }
};

struct Channel {
  std::string name;
  int pan = 0x80;   // 00 left, 80 centre, FF right
  Strip strip;
  // THE CHANNEL'S PICTURE goes through these before it is put in its tile:
  // the cue's own picture effects (core/cue_effects.hpp), in order.
  std::vector<effects::CueEffect> picture;
  std::vector<KnobLink> knobs;   // at most one for each letter
  bool operator==(const Channel&) const = default;
};

// An ADSR time keeps its unit: ticks follow the tempo, ms stay fixed.
struct EnvTime {
  int v = 0;
  bool ms = false;
  bool operator==(const EnvTime& o) const { return v == o.v && ms == o.ms; }
};
inline double envSeconds(const EnvTime& e, double tickSeconds) {
  return e.ms ? e.v / 1000.0 : e.v * tickSeconds;
}

enum class LoopMode { None, Forward, PingPong };

struct AmpStep {
  int a = 100;   // gain in percent at the region's start
  int b = 100;   // ... and at its end
  bool operator==(const AmpStep&) const = default;
};

struct FocusKey {
  double t = 0.0;   // seconds on the clip's own timeline
  double x = 0.5;   // 0-1 across the frame
  double y = 0.5;
  bool operator==(const FocusKey&) const = default;
};

// An instrument is a REGION of a media file (a video, or a sound file for a
// tracker that is only music), with how it plays. Every time is seconds on
// the file's own timeline, kept to the millisecond.
struct Instrument {
  std::string name;
  std::string video;        // the media file: a path (or a name inside a .poop)
  double start = 0.0;
  double end = 1.0;
  double hit = 0.0;         // where the sound hits; a note's hit lands on its row
  int baseNote = 48;        // C-4: the clip plays at its own speed
  int fine = 0;             // FT2 finetune, 1/128 of a semitone
  int vol = 64;             // the loudest this instrument gets, 00-40
  int reverb = 0;           // send to the shared hall, 00-40
  EnvTime a {0, false};
  EnvTime d {0, false};
  int s = 64;               // sustain level 00-40
  EnvTime r {0, false};
  LoopMode loop = LoopMode::None;
  double loopStart = 0.0;
  double loopEnd = 1.0;
  int avOffsetMs = 0;       // a video whose sound is shifted against its picture
  std::vector<AmpStep> amp;
  std::vector<FocusKey> focus;
  std::string source;
  std::vector<std::string> tags;
  // A PLUGIN PLAYS IT: the VST3 instrument its notes go to, and that plugin's
  // own settings. The file is then only what the tile shows, and may be none.
  std::string plugin;
  std::string pluginState;
  bool operator==(const Instrument&) const = default;
};

struct Song {
  std::string title;
  int bpm = 125;
  int speed = 6;
  int rowsPerBeat = 4;
  std::vector<Channel> channels = std::vector<Channel>(4);
  std::vector<Pattern> patterns;
  std::vector<int> order {0};
  std::vector<Instrument> instruments;   // instrument n is instruments[n - 1]
  std::vector<SendTrack> sends;          // at most kMaxSends
  Strip master;
  bool operator==(const Song&) const = default;

  int channelCount() const { return static_cast<int>(channels.size()); }
  const Instrument* instrument(int n) const {
    return n >= 1 && n <= static_cast<int>(instruments.size()) ? &instruments[static_cast<std::size_t>(n - 1)] : nullptr;
  }
  // Anything in the mix that an old song has not got.
  bool mixed() const {
    if (!sends.empty() || !master.plain()) return true;
    return std::any_of(channels.begin(), channels.end(), [](const Channel& c) { return !c.strip.plain(); });
  }
  // Does any instrument play a plugin?
  bool plugged() const {
    return std::any_of(instruments.begin(), instruments.end(), [](const Instrument& i) { return !i.plugin.empty(); });
  }
  // Has any channel picture effects?
  bool pictured() const {
    return std::any_of(channels.begin(), channels.end(), [](const Channel& c) { return !c.picture.empty(); });
  }
  // Has any channel given a letter to a knob?
  bool linked() const {
    return std::any_of(channels.begin(), channels.end(), [](const Channel& c) { return !c.knobs.empty(); });
  }
  bool empty() const {
    if (!instruments.empty()) return false;
    for (const Pattern& p : patterns) {
      for (const auto& row : p.rows) {
        for (const Cell& c : row) {
          if (!c.empty()) return false;
        }
      }
    }
    return true;
  }
};

// -- KNOB LINKS --------------------------------------------------------------
// As it is written, in the song and on the wire: "fx2.a", "pic1.amount",
// "gain", "send3", "s1.fx1.b", "s1.gain", "master.fx1.amount", "master.gain",
// "inst08.3".
inline std::string knobTarget(const KnobLink& k) {
  const auto param = [&] { return k.param == 0 ? std::string("amount") : std::string(1, static_cast<char>('a' + k.param - 1)); };
  if (k.where == KnobLink::Instrument) return "inst" + hex2(k.which + 1) + "." + std::to_string(k.param + 1);
  if (k.where == KnobLink::Picture) return "pic" + std::to_string(k.slot + 1) + "." + param();
  std::string o = k.where == KnobLink::Send ? "s" + std::to_string(k.which + 1) + "." : k.where == KnobLink::Master ? "master." : "";
  if (k.slot >= 0) return o + "fx" + std::to_string(k.slot + 1) + "." + param();
  return k.param == 0 ? o + "gain" : o + "send" + std::to_string(k.param);
}
// The knob a target names, its letter left alone. False when it names none.
inline bool parseKnobTarget(const std::string& text, KnobLink& out) {
  std::string t;
  for (char c : text) t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  KnobLink k;
  k.letter = out.letter;
  const auto number = [](const std::string& s, int base, int lo, int hi, int& n) {
    if (s.empty() || s.size() > 4) return false;
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, base);
    if (*end || v < lo || v > hi) return false;
    n = static_cast<int>(v);
    return true;
  };
  const auto slot = [&](std::size_t prefix, int slots, int params) {
    const std::size_t dot = t.find('.');
    int n = 0;
    if (dot == std::string::npos || !number(t.substr(prefix, dot - prefix), 10, 1, slots, n)) return false;
    k.slot = n - 1;
    const std::string p = t.substr(dot + 1);
    if (p == "amount") k.param = 0;
    else if (p.size() == 1 && p[0] >= 'a' && p[0] < 'a' + params) k.param = p[0] - 'a' + 1;
    else return false;
    return true;
  };
  bool ok = false;
  if (t.rfind("inst", 0) == 0) {
    k.where = KnobLink::Instrument;
    const std::size_t dot = t.find('.');
    ok = dot != std::string::npos && number(t.substr(4, dot - 4), 16, 1, 255, k.which) && number(t.substr(dot + 1), 10, 1, 9999, k.param);
    k.which -= 1;
    k.param -= 1;
  } else if (t.rfind("pic", 0) == 0) {
    k.where = KnobLink::Picture;
    ok = slot(3, kMaxPictureFx, 6);
  } else {
    if (t.rfind("master.", 0) == 0) {
      k.where = KnobLink::Master;
      t = t.substr(7);
    } else if (t.size() > 3 && t[0] == 's' && t[2] == '.' && t[1] >= '1' && t[1] < '1' + kMaxSends) {
      k.where = KnobLink::Send;
      k.which = t[1] - '1';
      t = t.substr(3);
    }
    if (t == "gain") ok = true;
    else if (t.rfind("send", 0) == 0) ok = k.where == KnobLink::Sound && number(t.substr(4), 10, 1, kMaxSends, k.param);
    else if (t.rfind("fx", 0) == 0) ok = slot(2, kMaxStripFx, 4);
  }
  if (ok) out = k;
  return ok;
}
inline const KnobLink* knobAt(const Channel& c, char letter) {
  for (const KnobLink& k : c.knobs) {
    if (k.letter == letter) return &k;
  }
  return nullptr;
}
// Give a letter to a knob, or (null) take it back. The letters stay in order.
inline void setKnob(Channel& c, char letter, const KnobLink* to) {
  std::erase_if(c.knobs, [&](const KnobLink& k) { return k.letter == letter; });
  if (!to) return;
  KnobLink k = *to;
  k.letter = letter;
  const auto rank = [](char l) { return knobLetterIndex(fxIndex(l)); };
  c.knobs.insert(std::find_if(c.knobs.begin(), c.knobs.end(), [&](const KnobLink& o) { return rank(o.letter) > rank(letter); }), k);
}
// The effects of a chain moved: every letter stays with the knob it was given
// to. to[i] is where slot i is now, -1 when it is gone. For a send that is
// gone, or an instrument, `slots` false: `to` is then by send or instrument.
inline void moveKnobs(Song& song, int channel, int where, int which, const std::vector<int>& to, bool slots = true) {
  for (std::size_t ch = 0; ch < song.channels.size(); ++ch) {
    std::vector<KnobLink>& all = song.channels[ch].knobs;
    std::erase_if(all, [&](KnobLink& k) {
      const bool own = where == KnobLink::Sound || where == KnobLink::Picture;
      if (own && static_cast<int>(ch) != channel) return false;
      int* at = slots ? &k.slot : &k.which;
      if (k.where != where && !(where == KnobLink::Send && !slots && k.where == KnobLink::Sound && k.slot < 0 && k.param > 0)) return false;
      int feed = k.param - 1;
      if (k.where != where) at = &feed;   // what a channel gives a send that moved
      if (slots && !own && k.which != which) return false;
      if (*at < 0 || *at >= static_cast<int>(to.size())) return false;
      const int now = to[static_cast<std::size_t>(*at)];
      if (now < 0) return true;
      if (at == &feed) k.param = now + 1;
      else *at = now;
      return false;
    });
  }
}
// What 00-FF means to a fader: 80 is 0 dB, 00 is off, FF is +6 dB.
inline double knobGain(double v) { return v * 255.0 / 128.0; }

inline Pattern newPattern(int rows, int channels) {
  Pattern p;
  p.rows.assign(static_cast<std::size_t>(std::clamp(rows, 1, kMaxRows)),
                std::vector<Cell>(static_cast<std::size_t>(std::clamp(channels, 1, kMaxChannels))));
  return p;
}

// A new song: one empty 64-row pattern on four channels.
inline Song newSong() {
  Song s;
  s.patterns.push_back(newPattern(64, s.channelCount()));
  return s;
}

// Every pattern row as wide as the song's channel list.
inline void fitChannels(Song& song) {
  const std::size_t n = static_cast<std::size_t>(song.channelCount());
  for (Pattern& p : song.patterns) {
    for (auto& row : p.rows) row.resize(n);
  }
}

inline bool loops(const Instrument& I) { return I.loop != LoopMode::None && I.loopEnd > I.loopStart; }
inline double hitPos(const Instrument& I) { return I.hit - I.start; }
// The clip's speed at a pitch: twelve semitones up plays twice as fast.
inline double rateFor(const Instrument& I, double pitch) {
  return std::pow(2.0, (pitch - I.baseNote - I.fine / 128.0) / 12.0);
}
// One tick is 2.5 / BPM seconds, as in every tracker since the Amiga.
inline double tickSeconds(int bpm) { return 2.5 / std::max(1, bpm); }

// Gxy: the cells a channel's tile covers in a cols x rows grid, x columns and
// y rows from its own cell, rightwards and down; 0 is the whole width or
// height, so G00 fills the screen. c1 and r1 are exclusive.
struct CellSpan {
  int c0 = 0, r0 = 0, c1 = 1, r1 = 1;
};
inline CellSpan spanCells(int ch, int p, int cols, int rows) {
  const int c = ch % std::max(1, cols), r = ch / std::max(1, cols), x = (p >> 4) & 15, y = p & 15;
  CellSpan s;
  s.c0 = x ? c : 0;
  s.r0 = y ? r : 0;
  s.c1 = x ? std::min(cols, c + x) : cols;
  s.r1 = y ? std::min(rows, r + y) : rows;
  return s;
}

// The tile grid: one to three channels stack as one column, four to ten make two.
inline void tileGrid(int channels, int& cols, int& rows) {
  const int n = std::clamp(channels, 1, kMaxChannels);
  cols = n <= 3 ? 1 : 2;
  rows = (n + cols - 1) / cols;
}

// -- CHECKS: one set of rules for the desk, the files and the remote ---------
namespace detail {
inline std::string t3(double x) {
  char b[32];
  std::snprintf(b, sizeof(b), "%.3f", x);
  return b;
}
inline double round3(double x) { return std::round(x * 1000.0) / 1000.0; }
inline bool isTime(double x) { return std::isfinite(x) && x >= 0.0; }
inline std::string showHex(int x) { return x >= 0 && x <= 255 ? hex2(x) : std::to_string(x); }
inline std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
inline std::string upper(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}
inline std::string trim(const std::string& s) {
  std::size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}
inline bool isHex(const std::string& s, std::size_t len) {
  if (s.size() != len) return false;
  for (char c : s) {
    if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
  }
  return true;
}
inline bool isDigits(const std::string& s) {
  if (s.empty()) return false;
  for (char c : s) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  }
  return true;
}
inline bool oneLine(const std::string& s) { return s.find('\n') == std::string::npos && s.find('\r') == std::string::npos; }
// A tag: lowercase letters and digits, words joined by dashes. Bytes past
// ASCII are let through as letters (a tag in another script).
inline bool validTag(const std::string& t) {
  if (t.empty() || t.size() > static_cast<std::size_t>(kMaxTag)) return false;
  if (t.front() == '-' || t.back() == '-' || t.find("--") != std::string::npos) return false;
  for (unsigned char c : t) {
    if (c >= 0x80) continue;
    if (!(std::islower(c) || std::isdigit(c) || c == '-')) return false;
  }
  return true;
}
}  // namespace detail

inline std::string checkTags(const std::vector<std::string>& tags) {
  if (tags.size() > static_cast<std::size_t>(kMaxTags)) {
    return "there are " + std::to_string(tags.size()) + " tags; at most " + std::to_string(kMaxTags);
  }
  std::set<std::string> seen;
  for (const auto& t : tags) {
    if (!detail::validTag(t)) {
      return "tag '" + t + "' is invalid (lowercase letters and digits, words joined by dashes, at most " +
             std::to_string(kMaxTag) + " characters, e.g. snare or big-room)";
    }
    if (!seen.insert(t).second) return "a tag is written twice";
  }
  return {};
}

// "#Snare #hit, crash" -> snare, hit, crash: tags as people type them.
inline std::vector<std::string> tagsFrom(const std::string& text) {
  std::vector<std::string> out;
  std::string cur;
  auto flush = [&] {
    std::size_t i = 0;
    while (i < cur.size() && cur[i] == '#') ++i;
    std::string t = detail::lower(cur.substr(i));
    if (!t.empty() && std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
    cur.clear();
  };
  for (char c : text) {
    if (std::isspace(static_cast<unsigned char>(c)) || c == ',' || c == '|') {
      flush();
    } else {
      cur += c;
    }
  }
  flush();
  return out;
}

inline std::string checkInstrument(const Instrument& I) {
  using detail::t3;
  if (I.name.size() > 16 || !detail::oneLine(I.name)) return "name must be at most 16 characters, on one line";
  const std::pair<double, const char*> times[] = {{I.start, "region start"}, {I.end, "region end"}, {I.hit, "hit point"},
                                                   {I.loopStart, "loop start"}, {I.loopEnd, "loop end"}};
  for (const auto& [v, label] : times) {
    if (!detail::isTime(v)) return std::string(label) + " is invalid (seconds, 0 or more)";
  }
  if (I.baseNote < 0 || I.baseNote > kTopNote) return "base note is invalid (C-0...B-7)";
  if (I.fine < -128 || I.fine > 127) return "finetune '" + std::to_string(I.fine) + "' is invalid (-128-127, integer)";
  if (I.vol < 0 || I.vol > 64) return "volume '" + detail::showHex(I.vol) + "' is invalid (range 00-40)";
  if (I.reverb < 0 || I.reverb > 64) return "reverb '" + detail::showHex(I.reverb) + "' is invalid (range 00-40)";
  const std::pair<const EnvTime*, const char*> envs[] = {{&I.a, "A"}, {&I.d, "D"}, {&I.r, "R"}};
  for (const auto& [e, k] : envs) {
    const int max = e->ms ? kEnvMaxMs : kEnvMaxTicks;
    if (e->v < 0 || e->v > max) {
      return std::string(k) + " '" + std::to_string(e->v) + (e->ms ? "ms" : "t") + "' is invalid (0-" + std::to_string(max) +
             (e->ms ? "ms" : "t") + ", integer)";
    }
  }
  if (I.s < 0 || I.s > 64) return "S '" + detail::showHex(I.s) + "' is invalid (range 00-40)";
  if (I.amp.size() > static_cast<std::size_t>(kMaxAmpSteps)) return "amp has too many steps (at most 100)";
  for (std::size_t i = 0; i < I.amp.size(); ++i) {
    const AmpStep& s = I.amp[i];
    if (s.a < 0 || s.a > kMaxAmp || s.b < 0 || s.b > kMaxAmp) {
      return "amp step " + std::to_string(i + 1) + ": '" + std::to_string(s.a) + "-" + std::to_string(s.b) +
             "' is invalid (start-end in percent, 0-200 each, integers)";
    }
  }
  if (I.focus.size() > static_cast<std::size_t>(kMaxFocusKeys)) return "focus has too many keys (at most 1000)";
  for (std::size_t i = 0; i < I.focus.size(); ++i) {
    const FocusKey& k = I.focus[i];
    const std::string at = "focus key " + std::to_string(i + 1);
    if (!detail::isTime(k.t)) return at + ": time is invalid (seconds, 0 or more)";
    if (!(k.x >= 0.0 && k.x <= 1.0) || !(k.y >= 0.0 && k.y <= 1.0)) return at + ": x and y must be 0-1 across the frame";
    if (i && k.t <= I.focus[i - 1].t) return at + ": time " + t3(k.t) + " must be after the key before it (" + t3(I.focus[i - 1].t) + ")";
  }
  if (const std::string e = checkTags(I.tags); !e.empty()) return e;
  if (I.source.size() > kMaxSource || !detail::oneLine(I.source)) return "source must be at most 500 characters, on one line";
  if (I.start >= I.end) return "region start (" + t3(I.start) + ") must be before region end (" + t3(I.end) + ")";
  if (I.end - I.start > kMaxInstrumentSeconds + 0.0005) {
    return "region (" + t3(I.start) + "-" + t3(I.end) + ") is longer than 8 seconds; cut the part you want";
  }
  if (I.hit < I.start || I.hit > I.end) {
    return "hit point (" + t3(I.hit) + ") must be inside the region (" + t3(I.start) + "-" + t3(I.end) + ")";
  }
  if (I.loop != LoopMode::None) {
    if (I.loopStart < I.start || I.loopEnd > I.end || I.loopStart >= I.loopEnd) {
      return "loop (" + t3(I.loopStart) + "-" + t3(I.loopEnd) + ") must be inside the region, with loop start before loop end (region " +
             t3(I.start) + "-" + t3(I.end) + ")";
    }
    if (I.loopStart < I.hit) return "loop start (" + t3(I.loopStart) + ") can't be before the hit point (" + t3(I.hit) + ")";
  }
  return {};
}

inline std::string checkCell(const Cell& c, int instruments) {
  if (!(c.note == kNoNote || c.note == kKeyOff || (c.note >= 0 && c.note <= kTopNote))) return "note is invalid (C-0...B-7, === or empty)";
  if (c.inst < 0 || c.inst > 255) return "instrument number is invalid (00-FF)";
  if (c.inst > instruments) {
    return "instrument '" + hex2(c.inst) + "' doesn't exist (" +
           (instruments ? "existing: 01-" + hex2(instruments) : std::string("there are no instruments")) + ")";
  }
  if (!(c.vol == -1 || (c.vol >= 0 && c.vol <= 64))) return "volume '" + detail::showHex(c.vol) + "' is invalid (range 00-40)";
  if (c.fx == -1) return c.param == 0 ? std::string() : std::string("a parameter needs an effect (enter the effect letter first)");
  if (!fxAllowed(c.fx)) {
    std::string list;
    for (const char* p = kFxAllowed; *p; ++p) {
      list += (list.empty() ? "" : " ") + std::string(1, *p);
    }
    return std::string("there is no '") + fxLetter(c.fx) + "' effect (effects: " + list + ")";
  }
  if (c.param < 0 || c.param > 255) return "effect parameter is invalid (00-FF)";
  if (c.fx == fxIndex('E') && c.param != 0) {
    const int x = c.param >> 4;
    if (x != 0x9 && x != 0xC && x != 0xD) return "there is no 'E" + hex2(c.param) + "': the only E commands are E9x, ECx, EDx";
  }
  return {};
}

inline std::string checkStrip(const Strip& s) {
  if (s.fx.size() > static_cast<std::size_t>(kMaxStripFx)) return "at most 8 effects in a chain";
  if (!std::isfinite(s.db) || s.db < kStripOffDb || s.db > kStripTopDb) return "gain is invalid (-60 to 12 dB)";
  for (int v : s.sends) {
    if (v < 0 || v > 64) return "send '" + detail::showHex(v) + "' is invalid (range 00-40)";
  }
  return {};
}

inline std::string checkSongSettings(const Song& s) {
  if (s.title.size() > 64 || !detail::oneLine(s.title)) return "title must be at most 64 characters, on one line";
  if (s.rowsPerBeat < 1 || s.rowsPerBeat > 32) return "rowsPerBeat '" + std::to_string(s.rowsPerBeat) + "' is invalid (1-32)";
  if (s.bpm < 32 || s.bpm > 255) return "BPM '" + std::to_string(s.bpm) + "' is invalid (32-255)";
  if (s.speed < 1 || s.speed > 31) return "speed '" + std::to_string(s.speed) + "' is invalid (1-31)";
  if (s.channels.empty() || s.channelCount() > kMaxChannels) return "channels must be 1-10";
  for (const Channel& c : s.channels) {
    if (c.name.size() > 16 || !detail::oneLine(c.name)) return "channel name must be at most 16 characters, on one line";
    if (c.pan < 0 || c.pan > 255) return "pan '" + detail::showHex(c.pan) + "' is invalid (00 left - 80 center - FF right)";
    if (const std::string e = checkStrip(c.strip); !e.empty()) return "channel mix: " + e;
  }
  if (s.sends.size() > static_cast<std::size_t>(kMaxSends)) return "at most 4 sends";
  for (const SendTrack& t : s.sends) {
    if (t.name.size() > 16 || !detail::oneLine(t.name)) return "send name must be at most 16 characters, on one line";
    if (const std::string e = checkStrip(t.strip); !e.empty()) return "send: " + e;
  }
  if (const std::string e = checkStrip(s.master); !e.empty()) return "master: " + e;
  return {};
}

inline std::string checkOrder(const std::vector<int>& order, int patterns) {
  if (order.empty()) return "order can't be empty";
  if (order.size() > static_cast<std::size_t>(kMaxOrder)) return "order can have at most 256 positions";
  for (std::size_t k = 0; k < order.size(); ++k) {
    if (order[k] < 0 || order[k] >= patterns) {
      return "order position " + hex2(static_cast<int>(k)) + ": there is no pattern '" + detail::showHex(order[k]) +
             "' (existing: 00-" + hex2(std::max(0, patterns - 1)) + ")";
    }
  }
  return {};
}

// The whole song, as a file would be checked. Empty when it is sound.
inline std::string checkSong(const Song& s) {
  if (const std::string e = checkSongSettings(s); !e.empty()) return e;
  if (s.patterns.empty()) return "there are no patterns";
  if (s.patterns.size() > static_cast<std::size_t>(kMaxPatterns)) return "at most 256 patterns";
  if (s.instruments.size() > static_cast<std::size_t>(kMaxInstruments)) return "at most 255 instruments";
  if (const std::string e = checkOrder(s.order, static_cast<int>(s.patterns.size())); !e.empty()) return e;
  for (std::size_t i = 0; i < s.instruments.size(); ++i) {
    if (const std::string e = checkInstrument(s.instruments[i]); !e.empty()) return "instrument " + hex2(static_cast<int>(i + 1)) + ": " + e;
  }
  for (std::size_t p = 0; p < s.patterns.size(); ++p) {
    const Pattern& P = s.patterns[p];
    if (P.rows.empty() || P.rows.size() > static_cast<std::size_t>(kMaxRows)) return "pattern " + hex2(static_cast<int>(p)) + ": 1-256 rows";
    for (std::size_t r = 0; r < P.rows.size(); ++r) {
      if (P.rows[r].size() != s.channels.size()) return "pattern " + hex2(static_cast<int>(p)) + " row " + hex2(static_cast<int>(r)) + ": wrong channel count";
      for (std::size_t ch = 0; ch < P.rows[r].size(); ++ch) {
        if (const std::string e = checkCell(P.rows[r][ch], static_cast<int>(s.instruments.size())); !e.empty()) {
          return "pattern " + hex2(static_cast<int>(p)) + " row " + hex2(static_cast<int>(r)) + " channel " + std::to_string(ch + 1) + ": " + e;
        }
      }
    }
  }
  return {};
}

// -- THE TEXT ------------------------------------------------------------------
inline constexpr const char* kTurdVersion = "TURD1";
inline constexpr const char* kSongMagic = "POOPTRACKER SONG 1";

namespace detail {
inline std::string esc(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (c == '%') o += "%25";
    else if (c == ';') o += "%3B";
    else if (c == '=') o += "%3D";
    else o += c;
  }
  return o;
}
inline std::string unesc(const std::string& s) {
  std::string o;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      const std::string code = upper(s.substr(i + 1, 2));
      if (code == "3B") { o += ';'; i += 2; continue; }
      if (code == "3D") { o += '='; i += 2; continue; }
      if (code == "25") { o += '%'; i += 2; continue; }
    }
    o += s[i];
  }
  return o;
}
inline std::string envStr(const EnvTime& e) { return std::to_string(e.v) + (e.ms ? "ms" : "t"); }
inline const char* loopToken(LoopMode m) {
  return m == LoopMode::Forward ? "forward" : m == LoopMode::PingPong ? "pingpong" : "none";
}
inline bool parseTime(const std::string& v, double& out) {
  // seconds written plainly: digits, optionally a dot and digits
  if (v.empty()) return false;
  bool dot = false, digit = false;
  for (std::size_t i = 0; i < v.size(); ++i) {
    if (std::isdigit(static_cast<unsigned char>(v[i]))) digit = true;
    else if (v[i] == '.' && !dot && i > 0 && i + 1 < v.size()) dot = true;
    else return false;
  }
  if (!digit) return false;
  out = round3(std::strtod(v.c_str(), nullptr));
  return true;
}
inline bool parseHexMax(const std::string& v, int max, int& out) {
  if (v.empty() || v.size() > 2 || !std::isxdigit(static_cast<unsigned char>(v[0])) ||
      (v.size() == 2 && !std::isxdigit(static_cast<unsigned char>(v[1])))) {
    return false;
  }
  const int n = static_cast<int>(std::strtol(v.c_str(), nullptr, 16));
  if (n > max) return false;
  out = n;
  return true;
}
}  // namespace detail

// One instrument as a TURD1 line: what goes into a song and into a video's
// own metadata in PoopTracker. video: the file the instrument plays.
inline std::string formatInstrument(const Instrument& I, const std::string& video) {
  using detail::esc;
  using detail::t3;
  // Appended a field at a time (GCC 12 -Werror=restrict, see formatCell).
  std::string f = kTurdVersion;
  const auto kv = [&f](const char* key, const std::string& value) {
    f += ';';
    f += key;
    f += '=';
    f += value;
  };
  kv("name", esc(I.name));
  if (!video.empty()) kv("video", esc(video));
  kv("start", t3(I.start));
  kv("end", t3(I.end));
  kv("hit", t3(I.hit));
  kv("base", noteName(I.baseNote));
  if (I.fine) kv("fine", std::to_string(I.fine));
  kv("vol", hex2(I.vol));
  kv("rev", hex2(I.reverb));
  kv("a", detail::envStr(I.a));
  kv("d", detail::envStr(I.d));
  kv("s", hex2(I.s));
  kv("r", detail::envStr(I.r));
  kv("loop", detail::loopToken(I.loop));
  kv("ls", t3(I.loopStart));
  kv("le", t3(I.loopEnd));
  kv("av", std::to_string(I.avOffsetMs));
  if (!I.amp.empty()) {
    f += ";amp=";
    for (std::size_t i = 0; i < I.amp.size(); ++i) {
      if (i) f += '|';
      f += std::to_string(I.amp[i].a);
      f += '-';
      f += std::to_string(I.amp[i].b);
    }
  }
  if (!I.focus.empty()) {
    f += ";focus=";
    for (std::size_t i = 0; i < I.focus.size(); ++i) {
      char b[64];
      std::snprintf(b, sizeof(b), "%s%.3f:%.3f,%.3f", i ? "|" : "", I.focus[i].t, I.focus[i].x, I.focus[i].y);
      f += b;
    }
  }
  if (!I.tags.empty()) {
    f += ";tags=";
    for (std::size_t i = 0; i < I.tags.size(); ++i) {
      if (i) f += '|';
      f += I.tags[i];
    }
  }
  if (!I.source.empty()) kv("src", esc(I.source));
  if (!I.plugin.empty()) kv("plugin", esc(I.plugin));
  if (!I.plugin.empty() && !I.pluginState.empty()) kv("pstate", esc(I.pluginState));
  return f;
}

// A TURD1 line back to an instrument. False with `why` naming the field and
// what it may be; nothing is guessed.
inline bool parseInstrument(const std::string& line, Instrument& out, std::string& why) {
  using namespace detail;
  std::vector<std::string> parts;
  {
    std::string cur;
    for (char c : trim(line)) {
      if (c == ';') {
        if (!trim(cur).empty()) parts.push_back(trim(cur));
        cur.clear();
      } else {
        cur += c;
      }
    }
    if (!trim(cur).empty()) parts.push_back(trim(cur));
  }
  if (parts.empty() || parts[0] != kTurdVersion) {
    why = std::string("an instrument line must start with '") + kTurdVersion + "' (found: '" + (parts.empty() ? "" : parts[0]) + "')";
    return false;
  }
  Instrument I;
  I.r = EnvTime {0, false};
  std::set<std::string> seen;
  bool haveLs = false, haveLe = false;
  auto bad = [&](const std::string& k, const std::string& v, const std::string& rule) {
    why = std::string(kTurdVersion) + " line: '" + k + "' value '" + v + "' is invalid (" + rule + ")";
    return false;
  };
  auto env = [&](const std::string& k, const std::string& v, EnvTime& e) {
    std::size_t i = 0;
    while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]))) ++i;
    const std::string num = v.substr(0, i), unit = lower(v.substr(i));
    if (num.empty() || (unit != "t" && unit != "ms")) return bad(k, v, "must be written with its unit, e.g. 4t or 800ms");
    const long n = std::strtol(num.c_str(), nullptr, 10);
    const int max = unit == "ms" ? kEnvMaxMs : kEnvMaxTicks;
    if (num.size() > 6 || n > max) return bad(k, v, "at most " + std::to_string(max) + unit);
    e = EnvTime {static_cast<int>(n), unit == "ms"};
    return true;
  };
  for (std::size_t i = 1; i < parts.size(); ++i) {
    const std::string& p = parts[i];
    const std::size_t eq = p.find('=');
    if (eq == std::string::npos || eq < 1) {
      why = std::string(kTurdVersion) + " line: '" + p + "' is not in key=value form";
      return false;
    }
    const std::string k = lower(trim(p.substr(0, eq))), v = trim(p.substr(eq + 1));
    if (!seen.insert(k).second) {
      why = std::string(kTurdVersion) + " line: '" + k + "' is written twice";
      return false;
    }
    if (k == "name") I.name = unesc(v);
    else if (k == "video") I.video = unesc(v);
    else if (k == "plugin") I.plugin = unesc(v);
    else if (k == "pstate") I.pluginState = unesc(v);
    else if (k == "start" || k == "end" || k == "hit" || k == "ls" || k == "le") {
      double t = 0.0;
      if (!parseTime(v, t)) return bad(k, v, "seconds, e.g. 1.250");
      if (k == "start") I.start = t;
      else if (k == "end") I.end = t;
      else if (k == "hit") I.hit = t;
      else if (k == "ls") { I.loopStart = t; haveLs = true; }
      else { I.loopEnd = t; haveLe = true; }
    } else if (k == "base") {
      const int n = parseNote(v);
      if (n < 0 || n > kTopNote) return bad(k, v, "C-0...B-7");
      I.baseNote = n;
    } else if (k == "fine") {
      std::string d = v;
      if (!d.empty() && (d[0] == '-' || d[0] == '+')) d = d.substr(1);
      if (!isDigits(d) || d.size() > 4) return bad(k, v, "-128-127, integer");
      const long n = std::strtol(v.c_str(), nullptr, 10);
      if (n < -128 || n > 127) return bad(k, v, "-128-127, integer");
      I.fine = static_cast<int>(n);
    } else if (k == "vol") {
      if (!parseHexMax(v, 64, I.vol)) return bad(k, v, "00-40");
    } else if (k == "rev") {
      if (!parseHexMax(v, 64, I.reverb)) return bad(k, v, "00-40");
    } else if (k == "a") {
      if (!env(k, v, I.a)) return false;
    } else if (k == "d") {
      if (!env(k, v, I.d)) return false;
    } else if (k == "r") {
      if (!env(k, v, I.r)) return false;
    } else if (k == "s") {
      // Two hex digits; files from before 2026-10-13 wrote 0-1 ("1", "0.4"),
      // which can never be mistaken for the hex form, read as what it meant.
      if (isHex(v, 2)) {
        if (!parseHexMax(v, 64, I.s)) return bad(k, v, "two hex digits 00-40");
      } else {
        double f = 0.0;
        const bool legacy = !v.empty() && v.size() <= 6 && (v[0] == '0' || v[0] == '1' || v[0] == '.') && parseTime(v[0] == '.' ? "0" + v : v, f) && f <= 1.0;
        if (!legacy) return bad(k, v, "two hex digits 00-40");
        I.s = static_cast<int>(std::lround(f * 64.0));
      }
    } else if (k == "loop") {
      if (v == "none" || v == "0") I.loop = LoopMode::None;
      else if (v == "forward" || v == "1") I.loop = LoopMode::Forward;
      else if (v == "pingpong") I.loop = LoopMode::PingPong;
      else return bad(k, v, "none, forward or pingpong");
    } else if (k == "av") {
      std::string d = v;
      if (!d.empty() && d[0] == '-') d = d.substr(1);
      if (!isDigits(d) || d.size() > 6) return bad(k, v, "milliseconds, integer");
      I.avOffsetMs = static_cast<int>(std::strtol(v.c_str(), nullptr, 10));
    } else if (k == "amp") {
      std::stringstream ss(v);
      std::string step;
      while (std::getline(ss, step, '|')) {
        step = trim(step);
        const std::size_t dash = step.find('-');
        const std::string a = dash == std::string::npos ? "" : step.substr(0, dash);
        const std::string b = dash == std::string::npos ? "" : step.substr(dash + 1);
        if (!isDigits(a) || !isDigits(b) || a.size() > 3 || b.size() > 3 || std::stoi(a) > kMaxAmp || std::stoi(b) > kMaxAmp) {
          return bad(k, v, "'" + step + "' must be start-end in percent, 0-200 each, e.g. 150-150 or 100-0");
        }
        I.amp.push_back(AmpStep {std::stoi(a), std::stoi(b)});
      }
    } else if (k == "focus") {
      std::stringstream ss(v);
      std::string key;
      while (std::getline(ss, key, '|')) {
        key = trim(key);
        const std::size_t colon = key.find(':'), comma = key.find(',');
        double t = 0, x = 0, y = 0;
        if (colon == std::string::npos || comma == std::string::npos || comma < colon ||
            !parseTime(key.substr(0, colon), t) || !parseTime(key.substr(colon + 1, comma - colon - 1), x) ||
            !parseTime(key.substr(comma + 1), y) || x > 1.0 || y > 1.0) {
          return bad(k, v, "'" + key + "' must be time:x,y with x and y 0-1, e.g. 1.250:0.300,0.450");
        }
        I.focus.push_back(FocusKey {t, x, y});
      }
    } else if (k == "src") {
      I.source = unesc(v);
    } else if (k == "tags") {
      std::stringstream ss(v);
      std::string t;
      while (std::getline(ss, t, '|')) I.tags.push_back(trim(t));
    } else {
      why = std::string(kTurdVersion) + " line: unknown field '" + k +
            "' (valid: name, video, start, end, hit, base, fine, vol, rev, a, d, s, r, loop, ls, le, av, amp, focus, src, tags)";
      return false;
    }
  }
  for (const char* req : {"name", "start", "end", "hit", "base"}) {
    if (!seen.count(req)) {
      why = std::string(kTurdVersion) + " line: field '" + req + "' is missing";
      return false;
    }
  }
  if (!haveLs) I.loopStart = I.hit;
  if (!haveLe) I.loopEnd = I.end;
  if (const std::string e = checkInstrument(I); !e.empty()) {
    why = std::string(kTurdVersion) + " line: " + e;
    return false;
  }
  out = I;
  return true;
}

inline std::string formatCell(const Cell& c) {
  std::string s = noteName(c.note == kNoNote ? -1 : c.note) + " ";
  s += c.inst ? hex2(c.inst) : std::string("..");
  s += " ";
  s += c.vol >= 0 ? hex2(c.vol) : std::string("..");
  s += " ";
  if (c.fx >= 0) {
    // Appended a piece at a time: GCC 12 at -O2 reads string&& + string&& as
    // an overlapping memcpy (-Werror=restrict), a false alarm that fails CI.
    s += fxLetter(c.fx);
    s += hex2(c.param);
  } else {
    s += "...";
  }
  return s;
}

// "C-4 01 40 S40" -> a cell. False with why.
inline bool parseCell(const std::string& text, Cell& out, std::string& why) {
  using namespace detail;
  std::vector<std::string> t;
  {
    std::stringstream ss(text);
    std::string w;
    while (ss >> w) t.push_back(upper(w));
  }
  if (t.size() != 4) {
    why = "a cell must have 4 fields (note instrument volume effect), found '" + trim(text) + "'";
    return false;
  }
  Cell c;
  if (t[0] == "...") c.note = kNoNote;
  else if (t[0] == "===") c.note = kKeyOff;
  else {
    c.note = parseNote(t[0]);
    if (c.note < 0) {
      why = "note '" + t[0] + "' is invalid (C-0...B-7, === or ...)";
      return false;
    }
  }
  if (t[1] == "..") c.inst = 0;
  else if (!isHex(t[1], 2) || t[1] == "00") {
    why = "instrument '" + t[1] + "' is invalid (01-FF or ..)";
    return false;
  } else c.inst = static_cast<int>(std::strtol(t[1].c_str(), nullptr, 16));
  if (t[2] == "..") c.vol = -1;
  else if (!isHex(t[2], 2)) {
    why = "volume '" + t[2] + "' is invalid (00-40 or ..)";
    return false;
  } else c.vol = static_cast<int>(std::strtol(t[2].c_str(), nullptr, 16));
  if (t[3] == "...") {
    c.fx = -1;
    c.param = 0;
  } else if (t[3].size() == 3 && std::isalnum(static_cast<unsigned char>(t[3][0])) && isHex(t[3].substr(1), 2)) {
    c.fx = fxIndex(t[3][0]);
    c.param = static_cast<int>(std::strtol(t[3].substr(1).c_str(), nullptr, 16));
  } else {
    why = "effect '" + t[3] + "' is invalid (e.g. A20 or ...)";
    return false;
  }
  out = c;
  return true;
}

inline std::string formatPatternRows(const Pattern& P) {
  std::string o;
  for (std::size_t r = 0; r < P.rows.size(); ++r) {
    // Appended piece by piece throughout: GCC 12 at -O2 reports a string
    // built from two temporaries as an overlapping copy (-Werror=restrict).
    o += hex2(static_cast<int>(r));
    o += " |";
    for (std::size_t ch = 0; ch < P.rows[r].size(); ++ch) {
      o += ch ? " | " : " ";
      o += formatCell(P.rows[r][ch]);
    }
    o += '\n';
  }
  return o;
}

// song.txt: the header, the channels and the instruments. videoName(n, I)
// says what each instrument's video= is written as (a path in a show, a name
// inside a .poop).
template <typename VideoName>
inline std::string formatSongHeader(const Song& S, VideoName videoName) {
  std::string L = std::string(kSongMagic) + "\n";
  L += "title=" + S.title + "\n";
  L += "bpm=" + std::to_string(S.bpm) + "\n";
  L += "speed=" + std::to_string(S.speed) + "\n";
  L += "rowsPerBeat=" + std::to_string(S.rowsPerBeat) + "\n";
  L += "channels=" + std::to_string(S.channels.size()) + "\n";
  L += "order=";
  for (std::size_t k = 0; k < S.order.size(); ++k) {
    if (k) L += ' ';
    L += hex2(S.order[k]);
  }
  L += "\n\n=== CHANNELS ===\n";
  for (std::size_t k = 0; k < S.channels.size(); ++k) {
    L += std::to_string(k + 1);
    L += ";name=";
    L += detail::esc(S.channels[k].name);
    L += ";pan=";
    L += hex2(S.channels[k].pan);
    L += '\n';
  }
  for (std::size_t k = 0; k < S.instruments.size(); ++k) {
    L += "\n=== INSTRUMENT ";
    L += hex2(static_cast<int>(k + 1));
    L += " ===\n";
    L += formatInstrument(S.instruments[k], videoName(static_cast<int>(k + 1), S.instruments[k]));
    L += '\n';
  }
  return L;
}

// THE MIX, a section of its own, and only for what is not as made: a song
// with no effects, faders or sends is written byte for byte as it always was.
//   CH 1;gain=-6.0;s1=20;fx=<the cue's own chain text>
//   SEND 1;name=Echo;gain=0.0;fx=...
//   MASTER;gain=-1.5;fx=...
inline std::string formatStrip(const Strip& s) {
  std::string o;
  if (s.db != 0.0) {
    char b[32];
    std::snprintf(b, sizeof(b), ";gain=%.1f", s.db);
    o += b;
  }
  for (std::size_t k = 0; k < s.sends.size(); ++k) {
    if (s.sends[k] == 0) continue;
    o += ";s";
    o += std::to_string(k + 1);
    o += '=';
    o += hex2(s.sends[k]);
  }
  if (!s.fx.empty()) {
    o += ";fx=";
    o += detail::esc(audiofx::serializeAudioEffects(s.fx));
  }
  return o;
}

inline std::string formatMix(const Song& S) {
  if (!S.mixed() && !S.pictured() && !S.linked()) return {};
  std::string o = "\n=== MIX ===\n";
  for (std::size_t k = 0; k < S.channels.size(); ++k) {
    if (S.channels[k].strip.plain() && S.channels[k].picture.empty() && S.channels[k].knobs.empty()) continue;
    o += "CH ";
    o += std::to_string(k + 1);
    o += formatStrip(S.channels[k].strip);
    if (!S.channels[k].picture.empty()) {
      o += ";pic=";
      o += detail::esc(effects::serializeCueEffects(S.channels[k].picture));
    }
    for (std::size_t i = 0; i < S.channels[k].knobs.size(); ++i) {
      const KnobLink& link = S.channels[k].knobs[i];
      o += i ? "," : ";knobs=";
      o += std::string(1, link.letter) + ":" + knobTarget(link);
    }
    o += '\n';
  }
  for (std::size_t k = 0; k < S.sends.size(); ++k) {
    o += "SEND ";
    o += std::to_string(k + 1);
    o += ";name=";
    o += detail::esc(S.sends[k].name);
    o += formatStrip(S.sends[k].strip);
    o += '\n';
  }
  if (!S.master.plain()) {
    o += "MASTER";
    o += formatStrip(S.master);
    o += '\n';
  }
  return o;
}

// The whole song as ONE text: song.txt, the mix when there is one, then each
// pattern in its own "=== PATTERN NN ===" section. What the show file keeps.
inline std::string formatSong(const Song& S) {
  std::string o = formatSongHeader(S, [](int, const Instrument& I) { return I.video; });
  o += formatMix(S);
  for (std::size_t p = 0; p < S.patterns.size(); ++p) {
    o += "\n=== PATTERN ";
    o += hex2(static_cast<int>(p));
    o += " ===\n";
    o += formatPatternRows(S.patterns[p]);
  }
  return o;
}

// Errors carry "file:line  what" as PoopTracker writes them.
struct ParseResult {
  Song song;
  std::vector<std::string> errors;
  bool ok() const { return errors.empty(); }
};

namespace detail {
inline std::vector<std::string> splitLines(const std::string& text) {
  std::vector<std::string> lines;
  std::string cur;
  for (char c : text) {
    if (c == '\n') {
      if (!cur.empty() && cur.back() == '\r') cur.pop_back();
      lines.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) {
    if (cur.back() == '\r') cur.pop_back();
    lines.push_back(cur);
  }
  if (!lines.empty() && lines[0].size() >= 3 && static_cast<unsigned char>(lines[0][0]) == 0xEF &&
      static_cast<unsigned char>(lines[0][1]) == 0xBB && static_cast<unsigned char>(lines[0][2]) == 0xBF) {
    lines[0] = lines[0].substr(3);
  }
  return lines;
}

inline void parsePatternLines(const std::vector<std::string>& rowsTxt, std::size_t firstLine, const std::string& file,
                              int nCh, Pattern& P, std::vector<std::string>& errors) {
  auto err = [&](std::size_t ln, const std::string& msg) {
    errors.push_back(file + (ln ? ":" + std::to_string(ln) : std::string()) + "  " + msg);
  };
  std::vector<std::string> lines = rowsTxt;
  while (!lines.empty() && trim(lines.back()).empty()) lines.pop_back();
  for (std::size_t ri = 0; ri < lines.size(); ++ri) {
    const std::string& L = lines[ri];
    const std::size_t ln = firstLine + ri;
    const std::size_t bar = L.find('|');
    const std::string num = bar == std::string::npos ? "" : trim(L.substr(0, bar));
    if (bar == std::string::npos || !isHex(num, 2)) {
      err(ln, "a row must look like 'NN | cell | cell ...'");
      continue;
    }
    if (static_cast<std::size_t>(std::strtol(num.c_str(), nullptr, 16)) != ri) {
      err(ln, "row number must be " + hex2(static_cast<int>(ri)) + " (found " + upper(num) + ")");
    }
    std::vector<std::string> cells;
    {
      std::string rest = L.substr(bar + 1), cur;
      for (char c : rest) {
        if (c == '|') {
          cells.push_back(cur);
          cur.clear();
        } else {
          cur += c;
        }
      }
      cells.push_back(cur);
    }
    if (nCh > 0 && static_cast<int>(cells.size()) != nCh) {
      err(ln, "must have " + std::to_string(nCh) + " channels (channels=" + std::to_string(nCh) + "), found " +
                  std::to_string(cells.size()));
      continue;
    }
    std::vector<Cell> row;
    for (std::size_t ch = 0; ch < cells.size(); ++ch) {
      Cell c;
      std::string why;
      if (!parseCell(cells[ch], c, why)) {
        err(ln, "channel " + std::to_string(ch + 1) + ": " + why);
        c = Cell {};
      }
      row.push_back(c);
    }
    P.rows.push_back(row);
  }
  if (P.rows.empty() || P.rows.size() > static_cast<std::size_t>(kMaxRows)) {
    err(0, "pattern length '" + std::to_string(P.rows.size()) + "' is invalid (1-256 rows)");
  }
}
}  // namespace detail

// One line of the MIX section, into the song as read so far. False with why.
inline bool parseMixLine(const std::string& L, std::map<int, Channel>& channels, std::map<int, SendTrack>& sends,
                         Strip& master, bool& masterSeen, std::string& why) {
  using namespace detail;
  std::vector<std::string> parts;
  {
    std::stringstream ss(L);
    std::string part;
    while (std::getline(ss, part, ';')) parts.push_back(trim(part));
  }
  const std::string who = parts.empty() ? std::string() : upper(parts[0]);
  SendTrack read;
  Strip& s = read.strip;
  std::vector<effects::CueEffect> picture;
  Channel linked;
  for (std::size_t i = 1; i < parts.size(); ++i) {
    const std::size_t q = parts[i].find('=');
    const std::string key = q == std::string::npos ? "" : trim(parts[i].substr(0, q));
    const std::string val = q == std::string::npos ? "" : trim(parts[i].substr(q + 1));
    if (key == "gain") {
      char* end = nullptr;
      s.db = deckboy::core::utils::finiteStrtod(val.c_str(), &end);
      if (val.empty() || !end || *end) {
        why = "gain '" + val + "' is invalid (-60 to 12 dB)";
        return false;
      }
    } else if (key.size() == 2 && key[0] == 's' && key[1] >= '1' && key[1] < '1' + kMaxSends) {
      if (!isHex(val, 2)) {
        why = "send '" + val + "' is invalid (range 00-40)";
        return false;
      }
      s.sends[static_cast<std::size_t>(key[1] - '1')] = static_cast<int>(std::strtol(val.c_str(), nullptr, 16));
    } else if (key == "fx") {
      s.fx = audiofx::parseAudioEffects(unesc(val));
    } else if (key == "pic" && who.rfind("CH ", 0) == 0) {
      picture = effects::parseCueEffects(unesc(val));
      if (picture.size() > static_cast<std::size_t>(kMaxPictureFx)) {
        why = "at most " + std::to_string(kMaxPictureFx) + " picture effects on a channel";
        return false;
      }
    } else if (key == "knobs" && who.rfind("CH ", 0) == 0) {
      std::stringstream links(val);
      std::string one;
      while (std::getline(links, one, ',')) {
        KnobLink k;
        one = trim(one);
        const char letter = one.empty() ? '?' : static_cast<char>(std::toupper(static_cast<unsigned char>(one[0])));
        if (one.size() < 3 || one[1] != ':' || knobLetterIndex(fxIndex(letter)) < 0 || !parseKnobTarget(one.substr(2), k)) {
          why = "knob '" + one + "' is invalid (a letter of J M N U V W Y Z, then its knob: J:fx1.amount)";
          return false;
        }
        setKnob(linked, letter, &k);
      }
    } else if (key == "name") {
      read.name = unesc(val);
    } else if (!parts[i].empty()) {
      why = "'" + parts[i] + "' is invalid (fields: gain, s1-s4, fx, pic and knobs for a channel, and name for a send)";
      return false;
    }
  }
  if (const std::string e = checkStrip(s); !e.empty()) {
    why = e;
    return false;
  }
  if (who == "MASTER") {
    if (masterSeen) {
      why = "MASTER is written twice";
      return false;
    }
    masterSeen = true;
    master = s;
    return true;
  }
  const bool send = who.rfind("SEND ", 0) == 0;
  const std::string num = send ? trim(who.substr(5)) : who.rfind("CH ", 0) == 0 ? trim(who.substr(3)) : std::string();
  const int n = isDigits(num) && num.size() < 3 ? std::atoi(num.c_str()) : 0;
  if (n < 1 || n > (send ? kMaxSends : kMaxChannels)) {
    why = "a mix line must start with CH 1-10, SEND 1-4 or MASTER";
    return false;
  }
  if (send ? sends.count(n) : channels.count(n)) {
    why = who + " is written twice";
    return false;
  }
  if (send) sends[n] = read;
  else {
    channels[n].strip = s;
    channels[n].picture = std::move(picture);
    channels[n].knobs = std::move(linked.knobs);
  }
  return true;
}

// song.txt (with or without PATTERN sections) back to a song. extraPatterns:
// patterns that came as their own files (a .poop's patterns/NN.txt), each
// with its file name, read after song.txt.
inline ParseResult parseSong(const std::string& text, const std::string& file = "song.txt",
                             const std::map<int, std::pair<std::string, std::string>>& extraPatterns = {}) {
  using namespace detail;
  ParseResult R;
  auto err = [&](const std::string& f, std::size_t ln, const std::string& msg) {
    R.errors.push_back(f + (ln ? ":" + std::to_string(ln) : std::string()) + "  " + msg);
  };
  const std::vector<std::string> lines = splitLines(text);
  if (lines.empty() || trim(lines[0]) != kSongMagic) {
    const std::string first = lines.empty() ? "" : trim(lines[0]);
    err(file, 1, first.rfind("POOPTRACKER SONG ", 0) == 0 ? "format version '" + first.substr(17) + "' is not supported (this tracker: 1)"
                                                          : std::string("the first line must be '") + kSongMagic + "'");
    return R;
  }
  std::map<std::string, std::pair<std::string, std::size_t>> head;
  std::map<int, Channel> channels;
  std::map<int, std::size_t> chSeen;
  std::vector<std::pair<Instrument, bool>> insts;
  std::map<int, std::pair<std::vector<std::string>, std::size_t>> patternText;
  enum class Sec { None, Channels, Instrument, Pattern, Mix, Skip } sec = Sec::None;
  std::map<int, Channel> mixChannels;
  std::map<int, SendTrack> mixSends;
  Strip mixMaster;
  bool masterSeen = false;
  std::size_t mixLine = 0;
  std::string instNum;
  std::size_t instLine = 0;
  bool instDone = false;
  int patNum = -1;
  auto closeInstrument = [&] {
    if (sec == Sec::Instrument && !instDone) {
      err(file, instLine, "INSTRUMENT " + instNum + " section has no TURD1 line");
      insts.emplace_back(Instrument {}, false);
    }
  };
  for (std::size_t i = 1; i < lines.size(); ++i) {
    const std::string L = trim(lines[i]);
    const std::size_t ln = i + 1;
    if (sec == Sec::Pattern) {
      if (L.size() >= 6 && L.rfind("===", 0) == 0 && L.compare(L.size() - 3, 3, "===") == 0) {
        // a new section ends the pattern: fall through to the section header below
      } else {
        patternText[patNum].first.push_back(lines[i]);
        continue;
      }
    }
    if (L.empty()) continue;
    if (L.size() >= 6 && L.rfind("===", 0) == 0 && L.compare(L.size() - 3, 3, "===") == 0) {
      const std::string name = upper(trim(L.substr(3, L.size() - 6)));
      closeInstrument();
      if (name == "CHANNELS") {
        sec = Sec::Channels;
      } else if (name == "MIX") {
        sec = Sec::Mix;
        mixLine = ln;
      } else if (name.rfind("INSTRUMENT ", 0) == 0 && isHex(trim(name.substr(11)), 2)) {
        const std::string want = hex2(static_cast<int>(insts.size() + 1));
        instNum = trim(name.substr(11));
        if (instNum != want) err(file, ln, "expected INSTRUMENT " + want + ", found " + instNum + " (instruments must start at 01 and have no gaps)");
        sec = Sec::Instrument;
        instLine = ln;
        instDone = false;
      } else if (name.rfind("PATTERN ", 0) == 0 && isHex(trim(name.substr(8)), 2)) {
        patNum = static_cast<int>(std::strtol(trim(name.substr(8)).c_str(), nullptr, 16));
        if (patternText.count(patNum)) err(file, ln, "PATTERN " + hex2(patNum) + " is written twice");
        patternText[patNum] = {{}, ln + 1};
        sec = Sec::Pattern;
      } else {
        err(file, ln, "unknown section '" + trim(L.substr(3, L.size() - 6)) + "' (valid: CHANNELS, INSTRUMENT NN, MIX, PATTERN NN)");
        sec = Sec::Skip;
      }
      continue;
    }
    if (sec == Sec::None) {
      const std::size_t k = L.find('=');
      if (k == std::string::npos || k < 1) {
        err(file, ln, "'" + L + "' is not in key=value form");
        continue;
      }
      const std::string key = trim(L.substr(0, k)), val = trim(L.substr(k + 1));
      static const std::set<std::string> keys {"title", "bpm", "speed", "rowsPerBeat", "channels", "order"};
      if (!keys.count(key)) {
        err(file, ln, "unknown field '" + key + "' (valid: title, bpm, speed, rowsPerBeat, channels, order)");
        continue;
      }
      if (head.count(key)) {
        err(file, ln, "'" + key + "' is written twice");
        continue;
      }
      head[key] = {val, ln};
    } else if (sec == Sec::Channels) {
      const std::size_t semi = L.find(';');
      const std::string numText = semi == std::string::npos ? "" : trim(L.substr(0, semi));
      if (!isDigits(numText)) {
        err(file, ln, "a channel line must look like 'N;name=...;pan=...'");
        continue;
      }
      const int n = std::atoi(numText.c_str());
      Channel c;
      bool okLine = true;
      std::stringstream ss(L.substr(semi + 1));
      std::string part;
      while (std::getline(ss, part, ';')) {
        part = trim(part);
        if (part.empty()) continue;
        const std::size_t q = part.find('=');
        const std::string key = q == std::string::npos ? "" : trim(part.substr(0, q)), val = q == std::string::npos ? "" : trim(part.substr(q + 1));
        if (key == "name") c.name = unesc(val);
        else if (key == "pan" && isHex(val, 2)) c.pan = static_cast<int>(std::strtol(val.c_str(), nullptr, 16));
        else if (key == "pan") {
          err(file, ln, "channel " + std::to_string(n) + ": pan '" + val + "' is invalid (00 left - 80 center - FF right)");
          okLine = false;
        } else {
          err(file, ln, "channel " + std::to_string(n) + ": '" + part + "' is invalid (fields: name, pan)");
          okLine = false;
        }
      }
      if (!okLine) continue;
      if (c.name.size() > 16) err(file, ln, "channel " + std::to_string(n) + ": channel name must be at most 16 characters, on one line");
      else if (chSeen.count(n)) err(file, ln, "channel " + std::to_string(n) + " is written twice");
      else {
        chSeen[n] = ln;
        channels[n] = c;
      }
    } else if (sec == Sec::Mix) {
      std::string why;
      if (!parseMixLine(L, mixChannels, mixSends, mixMaster, masterSeen, why)) err(file, ln, "mix: " + why);
    } else if (sec == Sec::Instrument) {
      if (instDone) {
        err(file, ln, "INSTRUMENT " + instNum + " section must have exactly one line");
        continue;
      }
      instDone = true;
      Instrument I;
      std::string why;
      if (!parseInstrument(L, I, why)) {
        err(file, ln, why);
        insts.emplace_back(Instrument {}, false);
      } else {
        if (I.video.empty() && I.plugin.empty()) err(file, ln, "instrument " + instNum + ": field 'video' is missing");
        insts.emplace_back(I, true);
      }
    }
  }
  closeInstrument();

  Song& S = R.song;
  S.title = head.count("title") ? head["title"].first : "";
  for (const char* k : {"bpm", "speed", "rowsPerBeat", "channels", "order"}) {
    if (!head.count(k)) err(file, 0, std::string("line '") + k + "=' is missing");
  }
  int nCh = -1;
  for (const char* k : {"bpm", "speed", "rowsPerBeat", "channels"}) {
    if (!head.count(k)) continue;
    const auto& [val, ln] = head[k];
    if (!isDigits(val) || val.size() > 6) {
      err(file, ln, std::string(k) + " '" + val + "' is not a number");
      continue;
    }
    const int n = std::atoi(val.c_str());
    if (std::string(k) == "bpm") S.bpm = n;
    else if (std::string(k) == "speed") S.speed = n;
    else if (std::string(k) == "rowsPerBeat") S.rowsPerBeat = n;
    else nCh = n;
  }
  if (S.title.size() > 64) err(file, head["title"].second, "title must be at most 64 characters, on one line");
  if (S.bpm < 32 || S.bpm > 255) err(file, head.count("bpm") ? head["bpm"].second : 0, "BPM '" + std::to_string(S.bpm) + "' is invalid (32-255)");
  if (S.speed < 1 || S.speed > 31) err(file, head.count("speed") ? head["speed"].second : 0, "speed '" + std::to_string(S.speed) + "' is invalid (1-31)");
  if (S.rowsPerBeat < 1 || S.rowsPerBeat > 32) err(file, head.count("rowsPerBeat") ? head["rowsPerBeat"].second : 0, "rowsPerBeat '" + std::to_string(S.rowsPerBeat) + "' is invalid (1-32)");
  if (nCh != -1 && (nCh < 1 || nCh > kMaxChannels)) {
    err(file, head["channels"].second, "channels=" + std::to_string(nCh) + " is invalid (1-10)");
    nCh = -1;
  }
  if (nCh > 0) {
    for (const auto& [n, ln] : chSeen) {
      if (n > nCh || n < 1) err(file, ln, "there is no channel " + std::to_string(n) + " (channels=" + std::to_string(nCh) + ": 1-" + std::to_string(nCh) + ")");
    }
  }
  S.channels.assign(static_cast<std::size_t>(std::max(0, nCh)), Channel {});
  for (const auto& [n, c] : channels) {
    if (n >= 1 && n <= nCh) S.channels[static_cast<std::size_t>(n - 1)] = c;
  }
  for (const auto& [n, mix] : mixChannels) {
    if (n <= S.channelCount()) {
      S.channels[static_cast<std::size_t>(n - 1)].strip = mix.strip;
      S.channels[static_cast<std::size_t>(n - 1)].picture = mix.picture;
      S.channels[static_cast<std::size_t>(n - 1)].knobs = mix.knobs;
    }
    else err(file, mixLine, "mix: there is no channel " + std::to_string(n));
  }
  for (const auto& [n, send] : mixSends) {
    if (n == static_cast<int>(S.sends.size()) + 1) S.sends.push_back(send);
    else err(file, mixLine, "mix: sends must start at 1 and have no gaps");
  }
  S.master = mixMaster;
  for (const auto& [I, ok] : insts) S.instruments.push_back(I);

  // Patterns: the PATTERN sections of this text, then any given as files.
  std::map<int, Pattern> pats;
  for (const auto& [n, body] : patternText) {
    Pattern P;
    detail::parsePatternLines(body.first, body.second, file, nCh, P, R.errors);
    pats[n] = P;
  }
  for (const auto& [n, named] : extraPatterns) {
    if (pats.count(n)) {
      err(named.first, 0, "pattern " + hex2(n) + " is written twice");
      continue;
    }
    Pattern P;
    detail::parsePatternLines(detail::splitLines(named.second), 1, named.first, nCh, P, R.errors);
    pats[n] = P;
  }
  if (pats.empty()) err("patterns/", 0, "there are no patterns (patterns/00.txt must exist)");
  int expect = 0;
  for (const auto& [n, P] : pats) {
    if (n != expect) {
      err("patterns/" + hex2(expect) + ".txt", 0, "file is missing (patterns must start at 00 and have no gaps; " + hex2(n) + " exists)");
      break;
    }
    S.patterns.push_back(P);
    ++expect;
  }
  const int nInst = static_cast<int>(S.instruments.size());
  for (std::size_t p = 0; p < S.patterns.size(); ++p) {
    for (std::size_t r = 0; r < S.patterns[p].rows.size(); ++r) {
      for (std::size_t ch = 0; ch < S.patterns[p].rows[r].size(); ++ch) {
        const std::string e = checkCell(S.patterns[p].rows[r][ch], nInst);
        if (!e.empty()) {
          err("pattern " + hex2(static_cast<int>(p)), r + 1, "channel " + std::to_string(ch + 1) + ": " + e);
          S.patterns[p].rows[r][ch] = Cell {};
        }
      }
    }
  }
  if (head.count("order")) {
    const auto& [val, ln] = head["order"];
    std::stringstream ss(val);
    std::string tok;
    std::vector<int> order;
    bool okOrder = true;
    while (ss >> tok) {
      if (!isHex(tok, 2)) {
        okOrder = false;
        break;
      }
      order.push_back(static_cast<int>(std::strtol(tok.c_str(), nullptr, 16)));
    }
    if (!okOrder) {
      err(file, ln, "order '" + val + "' is invalid (hex pattern numbers, e.g. 00 01 00 02)");
    } else {
      S.order = order;
      if (const std::string e = checkOrder(S.order, static_cast<int>(S.patterns.size())); !e.empty()) err(file, ln, e);
    }
  }
  return R;
}

}  // namespace deckboy::music
