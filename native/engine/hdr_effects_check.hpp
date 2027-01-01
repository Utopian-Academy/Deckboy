// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// THE HDR EFFECTS' TEST, without its graphics card. Every effect has two
// versions on the card: the 8-bit one (gpu_effects.hlsl), which every SDR
// picture has always had, and the one in half floats (gpu_effects_deep.hpp) an
// HDR picture gets. They must be the same effect. This holds what is compared
// and what is asked of it; who runs the kernels is the Runner:
//   Deckboy --hdr-effects-check      this computer's card (hdr_effects_check.cpp)
//   tools/check_hdr_effects_cpu.py   the same shaders compiled for the processor
// The effects only the processor draws have one piece of code for both
// (core/cue_effects_sampled.hpp), run here as it is (Processor), on any computer.
// EVERY EFFECT THERE IS HAS TO BE IN cases(): one that is not, and a name the
// check does not know, fail it (untested(); Diver's coverage audit, 2026-12-31).
#pragma once

#include "core/cue_effects.hpp"
#include "core/hdr_to_sdr.hpp"
#include "core/pixel_effects.hpp"
#include "engine/deep_effects.hpp"
#include "engine/gpu_effects.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

namespace deckboy::hdreffects {

// RGBA, w x h: linear light as an HDR output's compositor holds it (1 = SDR white).
using Light = std::vector<float>;
using Bytes = std::vector<std::uint8_t>;

struct Runner {
  virtual ~Runner() = default;
  // One frame of `stack`, 8 bits in and out.
  virtual bool sdr(const Bytes& in, int w, int h, const std::vector<effects::CueEffect>& stack,
                   const effects::CueEffectContext& ctx, Bytes& out) = 0;
  // The same in half floats. An empty stack is allowed: the picture goes in and out.
  virtual bool hdr(const Light& in, int w, int h, const std::vector<effects::CueEffect>& stack,
                   const effects::CueEffectContext& ctx, bool toSdr, const gpu::HdrLook& look, Light& out,
                   std::string& why) = 0;
  // Forget every picture an effect keeps.
  virtual void fresh() = 0;
  // Whether hdr() takes a stack with the processor's effects among the card's.
  virtual bool takesParts() const { return false; }
  // The transitions the card draws itself (only it has them).
  virtual bool transitions(int, int) { return true; }
};

// The effects the processor draws.
struct Processor final : Runner {
  bool sdr(const Bytes& in, int, int, const std::vector<effects::CueEffect>& stack, const effects::CueEffectContext& ctx,
           Bytes& out) override {
    out = in;
    effects::applyCueEffectStack(out, stack, ctx);
    return true;
  }
  bool hdr(const Light& in, int, int, const std::vector<effects::CueEffect>& stack, const effects::CueEffectContext& ctx,
           bool, const gpu::HdrLook& look, Light& out, std::string&) override {
    std::vector<std::uint16_t> half(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) half[i] = deepfx::halfOf(in[i]);
    std::vector<float> deep;
    deepfx::fromLight(half.data(), half.size() / 4, deep);
    deepfx::grade(deep, look);
    for (std::size_t i = 0; i < stack.size(); ++i) deepfx::apply(deep, stack[i], ctx, ctx.effectState ? &(*ctx.effectState)[i] : nullptr);
    deepfx::toLight(deep, half);
    out.resize(half.size());
    for (std::size_t i = 0; i < half.size(); ++i) out[i] = deepfx::floatOf(half[i]);
    return true;
  }
  void fresh() override {}
};

inline double decoded(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
inline double encoded(double c) {
  const double a = std::abs(c), v = a <= 0.0031308 ? a * 12.92 : 1.055 * std::pow(a, 1.0 / 2.4) - 0.055;
  return c < 0 ? -v : v;
}

// token:amount:a:b:c:d:colour:e:f:choiceA:choiceB[@frames], as --effect-dump's.
inline bool parseSpec(std::string spec, effects::CueEffect& e, int& frames) {
  frames = 1;
  if (const auto at = spec.find('@'); at != std::string::npos) {
    frames = std::clamp(std::atoi(spec.c_str() + at + 1), 1, 240);
    spec.resize(at);
  }
  std::vector<std::string> p;
  for (std::size_t s = 0;;) {
    const auto colon = spec.find(':', s);
    p.push_back(spec.substr(s, colon == std::string::npos ? colon : colon - s));
    if (colon == std::string::npos) break;
    s = colon + 1;
  }
  e = {};
  e.kind = effects::cueEffectFromToken(p[0]);
  const auto f = [&](std::size_t i, float& v) {
    if (i < p.size() && !p[i].empty()) v = static_cast<float>(std::atof(p[i].c_str()));
  };
  f(1, e.amount);
  f(2, e.paramA);
  f(3, e.paramB);
  f(4, e.paramC);
  f(5, e.paramD);
  if (p.size() > 6 && !p[6].empty()) {
    e.colour = static_cast<std::uint32_t>(std::strtoul(p[6].c_str(), nullptr, 16)) & 0xFFFFFF;
  }
  f(7, e.paramE);
  f(8, e.paramF);
  if (p.size() > 9) e.choiceA = std::max(0, std::atoi(p[9].c_str()));
  if (p.size() > 10) e.choiceB = std::max(0, std::atoi(p[10].c_str()));
  return e.kind != effects::CueEffectKind::None;
}

// What is asked of an effect. `keeps`: it moves, blurs or bends the picture and
// has no business losing the highlights or the steps between two shades.
struct Case {
  std::string spec;
  bool keeps = false;
  double off = 1.0;   // the share of values more than 3 of 255 out, percent
  double mean = 1.4, worst = 256.0;
};

inline std::vector<Case> cases() {
  std::vector<Case> out;
  const char* const kSettings[] = {"1", "0.7:0.2:0.6:0.4:0.3", "1:0.9:0.3:0.8:0.1", "0.4:0.05:1:0.2:0.9"};
  const auto each = [&](const char* token, bool keeps, const char* tail = "", double off = 1.0) {
    for (const char* s : kSettings) out.push_back({std::string(token) + ":" + s + tail, keeps, off});
  };
  for (const char* t : {"invert", "posterise", "solarise", "threshold", "edges", "stereogram"}) each(t, false);
  // The 8-bit version cuts to a whole level before its curve, and a curve is
  // steep near black: up to 13 of 255 there, all of it the bytes' error.
  each("levels", false, "", 12.0);
  for (const char* t : {"curves", "strobe", "scanlines", "colour", "colour_replace", "vignette", "grain",
                        "channel_offset", "mirror", "polar_warp", "luma_displace", "relativistic",
                        "ripple", "kaleidoscope", "mosaic", "blur", "glow", "sharpen", "breath"}) {
    each(t, std::string(t) != "mosaic" && std::string(t) != "vignette" && std::string(t) != "relativistic");
  }
  // The 8-bit key's edge moves in whole levels of brightness, this one doesn't;
  // and where Kuwahara's four corners tie, a rounding picks another of them.
  each("luma_key", true, "", 4.0);
  each("kuwahara", true, "", 5.0);
  for (const char* s : {"1:0.4:0.35:0.4:0.45::0.25:0", "1:0.9:0.8:0.0:1::1:0", "0.6:0.1:0.2:0.9:0.1::0:0",
                        "1:0.6:0.5:0.6:0.7::0.5:0"}) out.push_back({std::string("circuit_bend:") + s, false});
  for (const char* s : {"1:0.3:0.3:0.2:0.3::0.4:0:0:0", "1:0.8:0.7:0.6:0.7::0.8:0.75:2:3",
                        "0.7:0.5:0.2:0.9:0.1::0.2:0.25:1:1", "1:0.6:0.6:0.5:0.5::0.6:0.5:0:2"})
    out.push_back({std::string("tape:") + s, true});
  for (const char* s : {"1:0.5:0.35:0.6:0.04::0.6:0:0:0", "1:0.9:0.7:0.9:0.2::0.9:0:1:0",
                        "0.8:0.7:0.4:0.3:0.0::0.3:0:2:1", "1:0.6:0.5:0.8:0.5::0.0:0:0:1",
                        "1:0.5:0.4:0.5:0.3::0.7:0:0:2", "0.8:0.9:0.9:1.0:0.6::1.0:0:2:2"})
    out.push_back({std::string("melt:") + s + "@8", true});
  for (const char* s : {"1:0.5:0.3:0.4:0::0:0.5:0:0", "0.8:0.9:0.1:0.7:0.6::0.5:0.8:1:0",
                        "1:0.3:0.6:0.2:0.9::0.9:0.3:2:0", "0.5:0.7:0.4:0.5:0.2::0.2:1:0:0"})
    out.push_back({std::string("mega_ripple:") + s + "@8", false});
  for (const char* s : {"0.6:0.55:0.5:0.65:0.55::0.4:0:0", "1:0.9:0.2:1:0.9::1:0:1", "0.8:0.1:0.9:0.2:0.3::0:0:2",
                        "0.4:0.5:0.5:0.5:0::0.6:0:0"}) out.push_back({std::string("super_ripple:") + s, true});
  each("droste", true, "@8");
  each("pickup_tube", true, "@8");
  each("tape_physical", true);
  for (const char* s : {"1:0.5:0.5:0.5:0.5", "1:0.9:0.8:0.3:0.2", "0.7:0.2:0.6:0.4:0.3"})
    for (const char* q : {"0", "1", "2"})
      out.push_back({std::string("flow_mosh:") + s + "::0.5:0.5:" + q + ":0@6", true});

  // THE PROCESSOR'S. The ones that keep the last frames run eight of them.
  for (const char* t : {"motion_puppet", "pixel_sort", "block_glitch", "dye_advect", "caustics", "wavefront", "crystallise",
                        "ferrofluid", "shatter", "edge_ignite", "relight", "depth_split", "audioprint", "databend",
                        "grain_flow"}) {
    each(t, true, "", std::string(t) == "pixel_sort" ? 40.0 : 3.0);
  }
  // These quantise, fold or replace the picture, or hold it inside something.
  for (const char* t : {"temporal_dither", "reaction_bloom", "schlieren"}) each(t, false, "", 3.0);
  each("text_mode", false, "", 3.0);
  for (const char* t : {"feedback", "feedback_bloom", "scotopic", "slit_scan", "motion_mosh", "motion_trails"}) {
    each(t, true, "@8", 3.0);
  }
  // Eight frames of keeping whole steps leave the 8-bit version behind where it
  // is going (a share of a small step is none): more values out, none far.
  for (Case& c : out) {
    if (c.spec == "feedback:1:0.9:0.3:0.8:0.1@8") c.off = 6.0, c.worst = 5.0;
    if (c.spec == "motion_trails:1:0.9:0.3:0.8:0.1@8") c.off = 30.0, c.mean = 1.8, c.worst = 8.0;
  }
  each("time_cube", false, "@8", 3.0);
  for (const char* q : {"0", "1", "2"}) {
    each("chladni", true, (std::string(":") + "::" + q + "@8").c_str(), 3.0);
  }
  for (const char* s : {"1:0.5:0.6:0.1:0.5::0.0:0:0", "1:0.9:1:0.4:1:ff8800:0.0:1:0", "0.6:0.2:0.3:0.7:0.2:3366ff:0.0:0.5:0"})
    out.push_back({std::string("light_sweep:") + s + "@4", true});
  return out;
}

// The effects there are that the list above leaves out, and why none may be.
// Datamosh is the one with nothing to test here: it is done to the clip's own
// code before there is a picture, and an HDR clip's stays HDR.
inline std::vector<std::string> untested(const std::vector<Case>& list) {
  std::vector<std::string> out;
  for (int i = 1; i < static_cast<int>(effects::CueEffectKind::Count); ++i) {
    const auto kind = static_cast<effects::CueEffectKind>(i);
    if (kind == effects::CueEffectKind::Datamosh) continue;
    const std::string token = effects::cueEffectToken(kind);
    if (std::none_of(list.begin(), list.end(), [&](const Case& c) { return c.spec.rfind(token + ":", 0) == 0; })) out.push_back(token);
  }
  return out;
}

// A moving SDR picture: smooth colour, a grey ramp, bars, white and a fine
// pattern, in bytes and as the light those bytes are.
inline void sdrPicture(int w, int h, int frame, Bytes& bytes, Light& light) {
  bytes.assign(static_cast<std::size_t>(w) * h * 4, 255);
  light.assign(static_cast<std::size_t>(w) * h * 4, 1.0f);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const double u = (x + frame * 2) / static_cast<double>(w), v = y / static_cast<double>(h);
      double c[3] = {0.5 + 0.5 * std::sin(u * 9 + v * 3), 0.5 + 0.5 * std::sin(u * 5 - v * 7 + 1),
                     0.5 + 0.5 * std::cos((u + v) * 11)};
      if (x < w / 6) c[0] = c[1] = c[2] = v;
      if (y < h / 8) {
        const int k = x * 8 / w;
        for (int i = 0; i < 3; ++i) c[i] = (k >> i) & 1 ? 0.75 : 0.0;
      }
      if ((x - w * 3 / 4) * (x - w * 3 / 4) + (y - h / 2) * (y - h / 2) < h * h / 40) c[0] = c[1] = c[2] = 1.0;
      if ((x / 3 + y / 3) % 2 && x > w * 4 / 6 && y > h * 3 / 4) c[0] = c[1] = c[2] = 0.0;
      const std::size_t at = (static_cast<std::size_t>(y) * w + x) * 4;
      for (int i = 0; i < 3; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>(std::lround(c[i] * 255.0));
        light[at + i] = static_cast<float>(decoded(bytes[at + i] / 255.0));
      }
    }
  }
}

