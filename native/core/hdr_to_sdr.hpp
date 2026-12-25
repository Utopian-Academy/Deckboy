// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// hdr_to_sdr.hpp -- an HDR10 (PQ) or HLG picture, made right for an SDR output.
//
// Measured 2026-10-15 (tools/check_hdr_sources.py): handed to SDL as a
// BT.2020 PQ/HLG texture, an HDR clip came out DIM on Direct3D 11 -- the
// 203-nit reference white at 149 of 255, colours washed out, and the result
// depending on the desktop's own HDR settings -- and BLACK on the software
// renderer, which cannot draw that colourspace at all. So Deckboy does the
// conversion itself, the same on every platform and every display:
//
//  - the signal is decoded to display light in nits (PQ absolute; HLG on a
//    1000-nit display, its OOTF gamma 1.2)
//  - BT.2020 primaries to BT.709, linear
//  - the BT.2408 reference white, 203 nits, is SDR white
//  - up to 90% of that is unchanged, so the 75% bars come back as 191/0;
//    above it the brightest channel eases into SDR white instead of clipping
//    (hue kept: all three channels scaled together)
//  - BT.1886 (gamma 2.4) for the SDR display
//
// SDL-free. Input: 4:2:0 Y'CbCr at 10 to 12 bits as a decoder makes it
// (convert420), or 4:4:4 at 16 bits a sample, where swscale brings any other
// layout first (convert). Output: 8-bit RGBA -- and, for an
// HDR output, the same picture as LINEAR LIGHT too (half floats, BT.709
// primaries, 1.0 = the 203-nit reference white, highlights kept above it: the
// units an HDR output's float compositor holds), made in the same pass.
// ============================================================================

#pragma once

#include <algorithm>
#include <atomic>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <future>
#include <thread>
#include <limits>
#include <memory>
#include <vector>

namespace deckboy::core::hdr {

enum class Transfer { Sdr, Pq, Hlg };

constexpr double kReferenceWhiteNits = 203.0;   // ITU-R BT.2408
constexpr double kHlgDisplayPeakNits = 1000.0;  // the BT.2100 HLG reference display
constexpr double kKnee = 0.9;                   // of reference white: unchanged below

// The highlight roll-off, in units of reference white: exact up to the knee,
// then an exponential ease whose slope matches at the knee and which never
// reaches 1 -- so SDR white is approached, not slammed into.
inline double rolloff(double x) {
  if (x <= kKnee) return x;
  const double room = 1.0 - kKnee;
  return kKnee + room * (1.0 - std::exp(-(x - kKnee) / room));
}

// A float as an IEEE half, by two 512-entry tables indexed by the float's sign
// and exponent (van der Zijp, "Fast Half Float Conversions"): no branches, a
// table read and a shift a channel. Truncates the mantissa (at most one half
// step, 0.1%). For the linear-light copy, whose values run from 0 to
// 10000 / 203 (about 49), well inside a half's range. A branching version cost
// 6-8 ms more a 4K frame (measured).
struct HalfTables {
  std::uint16_t base[512];
  std::uint8_t shift[512];
  HalfTables() {
    for (int i = 0; i < 256; ++i) {
      const int e = i - 127;
      std::uint16_t b = 0;
      std::uint8_t sh = 24;
      if (e < -24) {            // too small: zero
        b = 0x0000; sh = 24;
      } else if (e < -14) {     // a half subnormal
        b = static_cast<std::uint16_t>(0x0400 >> (-e - 14));
        sh = static_cast<std::uint8_t>(-e - 1);
      } else if (e <= 15) {     // a normal half
        b = static_cast<std::uint16_t>((e + 15) << 10);
        sh = 13;
      } else if (e < 128) {     // too big: infinity
        b = 0x7c00; sh = 24;
      } else {                  // infinity and NaN stay so
        b = 0x7c00; sh = 13;
      }
      base[i] = b;
      base[i | 0x100] = static_cast<std::uint16_t>(b | 0x8000);
      shift[i] = sh;
      shift[i | 0x100] = sh;
    }
  }
};

inline std::uint16_t floatToHalf(float f) {
  static const HalfTables tables;
  std::uint32_t x = 0;
  std::memcpy(&x, &f, sizeof(x));
  const std::uint32_t i = x >> 23;   // sign and exponent, 0..511
  return static_cast<std::uint16_t>(tables.base[i] + ((x & 0x007fffffu) >> tables.shift[i]));
}

// Buffers for the linear-light copy, used again once no frame holds them: a
// 4K copy is 66 MB, and making (and zeroing) a new one every frame cost about
// as much as filling it. One pool per decode thread; a buffer is free when the
// pool's is its only reference. Past eight in use, a frame gets one of its own.
class LinearBufferPool {
 public:
  std::shared_ptr<std::vector<std::uint16_t>> take(std::size_t samples) {
    for (auto& buffer : pool_) {
      if (buffer.use_count() == 1) {
        // The last reader let go on another thread: its reads are over first.
        std::atomic_thread_fence(std::memory_order_acquire);
        if (buffer->size() != samples) buffer->assign(samples, 0);   // a new size: once
        return buffer;
      }
    }
    auto buffer = std::make_shared<std::vector<std::uint16_t>>(samples);
    if (pool_.size() < 8) pool_.push_back(buffer);
    return buffer;
  }

