// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// music_engine.hpp -- PLAYS THE TRACKER'S MUSIC MODE (core/music_tracker.hpp):
// rows into voices, voices into sound, and the same voices into the picture.
// SDL-free and thread-free: whoever owns it calls render() for sound and
// compose() for a picture, so the desk's own preview, a deck carrying the
// "tracker" source and an offline render all run the same code, and the
// CTest (tools/music_tracker_check.cpp) plays songs with no device at all.
//
// THE SHAPE IS POOPTRACKER'S PLAYER (src/engine/player.js, voice.js; WTFPL),
// moved from Web Audio's scheduled automation onto a sample clock:
//   * rows are scheduled AHEAD of the sound by a little more than the longest
//     pre-roll, so a clip whose hit is not at its start can start early and
//     still hit exactly on its row -- but only in free time, never before the
//     channel's previous note has gone silent;
//   * a voice is a piecewise-linear POSITION (segments of rate) and a
//     piecewise-linear GAIN (envelope x volume), and the sound and the
//     picture both read those same two functions, so they cannot drift;
//   * a voice's envelope is in seconds, fixed when it starts, at that
//     moment's tempo.
// Nothing here allocates on a hot path that a slow machine would notice: a
// voice is a few small vectors, pruned as the clock passes them.
#pragma once

#include "core/music_mixer.hpp"
#include "core/music_tracker.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <vector>

namespace deckboy::music {

// -- WHAT AN INSTRUMENT PLAYS -------------------------------------------------

// The instrument's sound: its REGION only, stereo interleaved floats, already
// normalised and amplified (amp steps), at the engine's rate.
struct Sound {
  int rate = 48000;
  std::vector<float> pcm;
  std::size_t frames() const { return pcm.size() / 2; }
  double seconds() const { return rate > 0 ? static_cast<double>(frames()) / rate : 0.0; }
};

// The instrument's picture: frames of the file at a reduced size, each with
// its time on the FILE's timeline, sorted.
struct Picture {
  struct Frame {
    double t = 0.0;
    int w = 0;
    int h = 0;
    std::vector<std::uint8_t> rgba;
  };
  std::vector<Frame> frames;
  // The frame showing at file time t: the last one at or before it.
  // The index of the frame at(t) returns, or -1.
  int indexAt(double t) const {
    if (frames.empty()) return -1;
    auto it = std::upper_bound(frames.begin(), frames.end(), t, [](double v, const Frame& f) { return v < f.t; });
    return it == frames.begin() ? 0 : static_cast<int>(it - frames.begin()) - 1;
  }
  const Frame* at(double t) const {
    if (frames.empty()) return nullptr;
    auto it = std::upper_bound(frames.begin(), frames.end(), t, [](double v, const Frame& f) { return v < f.t; });
    if (it == frames.begin()) return &frames.front();
    return &*(it - 1);
  }
};

struct InstrumentMedia {
  std::shared_ptr<const Sound> sound;
  std::shared_ptr<const Picture> picture;
};

// WHAT ONE MOMENT OF THE SONG LOOKS LIKE, as a list of things to draw: the
// CPU rasters it (Engine::compose, rasterDrawList) and an output's graphics
// card draws the same list with its renderer (gpu_effects.cpp), so the two
// pictures are one picture. Clip frames are held by their Picture, shared:
// a list stays valid on another thread after the voice that made it is gone.
struct TileDraw {
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;          // the tile on the frame, clipped to it
  // A CLIP'S FRAME: picture->frames[frame], its part (sx, sy, sw, sh)
  // stretched over (dx, dy, dw, dh) -- which may overhang the tile, cut to it.
  std::shared_ptr<const Picture> picture;
  int frame = -1;
  double sx = 0, sy = 0, sw = 0, sh = 0;
  double dx = 0, dy = 0, dw = 0, dh = 0;
  double bright = 1.0;                         // the frame's colour times this
  // A SOUND WITH NO PICTURE: the tile washed in its colour, and one bar per
  // column of the waveform (x, top, bottom), barW wide.
  std::uint32_t colour = 0;
  double wash = 0.0;
  double barAlpha = 0.0;
  int barW = 1;
  std::vector<std::int32_t> bars;              // x, top, bottom; x, top, bottom; ...
  double invert = 0.0;                         // Ixx
  double dark = 0.0;                           // a muted channel dimmed
  std::uint32_t accent = 0;                    // the hit flash's border
  double borderAlpha = 0.0;
  int borderW = 0;
  // THE CHANNEL'S PICTURE EFFECTS, their oscillators already read for this
  // moment. The tile as far as `invert` goes through them; a muted channel's
  // dimming and the hit flash's border are drawn over what comes out.
  std::shared_ptr<const std::vector<effects::CueEffect>> effects;
  int channel = 0;
  std::vector<float> trace;                    // its sound just now, for an effect that draws with it
};

struct DrawList {
  int w = 0, h = 0;
  double seconds = 0.0;                        // the moment, on the song's clock
  double pixelScale = 1.0;                     // this frame's pixels per pixel of a 1080 x 1920 one
  std::vector<TileDraw> tiles;
};

// WHAT A CHANNEL'S EFFECTS REMEMBER from one picture to the next (feedback, a
// slow phosphor), for ONE viewer: the desk's little picture, an output, a
// render. Two viewers sharing one would each step it, and both run fast.
struct PictureMemory {
  struct Channel {
    int w = 0, h = 0;
    std::vector<effects::CueEffectKind> kinds;
    std::vector<std::vector<std::uint8_t>> state;
    std::uint64_t frame = 0;
    bool any = false;
    std::vector<std::uint8_t> pixels;          // the tile being worked on, kept to save making it again
  };
  std::map<int, Channel> channels;
};
inline void rasterDrawList(const DrawList& L, std::uint8_t* rgba, int stride, PictureMemory* memory = nullptr);

// FT2's sample editor Volume: a gain from a% at the start to b% at the end,
// clipped at full scale after each step (so 200-200 distorts, as in FT2).
inline void amplify(std::vector<float>& pcm, const std::vector<AmpStep>& steps) {
  const std::size_t n = pcm.size() / 2;
  for (const AmpStep& s : steps) {
    const double k = (s.b - s.a) / 100.0 / std::max<double>(1.0, static_cast<double>(n) - 1.0);
    for (std::size_t i = 0; i < n; ++i) {
      const double g = s.a / 100.0 + k * static_cast<double>(i);
      for (int c = 0; c < 2; ++c) {
        float& v = pcm[i * 2 + static_cast<std::size_t>(c)];
        v = static_cast<float>(std::clamp(v * g, -1.0, 1.0));
      }
    }
  }
}

// Every file is peak-normalised as it loads (the file itself is untouched):
// quiet phone recordings come up to the same level. -1 dBFS, at most +24 dB.
inline double normalisePeak(std::vector<float>& pcm) {
  float peak = 0.0f;
  for (float v : pcm) peak = std::max(peak, std::fabs(v));
  if (peak <= 0.0f) return 1.0;
  const double g = std::min(0.891 / peak, 15.85);
  for (float& v : pcm) v = static_cast<float>(v * g);
  return g;
}

// Where the sound hits: the largest jump in short-window energy, refined to
// the first sample over 30% of that window's peak. Seconds into `pcm`.
inline double detectHit(const std::vector<float>& pcm, int rate) {
  const std::size_t n = pcm.size() / 2;
  const std::size_t win = static_cast<std::size_t>(std::max(1, rate / 100));
  std::vector<double> e;
  for (std::size_t i = 0; i + win <= n; i += win) {
    double s = 0.0;
    for (std::size_t j = i; j < i + win; ++j) {
      const double m = 0.5 * (pcm[j * 2] + pcm[j * 2 + 1]);
      s += m * m;
    }
    e.push_back(std::sqrt(s / static_cast<double>(win)));
  }
  double best = 0.0;
  std::size_t bk = 0;
  for (std::size_t k = 1; k < e.size(); ++k) {
    const double prev = std::max(e[k - 1], k > 2 ? (e[k - 2] + e[k - 3]) / 2.0 : 0.0);
    const double f = e[k] - prev;
    if (f > best) {
      best = f;
      bk = k;
    }
  }
  const std::size_t i0 = bk > 0 ? (bk - 1) * win : 0, i1 = std::min(n, (bk + 1) * win);
  double pk = 0.0;
  for (std::size_t j = i0; j < i1; ++j) pk = std::max(pk, std::fabs(0.5 * (pcm[j * 2] + pcm[j * 2 + 1])));
  for (std::size_t j = i0; j < i1; ++j) {
    if (std::fabs(0.5 * (pcm[j * 2] + pcm[j * 2 + 1])) > pk * 0.3) return static_cast<double>(j) / rate;
  }
  return static_cast<double>(bk * win) / rate;
}

// The pitch of a sound in Hz (YIN on 30 ms windows over the 2 s after `from`,
// the median of the windows that have one), or 0 when it has none clear
// enough: a drum, noise, silence.
inline double detectPitch(const std::vector<float>& pcm, int rate, double from = 0.0) {
  const std::size_t n = pcm.size() / 2;
  std::vector<float> d(n);
  for (std::size_t i = 0; i < n; ++i) d[i] = 0.5f * (pcm[i * 2] + pcm[i * 2 + 1]);
  const std::size_t W = static_cast<std::size_t>(rate * 0.03), minLag = static_cast<std::size_t>(rate / 1500),
                    maxLag = static_cast<std::size_t>(std::ceil(rate / 50.0)), hop = static_cast<std::size_t>(rate * 0.02);
  const std::size_t i1 = std::min(n, static_cast<std::size_t>((from + 2.0) * rate));
  float peak = 0.0f;
  for (float v : d) peak = std::max(peak, std::fabs(v));
  std::vector<double> dd(maxLag + 2);
  std::vector<double> found;
  const std::size_t last = std::min(n, i1 + W + maxLag + 1);
  for (std::size_t i0 = static_cast<std::size_t>(from * rate); i0 + W + maxLag + 1 <= last; i0 += hop) {
    double e = 0.0;
    for (std::size_t i = i0; i < i0 + W; ++i) e += static_cast<double>(d[i]) * d[i];
    if (std::sqrt(e / static_cast<double>(W)) < peak * 0.05) continue;
    double sum = 0.0;
    dd[0] = 1.0;
    for (std::size_t tau = 1; tau <= maxLag + 1; ++tau) {
      double s = 0.0;
      for (std::size_t i = i0; i < i0 + W; ++i) {
        const double q = static_cast<double>(d[i]) - d[i + tau];
        s += q * q;
      }
      sum += s;
      dd[tau] = sum > 0.0 ? s * static_cast<double>(tau) / sum : 1.0;
    }
    long tau = -1;
    for (std::size_t t = std::max<std::size_t>(1, minLag); t <= maxLag; ++t) {
      if (dd[t] < 0.15) {
        while (t < maxLag && dd[t + 1] < dd[t]) ++t;
        tau = static_cast<long>(t);
        break;
      }
    }
    if (tau < 1) continue;
    const double a = dd[static_cast<std::size_t>(tau - 1)], b = dd[static_cast<std::size_t>(tau)], c = dd[static_cast<std::size_t>(tau + 1)];
    const double den = a - 2 * b + c;
    found.push_back(rate / (den != 0.0 ? static_cast<double>(tau) + (a - c) / (2 * den) : static_cast<double>(tau)));
  }
  if (found.size() < 3) return 0.0;
  std::sort(found.begin(), found.end());
  return found[found.size() / 2];
}

// A pitch in Hz to the base note and finetune that play the clip as itself
// (A-4 = 440 Hz = note 57). False outside C-0...B-7.
inline bool tuneFor(double hz, int& baseNote, int& fine) {
  if (!(hz > 0.0)) return false;
  const double n = 57.0 + 12.0 * std::log2(hz / 440.0);
  const int b = static_cast<int>(std::lround(n));
  if (b < 0 || b > kTopNote) return false;
  baseNote = b;
  fine = static_cast<int>(std::lround((n - b) * 128.0));
  return true;
}

// Fit (Renoise's beat sync): the base note and finetune that make `len`
// seconds last exactly `rows` rows when played at C-4 (rows <= 0: the power
// of two nearest to how long it lasts now). False outside C-0...B-7.
inline bool fitFor(double len, int bpm, int speed, int& rows, int& baseNote, int& fine) {
  const double rowSec = speed * tickSeconds(bpm);
  if (!(len > 0.0) || !(rowSec > 0.0)) return false;
  if (rows <= 0) rows = 1 << std::max(0, static_cast<int>(std::lround(std::log2(len / rowSec))));
  const double n = 48.0 - 12.0 * std::log2(len / (rows * rowSec));
  const int b = static_cast<int>(std::lround(n));
  if (b < 0 || b > kTopNote) return false;
  baseNote = b;
  fine = static_cast<int>(std::lround((n - b) * 128.0));
  return true;
}

// Where the picture looks at file time t (0-1 across the frame), along the
// focus path; the middle without one.
inline FocusKey focusAt(const Instrument& I, double t) {
  const auto& K = I.focus;
  if (K.empty()) return FocusKey {t, 0.5, 0.5};
  if (t <= K.front().t) return K.front();
  for (std::size_t i = 1; i < K.size(); ++i) {
    if (t < K[i].t) {
      const FocusKey& a = K[i - 1];
      const FocusKey& b = K[i];
      const double f = (t - a.t) / (b.t - a.t);
      return FocusKey {t, a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f};
    }
  }
  return K.back();
}

// -- THE ENGINE ---------------------------------------------------------------

struct ComposeOptions {
  bool hitFlash = true;              // the tile's border flashes on every hit
  bool muteDark = true;              // a muted channel's tile is darkened
  std::uint32_t accent = 0xFFB000;   // the flash colour, 0xRRGGBB
  PictureMemory* memory = nullptr;   // this viewer's, for the effects that remember
};

class Engine {
 public:
  static constexpr double kNever = std::numeric_limits<double>::infinity();
  static constexpr int kPreviewChannelBase = 0;