// An HDR one: a ramp from black to 4,060 nits in five sixths of it, one shade a
// pixel, and BT.2020's own three primaries up to 1,624 nits (which BT.709 can
// only hold as light below nothing) in the rest.
inline void hdrPicture(int w, int h, Light& light) {
  light.assign(static_cast<std::size_t>(w) * h * 4, 1.0f);
  static const float kWide[3][3] = {{1.6605f, -0.1246f, -0.0182f}, {-0.5876f, 1.1329f, -0.1006f}, {-0.0728f, -0.0083f, 1.1187f}};
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const std::size_t at = (static_cast<std::size_t>(y) * w + x) * 4;
      const float t = static_cast<float>(y * w + x) / static_cast<float>(w * h);
      for (int i = 0; i < 3; ++i) {
        light[at + i] = y > h * 5 / 6 ? kWide[(y - h * 5 / 6) % 3][i] * 8.0f * static_cast<float>(x) / static_cast<float>(w)
                                      : 20.0f * t * t * t;
      }
    }
  }
}

struct Seen {
  bool finite = true;
  float top = 0.0f, low = 0.0f;
  std::size_t steps = 0;   // different shades of the ramp's green, 1,023 of them to SDR white
};
inline Seen look(const Light& p, int w, int h) {
  Seen s;
  std::set<int> shades;
  for (std::size_t i = 0; i < p.size(); ++i) {
    if (!std::isfinite(p[i])) {
      s.finite = false;
      return s;
    }
    if (i % 4 == 3) continue;
    s.top = std::max(s.top, p[i]);
    s.low = std::min(s.low, p[i]);
    if (i % 4 == 1 && static_cast<int>(i / 4 / static_cast<std::size_t>(w)) < h * 5 / 6) {
      shades.insert(static_cast<int>(std::lround(encoded(p[i]) * 1023.0)));
    }
  }
  s.steps = shades.size();
  return s;
}