 private:
  std::vector<std::shared_ptr<std::vector<std::uint16_t>>> pool_;
};

inline double pqToNits(double e) {
  const double m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
  const double c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
  const double p = std::pow(std::clamp(e, 0.0, 1.0), 1.0 / m2);
  return 10000.0 * std::pow(std::max(p - c1, 0.0) / (c2 - c3 * p), 1.0 / m1);
}

// HLG signal to SCENE light, 0..1 (inverse OETF, BT.2100).
inline double hlgToScene(double e) {
  const double a = 0.17883277, b = 0.28466892, c = 0.55991073;
  e = std::clamp(e, 0.0, 1.0);
  return e <= 0.5 ? e * e / 3.0 : (std::exp((e - c) / a) + b) / 12.0;
}

struct Source {
  Transfer transfer = Transfer::Pq;
  bool bt2020Primaries = true;
  double kr = 0.2627, kb = 0.0593;  // the Y'CbCr matrix (BT.2020 NCL unless tagged otherwise)
  bool fullRange = false;
  int bitDepth = 10;                // what the 16-bit samples were before scaling up
};

class Converter {
 public:
  explicit Converter(const Source& source) : s_(source) {
    // Signal (0..1, 4096 steps) -> linear light in units of reference white,
    // for PQ; scene light for HLG (the OOTF needs all three channels).
    for (int i = 0; i < kLut; ++i) {
      const double e = static_cast<double>(i) / (kLut - 1);
      eotf_[i] = static_cast<float>(s_.transfer == Transfer::Pq ? pqToNits(e) / kReferenceWhiteNits
                                                               : hlgToScene(e));
    }
    // Linear (0..1 of SDR white) -> 8-bit BT.1886 code. 64K steps, indexed
    // directly: a 4096-step linear table has no step below code 8 (dark
    // scenes band) and a square-root index cost a sqrt and a round per channel
    // per pixel -- most of a 4K frame's 68 ms (measured).
    for (int i = 0; i < kEncode; ++i) {
      encode_[i] = static_cast<std::uint8_t>(
        std::lround(255.0 * std::pow(static_cast<double>(i) / (kEncode - 1), 1.0 / 2.4)));
    }
    // HLG's Ys^0.2 (the OOTF), tabled over Ys.
    for (int i = 0; i < kLut; ++i) {
      ootf_[i] = static_cast<float>(kHlgDisplayPeakNits / kReferenceWhiteNits *
                                    std::pow(static_cast<double>(i) / (kLut - 1), 0.2));
    }
    for (int i = 0; i < kLut; ++i) {
      roll_[i] = static_cast<float>(rolloff(kKnee + static_cast<double>(kRollSpan) * i / (kLut - 1)));
    }
    eotf_[kLut] = eotf_[kLut - 1];
    ootf_[kLut] = ootf_[kLut - 1];
    roll_[kLut] = roll_[kLut - 1];
    const double scale = static_cast<double>(1 << (s_.bitDepth - 8));
    const double sampleMax = static_cast<double>((1 << s_.bitDepth) - 1);
    // 16-bit samples back to the source's code values.
    toCode_ = static_cast<float>(sampleMax / 65535.0);
    yOff_ = s_.fullRange ? 0.0f : static_cast<float>(16.0 * scale);
    yGain_ = static_cast<float>(1.0 / (s_.fullRange ? sampleMax : 219.0 * scale));
    cOff_ = static_cast<float>(s_.fullRange ? (sampleMax + 1) / 2.0 : 128.0 * scale);
    cGain_ = static_cast<float>(1.0 / (s_.fullRange ? sampleMax : 224.0 * scale));
  }

  // One output pixel from one Y'CbCr sample triple (16-bit). With `linear`,
  // also the pixel as linear light before the roll-off (4 halves, RGBA).
  void pixel(std::uint16_t y16, std::uint16_t cb16, std::uint16_t cr16, std::uint8_t* rgba,
             std::uint16_t* linear = nullptr) const {
    const float y = (y16 * toCode_ - yOff_) * yGain_;
    const float cb = (cb16 * toCode_ - cOff_) * cGain_;
    const float cr = (cr16 * toCode_ - cOff_) * cGain_;
    const float kr = static_cast<float>(s_.kr), kb = static_cast<float>(s_.kb), kg = 1.0f - kr - kb;
    const float rp = y + 2.0f * (1.0f - kr) * cr;
    const float bp = y + 2.0f * (1.0f - kb) * cb;
    const float gp = (y - kr * rp - kb * bp) / kg;
    float r = lookup(eotf_, rp), g = lookup(eotf_, gp), b = lookup(eotf_, bp);
    if (s_.transfer == Transfer::Hlg) {
      // OOTF on the 1000-nit reference display: Fd = Lw * Ys^(gamma-1) * Es.
      const float ys = std::max(0.0f, kr * r + kg * g + kb * b);
      const float k = lookup(ootf_, ys);
      r *= k; g *= k; b *= k;
    }
    if (s_.bt2020Primaries) {
      const float r7 = 1.6605f * r - 0.5876f * g - 0.0728f * b;   // ITU-R BT.2087, 2020 -> 709
      const float g7 = -0.1246f * r + 1.1329f * g - 0.0083f * b;
      const float b7 = -0.0182f * r - 0.1006f * g + 1.1187f * b;
      r = r7; g = g7; b = b7;
    }
    r = std::max(r, 0.0f); g = std::max(g, 0.0f); b = std::max(b, 0.0f);  // outside BT.709: clipped
    if (linear) {
      linear[0] = floatToHalf(r);
      linear[1] = floatToHalf(g);
      linear[2] = floatToHalf(b);
      linear[3] = 0x3c00;   // 1.0
    }
    const float m = std::max({r, g, b});
    if (m > static_cast<float>(kKnee)) {
      const float k = static_cast<float>(rolloff(m) / m);
      r *= k; g *= k; b *= k;
    }
    rgba[0] = encodeLinear(r);
    rgba[1] = encodeLinear(g);
    rgba[2] = encodeLinear(b);
    rgba[3] = 255;
  }