  enum class Mode { Song, Pattern };

  struct RowAt {
    double t = 0.0;
    int pattern = 0;
    int order = 0;
    int row = 0;
  };

  using ComposeOptions = music::ComposeOptions;

  struct ChannelView {
    bool sounding = false;
    int inst = 0;
    int note = kNoNote;
    double gain = 0.0;   // envelope x volume, 0-1
    double lastHit = -kNever;
  };

  explicit Engine(int rate = 48000) : rate_(std::max(8000, rate)), mixer_(rate_) {}

  int rate() const { return rate_; }
  // Seconds of sound rendered so far: the engine's clock.
  double now() const { return now_; }
  // What the notes go through: chains, sends, the hall, the master. Its rig
  // is made from the song by whoever owns the plugins (makeRig).
  Mixer& mixer() { return mixer_; }
  const Mixer& mixer() const { return mixer_; }
  // An effect's tail, or a plugin's, still to be heard after the notes.
  bool ringing() const { return mixer_.ringing() || pluginsRinging_; }
  // How late the finished sound is for the plugins' look-ahead, in seconds:
  // what render() hands out now was played this long before now().
  double latencySeconds() const { return static_cast<double>(mixer_.latencyFrames()) / rate_; }

  // The song it plays, read every row (so an edit is heard on the next one).
  void setSong(const Song* song) { song_ = song; }
  // The engine's OWN copy of the song, for an engine that another thread
  // renders from (a deck): the editor changes its song whenever it likes, and
  // this copy changes only here, under whatever lock the caller holds for
  // render(). Copied only when it differs, so a song nobody edits costs one
  // comparison.
  void adoptSong(const Song& song) {
    if (song_ != &own_ || !(own_ == song)) {
      // A channel's pan turned in the mixer is heard now, not at the next
      // play: from there on the channel is where 8xx last put it, as before.
      for (std::size_t c = 0; song_ == &own_ && c < song.channels.size() && c < own_.channels.size() && c < P_.chans.size(); ++c) {
        if (song.channels[c].pan != own_.channels[c].pan) P_.chans[c].pan = song.channels[c].pan;
      }
      own_ = song;
      song_ = &own_;
    }
  }
  const Song* song() const { return song_; }

  // What instrument n (1-based) plays. A missing one plays nothing.
  void setMedia(int inst, InstrumentMedia media) {
    if (inst < 1) return;
    if (static_cast<int>(media_.size()) < inst) media_.resize(static_cast<std::size_t>(inst));
    media_[static_cast<std::size_t>(inst - 1)] = std::move(media);
  }
  void clearMedia() { media_.clear(); }
  const InstrumentMedia* media(int inst) const {
    return inst >= 1 && inst <= static_cast<int>(media_.size()) ? &media_[static_cast<std::size_t>(inst - 1)] : nullptr;
  }

  // -- TRANSPORT -------------------------------------------------------------

  // mode Song plays the order from position fromOrder; Pattern loops one
  // pattern (setLoopPattern, asked every row so it can change while it plays)
  // from row fromRow.
  void play(Mode mode, int fromOrder = 0, int fromRow = 0) {
    stop();
    if (!song_ || song_->patterns.empty()) return;
    P_ = Seq {};
    P_.mode = mode;
    P_.bpm = song_->bpm;
    P_.speed = song_->speed;
    P_.chans.assign(static_cast<std::size_t>(song_->channelCount()), Chan {});
    for (int ch = 0; ch < song_->channelCount(); ++ch) P_.chans[static_cast<std::size_t>(ch)].pan = song_->channels[static_cast<std::size_t>(ch)].pan;
    if (mode == Mode::Song && fromOrder > 0) skipTo(std::min(fromOrder, static_cast<int>(song_->order.size()) - 1));
    if (mode == Mode::Pattern) P_.row = std::max(0, fromRow);
    // room for the longest pre-roll, so even the very first note gets its wind-up
    P_.nextRowTime = now_ + 0.1 + maxPreroll() * 1.2;
    // started in the middle: the knobs stand where the rows before left them
    for (std::size_t ch = 0; ch < P_.chans.size() && ch < knobAt_.size(); ++ch) {
      for (std::size_t k = 0; k < kKnobLetterCount; ++k) {
        if (P_.chans[ch].knobs[k] >= 0) knobAt_[ch][k].push_back({now_, P_.chans[ch].knobs[k] / 255.0});
      }
    }
    playing_ = true;
    schedule();
  }

  // A render plays the song once: at the end of the order (or a jump back to
  // an earlier position) no new row starts, and the last notes ring out.
  void playOnce(bool on) { once_ = on; }

  void stop() {
    playing_ = false;
    uiQueue_.clear();
    for (auto& list : voices_) {
      for (Voice& v : list) v.cut(now_, 0.006);
    }
    for (auto& ev : visEv_) ev.clear();
    forgetKnobs();
  }
  // A new song: stopped, and nothing of the old one left to show. stop() lets
  // the last voices fade and keeps them, so a stopped page still shows the
  // last picture each channel played; after another song is opened that
  // picture belongs to a song that is gone.
  void forgetVoices() {
    stop();
    for (auto& list : voices_) list.clear();
  }

  // Silence now, no fade: a new song, or a reset.
  void kill() {
    playing_ = false;
    uiQueue_.clear();
    for (auto& list : voices_) list.clear();
    for (auto& ev : visEv_) ev.clear();
    forgetKnobs();
    cutDead_ = true;
  }

  // Where the pattern has channel ch's letter (0-7) at time t, 0-1, or -1 when
  // it has not touched it since the song began.
  double knobValue(int ch, int letter, double t) const {
    if (ch < 0 || ch >= kMaxChannels || letter < 0 || letter >= kKnobLetterCount) return -1.0;
    const auto& all = knobAt_[static_cast<std::size_t>(ch)][static_cast<std::size_t>(letter)];
    for (std::size_t i = all.size(); i-- > 0;) {
      if (all[i].t > t) continue;
      const double u = (t - all[i].t) / kKnobGlide;
      return u >= 1.0 || i == 0 ? all[i].v : all[i - 1].v + (all[i].v - all[i - 1].v) * u;
    }
    return -1.0;
  }
  // The knob was taken in hand: the pattern lets go of it until it turns it again.
  void releaseKnob(int ch, int letter) {
    if (ch >= 0 && ch < kMaxChannels && letter >= 0 && letter < kKnobLetterCount) knobAt_[static_cast<std::size_t>(ch)][static_cast<std::size_t>(letter)].clear();
  }

  bool playing() const { return playing_; }
  Mode mode() const { return P_.mode; }
  void setLoopPattern(int p) { loopPattern_ = std::max(0, p); }
  int loopPattern() const { return loopPattern_; }
  int currentBpm() const { return playing_ ? P_.bpm : (song_ ? song_->bpm : 125); }
  int currentSpeed() const { return playing_ ? P_.speed : (song_ ? song_->speed : 6); }
  // The tempo was edited: playback follows from the next row.
  void tempoChanged() {
    if (song_) {
      P_.bpm = song_->bpm;
      P_.speed = song_->speed;
    }
  }