struct Difference {
  double mean = 0.0, off = 0.0, worst = 0.0;   // in 255ths; off: percent more than 3 out
};
// Bytes against light: the light as bytes would hold it, past white is white.
inline Difference compare(const Bytes& bytes, const Light& light) {
  Difference d;
  std::size_t off = 0;
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    const double v = i % 4 == 3 ? light[i] * 255.0 : encoded(light[i]) * 255.0;
    const double e = std::abs(std::clamp(v, 0.0, 255.0) - bytes[i]);
    d.mean += e;
    d.worst = std::max(d.worst, e);
    if (e > 3.0) ++off;
  }
  d.mean /= static_cast<double>(std::max<std::size_t>(1, bytes.size()));
  d.off = 100.0 * static_cast<double>(off) / static_cast<double>(std::max<std::size_t>(1, bytes.size()));
  return d;
}

inline effects::CueEffectContext contextAt(int w, int h, int frame, std::vector<std::vector<std::uint8_t>>& state) {
  effects::CueEffectContext c;
  c.width = w;
  c.height = h;
  c.frameIndex = static_cast<std::uint64_t>(12 + frame);
  c.seconds = (12 + frame) / 30.0;
  c.effectState = &state;
  // What a deck hands the effects that ask for it: a driver clip's motion, the
  // sound it plays, and a way to draw letters (plain blocks here).
  static const motion::MotionField field = [] {
    motion::MotionField f;
    f.cols = 20;
    f.rows = 12;
    f.sourceWidth = 320;
    f.sourceHeight = 180;
    for (int i = 0; i < 240; ++i) {
      f.dx.push_back(static_cast<decltype(f.dx)::value_type>(i % 7 - 3));
      f.dy.push_back(static_cast<decltype(f.dy)::value_type>(i % 5 - 2));
    }
    return f;
  }();
  static const std::vector<float> sound = [] {
    std::vector<float> v(4800);
    for (std::size_t i = 0; i < v.size(); ++i) v[i] = 0.8f * std::sin(static_cast<float>(i) * 0.05f);
    return v;
  }();
  c.motion = &field;
  c.audioSamples = sound.data();
  c.audioSampleCount = sound.size();
  constexpr int kLetters = 40;
  const auto letters = [](std::uint8_t* px, int pw, int ph) {
    const int cw = std::max(3, pw / kLetters), rows = std::max(1, ph / std::max(4, cw * 7 / 5));
    for (int cy = 0; cy < rows; ++cy) {
      for (int cx = 0; cx < kLetters; ++cx) {
        const int x0 = cx * pw / kLetters, x1 = (cx + 1) * pw / kLetters, y0 = cy * ph / rows, y1 = (cy + 1) * ph / rows;
        int sum[3] = {}, n = 0;
        for (int y = y0; y < y1; ++y)
          for (int x = x0; x < x1; ++x, ++n)
            for (int k = 0; k < 3; ++k) sum[k] += px[(static_cast<std::size_t>(y) * pw + x) * 4 + k];
        for (int y = y0; y < y1; ++y)
          for (int x = x0; x < x1; ++x)
            for (int k = 0; k < 3; ++k)
              px[(static_cast<std::size_t>(y) * pw + x) * 4 + k] =
                x > x0 && y > y0 && (x + y) % 3 ? static_cast<std::uint8_t>(sum[k] / std::max(1, n)) : std::uint8_t {0};
      }
    }
  };
  c.textMode = letters;
  c.textModeDeep = [letters](float* px, int pw, int ph) { deepfx::textMode(px, pw, ph, kLetters, true, letters); };
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  c.pickupOwner = 7;
  c.pickupSourceSeconds = c.seconds;
#endif
  return c;
}