  // A row, a stretch of it at a time: the same arithmetic as pixel(), which
  // stays the reference, laid out so the compiler does four or eight pixels at
  // once and only the table reads go one by one. pixel() took a 4K frame past
  // a 30 fps clip's 33 ms on twelve cores, most of it in the roll-off's
  // exponential and in doing one channel at a time.
  void row(const std::uint16_t* yIn, const std::uint16_t* cbIn, const std::uint16_t* crIn, int width,
           std::uint8_t* rgba, std::uint16_t* linear) const {
    constexpr int kRun = 256;
    alignas(32) float r[kRun], g[kRun], b[kRun], part[3][kRun];
    alignas(32) std::int32_t at[3][kRun];
    const float kr = static_cast<float>(s_.kr), kb = static_cast<float>(s_.kb), kg = 1.0f - kr - kb;
    const float rCr = 2.0f * (1.0f - kr), bCb = 2.0f * (1.0f - kb);
    const float gCr = kr * rCr / kg, gCb = kb * bCb / kg;
    const float top = static_cast<float>(kLut - 1);
    const float yGain = toCode_ * yGain_, yOff = yOff_ * yGain_;
    const float cGain = toCode_ * cGain_, cOff = cOff_ * cGain_;
    // An index into a table and how far past it: 0 and below reads the first
    // entry, the top and above the last (the tables hold one entry more).
    // Clamped in one loop and split in the next: in a single loop the compiler
    // turns the clamp back into a branch and does one pixel at a time.
    auto place = [top](float* e, std::int32_t* index, float* past, int n) {
      for (int i = 0; i < n; ++i) e[i] = e[i] > 0.0f ? e[i] : 0.0f;
      for (int i = 0; i < n; ++i) e[i] = e[i] < top ? e[i] : top;
      for (int i = 0; i < n; ++i) {
        index[i] = static_cast<std::int32_t>(e[i]);
        past[i] = e[i] - static_cast<float>(index[i]);
      }
    };
    for (int from = 0; from < width; from += kRun) {
      const int n = std::min(kRun, width - from);
      const std::uint16_t* const ys = yIn + from;
      const std::uint16_t* const cbs = cbIn + from;
      const std::uint16_t* const crs = crIn + from;
      for (int i = 0; i < n; ++i) {
        const float y = static_cast<float>(ys[i]) * yGain - yOff;
        const float cb = static_cast<float>(cbs[i]) * cGain - cOff;
        const float cr = static_cast<float>(crs[i]) * cGain - cOff;
        r[i] = (y + rCr * cr) * top;
        g[i] = (y - gCr * cr - gCb * cb) * top;
        b[i] = (y + bCb * cb) * top;
      }
      place(r, at[0], part[0], n);
      place(g, at[1], part[1], n);
      place(b, at[2], part[2], n);
      for (int i = 0; i < n; ++i) {
        r[i] = eotf_[at[0][i]] + (eotf_[at[0][i] + 1] - eotf_[at[0][i]]) * part[0][i];
        g[i] = eotf_[at[1][i]] + (eotf_[at[1][i] + 1] - eotf_[at[1][i]]) * part[1][i];
        b[i] = eotf_[at[2][i]] + (eotf_[at[2][i] + 1] - eotf_[at[2][i]]) * part[2][i];
      }
      if (s_.transfer == Transfer::Hlg) {
        for (int i = 0; i < n; ++i) part[1][i] = (kr * r[i] + kg * g[i] + kb * b[i]) * top;
        place(part[1], at[0], part[0], n);
        for (int i = 0; i < n; ++i) part[1][i] = ootf_[at[0][i]] + (ootf_[at[0][i] + 1] - ootf_[at[0][i]]) * part[0][i];
        for (int i = 0; i < n; ++i) {
          r[i] *= part[1][i];
          g[i] *= part[1][i];
          b[i] *= part[1][i];
        }
      }
      if (s_.bt2020Primaries) {
        for (int i = 0; i < n; ++i) {
          const float r7 = 1.6605f * r[i] - 0.5876f * g[i] - 0.0728f * b[i];   // ITU-R BT.2087, 2020 -> 709
          const float g7 = -0.1246f * r[i] + 1.1329f * g[i] - 0.0083f * b[i];
          const float b7 = -0.0182f * r[i] - 0.1006f * g[i] + 1.1187f * b[i];
          r[i] = r7;
          g[i] = g7;
          b[i] = b7;
        }
      }
      // Outside BT.709: clipped. And the brightest channel, for the roll-off.
      for (int i = 0; i < n; ++i) {
        r[i] = r[i] > 0.0f ? r[i] : 0.0f;
        g[i] = g[i] > 0.0f ? g[i] : 0.0f;
        b[i] = b[i] > 0.0f ? b[i] : 0.0f;
      }
      if (linear) {
        // floatToHalf() for numbers from 0 to 50, by arithmetic: the exponent
        // moved over for a normal half, a count of its smallest step below.
        const float* const from3[3] = {r, g, b};
        for (int c = 0; c < 3; ++c) {
          const float* const v = from3[c];
          for (int i = 0; i < n; ++i) at[c][i] = static_cast<std::int32_t>(v[i] * 16777216.0f);
          for (int i = 0; i < n; ++i) {
            const std::int32_t bits = std::bit_cast<std::int32_t>(v[i]);
            const std::int32_t normal = (bits - 0x38000000) >> 13, tiny = at[c][i];
            at[c][i] = bits >= 0x38800000 ? normal : tiny;
          }
        }
        std::uint16_t* const lin = linear + static_cast<std::size_t>(from) * 4;
        for (int i = 0; i < n; ++i) {
          lin[i * 4] = static_cast<std::uint16_t>(at[0][i]);
          lin[i * 4 + 1] = static_cast<std::uint16_t>(at[1][i]);
          lin[i * 4 + 2] = static_cast<std::uint16_t>(at[2][i]);
          lin[i * 4 + 3] = 0x3c00;   // 1.0
        }
      }
      // The roll-off, from its table: its first entry is the knee, so below
      // the knee the gain comes out as knee / knee, 1.
      constexpr float knee = static_cast<float>(kKnee);
      for (int i = 0; i < n; ++i) {
        float m = r[i] > g[i] ? r[i] : g[i];
        m = m > b[i] ? m : b[i];
        part[2][i] = m > knee ? m : knee;
      }
      for (int i = 0; i < n; ++i) part[1][i] = (part[2][i] - knee) * (top / kRollSpan);
      place(part[1], at[0], part[0], n);
      const float scale = static_cast<float>(kEncode - 1);
      for (int i = 0; i < n; ++i) {
        part[1][i] = (roll_[at[0][i]] + (roll_[at[0][i] + 1] - roll_[at[0][i]]) * part[0][i]) / part[2][i] * scale;
      }
      for (int c = 0; c < 3; ++c) {
        float* const v = c == 0 ? r : c == 1 ? g : b;
        for (int i = 0; i < n; ++i) v[i] = v[i] * part[1][i] + 0.5f;
        for (int i = 0; i < n; ++i) v[i] = v[i] < scale ? v[i] : scale;
        for (int i = 0; i < n; ++i) at[c][i] = static_cast<std::int32_t>(v[i]);
      }
      std::uint8_t* const out = rgba + static_cast<std::size_t>(from) * 4;
      const std::uint8_t* const encode = encode_.data();
      for (int i = 0; i < n; ++i) {
        out[i * 4] = encode[at[0][i]];
        out[i * 4 + 1] = encode[at[1][i]];
        out[i * 4 + 2] = encode[at[2][i]];
        out[i * 4 + 3] = 255;
      }
    }
  }