  // The row that is heard at time t (for the cursor and the order list to
  // follow the sound, not the scheduler).
  bool rowAt(double t, RowAt& out) const {
    const RowAt* best = nullptr;
    for (const RowAt& r : uiQueue_) {
      if (r.t <= t) best = &r;
      else break;
    }
    if (!best) return false;
    out = *best;
    return true;
  }

  // -- MUTE ------------------------------------------------------------------
  void setMuted(int ch, bool m) {
    if (ch >= 0 && ch < kMaxChannels) muted_[static_cast<std::size_t>(ch)] = m;
  }
  bool muted(int ch) const { return ch >= 0 && ch < kMaxChannels && muted_[static_cast<std::size_t>(ch)]; }
  void clearMutes() { muted_.fill(false); }
  // FT2's scopes: only this channel heard; soloing the one already alone brings all back.
  void solo(int ch, int channels) {
    bool alone = true;
    for (int k = 0; k < channels; ++k) {
      if (muted(k) != (k != ch)) alone = false;
    }
    for (int k = 0; k < channels; ++k) setMuted(k, alone ? false : k != ch);
  }

  // -- LIVE NOTES (the keyboard) -----------------------------------------------
  // We can't see the future, so a key starts right AT the hit point (no
  // pre-roll); a new key on the same channel cuts the last.
  void previewNote(int inst, int ch, int note, bool fromStart = false) {
    if (ch < 0 || ch >= kMaxChannels || !song_) return;
    const Instrument* I = song_->instrument(inst);
    const InstrumentMedia* m = media(inst);
    if (!I || (I->plugin.empty() && (!m || !m->sound))) return;
    // A VSTi makes its own sound; the optional clip is only for its tile.
    static const InstrumentMedia none {};
    const InstrumentMedia& mm = m ? *m : none;
    const double t = now_ + 0.005;
    auto& list = voices_[static_cast<std::size_t>(ch)];
    if (preview_[static_cast<std::size_t>(ch)] >= 0) {
      for (Voice& v : list) {
        if (v.id == preview_[static_cast<std::size_t>(ch)]) v.cut(t, 0.006);
      }
    }
    Voice v = makeVoice(*I, inst, mm, ch, t, rateFor(*I, note), 1.0, 0x80, note, tickSeconds(currentBpm()),
                        fromStart ? 0.0 : hitPos(*I), -kNever);
    preview_[static_cast<std::size_t>(ch)] = v.id;
    addVoice(ch, std::move(v));
  }
  // The key was let go: the note releases (its envelope's R).
  void previewRelease(int ch) {
    if (ch < 0 || ch >= kMaxChannels) return;
    const int id = preview_[static_cast<std::size_t>(ch)];
    if (id < 0) return;
    for (Voice& v : voices_[static_cast<std::size_t>(ch)]) {
      if (v.id == id) v.letGo(now_ + 0.005);
    }
    preview_[static_cast<std::size_t>(ch)] = -1;
  }

  // -- SOUND -----------------------------------------------------------------
  // `frames` stereo frames into out (interleaved), advancing the clock.
  void render(float* out, int frames) {
    if (frames <= 0) return;
    std::fill(out, out + static_cast<std::size_t>(frames) * 2, 0.0f);
    int done = 0;
    while (done < frames) {
      // A block small enough that a row scheduled mid-block still lands within
      // a few milliseconds: rows are scheduled whole, ahead of the sound.
      const int block = std::min(frames - done, kMixBlock);
      if (playing_) schedule();
      renderBlock(out + static_cast<std::size_t>(done) * 2, block);
      done += block;
    }
    prune();
  }

  // -- PICTURE ---------------------------------------------------------------
  // What a channel's tile shows at time t.
  ChannelView channelView(int ch, double t) const {
    ChannelView cv;
    if (ch < 0 || ch >= kMaxChannels) return cv;
    const Voice* v = shownVoice(ch, t);
    for (const Voice& x : voices_[static_cast<std::size_t>(ch)]) {
      if (x.hitT <= t && x.hitT > cv.lastHit) cv.lastHit = x.hitT;
    }
    if (!v) return cv;
    cv.sounding = t < v->silentFrom();
    cv.inst = v->inst;
    cv.note = v->note;
    cv.gain = std::clamp(v->gainAt(t), 0.0, 1.0);
    return cv;
  }

  // The tile rectangles at time t, in drawing order (the last is on top),
  // in a w x h frame.
  struct Tile {
    int ch = 0;
    int x = 0, y = 0, w = 0, h = 0;
    bool span = false;
  };
  std::vector<Tile> tiles(double t, int w, int h) const {
    std::vector<Tile> out;
    if (!song_) return out;
    const int n = std::clamp(song_->channelCount(), 1, kMaxChannels);
    int cols = 1, rows = 1;
    gridFor(n, w, h, cols, rows);
    std::vector<Tile> spans;
    for (int ch = 0; ch < n; ++ch) {
      Tile T;
      T.ch = ch;
      const Voice* v = shownVoice(ch, t);
      const int p = v ? v->spanAt(t) : -1;
      int c0, r0, c1, r1;
      if (p < 0) {
        c0 = ch % cols;
        r0 = ch / cols;
        c1 = c0 + 1;
        r1 = r0 + 1;
      } else {
        const CellSpan s = spanCells(ch, p, cols, rows);
        c0 = s.c0;
        r0 = s.r0;
        c1 = s.c1;
        r1 = s.r1;
        T.span = true;
      }
      T.x = c0 * w / cols;
      T.y = r0 * h / rows;
      T.w = c1 * w / cols - T.x;
      T.h = r1 * h / rows - T.y;
      (T.span ? spans : out).push_back(T);
    }
    out.insert(out.end(), spans.begin(), spans.end());
    return out;
  }

  // The music video at time t into an RGBA buffer (w x h, `stride` bytes a
  // row): one tile per channel, the clip each plays at the frame its sound
  // is at, cropped around the instrument's focus, as bright as its envelope.
  void compose(double t, std::uint8_t* rgba, int w, int h, int stride, const ComposeOptions& opt = {}) const {
    if (!rgba || w <= 0 || h <= 0) return;
    for (int y = 0; y < h; ++y) {
      std::uint8_t* row = rgba + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride);
      for (int x = 0; x < w; ++x) {
        row[x * 4 + 0] = 0;
        row[x * 4 + 1] = 0;
        row[x * 4 + 2] = 0;
        row[x * 4 + 3] = 255;
      }
    }
    if (!song_) return;
    rasterDrawList(drawList(t, w, h, opt), rgba, stride, opt.memory);
  }

  // The moment t as a list of things to draw (see TileDraw): what compose
  // rasters, and what an output's graphics card draws instead.
  DrawList drawList(double t, int w, int h, const ComposeOptions& opt = {}) const {
    DrawList L;
    L.w = w;
    L.h = h;
    if (!song_ || w <= 0 || h <= 0) return L;
    const double scale = std::min(w, h) / 540.0;
    L.seconds = t;
    L.pixelScale = std::min(w, h) / 1080.0;
    for (const Tile& T : tiles(t, w, h)) L.tiles.push_back(describeTile(T, t, w, h, scale, opt));
    return L;
  }

  // The grid for n channels in a w x h frame: 9:16 and square stack one to
  // three channels in a column (four to ten in two); a landscape frame turns
  // that on its side.
  static void gridFor(int n, int w, int h, int& cols, int& rows) {
    tileGrid(n, cols, rows);
    if (w > h) std::swap(cols, rows);
  }

  // Voices alive now, over every channel (the desk's stats line).
  int activeVoices() const {
    int n = 0;
    for (const auto& list : voices_) {
      for (const Voice& v : list) {
        if (v.start <= now_ && now_ < v.silentFrom()) ++n;
      }
    }
    return n;
  }

 private:
  // ---- a voice: one triggered note on one channel ----
  struct Seg {
    double t, pos, rate;
  };
  struct Pt {
    double t, v;
  };
  struct PanAt {
    double t;
    int pan;
  };
  struct SpanAt {
    double t;
    int p;
  };

  struct Voice {
    int id = 0;
    int ch = 0;
    int inst = 0;
    Instrument I;
    std::shared_ptr<const Sound> sound;
    std::shared_ptr<const Picture> picture;
    double hitT = 0.0, start = 0.0;
    double rate = 1.0, vol = 1.0;
    int pan = 0x80;
    int note = kNoNote;
    double eA = 0, eD = 0, eS = 1, eR = 0;
    double relT = kNever, cutT = kNever;
    double len = 0.0;   // region length, seconds
    bool started = false;
    std::vector<Seg> segs;
    std::vector<Pt> pts;
    std::vector<PanAt> pans;
    std::vector<SpanAt> spans;