// Everything but the effects: the picture in and out untouched, the roll-off
// for an SDR output, and the cue's own colour controls and key.
inline int checkCarriage(Runner& run, int w, int h) {
  int wrong = 0;
  const auto say = [&](const char* what, bool ok, const std::string& detail) {
    std::printf("  %-58s %s%s\n", what, ok ? "ok" : "WRONG", detail.empty() ? "" : (" (" + detail + ")").c_str());
    std::fflush(stdout);
    if (!ok) ++wrong;
  };
  std::vector<std::vector<std::uint8_t>> state(1);
  const auto ctx = contextAt(w, h, 0, state);
  Light in, out;
  Bytes bytes, graded;
  std::string why;
  hdrPicture(w, h, in);
  char text[160];

  // A half float holds 11 bits of a number: 1/1024 of it is the pass, and what
  // the way to the effects' own scale and back costs is a little more.
  if (!run.hdr(in, w, h, {}, ctx, false, {}, out, why)) {
    say("an HDR picture goes through with nothing done to it", false, why);
    return wrong;
  }
  // As HDR10 would hold them: how far a value moved, in codes of 1,023, and how
  // many of the ramp's codes are still there.
  const auto code = [](double light) {
    const double m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
    const double c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
    const double v = std::pow(std::clamp(light * 203.0 / 10000.0, 0.0, 1.0), m1);
    return 1023.0 * std::pow((c1 + c2 * v) / (1.0 + c3 * v), m2);
  };
  double worst = 0.0, moved = 0.0;
  std::set<int> had, has;
  for (std::size_t i = 0; i < in.size(); ++i) {
    if (i % 4 == 3) continue;
    const double was = in[i];
    if (std::abs(was) >= 1e-3) worst = std::max(worst, std::abs(out[i] - was) / std::abs(was));
    if (was < 0.0) continue;
    moved = std::max(moved, std::abs(code(out[i]) - code(was)));
    had.insert(static_cast<int>(std::lround(code(was))));
    has.insert(static_cast<int>(std::lround(code(out[i]))));
  }
  const Seen a = look(in, w, h), b = look(out, w, h);
  std::snprintf(text, sizeof text, "within %.2f%% of its light and %.2f of an HDR10 code, brightest %.0f nits of %.0f, %zu codes of %zu",
                worst * 100.0, moved, b.top * 203.0, a.top * 203.0, has.size(), had.size());
  say("an HDR picture goes through with nothing done to it", worst < 0.006 && moved < 0.5 && has.size() + 2 >= had.size() && b.low < -4.0f, text);

  // An SDR output: core/hdr_to_sdr.hpp's own curve, once.
  worst = 0.0;
  if (run.hdr(in, w, h, {}, ctx, true, {}, out, why)) {
    for (std::size_t p = 0; p + 3 < in.size(); p += 4) {
      const double r = std::max(0.0f, in[p]), g = std::max(0.0f, in[p + 1]), bl = std::max(0.0f, in[p + 2]);
      const double top = std::max({r, g, bl}), k = top > 0.0 ? core::hdr::rolloff(top) / top : 1.0;
      worst = std::max({worst, std::abs(out[p] - r * k), std::abs(out[p + 1] - g * k), std::abs(out[p + 2] - bl * k)});
    }
    std::snprintf(text, sizeof text, "worst %.4f of white, brightest %.4f", worst, look(out, w, h).top);
    say("for an SDR output its highlights are rolled off once", worst < 0.004, text);
  } else {
    say("for an SDR output its highlights are rolled off once", false, why);
  }

  // The cue's own controls, against the processor's (core/pixel_effects.hpp).
  sdrPicture(w, h, 0, bytes, in);
  struct Grade {
    const char* name;
    gpu::HdrLook look;
  };
  std::vector<Grade> grades(4);
  grades[0] = {"brightness and contrast", {1.2f, 0.8f, 1.0f, 0.0f}};
  grades[1] = {"saturation", {1.0f, 1.0f, 1.6f, 0.0f}};
  grades[2] = {"hue", {1.0f, 1.0f, 1.0f, 70.0f}};
  grades[3].name = "a key and its edge";
  grades[3].look.key = true;
  grades[3].look.keyColour[1] = 200.0f;
  grades[3].look.keyTolerance = 140.0f;
  grades[3].look.keySoftness = 50.0f;
  for (const Grade& g : grades) {
    graded = bytes;
    ::applyCueVisualEffectsToPixels(graded, g.look.key,
                                  SDL_Color {static_cast<Uint8>(g.look.keyColour[0]), static_cast<Uint8>(g.look.keyColour[1]),
                                             static_cast<Uint8>(g.look.keyColour[2]), 255},
                                  g.look.keyTolerance, g.look.keySoftness, g.look.brightness, g.look.contrast,
                                  g.look.saturation, g.look.hueShift);
    const std::string name = std::string("the cue's ") + g.name;
    if (!run.hdr(in, w, h, {}, ctx, false, g.look, out, why)) {
      say(name.c_str(), false, why);
      continue;
    }
    const Difference d = compare(graded, out);
    std::snprintf(text, sizeof text, "mean %.2f of 255, %.2f%% off, worst %.0f", d.mean, d.off, d.worst);
    say(name.c_str(), d.mean < 1.0 && d.off < 0.5, text);
  }
  return wrong;
}