  // Planar 4:4:4, 16-bit; rows across the cores. `linear` (width * 4 halves
  // a row, tightly packed), when given, gets the linear-light copy too.
  void convert(const std::uint16_t* yPlane, const std::uint16_t* cbPlane, const std::uint16_t* crPlane,
               int strideSamples, int width, int height, std::uint8_t* rgba, int rgbaStride,
               std::uint16_t* linear = nullptr) const {
    inBands(height, [=, this](int y0, int y1) {
      for (int y = y0; y < y1; ++y) {
        const std::size_t at = static_cast<std::size_t>(y) * strideSamples;
        std::uint8_t* out = rgba + static_cast<std::size_t>(y) * rgbaStride;
        std::uint16_t* lin = linear ? linear + static_cast<std::size_t>(y) * width * 4 : nullptr;
        row(yPlane + at, cbPlane + at, crPlane + at, width, out, lin);
      }
    });
  }

  // 4:2:0 as a decoder makes it. `step` is 1 for a chroma plane each and 2 for
  // one plane with the two side by side (P010: cr is cb + 1); `down` is how far
  // the sample sits above bit 0 (P010: 16 less the depth). Strides in samples.
  struct Planes420 {
    const std::uint16_t* y = nullptr;
    const std::uint16_t* cb = nullptr;
    const std::uint16_t* cr = nullptr;
    int yStride = 0, cStride = 0, step = 1, down = 0;
    int firstRow = 0, firstChromaRow = 0;   // which rows y and the chroma begin with
  };
  bool takes420() const { return s_.bitDepth >= 10 && s_.bitDepth <= 12; }

  // The same picture from 4:2:0, 10 to 12 bits. The chroma is brought up here,
  // on the bands' threads, instead of by swscale on one: a 4K frame comes
  // through a pipe as 25 MB and not 50, and one from the decoder in this
  // process skips a whole pass. Each chroma sample stands
  // in the middle of its 2x2 and its neighbours weigh in by distance (9, 3, 3
  // and 1 sixteenths). Width and height even.
  //
  // `turns` clockwise quarter turns make a phone's portrait clip upright on the
  // way (`width` and `height` are the size it is stored at; a quarter swaps them
  // in the result). THE SAMPLES are turned, 64 rows of the result at a time,
  // and then converted: 3 bytes a pixel where the finished picture is 4 and an
  // HDR output's copy 8 more, which are then written in order.
  void convert420(const Planes420& in, int width, int height, std::uint8_t* rgba, int rgbaStride,
                  std::uint16_t* linear = nullptr, int turns = 0) const {
    if (turns == 0) {
      inBands(height, [=, this](int y0, int y1) {
        rows420(in, width, height, y0, y1, rgba, rgbaStride, linear);
      });
      return;
    }
    const int outW = turns == 2 ? width : height, outH = turns == 2 ? height : width;
    inBands(outH, [=, this](int from, int to) {
      constexpr int kBlock = 64;
      const int halfW = outW / 2, halfH = outH / 2;
      std::vector<std::uint16_t> luma(static_cast<std::size_t>(outW) * kBlock);
      // The chroma rows of the block and one more on either side, which its
      // first and last rows are blended with.
      std::vector<std::uint16_t> cb(static_cast<std::size_t>(halfW) * (kBlock / 2 + 3)), cr = cb;
      for (int y0 = from; y0 < to; y0 += kBlock) {
        const int y1 = std::min(to, y0 + kBlock);
        const int c0 = std::max(0, y0 / 2 - 1), c1 = std::min(halfH, (y1 - 1) / 2 + 2);
        turnPlane(in.y, in.yStride, 1, in.down, width, height, turns, y0, y1, luma.data());
        turnPlane(in.cb, in.cStride, in.step, in.down, width / 2, height / 2, turns, c0, c1, cb.data());
        turnPlane(in.cr, in.cStride, in.step, in.down, width / 2, height / 2, turns, c0, c1, cr.data());
        Planes420 upright;
        upright.y = luma.data();
        upright.cb = cb.data();
        upright.cr = cr.data();
        upright.yStride = outW;
        upright.cStride = halfW;
        upright.firstRow = y0;
        upright.firstChromaRow = c0;
        rows420(upright, outW, outH, y0, y1, rgba, rgbaStride, linear);
      }
    });
  }