    double envRaw(double x) const {
      if (x < 0) return 0;
      if (eA > 0 && x < eA) return x / eA;
      x -= eA;
      if (eD > 0 && x < eD) return 1 - (1 - eS) * x / eD;
      return eS;
    }
    double env(double t) const {
      if (relT != kNever && t > relT) {
        const double er = envRaw(relT - start);
        return eR <= 0 ? 0 : std::max(0.0, er * (1 - (t - relT) / eR));
      }
      return envRaw(t - start);
    }
    void pt(double t, double v) {
      if (!pts.empty() && t < pts.back().t) t = pts.back().t;
      pts.push_back(Pt {t, v});
    }
    // exact envelope breakpoints between the last point and t
    void advance(double t) {
      const double last = pts.empty() ? -kNever : pts.back().t;
      std::array<double, 3> bps {start + eA, start + eA + eD, relT != kNever ? relT + eR : kNever};
      std::sort(bps.begin(), bps.end());
      for (double b : bps) {
        if (b > last && b < t) pt(b, env(b) * vol);
      }
    }
    void update(double t, double v, double r, int p) {
      if (cutT != kNever) return;
      t = std::max(t, start);
      advance(t);
      vol = v;
      pt(t, env(t) * v);
      if (r != rate) {
        const Seg& s = segs.back();
        segs.push_back(Seg {t, s.pos + (t - s.t) * s.rate, r});
        rate = r;
      }
      if (p != pan) {
        pans.push_back(PanAt {t, p});
        pan = p;
      }
    }
    // A plugin's note: its key has gone down, and come up; and when the next
    // note took its place, which the short fade of a clip's sound comes after.
    bool keyDown = false, keyUp = false;
    double cutAt = kNever;
    void release(double t) {
      if (relT != kNever || cutT != kNever) return;
      t = std::max(t, start);
      advance(t);
      pt(t, env(t) * vol);
      relT = t;
    }
    // a key let go while jamming: nothing more is scheduled for it, so the
    // release is written out to its end and the voice ends there
    void letGo(double t) {
      if (relT != kNever || cutT != kNever) return;
      t = std::max(t, start);
      while (!pts.empty() && pts.back().t > t) pts.pop_back();
      pt(t, env(t) * vol);
      relT = t;
      const double end = t + std::max(eR, 0.006);
      pt(end, 0.0);
      cutT = end;
    }
    void cut(double t, double fade) {
      if (cutT != kNever) return;
      t = std::max(t, start);
      // drop what was scheduled past t (a release ramp), then fade from t
      const double g = gainAt(t);
      while (!pts.empty() && pts.back().t > t) pts.pop_back();
      pt(t, g);
      pt(t + fade, 0.0);
      cutT = t + fade;
      cutAt = t;
    }
    // when this voice goes silent, as scheduled so far
    double silentFrom() const {
      double t = cutT;
      double envEnd = eS == 0 ? start + eA + eD : kNever;
      if (relT != kNever && relT < envEnd) envEnd = relT + eR;
      t = std::min(t, envEnd);
      if (!loops(I)) {
        const Seg& s = segs.back();
        t = std::min(t, s.t + std::max(0.0, len - s.pos) / std::max(1e-9, s.rate));
      }
      return t;
    }
    double rawPos(double t) const {
      const Seg* s = &segs.front();
      for (std::size_t i = segs.size(); i-- > 0;) {
        if (segs[i].t <= t) {
          s = &segs[i];
          break;
        }
      }
      return s->pos + std::max(0.0, t - s->t) * s->rate;
    }
    // where the clip is at time t, on its region's timeline: forward wraps
    // round the loop, pingpong turns back at the loop end
    double posAt(double t) const { return wrap(rawPos(t)); }
    double wrap(double pos) const {
      if (loops(I)) {
        const double L = I.loopEnd - I.loopStart, ls = I.loopStart - I.start;
        if (pos > ls + L && L > 0) {
          const double x = std::fmod(pos - ls, I.loop == LoopMode::PingPong ? 2 * L : L);
          pos = ls + (x <= L ? x : 2 * L - x);
        }
      }
      return pos;
    }
    int spanAt(double t) const {
      int p = -1;
      for (const SpanAt& s : spans) {
        if (s.t <= t) p = s.p;
      }
      return p >= 0 && t < silentFrom() ? p : -1;
    }
    int panAt(double t) const {
      int p = pans.empty() ? pan : pans.front().pan;
      for (const PanAt& x : pans) {
        if (x.t <= t) p = x.pan;
      }
      return p;
    }
    double gainAt(double t) const {
      if (pts.empty()) return 0.0;
      if (t <= pts.front().t) return pts.front().v;
      for (std::size_t i = pts.size(); i-- > 0;) {
        if (pts[i].t <= t) {
          if (i + 1 >= pts.size() || pts[i + 1].t == pts[i].t) return pts[i].v;
          const Pt& a = pts[i];
          const Pt& b = pts[i + 1];
          return a.v + (b.v - a.v) * (t - a.t) / (b.t - a.t);
        }
      }
      return pts.back().v;
    }
  };

  // ---- the sequencer ----
  struct Chan {
    int voice = -1;   // id of the voice it plays
    int inst = 0;
    double pitch = 48, target = 48;
    int vol = 64;
    int pan = 0x80;
    double vibPos = 0;
    int vibSpeed = 0, vibDepth = 0;
    double vibOff = 0, arpOff = 0;
    int m3 = 0, mA = 0, m1 = 0, m2 = 0;
    int span = -1;
    int note = kNoNote;
    std::array<int, kKnobLetterCount> knobs = [] { std::array<int, kKnobLetterCount> a; a.fill(-1); return a; }();   // 00-FF, -1 untouched
  };
  struct Seq {
    Mode mode = Mode::Song;
    int ord = 0, row = 0;
    int bpm = 125, speed = 6;
    double nextRowTime = 0.0;
    std::vector<Chan> chans;
  };
  struct VisEv {
    double t;
    char type;
    double amt;
  };