// One effect: the SDR picture the same as its 8-bit version draws it, and the
// HDR one with nothing broken and, where it should, nothing lost.
inline bool checkEffect(Runner* card, const Case& c, int w, int h) {
  effects::CueEffect e;
  int frames = 1;
  if (!parseSpec(c.spec, e, frames)) {
    std::printf("  %-50s UNKNOWN\n", c.spec.c_str());
    return false;
  }
  Processor processor;
  Runner& run = card && !deepfx::draws(e.kind) ? *card : processor;
  const std::vector<effects::CueEffect> stack {e};
  std::vector<std::vector<std::uint8_t>> a(1), b(1), s(1);
  Bytes bytes, inBytes;
  Light light, large, hdr, shown;
  std::string why;
  run.fresh();
  for (int f = 0; f < frames; ++f) {
    sdrPicture(w, h, f, bytes, light);
    if (!run.sdr(bytes, w, h, stack, contextAt(w, h, f, a), inBytes)) {
      std::printf("  %-50s its 8-bit version did not run\n", c.spec.c_str());
      return false;
    }
    if (!run.hdr(light, w, h, stack, contextAt(w, h, f, b), false, {}, large, why)) {
      std::printf("  %-50s did not run: %s\n", c.spec.c_str(), why.c_str());
      return false;
    }
  }
  const Difference d = compare(inBytes, large);
  run.fresh();
  hdrPicture(w, h, hdr);
  const Seen in = look(hdr, w, h);
  for (int f = 0; f < frames; ++f) {
    if (!run.hdr(hdr, w, h, stack, contextAt(w, h, f, s), false, {}, shown, why)) {
      std::printf("  %-50s did not run on HDR: %s\n", c.spec.c_str(), why.c_str());
      return false;
    }
  }
  const Seen out = look(shown, w, h);
  const bool same = d.mean < c.mean && d.off < c.off && d.worst <= c.worst;
  const bool sound = out.finite && out.top < 80.0f;
  // 8 bits can show 256 shades and nothing brighter than white.
  const bool kept = !c.keeps || (out.steps > 512 && out.top > 1.2f);
  std::printf("  %-50s SDR mean %4.2f off %5.2f%% worst %3.0f | HDR to %5.0f nits (in: %.0f), %4zu shades  %s%s%s%s\n",
              c.spec.c_str(), d.mean, d.off, d.worst, out.top * 203.0, in.top * 203.0, out.steps,
              same && sound && kept ? "ok" : "", same ? "" : "NOT THE SAME EFFECT ", sound ? "" : "BROKEN ",
              kept ? "" : "LOST ITS HDR");
  std::fflush(stdout);
  return same && sound && kept;
}