 private:
  // Rows `y0` to `y1` of a plane turned `turns` clockwise quarters, tightly
  // packed. `width` and `height` are the plane's own.
  static void turnPlane(const std::uint16_t* plane, int stride, int step, int down, int width, int height, int turns,
                        int y0, int y1, std::uint16_t* out) {
    const int rows = y1 - y0;
    if (turns == 2) {
      for (int r = 0; r < rows; ++r) {
        const std::uint16_t* const in = plane + static_cast<std::ptrdiff_t>(height - 1 - y0 - r) * stride;
        std::uint16_t* const to = out + static_cast<std::size_t>(r) * width;
        for (int x = 0; x < width; ++x) to[x] = static_cast<std::uint16_t>(in[(width - 1 - x) * step] >> down);
      }
      return;
    }
    // Down the plane's rows, a few samples of each: they become a column of
    // every row asked for.
    for (int y = 0; y < height; ++y) {
      const std::uint16_t* const in = plane + static_cast<std::ptrdiff_t>(y) * stride;
      if (turns == 1) {
        std::uint16_t* const to = out + (height - 1 - y);
        for (int r = 0; r < rows; ++r) {
          to[static_cast<std::size_t>(r) * height] = static_cast<std::uint16_t>(in[(y0 + r) * step] >> down);
        }
      } else {
        std::uint16_t* const to = out + y;
        for (int r = 0; r < rows; ++r) {
          to[static_cast<std::size_t>(r) * height] = static_cast<std::uint16_t>(in[(width - 1 - y0 - r) * step] >> down);
        }
      }
    }
  }

  // Rows `y0` to `y1` of a 4:2:0 picture, to where they go in the result.
  void rows420(const Planes420& in, int width, int height, int y0, int y1, std::uint8_t* rgba, int rgbaStride,
               std::uint16_t* linear) const {
    const int half = width / 2, up = 16 - s_.bitDepth, over = 2 * s_.bitDepth - 16;
    std::vector<std::uint16_t> full(static_cast<std::size_t>(width) * 3), blend(static_cast<std::size_t>(half) + 2);
    std::uint16_t* const luma = full.data();
    // To 16 bits with the sample's top bits again below it, so that full
    // scale stays full scale and the middle stays the middle.
    for (int y = y0; y < y1; ++y) {
      const std::uint16_t* const yRow = in.y + static_cast<std::ptrdiff_t>(y - in.firstRow) * in.yStride;
      for (int x = 0; x < width; ++x) {
        const unsigned v = static_cast<unsigned>(yRow[x]) >> in.down;
        luma[x] = static_cast<std::uint16_t>((v << up) | (v >> over));
      }
      const int close = y / 2;
      const int next = std::clamp(close + ((y & 1) != 0 ? 1 : -1), 0, height / 2 - 1);
      for (int c = 0; c < 2; ++c) {
        const std::uint16_t* const plane = c == 0 ? in.cb : in.cr;
        const std::uint16_t* const a = plane + static_cast<std::ptrdiff_t>(close - in.firstChromaRow) * in.cStride;
        const std::uint16_t* const b = plane + static_cast<std::ptrdiff_t>(next - in.firstChromaRow) * in.cStride;
        std::uint16_t* const t = blend.data() + 1;   // four times the sample
        if (in.step == 1) {
          for (int x = 0; x < half; ++x) t[x] = static_cast<std::uint16_t>((a[x] >> in.down) * 3 + (b[x] >> in.down));
        } else {
          for (int x = 0; x < half; ++x) {
            t[x] = static_cast<std::uint16_t>((a[x * 2] >> in.down) * 3 + (b[x * 2] >> in.down));
          }
        }
        t[-1] = t[0];
        t[half] = t[half - 1];
        std::uint16_t* const out = luma + static_cast<std::size_t>(width) * (c + 1);
        const int lift = 12 - s_.bitDepth, low = over + 4;
        for (int x = 0; x < half; ++x) {
          const unsigned left = t[x] * 3u + t[x - 1], right = t[x] * 3u + t[x + 1];   // sixteen times
          out[x * 2] = static_cast<std::uint16_t>((left << lift) + (left >> low));
          out[x * 2 + 1] = static_cast<std::uint16_t>((right << lift) + (right >> low));
        }
      }
      row(luma, luma + width, luma + static_cast<std::size_t>(width) * 2, width,
          rgba + static_cast<std::size_t>(y) * rgbaStride,
          linear ? linear + static_cast<std::size_t>(y) * width * 4 : nullptr);
    }
  }