  int rate_;
  double now_ = 0.0;
  const Song* song_ = nullptr;
  Song own_;
  std::vector<InstrumentMedia> media_;
  bool playing_ = false;
  bool once_ = false;   // the song stops at the end of its order (playOnce)
  Seq P_;
  int loopPattern_ = 0;
  int nextId_ = 1;
  std::array<std::vector<Voice>, kMaxChannels> voices_;
  std::array<std::deque<VisEv>, kMaxChannels> visEv_;
  // Where the pattern put each letter's knob, and when: the last seconds of
  // it, because the picture and a plugin that looks ahead ask about the past.
  struct KnobAt {
    double t;
    double v;
  };
  std::array<std::array<std::deque<KnobAt>, kKnobLetterCount>, kMaxChannels> knobAt_;
  static constexpr double kKnobGlide = 0.02;   // it gets there in this long: a turn, not a click
  void forgetKnobs() {
    bool any = false;
    for (auto& channel : knobAt_) {
      for (auto& k : channel) {
        any = any || !k.empty();
        k.clear();
      }
    }
    if (any) mixer_.letKnobsGo();
  }
  std::array<bool, kMaxChannels> muted_ {};
  std::array<double, kMaxChannels> busGain_ {1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  std::array<int, kMaxChannels> preview_ {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
  std::deque<RowAt> uiQueue_;

  Mixer mixer_;
  Stems stems_;
  bool cutDead_ = false;

  double maxPreroll() const {
    double m = 0.0;
    if (!song_) return 0.0;
    for (const Instrument& I : song_->instruments) m = std::max(m, hitPos(I));
    return std::min(3.0, m);
  }

  const Pattern* patternFor(const Seq& S, int& patIdx) const {
    if (!song_ || song_->patterns.empty()) return nullptr;
    if (S.mode == Mode::Pattern) {
      patIdx = std::clamp(loopPattern_, 0, static_cast<int>(song_->patterns.size()) - 1);
    } else {
      const int o = song_->order.empty() ? 0 : std::clamp(S.ord, 0, static_cast<int>(song_->order.size()) - 1);
      patIdx = song_->order.empty() ? 0 : song_->order[static_cast<std::size_t>(o)];
      if (patIdx < 0 || patIdx >= static_cast<int>(song_->patterns.size())) patIdx = 0;
    }
    return &song_->patterns[static_cast<std::size_t>(patIdx)];
  }

  void schedule() {
    const double horizon = now_ + 0.15 + maxPreroll() * 1.25;
    int guard = 0;
    while (playing_ && P_.nextRowTime < horizon && guard++ < 64) processRow(P_, false);
  }

  // Starting mid-song: the earlier patterns are played silently, so tempo,
  // instruments, volumes and effect memory are what they would be there.
  void skipTo(int ord) {
    Seq sim = P_;
    sim.ord = 0;
    sim.row = 0;
    int guard = 0;
    while (sim.ord < ord && guard++ < 65536) processRow(sim, true);
    P_.ord = ord;
    P_.row = 0;
    P_.bpm = sim.bpm;
    P_.speed = sim.speed;
    P_.chans = sim.chans;
    for (Chan& c : P_.chans) c.voice = -1;
  }

  void processRow(Seq& S, bool sim) {
    int patIdx = 0;
    const Pattern* pat = patternFor(S, patIdx);
    if (!pat || pat->rows.empty()) {
      S.nextRowTime += 0.1;
      return;
    }
    if (S.row >= static_cast<int>(pat->rows.size())) S.row = 0;   // shortened while playing
    const std::vector<Cell>& row = pat->rows[static_cast<std::size_t>(S.row)];
    const double t0 = S.nextRowTime;
    const int fxF = fxIndex('F');
    for (const Cell& c : row) {
      if (c.fx == fxF && c.param > 0) {
        if (c.param < 32) S.speed = c.param;
        else S.bpm = c.param;
      }
    }
    if (S.chans.size() != row.size()) S.chans.resize(row.size());
    const double td = tickSeconds(S.bpm);
    if (!sim) {
      uiQueue_.push_back(RowAt {t0, patIdx, S.ord, S.row});
      while (uiQueue_.size() > 512) uiQueue_.pop_front();
    }
    int jumpOrder = -1, breakRow = -1;
    for (std::size_t ch = 0; ch < row.size(); ++ch) {
      const Cell& c = row[ch];
      if (c.fx == fxIndex('B')) jumpOrder = c.param;
      if (c.fx == fxIndex('D')) breakRow = (c.param >> 4) * 10 + (c.param & 15);
      processChannelRow(S.chans[ch], static_cast<int>(ch), c, t0, td, S.speed, sim);
    }
    S.nextRowTime = t0 + td * S.speed;
    const int orders = std::max(1, static_cast<int>(song_->order.size()));
    if (jumpOrder >= 0 || breakRow >= 0) {
      // Played once, a jump back is where the song would go round again.
      if (once_ && !sim && S.mode == Mode::Song && jumpOrder >= 0 && jumpOrder % orders <= S.ord) {
        playing_ = false;
        return;
      }
      if (S.mode == Mode::Song) {
        S.ord = jumpOrder >= 0 ? jumpOrder % orders : (S.ord + 1) % orders;
        int nextPat = 0;
        Seq probe = S;
        const Pattern* np = patternFor(probe, nextPat);
        const int nRows = np ? static_cast<int>(np->rows.size()) : 1;
        S.row = breakRow >= 0 ? std::min(breakRow, nRows - 1) : 0;
      } else {
        S.row = breakRow >= 0 ? std::min(breakRow, static_cast<int>(pat->rows.size()) - 1) : 0;
      }
      return;
    }
    if (++S.row >= static_cast<int>(pat->rows.size())) {
      S.row = 0;
      if (S.mode == Mode::Song) {
        // Played once (a render): the end of the order is the end, and what
        // is still sounding rings out instead of the song starting again.
        if (once_ && !sim && S.ord + 1 >= orders) {
          playing_ = false;
          return;
        }
        S.ord = (S.ord + 1) % orders;
      }
    }
  }

  Voice* voiceById(int ch, int id) {
    if (id < 0) return nullptr;
    for (Voice& v : voices_[static_cast<std::size_t>(ch)]) {
      if (v.id == id) return &v;
    }
    return nullptr;
  }

  void processChannelRow(Chan& C, int ch, const Cell& cell, double t0, double td, int spd, bool sim) {
    const int f = fxAllowed(cell.fx) ? cell.fx : -1, p = cell.param, x = p >> 4, y = p & 15;
    const bool isE = f == fxIndex('E');
    const int delay = isE && x == 0xD ? y : 0;
    const bool hasNote = cell.note >= 0 && cell.note <= kTopNote;
    const int F3 = 3, F4 = 4, F8 = 8, F9 = 9, F0 = 0, F1 = 1, F2 = 2, FA = fxIndex('A'), FC = fxIndex('C'),
              FS = fxIndex('S'), FI = fxIndex('I'), FG = fxIndex('G');
    if (f == F3 && p) C.m3 = p;
    if (f == F4) {
      if (x) C.vibSpeed = x;
      if (y) C.vibDepth = y;
    }
    if (f == FA && p) C.mA = p;
    if (f == F1 && p) C.m1 = p;
    if (f == F2 && p) C.m2 = p;
    for (int tick = 0; tick < spd; ++tick) {
      const double t = t0 + tick * td;
      if (f != F4) C.vibOff = 0;
      C.arpOff = 0;
      if (tick == delay) {
        // volume first, so the pre-roll part already uses the right volume
        if (cell.inst > 0) {
          C.inst = cell.inst;
          if (song_->instrument(C.inst)) C.vol = 64;   // full, under the instrument's own volume
        }
        if (cell.vol >= 0) C.vol = std::min(64, cell.vol);
        if (f == FC) C.vol = std::min(64, p);
        if (f == F8) C.pan = p;
        if (const int k = knobLetterIndex(f); k >= 0) {
          C.knobs[static_cast<std::size_t>(k)] = p;
          if (!sim && ch < kMaxChannels) knobAt_[static_cast<std::size_t>(ch)][static_cast<std::size_t>(k)].push_back({t, p / 255.0});
        }
        if (hasNote) {
          Voice* cur = sim ? nullptr : voiceById(ch, C.voice);
          // A plugin has no pitch of its own to slide, so 3xx strikes the key.
          if (f == F3 && cur && cur->cutT == kNever && cur->I.plugin.empty()) {
            C.target = cell.note;
          } else if (f == F3 && sim && C.voice >= 0) {
            C.target = cell.note;
          } else {
            triggerNote(C, ch, cell.note, t, f == F9 ? p / 256.0 : -1.0, td, sim);
          }
        } else if (cell.note == kKeyOff && !sim) {
          if (Voice* v = voiceById(ch, C.voice)) v->release(t);
        }
        if (!sim && f == FS) visEv_[static_cast<std::size_t>(ch)].push_back(VisEv {t, 'S', p / 255.0});
        if (!sim && f == FI) visEv_[static_cast<std::size_t>(ch)].push_back(VisEv {t, 'I', p / 255.0});
        // Gxy is a channel setting, like 8xx: it stays until the next G, also
        // through silence. On a note's own row it holds for the whole note,
        // pre-roll too.
        if (f == FG) {
          C.span = p;
          if (!sim) {
            if (Voice* v = voiceById(ch, C.voice)) v->spans.push_back(SpanAt {v->hitT == t ? -kNever : t, p});
          }
        }
      }
      if (tick > 0) {
        if (f == F3) {
          const double s = C.m3 / 16.0;
          C.pitch = C.pitch < C.target ? std::min(C.target, C.pitch + s) : std::max(C.target, C.pitch - s);
        }
        if (f == F1) C.pitch += C.m1 / 16.0;
        if (f == F2) C.pitch -= C.m2 / 16.0;
        if (f == F4) C.vibPos += C.vibSpeed;
        if (f == FA) {
          const int u = C.mA >> 4, dn = C.mA & 15;
          C.vol = u ? std::min(64, C.vol + u) : std::max(0, C.vol - dn);
        }
        if (isE && x == 9 && y > 0 && tick % y == 0) retrigger(C, ch, t, td, sim);
      }
      if (f == F0 && p) {
        const int k = tick % 3;
        C.arpOff = k == 1 ? x : k == 2 ? y : 0;
      }
      if (isE && x == 0xC && tick == y) C.vol = 0;
      if (f == F4) C.vibOff = std::sin(C.vibPos * 2 * 3.14159265358979323846 / 64.0) * C.vibDepth / 8.0;
      C.pitch = std::clamp(C.pitch, 0.0, 119.0);
      if (!sim) {
        if (Voice* v = voiceById(ch, C.voice)) v->update(t, C.vol / 64.0, rateFor(v->I, C.pitch + C.vibOff + C.arpOff), C.pan);
      }
    }
  }

  Voice makeVoice(const Instrument& I, int inst, const InstrumentMedia& m, int ch, double hitT, double rate, double vol,
                  int pan, int note, double td, double startPos /* <0: pre-roll */, double freeT) {
    Voice v;
    v.id = nextId_++;
    v.ch = ch;
    v.inst = inst;
    v.I = I;
    v.sound = m.sound;
    v.picture = m.picture;
    v.hitT = hitT;
    v.rate = rate;
    v.vol = vol;
    v.pan = pan;
    v.note = note;
    v.len = m.sound ? m.sound->seconds() : std::max(0.0, I.end - I.start);
    v.eA = envSeconds(I.a, td);
    v.eD = envSeconds(I.d, td);
    v.eS = I.s / 64.0;
    v.eR = envSeconds(I.r, td);
    if (!I.plugin.empty()) {
      // The plugin has its own envelope and no end: the note is held until it
      // is let go, and its tile stays a moment for the tail.
      v.len = 1e9;
      v.eA = v.eD = 0.0;
      v.eS = 1.0;
      v.eR = 1.0;
    }
    const bool preroll = startPos < 0.0;
    // THE PRE-ROLL: start early so the hit lands exactly on hitT -- but only
    // in free time, never before the channel's previous note went silent.
    double start = preroll ? std::min(hitT, std::max(hitT - hitPos(I) / rate, freeT)) : hitT;
    double pos = preroll ? std::max(0.0, hitPos(I) - (hitT - start) * rate) : startPos;
    if (start < now_) {   // too late: skip into the sample instead
      pos += (now_ - start) * rate;
      start = now_;
    }
    v.start = start;
    v.segs.push_back(Seg {start, pos, rate});
    v.pans.push_back(PanAt {start, pan});
    v.started = pos < v.len;
    const double h = std::max(hitT, start);
    v.pt(start, v.env(start) * vol);
    v.advance(h);
    v.pt(h, v.env(h) * vol);
    return v;
  }

  void triggerNote(Chan& C, int ch, int note, double t, double offsetFrac, double td, bool sim) {
    const Instrument* I = song_->instrument(C.inst);
    C.pitch = C.target = note;
    C.vibPos = 0;
    C.note = note;
    if (!I) return;
    if (sim) {
      C.voice = 0;
      return;
    }
    const InstrumentMedia* m = media(C.inst);
    Voice* prev = voiceById(ch, C.voice);
    const double freeT = prev ? prev->silentFrom() : -kNever;
    static const InstrumentMedia none {};
    const InstrumentMedia& mm = m ? *m : none;
    const double len = mm.sound ? mm.sound->seconds() : std::max(0.0, I->end - I->start);
    Voice v = makeVoice(*I, C.inst, mm, ch, t, rateFor(*I, note), C.vol / 64.0, C.pan, note, td,
                        offsetFrac >= 0.0 ? offsetFrac * len : -1.0, freeT);
    if (prev) prev->cut(t, 0.006);
    if (C.span >= 0) v.spans.push_back(SpanAt {-kNever, C.span});
    C.voice = v.id;
    addVoice(ch, std::move(v));
  }

  void retrigger(Chan& C, int ch, double t, double td, bool sim) {
    if (sim) return;
    Voice* old = voiceById(ch, C.voice);
    if (!old) return;
    const Instrument I = old->I;
    const int inst = old->inst, note = old->note;
    InstrumentMedia m {old->sound, old->picture};
    old->cut(t, 0.006);
    Voice v = makeVoice(I, inst, m, ch, t, rateFor(I, C.pitch), C.vol / 64.0, C.pan, note, td, hitPos(I), -kNever);
    if (C.span >= 0) v.spans.push_back(SpanAt {-kNever, C.span});
    C.voice = v.id;
    addVoice(ch, std::move(v));
  }

  void addVoice(int ch, Voice v) {
    auto& list = voices_[static_cast<std::size_t>(ch)];
    list.push_back(std::move(v));
    std::stable_sort(list.begin(), list.end(), [](const Voice& a, const Voice& b) { return a.start < b.start; });
  }

  // the voice a channel's tile shows at t: the last one sounding whose hit
  // has come; before its hit, the one before it
  const Voice* shownVoice(int ch, double t) const {
    const Voice* lastVis = nullptr;
    const Voice* lastHit = nullptr;
    for (const Voice& v : voices_[static_cast<std::size_t>(ch)]) {
      if (v.start <= t && (v.cutT == kNever || t < v.cutT)) {
        lastVis = &v;
        if (v.hitT <= t) lastHit = &v;
      }
    }
    return lastHit ? lastHit : lastVis;
  }

  // ---- the mix ----
  // Web Audio's stereo panner on a stereo input, so a song sounds as it did.
  static void panStereo(int pan, float inL, float inR, float& outL, float& outR) {
    const double p = std::clamp((pan - 128) / 128.0, -1.0, 1.0);
    const double xx = p <= 0 ? p + 1 : p;
    const double gL = std::cos(xx * 3.14159265358979323846 / 2), gR = std::sin(xx * 3.14159265358979323846 / 2);
    if (p <= 0) {
      outL = static_cast<float>(inL + inR * gL);
      outR = static_cast<float>(inR * gR);
    } else {
      outL = static_cast<float>(inL * gL);
      outR = static_cast<float>(inR + inL * gR);
    }
  }

  void renderBlock(float* out, int frames) {
    const double dt = 1.0 / rate_;
    const Rig& rig = mixer_.adopt();
    stems_.begin(frames);
    stems_.reset = cutDead_;
    cutDead_ = false;
    float* const send = stems_.hall.data();
    std::array<double, kMaxChannels> busFrom {};
    std::array<float, kMaxChannels> loud {};
    for (int ch = 0; ch < kMaxChannels; ++ch) {
      auto& list = voices_[static_cast<std::size_t>(ch)];
      busFrom[static_cast<std::size_t>(ch)] = busGain_[static_cast<std::size_t>(ch)];
      if (list.empty()) continue;
      const double target = muted_[static_cast<std::size_t>(ch)] ? 0.0 : 1.0;
      double bus = busGain_[static_cast<std::size_t>(ch)];
      const double busStep = (target - bus) / std::max(1, frames);
      const double busStart = bus;
      float loudest = 0.0f;   // for the meter: it changes nothing that is heard
      // A channel with effects of its own is kept apart; the rest are added
      // together here, in the order they always were.
      float* const into = rig.stems[static_cast<std::size_t>(ch)] ? stems_.channel[static_cast<std::size_t>(ch)].data() : stems_.straight.data();
      for (Voice& v : list) {
        if (!v.started || !v.sound || v.sound->pcm.empty() || !v.I.plugin.empty()) continue;
        const double tEnd = now_ + frames * dt;
        if (v.start >= tEnd || v.silentFrom() <= now_) continue;
        const Sound& S = *v.sound;
        const double srate = S.rate;
        const std::size_t n = S.frames();
        const double instGain = v.I.vol / 64.0;
        const double send01 = v.I.reverb / 64.0;
        bus = busStart;
        for (int k = 0; k < frames; ++k) {
          bus += busStep;
          const double t = now_ + k * dt;
          if (t < v.start || t >= v.cutT + 1e-9) continue;
          const double raw = v.rawPos(t);
          if (!loops(v.I) && raw >= v.len) break;
          const double pos = v.wrap(raw);
          const double fi = pos * srate;
          if (fi < 0) continue;
          const std::size_t i0 = static_cast<std::size_t>(fi);
          if (i0 >= n) continue;
          const std::size_t i1 = std::min(n - 1, i0 + 1);
          const float fr = static_cast<float>(fi - static_cast<double>(i0));
          const float l = S.pcm[i0 * 2] + (S.pcm[i1 * 2] - S.pcm[i0 * 2]) * fr;
          const float r = S.pcm[i0 * 2 + 1] + (S.pcm[i1 * 2 + 1] - S.pcm[i0 * 2 + 1]) * fr;
          const float g = static_cast<float>(v.gainAt(t) * instGain * bus);
          float ol = 0, orr = 0;
          panStereo(v.panAt(t), l * g, r * g, ol, orr);
          loudest = std::max({loudest, std::fabs(ol), std::fabs(orr)});
          into[k * 2] += ol;
          into[k * 2 + 1] += orr;
          if (send01 > 0) {
            send[static_cast<std::size_t>(k) * 2] += static_cast<float>(ol * send01);
            send[static_cast<std::size_t>(k) * 2 + 1] += static_cast<float>(orr * send01);
          }
        }
      }
      busGain_[static_cast<std::size_t>(ch)] = target;
      loud[static_cast<std::size_t>(ch)] = loudest;
    }
    mixer_.turnKnobs(frames, now_, [this](int ch, int k, double t) { return knobValue(ch, k, t); });
    renderPlugins(rig, frames, busFrom, loud);
    for (int ch = 0; ch < kMaxChannels; ++ch) {
      if (!rig.stems[static_cast<std::size_t>(ch)]) mixer_.noteChannel(ch, loud[static_cast<std::size_t>(ch)], frames);
    }
    mixer_.mix(stems_, out, now_);
    now_ += frames * dt;
  }

  // -- THE INSTRUMENTS A PLUGIN PLAYS ------------------------------------------
  // One plugin an instrument, however many channels its notes are on: what it
  // makes goes to the channel that played it last, through that channel's pan,
  // mute, effects and fader. A note is a voice like any other (so a new note on
  // the channel ends it, and the tile shows it), and here it becomes the key
  // going down and coming up, on the very frame.
  struct PluginRun {
    struct Key {
      int voice = 0, key = 60;
    };
    std::vector<Key> held;
    int channel = 0;
    int voice = -1;             // the note its level follows
    double onVol = 1.0;         // how hard that one was struck
    double level = 1.0;
    double quiet = 1e9;         // seconds since it last made a sound
    std::vector<float> trace;   // a second of what it made, for the tile
    std::int64_t traced = 0;    // the frame after the last one in it
  };
  std::vector<PluginRun> plugins_;
  std::vector<MixPlugin::Note> pluginNotes_;
  std::vector<float> pluginSound_;
  bool pluginsRinging_ = false;

  void renderPlugins(const Rig& rig, int frames, const std::array<double, kMaxChannels>& busFrom, std::array<float, kMaxChannels>& loud) {
    pluginsRinging_ = false;
    if (!song_ || rig.instruments.empty()) return;
    const std::size_t count = std::min(rig.instruments.size(), song_->instruments.size());
    if (plugins_.size() < count) plugins_.resize(count);
    const double dt = 1.0 / rate_, end = now_ + frames * dt;
    for (std::size_t n = 0; n < count; ++n) {
      MixPlugin* const plugin = rig.instruments[n].get();
      if (!plugin) continue;
      const Instrument& I = song_->instruments[n];
      PluginRun& run = plugins_[n];
      // It answers this much late, so its keys go down this much early.
      const double early = plugin->latencyFrames() * dt;
      pluginNotes_.clear();
      const auto at = [&](double t) { return std::clamp(static_cast<int>(std::lround((t - early - now_) * rate_)), 0, frames - 1); };
      const Voice* leads = nullptr;
      for (int ch = 0; ch < kMaxChannels; ++ch) {
        for (Voice& v : voices_[static_cast<std::size_t>(ch)]) {
          if (v.inst != static_cast<int>(n) + 1 || v.I.plugin.empty()) continue;
          const double on = std::max(v.hitT, v.start), off = std::min({v.relT, v.cutT, v.cutAt});
          const int key = std::clamp(v.note + 12, 0, 127);
          if (!v.keyDown && !v.keyUp && on - early < end) {
            const int onFrame = at(on);
            // A plugin may join after a note has already ended, or the
            // remaining note may round to zero samples. Sending both events
            // then puts OFF before ON at the same frame and strands the key.
            if (off <= on || (off - early < end && at(off) == onFrame)) {
              v.keyUp = true;   // there is no audible interval to start
              continue;
            }
            v.keyDown = true;
            const double struck = std::clamp(v.gainAt(on), 0.0, 1.0);
            pluginNotes_.push_back({true, key, static_cast<float>(std::max(struck, 1.0 / 127.0)), static_cast<float>(v.I.fine * 100.0 / 128.0), onFrame, v.id});
            run.held.push_back({v.id, key});
            run.voice = v.id;
            run.channel = ch;
            run.onVol = std::max(struck, 1.0 / 127.0);
          }
          if (v.keyDown && !v.keyUp && off - early < end) {
            v.keyUp = true;
            pluginNotes_.push_back({false, key, 0.0f, 0.0f, at(off), v.id});
            std::erase_if(run.held, [&](const auto& k) { return k.voice == v.id; });
          }
          if (v.id == run.voice) leads = &v;
        }
      }
      // A key whose note is gone altogether (the song was cut dead) comes up.
      for (const auto& k : run.held) {
        bool there = false;
        for (const auto& list : voices_) there = there || std::any_of(list.begin(), list.end(), [&](const Voice& v) { return v.id == k.voice; });
        if (!there) pluginNotes_.push_back({false, k.key, 0.0f, 0.0f, 0, k.voice});
      }
      std::erase_if(run.held, [&](const auto& k) {
        return std::any_of(pluginNotes_.begin(), pluginNotes_.end(), [&](const auto& note) { return !note.on && note.id == k.voice; });
      });
      if (pluginNotes_.empty() && run.held.empty() && run.quiet > 2.0) continue;   // silent, and left alone
      std::stable_sort(pluginNotes_.begin(), pluginNotes_.end(), [](const auto& a, const auto& b) {
        return a.offset != b.offset ? a.offset < b.offset : a.on < b.on;
      });
      pluginSound_.assign(static_cast<std::size_t>(frames) * 2, 0.0f);
      if (!plugin->play(pluginNotes_.data(), pluginNotes_.size(), pluginSound_.data(), static_cast<std::size_t>(frames))) continue;
      // Cxx, Axy and the volume column after the note: louder or quieter than
      // it was struck. A key let go keeps the level it had.
      const double from = run.level;
      if (leads && !leads->keyUp) run.level = std::clamp(leads->gainAt(end), 0.0, 1.0) / run.onVol;
      const std::size_t c = static_cast<std::size_t>(std::clamp(run.channel, 0, kMaxChannels - 1));
      const double busTo = muted_[c] ? 0.0 : 1.0;
      const double instGain = I.vol / 64.0, send01 = I.reverb / 64.0;
      const int pan = leads ? leads->panAt(now_) : 0x80;
      float* const into = rig.stems[c] ? stems_.channel[c].data() : stems_.straight.data();
      if (run.trace.empty()) run.trace.assign(static_cast<std::size_t>(rate_), 0.0f);
      std::int64_t traceAt = static_cast<std::int64_t>(std::llround(now_ * rate_));
      float loudest = 0.0f;
      for (int k = 0; k < frames; ++k) {
        const double part = static_cast<double>(k) / frames;
        const float g = static_cast<float>((from + (run.level - from) * part) * (busFrom[c] + (busTo - busFrom[c]) * part) * instGain);
        float l = 0, r = 0;
        const std::size_t i = static_cast<std::size_t>(k) * 2;
        panStereo(pan, pluginSound_[i] * g, pluginSound_[i + 1] * g, l, r);
        loudest = std::max({loudest, std::fabs(l), std::fabs(r)});
        into[i] += l;
        into[i + 1] += r;
        stems_.hall[i] += static_cast<float>(l * send01);
        stems_.hall[i + 1] += static_cast<float>(r * send01);
        run.trace[static_cast<std::size_t>(traceAt++ % rate_)] = 0.5f * (l + r);
      }
      run.traced = traceAt;
      busGain_[c] = busTo;
      loud[c] = std::max(loud[c], loudest);
      run.quiet = loudest > 1e-4f || !run.held.empty() ? 0.0 : run.quiet + frames * dt;
      pluginsRinging_ = pluginsRinging_ || run.quiet < 0.5;
    }
  }
  // What instrument n's plugin was making at time t, for its tile.
  float pluginTrace(int inst, double t) const {
    if (inst < 1 || static_cast<std::size_t>(inst) > plugins_.size()) return 0.0f;
    const PluginRun& run = plugins_[static_cast<std::size_t>(inst) - 1];
    const std::int64_t i = static_cast<std::int64_t>(std::llround(t * rate_));
    if (run.trace.empty() || i < 0 || i >= run.traced || i < run.traced - rate_) return 0.0f;
    return run.trace[static_cast<std::size_t>(i % rate_)];
  }

  // Forget what the picture can no longer show: it lags the sound by the
  // device's buffer, so a second is plenty.
  void prune() {
    const double horizon = now_ - 1.0 - latencySeconds();
    for (int ch = 0; ch < kMaxChannels; ++ch) {
      auto& list = voices_[static_cast<std::size_t>(ch)];
      // the newest voice stays while it is not cut: a clip that has played
      // to its end holds its last frame on the tile until the next note
      const int newest = list.empty() ? -1 : list.back().id;
      list.erase(std::remove_if(list.begin(), list.end(),
                                [&](const Voice& v) {
                                  if (v.id == newest && v.cutT == kNever) return false;
                                  return v.silentFrom() < horizon && v.start < horizon;
                                }),
                 list.end());
      while (list.size() > 16 && list.front().start <= horizon) list.erase(list.begin());
      for (Voice& v : list) {
        // trim history the clock has passed, keeping the point before it
        auto trimPts = [&](auto& vec) {
          std::size_t keep = 0;
          while (keep + 1 < vec.size() && vec[keep + 1].t < horizon) ++keep;
          if (keep > 0) vec.erase(vec.begin(), vec.begin() + static_cast<std::ptrdiff_t>(keep));
        };
        trimPts(v.segs);
        trimPts(v.pts);
        trimPts(v.pans);
      }
      auto& ev = visEv_[static_cast<std::size_t>(ch)];
      while (!ev.empty() && ev.front().t < now_ - 3.0) ev.pop_front();
      for (auto& k : knobAt_[static_cast<std::size_t>(ch)]) {
        while (k.size() > 2 && k[2].t < now_ - 3.0) k.pop_front();   // the one that holds stays, and the one it came from
      }
    }
    while (!uiQueue_.empty() && uiQueue_.size() > 2 && uiQueue_[1].t < horizon) uiQueue_.pop_front();
  }

  // ---- the picture ----
  void visualFx(int ch, double t, double& punch, double& inv) const {
    punch = 0;
    inv = 0;
    for (const VisEv& e : visEv_[static_cast<std::size_t>(ch)]) {
      if (e.t > t) break;
      const double a = t - e.t;
      if (e.type == 'S') punch = e.amt * std::exp(-a / 0.12);
      if (e.type == 'I') inv = e.amt * std::exp(-a / 0.18);
    }
  }

  // The channel's picture effects as they stand at time t. An oscillator runs
  // on the song's own seconds and beats, so a render moves as the desk did.
  void describeEffects(int ch, double t, const Voice* v, TileDraw& D) const {
    if (!song_ || ch >= song_->channelCount()) return;
    const auto& set = song_->channels[static_cast<std::size_t>(ch)].picture;
    if (set.empty()) return;
    std::vector<effects::CueEffect> turned;   // as the pattern has it, when it has
    for (const KnobLink& k : song_->channels[static_cast<std::size_t>(ch)].knobs) {
      if (k.where != KnobLink::Picture || k.slot < 0 || static_cast<std::size_t>(k.slot) >= set.size()) continue;
      const double at = knobValue(ch, knobLetterIndex(fxIndex(k.letter)), t);
      if (at < 0.0) continue;
      if (turned.empty()) turned = set;
      effects::CueEffect& fx = turned[static_cast<std::size_t>(k.slot)];
      (k.param == 0 ? fx.amount : effects::cueEffectParam(fx, k.param - 1)) = static_cast<float>(at);
    }
    const auto& stack = turned.empty() ? set : turned;
    if (!effects::cueEffectStackActive(stack)) return;
    const bool draws = effects::cueEffectStackDrawsWithAudio(stack);
    double level = 0.0;
    if (v && v->sound && !v->sound->pcm.empty() && (draws || effects::cueEffectStackHasLfo(stack))) {
      const Sound& S = *v->sound;
      const double gain = v->gainAt(t) * v->I.vol / 64.0;
      const long at = static_cast<long>(v->posAt(t) * S.rate);
      const long from = at - 2048;
      if (draws) D.trace.assign(2048, 0.0f);
      double sum = 0.0;
      for (long k = 0; k < 2048; ++k) {
        const long i = from + k;
        if (i < 0 || static_cast<std::size_t>(i) >= S.frames()) continue;
        const double m = 0.5 * gain * (S.pcm[static_cast<std::size_t>(i) * 2] + S.pcm[static_cast<std::size_t>(i) * 2 + 1]);
        sum += m * m;
        if (draws) D.trace[static_cast<std::size_t>(k)] = static_cast<float>(m);
      }
      level = std::clamp(std::sqrt(sum / 2048.0) * 3.0, 0.0, 1.0);
    }
    auto now = std::make_shared<std::vector<effects::CueEffect>>();
    if (!effects::modulateCueEffectStack(stack, t, t * song_->bpm / 60.0, *now, level)) *now = stack;
    D.effects = std::move(now);
  }

  // ONE TILE, described: what drawTile used to draw straight into the frame.
  // The CPU and the card each draw this (rasterTile / gpu_effects.cpp).
  TileDraw describeTile(const Tile& T, double t, int w, int h, double scale, const ComposeOptions& opt) const {
    TileDraw D;
    const int ch = T.ch;
    double punch = 0, inv = 0;
    visualFx(ch, t, punch, inv);
    const Voice* v = shownVoice(ch, t);
    D.x0 = std::max(0, T.x);
    D.y0 = std::max(0, T.y);
    D.x1 = std::min(w, T.x + T.w);
    D.y1 = std::min(h, T.y + T.h);
    if (D.x1 <= D.x0 || D.y1 <= D.y0) return D;
    const int cx0 = D.x0, cy0 = D.y0, cx1 = D.x1, cy1 = D.y1;
    if (v) {
      const double bright = std::sqrt(std::clamp(v->gainAt(t), 0.0, 1.0));
      const double zoom = 1 + punch * 0.35;
      const double dw = T.w * zoom, dh = T.h * zoom;
      const double dx = T.x + (T.w - dw) / 2 + punch * 10 * scale * std::sin(t * 97);
      const double dy = T.y + (T.h - dh) / 2 + punch * 8 * scale * std::cos(t * 83);
      const double pos = v->posAt(t);
      const double fileT = v->I.start + pos + v->I.avOffsetMs / 1000.0;
      const int fi = v->picture ? v->picture->indexAt(fileT) : -1;
      const Picture::Frame* fr = fi >= 0 ? &v->picture->frames[static_cast<std::size_t>(fi)] : nullptr;
      D.bright = bright;
      if (fr && fr->w > 0 && fr->h > 0 && fr->rgba.size() >= static_cast<std::size_t>(fr->w) * fr->h * 4) {
        // cover: the part of the frame a box of this shape shows, around the focus
        const FocusKey f = focusAt(v->I, fileT);
        const double aspect = dw / std::max(1.0, dh);
        D.picture = v->picture;
        D.frame = fi;
        D.sw = std::min<double>(fr->w, fr->h * aspect);
        D.sh = D.sw / aspect;
        D.sx = std::clamp(f.x * fr->w - D.sw / 2, 0.0, fr->w - D.sw);
        D.sy = std::clamp(f.y * fr->h - D.sh / 2, 0.0, fr->h - D.sh);
        D.dx = dx;
        D.dy = dy;
        D.dw = dw;
        D.dh = dh;
      } else if ((v->sound && !v->sound->pcm.empty()) || !v->I.plugin.empty()) {
        // A SOUND WITH NO PICTURE: its waveform around where it plays, in
        // the instrument's own colour, as bright as it sounds.
        const double hue = std::fmod(v->inst * 0.137, 1.0);
        const auto chan = [&](double off) {
          const double k = std::fmod(hue + off, 1.0) * 6.0;
          const double c = std::clamp(std::fabs(std::fmod(k, 6.0) - 3.0) - 1.0, 0.0, 1.0);
          return static_cast<int>(70 + 185 * c);
        };
        D.colour = (static_cast<std::uint32_t>(chan(0.0)) << 16) | (static_cast<std::uint32_t>(chan(2.0 / 3.0)) << 8) |
                   static_cast<std::uint32_t>(chan(1.0 / 3.0));
        D.wash = 0.12 * bright;
        D.barAlpha = bright;
        D.barW = 1;
        const bool byPlugin = !v->I.plugin.empty();
        const int mid = (cy0 + cy1) / 2, half = std::max(1, (cy1 - cy0) / 2 - 2);
        const double span = 0.04;   // seconds across the tile
        const int thick = std::max(1, static_cast<int>(scale));
        D.bars.reserve(static_cast<std::size_t>(cx1 - cx0) * 3);
        for (int x = cx0; x < cx1; ++x) {
          const double off = ((x - cx0) / std::max(1.0, static_cast<double>(cx1 - cx0)) - 0.5) * span;
          double sv = 0;
          if (byPlugin) {
            sv = pluginTrace(v->inst, t + off);
          } else if (const Sound& S = *v->sound; true) {
            const long i = static_cast<long>((pos + off) * S.rate);
          if (i >= 0 && static_cast<std::size_t>(i) < S.frames()) sv = 0.5 * (S.pcm[static_cast<std::size_t>(i) * 2] + S.pcm[static_cast<std::size_t>(i) * 2 + 1]);
          }
          const int yy = mid - static_cast<int>(sv * half * 1.6);
          const int ya = std::min(mid, yy), yb = std::max(mid, yy) + 1;
          D.bars.push_back(x);
          D.bars.push_back(std::max(cy0, ya));
          D.bars.push_back(std::min(cy1, yb + thick));
        }
      }
    }
    D.invert = inv > 0.01 ? std::clamp(inv, 0.0, 1.0) : 0.0;
    D.channel = ch;
    describeEffects(ch, t, v, D);
    if (opt.muteDark && muted(ch)) D.dark = 0.75;
    if (opt.hitFlash) {
      double lastHit = -kNever;
      for (const Voice& x : voices_[static_cast<std::size_t>(ch)]) {
        if (x.hitT <= t && x.hitT > lastHit) lastHit = x.hitT;
      }
      const double ha = lastHit > -kNever ? std::exp(-(t - lastHit) / 0.09) : 0.0;
      D.borderW = std::max(1, static_cast<int>(std::lround((1 + ha * 4) * scale)));
      D.borderAlpha = 0.15 + ha * 0.85;
      D.accent = opt.accent;
    }
    return D;
  }
};

// A DRAW LIST ON THE CPU, into an RGBA frame already cleared to black. The
// card draws the same list (gpu_effects.cpp, drawTrackerOnCard); keep the two
// in step.
// ONE TILE ON ITS OWN, as far as its effects see it: RGBA, opaque, the size
// it is on the frame. The CPU and the card both start from this.
inline void rasterTileAlone(const DrawList& L, const TileDraw& D, std::vector<std::uint8_t>& out) {
  const int w = D.x1 - D.x0, h = D.y1 - D.y0;
  DrawList one;
  one.w = w;
  one.h = h;
  one.tiles.push_back(D);
  TileDraw& t = one.tiles.front();
  t.x0 = t.y0 = 0;
  t.x1 = w;
  t.y1 = h;
  t.dx -= D.x0;
  t.dy -= D.y0;
  for (std::size_t i = 0; i + 2 < t.bars.size(); i += 3) {
    t.bars[i] -= D.x0;
    t.bars[i + 1] -= D.y0;
    t.bars[i + 2] -= D.y0;
  }
  t.effects.reset();
  t.dark = 0.0;
  t.borderW = 0;
  out.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u, 255);
  rasterDrawList(one, out.data(), w * 4, nullptr);
  (void) L;
}

// What the effects are told about that tile. They step thirty times a second
// of the song whatever the desk or the output draws at, so a feedback trail is
// as long on a 120 Hz screen as it is in the rendered file.
inline effects::CueEffectContext tileEffectContext(const DrawList& L, const TileDraw& D) {
  effects::CueEffectContext ctx;
  ctx.width = D.x1 - D.x0;
  ctx.height = D.y1 - D.y0;
  ctx.frameIndex = static_cast<std::uint64_t>(std::max(0.0, std::floor(L.seconds * 30.0 + 1e-6)));
  ctx.seconds = std::max(0.0, L.seconds);
  ctx.pixelScale = L.pixelScale;
  ctx.audioSamples = D.trace.empty() ? nullptr : D.trace.data();
  ctx.audioSampleCount = D.trace.size();
  return ctx;
}

// The tile through its effects on the processor, remembering for this viewer.
inline const std::vector<std::uint8_t>& runTileEffects(const DrawList& L, const TileDraw& D, PictureMemory& memory) {
  PictureMemory::Channel& m = memory.channels[D.channel];
  effects::CueEffectContext ctx = tileEffectContext(L, D);
  bool same = m.any && m.w == ctx.width && m.h == ctx.height && m.kinds.size() == D.effects->size() &&
              ctx.frameIndex >= m.frame && ctx.frameIndex <= m.frame + 60;
  for (std::size_t i = 0; same && i < m.kinds.size(); ++i) same = m.kinds[i] == (*D.effects)[i].kind;
  if (!same) {
    m.w = ctx.width;
    m.h = ctx.height;
    m.kinds.clear();
    for (const auto& fx : *D.effects) m.kinds.push_back(fx.kind);
    m.state.assign(D.effects->size(), {});
    m.any = false;
  }
  ctx.effectState = &m.state;
  ctx.stateHold = m.any && ctx.frameIndex == m.frame;
  m.frame = ctx.frameIndex;
  m.any = true;
  rasterTileAlone(L, D, m.pixels);
  effects::applyCueEffectStack(m.pixels, *D.effects, ctx);
  return m.pixels;
}

// These tiles through their effects, side by side on the processor's cores.
// (An effect that would split its own rows runs them itself when it is already
// on one of those cores: RowPool.) The pixels are in the memory, by channel.
inline void runTilesEffects(const DrawList& L, const std::vector<std::size_t>& which, PictureMemory& memory) {
  for (const std::size_t i : which) (void) memory.channels[L.tiles[i].channel];   // made before anything reads the map
  if (which.size() < 2) {
    for (const std::size_t i : which) runTileEffects(L, L.tiles[i], memory);
    return;
  }
  effects::detail::RowPool::instance().run(static_cast<int>(which.size()), [&](int k) {
    runTileEffects(L, L.tiles[which[static_cast<std::size_t>(k)]], memory);
  });
}

inline void rasterDrawList(const DrawList& L, std::uint8_t* rgba, int stride, PictureMemory* memory) {
  const int w = L.w, h = L.h;
  const auto fill = [&](int x0, int y0, int x1, int y1, std::uint32_t rgb, double alpha) {
    x0 = std::max(0, x0);
    y0 = std::max(0, y0);
    x1 = std::min(w, x1);
    y1 = std::min(h, y1);
    const int a = static_cast<int>(std::clamp(alpha, 0.0, 1.0) * 256.0);
    const int r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
    for (int y = y0; y < y1; ++y) {
      std::uint8_t* p = rgba + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(x0) * 4;
      for (int x = x0; x < x1; ++x, p += 4) {
        p[0] = static_cast<std::uint8_t>(p[0] + (((r - p[0]) * a) >> 8));
        p[1] = static_cast<std::uint8_t>(p[1] + (((g - p[1]) * a) >> 8));
        p[2] = static_cast<std::uint8_t>(p[2] + (((b - p[2]) * a) >> 8));
      }
    }
  };
  PictureMemory once;   // no viewer of its own: nothing to remember
  PictureMemory& remembered = memory ? *memory : once;
  std::vector<std::size_t> treated;
  for (std::size_t i = 0; i < L.tiles.size(); ++i) {
    if (L.tiles[i].effects && L.tiles[i].x1 > L.tiles[i].x0 && L.tiles[i].y1 > L.tiles[i].y0) treated.push_back(i);
  }
  runTilesEffects(L, treated, remembered);
  for (const TileDraw& D : L.tiles) {
    const int cx0 = D.x0, cy0 = D.y0, cx1 = D.x1, cy1 = D.y1;
    if (cx1 <= cx0 || cy1 <= cy0) continue;
    // the tile cleared first: a grown tile covers what is under it
    fill(cx0, cy0, cx1, cy1, 0x000000, 1.0);
    if (D.effects) {
      const std::vector<std::uint8_t>& done = remembered.channels[D.channel].pixels;
      for (int y = cy0; y < cy1; ++y) {
        const std::uint8_t* s = done.data() + static_cast<std::size_t>(y - cy0) * static_cast<std::size_t>(cx1 - cx0) * 4u;
        std::uint8_t* d = rgba + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(cx0) * 4;
        for (int x = cx0; x < cx1; ++x, s += 4, d += 4) {
          for (int c = 0; c < 3; ++c) d[c] = s[3] == 255 ? s[c] : static_cast<std::uint8_t>(s[c] * s[3] / 255);
        }
      }
    } else if (D.picture && D.frame >= 0 && static_cast<std::size_t>(D.frame) < D.picture->frames.size()) {
      const Picture::Frame& fr = D.picture->frames[static_cast<std::size_t>(D.frame)];
      if (fr.w > 0 && fr.h > 0 && fr.rgba.size() >= static_cast<std::size_t>(fr.w) * fr.h * 4) {
        const int b256 = static_cast<int>(D.bright * 256.0);
        const double kx = D.sw / D.dw, ky = D.sh / D.dh;
        // which column of the clip each column of the tile shows, worked out once
        std::vector<std::size_t> columns(static_cast<std::size_t>(cx1 - cx0));
        for (int x = cx0; x < cx1; ++x) {
          columns[static_cast<std::size_t>(x - cx0)] =
            static_cast<std::size_t>(std::clamp(static_cast<int>(D.sx + (x + 0.5 - D.dx) * kx), 0, fr.w - 1)) * 4u;
        }
        for (int y = cy0; y < cy1; ++y) {
          const int syi = std::clamp(static_cast<int>(D.sy + (y + 0.5 - D.dy) * ky), 0, fr.h - 1);
          const std::uint8_t* srow = fr.rgba.data() + static_cast<std::size_t>(syi) * static_cast<std::size_t>(fr.w) * 4;
          std::uint8_t* d = rgba + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(cx0) * 4;
          for (const std::size_t column : columns) {
            const std::uint8_t* sp = srow + column;
            d[0] = static_cast<std::uint8_t>((sp[0] * b256) >> 8);
            d[1] = static_cast<std::uint8_t>((sp[1] * b256) >> 8);
            d[2] = static_cast<std::uint8_t>((sp[2] * b256) >> 8);
            d += 4;
          }
        }
      }
    } else if (!D.bars.empty()) {
      fill(cx0, cy0, cx1, cy1, D.colour, D.wash);
      for (std::size_t i = 0; i + 2 < D.bars.size(); i += 3) {
        fill(D.bars[i], D.bars[i + 1], D.bars[i] + D.barW, D.bars[i + 2], D.colour, D.barAlpha);
      }
    }
    if (D.invert > 0.0 && !D.effects) {
      const int a = static_cast<int>(D.invert * 256.0);
      for (int y = cy0; y < cy1; ++y) {
        std::uint8_t* d = rgba + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(cx0) * 4;
        for (int x = cx0; x < cx1; ++x, d += 4) {
          for (int c = 0; c < 3; ++c) d[c] = static_cast<std::uint8_t>(d[c] + (((255 - 2 * d[c]) * a) >> 8));
        }
      }
    }
    if (D.dark > 0.0) fill(cx0, cy0, cx1, cy1, 0x000000, D.dark);
    if (D.borderW > 0) {
      const int lw = D.borderW;
      fill(cx0, cy0, cx1, cy0 + lw, D.accent, D.borderAlpha);
      fill(cx0, cy1 - lw, cx1, cy1, D.accent, D.borderAlpha);
      fill(cx0, cy0 + lw, cx0 + lw, cy1 - lw, D.accent, D.borderAlpha);
      fill(cx1 - lw, cy0 + lw, cx1, cy1 - lw, D.accent, D.borderAlpha);
    }
  }
}

// The picture of a 9:16 music video inside any frame: the largest 9:16
// rectangle centred in w x h (letterboxed or pillarboxed).
inline void fitNineSixteen(int w, int h, int& x, int& y, int& fw, int& fh) {
  fw = w;
  fh = w * 16 / 9;
  if (fh > h) {
    fh = h;
    fw = h * 9 / 16;
  }
  x = (w - fw) / 2;
  y = (h - fh) / 2;
}

}  // namespace deckboy::music