// STACKS WITH BOTH (gpu::runGpuEffectsHdr cuts them into parts): the whole
// stack at once, against its effects run one after the other.
inline bool checkParts(Runner& card, int w, int h) {
  struct Stack {
    const char* effects[4];
    int frames;
  };
  const Stack list[] = {
    {{"feedback:0.8:0.4:0.6:0.4:0.3", "", "", ""}, 6},
    {{"blur:0.4", "caustics:0.6", "glow:0.5", ""}, 1},
    {{"shatter:0.7", "relight:0.5", "blur:0.5", ""}, 1},
    {{"scotopic:0.8", "invert:0.3", "feedback_bloom:0.7:0.4:0.6", ""}, 6},
    {{"melt:0.5:0.4:0.5", "melt:0.8:0.7:0.2", "", ""}, 1},
    {{"melt:0.5:0.4:0.5", "wavefront:0.6", "melt:0.8:0.7:0.2", ""}, 1},
    // Not wavefront after the glow: it jumps at a brightness, so the half step
    // the glow is rounded by on its way through the chain moves a whole line.
    {{"glow:0.5", "melt:0.5:0.4:0.5", "relight:0.6", "melt:0.8:0.7:0.2"}, 1},
  };
  bool right = true;
  for (const Stack& s : list) {
    std::vector<effects::CueEffect> stack;
    std::string name;
    for (const char* spec : s.effects) {
      if (!*spec) continue;
      effects::CueEffect e;
      int frames = 1;
      if (!parseSpec(spec, e, frames)) {
        std::printf("  parts %-44s UNKNOWN\n", spec);
        right = false;
        continue;
      }
      stack.push_back(e);
      name += (name.empty() ? "" : " + ") + std::string(effects::cueEffectToken(e.kind));
    }
    Light in, whole, chain;
    hdrPicture(w, h, in);
    std::string why;
    bool ran = true;
    Processor processor;
    std::vector<std::vector<std::uint8_t>> a(stack.size()), b(stack.size());
    for (int f = 0; f < s.frames && ran; ++f) {
      chain = in;
      for (std::size_t i = 0; i < stack.size() && ran; ++i) {
        std::vector<effects::CueEffect> one = stack;
        for (std::size_t k = 0; k < one.size(); ++k) one[k].bypassed = k != i;
        Light next;
        if (!deepfx::draws(stack[i].kind)) card.fresh();
        Runner& run = deepfx::draws(stack[i].kind) ? static_cast<Runner&>(processor) : card;
        ran = run.hdr(chain, w, h, one, contextAt(w, h, f, a), false, {}, next, why);
        chain.swap(next);
      }
    }
    card.fresh();
    for (int f = 0; f < s.frames && ran; ++f) ran = card.hdr(in, w, h, stack, contextAt(w, h, f, b), false, {}, whole, why);
    card.fresh();
    // Compared as a wall shows them, in the effects' own steps.
    double worst = 0.0;
    std::size_t off = 0;
    for (std::size_t i = 0; ran && i < whole.size(); ++i) {
      const double x = std::clamp(static_cast<double>(whole[i]), 0.0, 50.0), y = std::clamp(static_cast<double>(chain[i]), 0.0, 50.0);
      const double d = std::abs(std::pow(x, 1.0 / 2.4) - std::pow(y, 1.0 / 2.4)) * 255.0;
      worst = std::max(worst, d);
      off += d > 2.0;
    }
    const bool ok = ran && whole.size() == chain.size() && !whole.empty() && off * 1000 < whole.size();
    std::printf("  parts %-44s worst %5.2f, %zu values off  %s%s\n", name.c_str(), worst, off, ok ? "ok" : "NOT ITS EFFECTS IN TURN ",
                ran ? "" : why.c_str());
    right = right && ok;
  }
  return right;
}