  // Rows 0 to `height` in stretches, one a core, but for two cores.
  template <class Work>
  static void inBands(int height, Work band) {
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    const int bands = std::clamp(static_cast<int>(cores) - 2, 1, 12);
    const int rows = (height + bands - 1) / bands;
    std::vector<std::future<void>> work;
    for (int y0 = 0; y0 < height; y0 += rows) {
      work.push_back(std::async(std::launch::async, band, y0, std::min(height, y0 + rows)));
    }
    for (auto& w : work) w.get();
  }

  static constexpr int kLut = 4096;
  static constexpr int kEncode = 65536;
  static constexpr float kRollSpan = 2.0f;

  static float lookup(const std::array<float, kLut + 1>& lut, float e) {
    const float at = (e < 0.0f ? 0.0f : e) * (kLut - 1);
    const int i = static_cast<int>(at);
    if (i >= kLut - 1) return lut[kLut - 1];
    const float f = at - static_cast<float>(i);
    return lut[i] + (lut[i + 1] - lut[i]) * f;
  }
  std::uint8_t encodeLinear(float l) const {
    // l >= 0 already (clipped above); only the top needs bounding.
    const int i = static_cast<int>(l * (kEncode - 1) + 0.5f);
    return encode_[i < kEncode ? i : kEncode - 1];
  }

  Source s_;
  // One entry past the end repeats the last, so row() reads i and i + 1 freely.
  std::array<float, kLut + 1> eotf_ {};
  std::array<float, kLut + 1> ootf_ {};
  std::array<float, kLut + 1> roll_ {};   // rolloff() from the knee over kRollSpan; past it, 1
  std::vector<std::uint8_t> encode_ = std::vector<std::uint8_t>(kEncode);
  float toCode_ = 1.0f, yOff_ = 0.0f, yGain_ = 1.0f, cOff_ = 0.0f, cGain_ = 1.0f;
};

// The other direction, for an HDR recording or send: linear BT.709 light
// (1.0 = the output's SDR white, `whiteNits`) to 16-bit BT.2020 R'G'B'
// (rgb48le), the way an HDR output's float compositor holds it -- as PQ
// (HDR10, absolute: a nit is a nit) or HLG (BT.2100, relative to the
// 1000-nit reference display, so SDR white at 203 nits lands on 75%, the
// BT.2408 reference). Table-driven: 64K-entry curves indexed by square roots
// (fine steps near black).
class HdrEncoder {
 public:
  explicit HdrEncoder(double whiteNits, Transfer transfer = Transfer::Pq)
      : white_(static_cast<float>(whiteNits)), hlg_(transfer == Transfer::Hlg) {
    if (hlg_) hlgGain_.resize(kSteps);
    const double m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
    const double c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
    const double a = 0.17883277, b = 0.28466892, c = 0.55991073;
    for (int i = 0; i < kSteps; ++i) {
      const double root = static_cast<double>(i) / (kSteps - 1);
      double e = 0.0;
      if (!hlg_) {
        const double y = std::pow(root * root, m1);   // luminance / 10000 nits
        e = std::pow((c1 + c2 * y) / (1.0 + c3 * y), m2);
      } else {
        // The HLG OETF of scene light root^2 (0..1).
        const double scene = root * root;
        e = scene <= 1.0 / 12.0 ? std::sqrt(3.0 * scene) : a * std::log(12.0 * scene - b) + c;
        // The inverse OOTF's gain, tabled over the display luminance
        // Yd = root^2 (of the 1000-nit peak): Es = Fd / Lw * (Yd / Lw)^(-1/6),
        // gamma 1.2 at 1000 nits. Black's gain is the next step's -- the
        // curve is 0 there anyway.
        const double yd = std::max(root * root, 1.0 / ((kSteps - 1.0) * (kSteps - 1.0)));
        hlgGain_[static_cast<std::size_t>(i)] = static_cast<float>(std::pow(yd, -1.0 / 6.0) / kHlgDisplayPeakNits);
      }
      lut_[static_cast<std::size_t>(i)] = static_cast<std::uint16_t>(std::lround(std::clamp(e, 0.0, 1.0) * 65535.0));
    }
    buildBitTables();
  }

  // THE CURVES INDEXED BY A FLOAT'S OWN BITS: exponent and the top ten bits
  // of mantissa, from 2^-24 to 1.0, each entry the curve at its bin's middle.
  // No square root per channel, which was most of convertHalfToP010's time;
  // a bin is 0.1% of its value wide, under half a 10-bit code anywhere on PQ
  // or HLG. Built here, from the same formulas as the 64K tables.
  void buildBitTables() {
    const double m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
    const double c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
    const double a = 0.17883277, b = 0.28466892, c = 0.55991073;
    signalBits_.resize(kBitsEntries);
    if (hlg_) gainBits_.resize(kBitsEntries);
    for (int i = 0; i < kBitsEntries; ++i) {
      const std::uint32_t bits = (static_cast<std::uint32_t>(i + (kBitsExpMin << 10)) << 13) | (1u << 12);
      float centre = 0.0f;
      std::memcpy(&centre, &bits, sizeof centre);
      const double v = std::min(1.0, static_cast<double>(centre));
      double e = 0.0;
      if (!hlg_) {
        e = std::pow((c1 + c2 * std::pow(v, m1)) / (1.0 + c3 * std::pow(v, m1)), m2);
      } else {
        e = v <= 1.0 / 12.0 ? std::sqrt(3.0 * v) : a * std::log(12.0 * v - b) + c;
        gainBits_[static_cast<std::size_t>(i)] = static_cast<float>(std::pow(v, -1.0 / 6.0) / kHlgDisplayPeakNits);
      }
      signalBits_[static_cast<std::size_t>(i)] = static_cast<float>(std::clamp(e, 0.0, 1.0));
    }
  }