// `card` null: only the processor's effects, on a computer whose card has no
// high-precision ones.
inline int checkAll(Runner* card, const std::vector<std::string>& only, int w = 320, int h = 180) {
  int wrong = only.empty() && card ? checkCarriage(*card, w, h) : 0, ran = 0, left = 0;
  if (only.empty() && card && card->takesParts() && !checkParts(*card, w, h)) ++wrong;
  if (only.empty() && card && !card->transitions(w, h)) ++wrong;
  const std::vector<Case> all = cases();
  for (const std::string& name : untested(all)) {
    std::printf("  %-50s IS TESTED BY NOTHING\n", name.c_str());
    ++wrong;
  }
  std::vector<Case> list;
  if (only.empty()) list = all;
  for (const std::string& o : only) {
    const std::size_t had = list.size();
    if (o.find(':') != std::string::npos) list.push_back({o, false, 100.0});
    for (const Case& c : all)
      if (c.spec.rfind(o + ":", 0) == 0) list.push_back(c);
    if (list.size() == had) {
      std::printf("  %-50s UNKNOWN\n", o.c_str());
      ++wrong;
    }
  }
  for (const Case& c : list) {
    effects::CueEffect e;
    int frames = 1;
    if (!card && parseSpec(c.spec, e, frames) && !deepfx::draws(e.kind)) {
      ++left;
      continue;
    }
    ++ran;
    if (!checkEffect(card, c, w, h)) ++wrong;
  }
  if (ran == 0) ++wrong;   // nothing asked is nothing shown
  std::printf("hdr effects: %d settings of the effects, %s\n", ran, wrong ? (std::to_string(wrong) + " WRONG").c_str() : "all right");
  if (left) std::printf("hdr effects: %d settings need a card with high-precision effects and were not run\n", left);
  std::fflush(stdout);
  return wrong ? 1 : 0;
}

// Deckboy --hdr-effects-check [effect ...]; and --effect-cost WxH [effect ...]:
// what each effect costs this card, in 8 bits and in HDR (hdr_effects_check.cpp).
int runCheck(const std::vector<std::string>& only);
int runCost(int w, int h, const std::vector<std::string>& only);

}  // namespace deckboy::hdreffects