  bool hlg() const { return hlg_; }

  // RGBA HALF floats, as the compositor holds them, straight in: a 64K-entry
  // table turns each half into a float. Going through a float surface first
  // (SDL_ConvertSurface) cost 200 ms a 4K frame on the render thread; this
  // costs what the encode does.
  void convertHalf(const std::uint16_t* rgbaHalf, int width, int height, int strideHalfs,
                   std::uint16_t* rgb48) const {
    const std::vector<float>& half = halfTable();
    run(width, height, [&](int x, int y, float& r, float& g, float& b) {
      const std::uint16_t* in = rgbaHalf + static_cast<std::size_t>(y) * strideHalfs + static_cast<std::size_t>(x) * 4;
      r = half[in[0]];
      g = half[in[1]];
      b = half[in[2]];
    }, rgb48);
  }

  // RGBA float (linear, 709) rows in, RGB 16-bit little-endian rows out.
  void convert(const float* rgba, int width, int height, int rgbaStrideFloats, std::uint16_t* rgb48) const {
    run(width, height, [&](int x, int y, float& r, float& g, float& b) {
      const float* in = rgba + static_cast<std::size_t>(y) * rgbaStrideFloats + static_cast<std::size_t>(x) * 4;
      r = in[0];
      g = in[1];
      b = in[2];
    }, rgb48);
  }

  // RGBA half floats straight to P010: 10-bit BT.2020 NCL Y'CbCr, limited
  // range, 4:2:0 (each chroma sample the mean of its 2x2), samples in the high
  // ten bits. What a hardware HEVC Main10 encoder takes as it is, and half the
  // bytes of rgb48 (MEASURED: 50 MB a 4K frame through the pipe held an HDR
  // stream to 30 fps). Same numbers as zscale's limited-range conversion of
  // the R'G'B' above. Width and height even; the planes are width samples a row.
  void convertHalfToP010(const std::uint16_t* rgbaHalf, int width, int height, int strideHalfs,
                         std::uint16_t* yPlane, std::uint16_t* uvPlane) const {
    const std::vector<float>& half = halfTable();
    // Most of a big CPU: this is the one heavy job on the writer thread.
    // MEASURED, i9-13900HX 4K: 12 bands and the 16-bit round trip 21 ms (PQ)
    // and 26 (HLG) a frame -- under the 16.7 a 60 fps stream has.
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    const int bands = std::clamp(static_cast<int>(cores) - 4, 1, 28);
    const int pairs = height / 2;
    const int pairsPerBand = (pairs + bands - 1) / bands;
    constexpr float kCb = 1.0f / 1.8814f, kCr = 1.0f / 1.4746f;
    std::vector<std::future<void>> work;
    for (int p0 = 0; p0 < pairs; p0 += pairsPerBand) {
      const int p1 = std::min(pairs, p0 + pairsPerBand);
      work.push_back(std::async(std::launch::async, [=, this, &half] {
        for (int pair = p0; pair < p1; ++pair) {
          const std::uint16_t* rows[2] = {
            rgbaHalf + static_cast<std::size_t>(pair * 2) * strideHalfs,
            rgbaHalf + static_cast<std::size_t>(pair * 2 + 1) * strideHalfs};
          std::uint16_t* yRows[2] = {yPlane + static_cast<std::size_t>(pair * 2) * width,
                                     yPlane + static_cast<std::size_t>(pair * 2 + 1) * width};
          std::uint16_t* uv = uvPlane + static_cast<std::size_t>(pair) * width;
          for (int x = 0; x + 1 < width; x += 2) {
            float cb = 0.0f, cr = 0.0f;
            for (int dy = 0; dy < 2; ++dy) {
              for (int dx = 0; dx < 2; ++dx) {
                const std::uint16_t* in = rows[dy] + static_cast<std::size_t>(x + dx) * 4;
                float e[3];
                encodeSignal(half[in[0]], half[in[1]], half[in[2]], e);
                const float luma = 0.2627f * e[0] + 0.6780f * e[1] + 0.0593f * e[2];
                yRows[dy][x + dx] = toP010(64.0f + 876.0f * luma);
                cb += e[2] - luma;
                cr += e[0] - luma;
              }
            }
            uv[x] = toP010(512.0f + 224.0f * kCb * cb);       // 896 x the mean of four
            uv[x + 1] = toP010(512.0f + 224.0f * kCr * cr);
          }
        }
      }));
    }
    for (auto& w : work) w.get();
  }

  // One pixel to its BT.2020 R'G'B' SIGNAL, 0..1 floats: encodePixel without
  // the trip through 16-bit integers, for convertHalfToP010.
  void encodeSignal(float r, float g, float b, float* out) const {
    r *= white_; g *= white_; b *= white_;
    const float r2 = 0.6274f * r + 0.3293f * g + 0.0433f * b;
    const float g2 = 0.0691f * r + 0.9195f * g + 0.0114f * b;
    const float b2 = 0.0164f * r + 0.0880f * g + 0.8956f * b;
    if (!hlg_) {
      constexpr float kPerNit = 1.0f / 10000.0f;
      out[0] = signalAtRoot(r2 * kPerNit);
      out[1] = signalAtRoot(g2 * kPerNit);
      out[2] = signalAtRoot(b2 * kPerNit);
      return;
    }
    const float yd = std::clamp(0.2627f * r2 + 0.6780f * g2 + 0.0593f * b2, 0.0f, 1000.0f) * 0.001f;
    const float gain = gainBits_[bitsIndex(yd)];
    out[0] = signalAtRoot(r2 * gain);
    out[1] = signalAtRoot(g2 * gain);
    out[2] = signalAtRoot(b2 * gain);
  }

  // One pixel: linear 709 (1.0 = SDR white) to 16-bit BT.2020 R'G'B'.
  void encodePixel(float r, float g, float b, std::uint16_t* out) const {
    r *= white_; g *= white_; b *= white_;
    // ITU-R BT.2087: BT.709 -> BT.2020 primaries, linear.
    const float r2 = 0.6274f * r + 0.3293f * g + 0.0433f * b;
    const float g2 = 0.0691f * r + 0.9195f * g + 0.0114f * b;
    const float b2 = 0.0164f * r + 0.0880f * g + 0.8956f * b;
    if (!hlg_) {
      out[0] = encodePq(r2);
      out[1] = encodePq(g2);
      out[2] = encodePq(b2);
      return;
    }
    // HLG: display light back to scene light through the inverse OOTF,
    // which scales all three by a gain of the display LUMINANCE (BT.2020
    // weights), then the OETF.
    const float yd = std::clamp(0.2627f * r2 + 0.6780f * g2 + 0.0593f * b2, 0.0f, 1000.0f) / 1000.0f;
    const float gain = hlgGain_[static_cast<std::size_t>(std::sqrt(yd) * (kSteps - 1) + 0.5f)];
    out[0] = encodeRoot(r2 * gain);
    out[1] = encodeRoot(g2 * gain);
    out[2] = encodeRoot(b2 * gain);
  }

 private:
  static constexpr int kSteps = 65536;
  template <class Read>
  void run(int width, int height, Read read, std::uint16_t* rgb48) const {
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    const int bands = std::clamp(static_cast<int>(cores) - 2, 1, 12);
    const int rows = (height + bands - 1) / bands;
    std::vector<std::future<void>> work;
    for (int y0 = 0; y0 < height; y0 += rows) {
      const int y1 = std::min(height, y0 + rows);
      work.push_back(std::async(std::launch::async, [=, this, &read] {
        for (int y = y0; y < y1; ++y) {
          std::uint16_t* out = rgb48 + static_cast<std::size_t>(y) * width * 3;
          for (int x = 0; x < width; ++x) {
            float r = 0, g = 0, b = 0;
            read(x, y, r, g, b);
            encodePixel(r, g, b, out + x * 3);
          }
        }
      }));
    }
    for (auto& w : work) w.get();
  }
  // IEEE 754 binary16 to float, every bit pattern.
  static const std::vector<float>& halfTable() {
    static const std::vector<float> table = [] {
      std::vector<float> t(65536);
      for (std::uint32_t h = 0; h < 65536; ++h) {
        const std::uint32_t sign = (h >> 15) & 1, exp = (h >> 10) & 31, mant = h & 1023;
        float v;
        if (exp == 0) v = std::ldexp(static_cast<float>(mant), -24);
        else if (exp == 31) v = mant ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
        else v = std::ldexp(static_cast<float>(mant + 1024), static_cast<int>(exp) - 25);
        t[h] = sign ? -v : v;
      }
      return t;
    }();
    return table;
  }
  // A 10-bit code (as a float) into P010's high bits, rounded and clamped.
  static std::uint16_t toP010(float code) {
    return static_cast<std::uint16_t>(std::clamp(static_cast<int>(code + 0.5f), 0, 1023) << 6);
  }
  // A 0..1 value's entry in the bit tables (buildBitTables).
  static std::size_t bitsIndex(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    const int i = static_cast<int>(bits >> 13) - (kBitsExpMin << 10);
    return static_cast<std::size_t>(std::clamp(i, 0, kBitsEntries - 1));
  }
  // The curve as a 0..1 float at a 0..1 value (PQ: of 10000 nits; HLG: of
  // scene light), straight from the value's bits.
  float signalAtRoot(float value) const { return signalBits_[bitsIndex(value)]; }
  std::uint16_t encodePq(float nits) const {
    return encodeRoot(std::clamp(nits, 0.0f, 10000.0f) / 10000.0f);
  }
  // The table at the square root of a 0..1 value.
  std::uint16_t encodeRoot(float value) const {
    const float root = std::sqrt(std::clamp(value, 0.0f, 1.0f));
    return lut_[static_cast<std::size_t>(root * (kSteps - 1) + 0.5f)];
  }
  float white_;
  bool hlg_ = false;
  std::vector<std::uint16_t> lut_ = std::vector<std::uint16_t>(kSteps);
  std::vector<float> hlgGain_;   // HLG only
  static constexpr int kBitsExpMin = 127 - 24;               // 2^-24
  static constexpr int kBitsEntries = 24 * 1024 + 1;         // up to 1.0
  std::vector<float> signalBits_;   // the curve, by a value's bits
  std::vector<float> gainBits_;     // HLG's inverse-OOTF gain, by Yd's bits
};

}  // namespace deckboy::core::hdr
