// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// deckboy-hdr-convert-check: an HDR picture made SDR on the processor
// (core/hdr_to_sdr.hpp). Converter::row() does a stretch of a row at once and
// must come out as Converter::pixel(), the reference written one step at a
// time, from 4:4:4 and from a decoder's own 4:2:0: PQ and HLG, limited and
// full range, colours a camera makes and colours no camera does, widths that do
// not fill a stretch, and the linear-light copy an HDR output draws. It prints what a 4K frame costs on this computer; the
// time is told and never judged.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "core/hdr_to_sdr.hpp"

using namespace deckboy::core::hdr;

namespace {

double halfToDouble(std::uint16_t h) {
  const int exponent = h >> 10, mantissa = h & 0x3ff;
  return exponent == 0 ? std::ldexp(mantissa, -24) : std::ldexp(1024 + mantissa, exponent - 25);
}

struct Picture {
  int width = 0, height = 0;
  std::vector<std::uint16_t> planes[3];
};

// `wild`: any three samples at all. Otherwise soft ramps with some noise and
// moderate chroma, what footage looks like.
Picture make(int width, int height, bool wild) {
  Picture p;
  p.width = width;
  p.height = height;
  const std::size_t n = static_cast<std::size_t>(width) * height;
  for (auto& plane : p.planes) plane.resize(n);
  std::uint32_t seed = 1;
  auto next = [&seed]() { return (seed = seed * 1664525u + 1013904223u) >> 16; };
  for (std::size_t i = 0; i < n; ++i) {
    const int x = static_cast<int>(i % width), y = static_cast<int>(i / width);
    if (wild) {
      for (auto& plane : p.planes) plane[i] = static_cast<std::uint16_t>(next());
    } else {
      p.planes[0][i] = static_cast<std::uint16_t>(3000 + (x * 17 + y * 9) % 58000 + (next() & 511));
      p.planes[1][i] = static_cast<std::uint16_t>(30768 + (x + y) % 4000);
      p.planes[2][i] = static_cast<std::uint16_t>(30268 + (x * 2 + y) % 5000);
    }
  }
  return p;
}

bool same(const char* name, const Converter& converter, const Picture& p) {
  const std::size_t n = p.planes[0].size();
  std::vector<std::uint8_t> want(n * 4), got(n * 4), plain(n * 4);
  std::vector<std::uint16_t> wantLinear(n * 4), gotLinear(n * 4);
  for (std::size_t i = 0; i < n; ++i) {
    converter.pixel(p.planes[0][i], p.planes[1][i], p.planes[2][i], &want[i * 4], &wantLinear[i * 4]);
  }
  converter.convert(p.planes[0].data(), p.planes[1].data(), p.planes[2].data(), p.width, p.width, p.height, got.data(),
                    p.width * 4, gotLinear.data());
  converter.convert(p.planes[0].data(), p.planes[1].data(), p.planes[2].data(), p.width, p.width, p.height, plain.data(),
                    p.width * 4);
  int worst = 0;
  double worstLinear = 0.0;
  for (std::size_t i = 0; i < n * 4; ++i) {
    // The first steps off black are 3 codes high in the curve itself.
    const int off = std::abs(want[i] - got[i]);
    if (off > 1 && std::max(want[i], got[i]) > 4) worst = std::max(worst, off);
    else worst = std::max(worst, std::min(off, 1));
    const double a = halfToDouble(wantLinear[i]), b = halfToDouble(gotLinear[i]);
    worstLinear = std::max(worstLinear, std::abs(a - b) / std::max(a, 0.05));
  }
  const bool ok = worst <= 1 && worstLinear < 0.004 && plain == got;
  std::printf("  %-58s %s  (8-bit within %d, linear within %.2f%%)\n", name, ok ? "ok" : "FAIL", worst,
              worstLinear * 100.0);
  return ok;
}

// 4:2:0 as a decoder hands it over, planar (low bits) and P010 (high bits,
// the two chroma side by side), against the same picture brought to 4:4:4 one
// sample at a time.
bool same420(const char* name, const Source& source, int width, int height, bool wild) {
  const Converter converter(source);
  const int halfW = width / 2, halfH = height / 2, top = (1 << source.bitDepth) - 1, down = 16 - source.bitDepth;
  const Picture from = make(width, height, wild);
  const int cStride = halfW + 6, yStride = width + 10;   // rows longer than the picture, as a decoder's are
  std::vector<std::uint16_t> y(static_cast<std::size_t>(yStride) * height, 0xffff), yHigh = y;
  std::vector<std::uint16_t> cb(static_cast<std::size_t>(cStride) * halfH, 0xffff), cr = cb, both(cb.size() * 2, 0xffff);
  for (int row = 0; row < height; ++row) {
    for (int x = 0; x < width; ++x) {
      const std::uint16_t v = from.planes[0][static_cast<std::size_t>(row) * width + x] >> down;
      y[static_cast<std::size_t>(row) * yStride + x] = v;
      yHigh[static_cast<std::size_t>(row) * yStride + x] = static_cast<std::uint16_t>(v << down);
    }
  }
  for (int row = 0; row < halfH; ++row) {
    for (int x = 0; x < halfW; ++x) {
      const std::size_t at = static_cast<std::size_t>(row) * cStride + x, in = static_cast<std::size_t>(row * 2) * width + x * 2;
      cb[at] = from.planes[1][in] >> down;
      cr[at] = from.planes[2][in] >> down;
      both[at * 2] = static_cast<std::uint16_t>(cb[at] << down);
      both[at * 2 + 1] = static_cast<std::uint16_t>(cr[at] << down);
    }
  }
  const std::size_t n = static_cast<std::size_t>(width) * height;
  std::vector<std::uint8_t> want(n * 4), planar(n * 4), card(n * 4);
  std::vector<std::uint16_t> planarLinear(n * 4), cardLinear(n * 4);
  for (int row = 0; row < height; ++row) {
    for (int x = 0; x < width; ++x) {
      double c[2] = {0.0, 0.0};
      for (int k = 0; k < 4; ++k) {
        const int cx = std::clamp(x / 2 + ((k & 1) ? (x % 2 ? 1 : -1) : 0), 0, halfW - 1);
        const int cy = std::clamp(row / 2 + ((k & 2) ? (row % 2 ? 1 : -1) : 0), 0, halfH - 1);
        const double weight = ((k & 1) ? 0.25 : 0.75) * ((k & 2) ? 0.25 : 0.75);
        const std::size_t at = static_cast<std::size_t>(cy) * cStride + cx;
        c[0] += weight * cb[at];
        c[1] += weight * cr[at];
      }
      const double up = 65535.0 / top;
      converter.pixel(static_cast<std::uint16_t>(std::lround(y[static_cast<std::size_t>(row) * yStride + x] * up)),
                      static_cast<std::uint16_t>(std::lround(c[0] * up)), static_cast<std::uint16_t>(std::lround(c[1] * up)),
                      &want[(static_cast<std::size_t>(row) * width + x) * 4]);
    }
  }
  Converter::Planes420 in;
  in.y = y.data();
  in.cb = cb.data();
  in.cr = cr.data();
  in.yStride = yStride;
  in.cStride = cStride;
  converter.convert420(in, width, height, planar.data(), width * 4, planarLinear.data());
  in.y = yHigh.data();
  in.cb = both.data();
  in.cr = in.cb + 1;
  in.cStride = cStride * 2;
  in.step = 2;
  in.down = down;
  converter.convert420(in, width, height, card.data(), width * 4, cardLinear.data());
  // A phone's portrait clip, turned on the way out: the same pixels, moved.
  bool turnedOk = true;
  for (int turns = 1; turns < 4; ++turns) {
    std::vector<std::uint8_t> turned(n * 4);
    std::vector<std::uint16_t> turnedLinear(n * 4);
    converter.convert420(in, width, height, turned.data(), (turns == 2 ? width : height) * 4, turnedLinear.data(), turns);
    for (int row = 0; row < height && turnedOk; ++row) {
      for (int x = 0; x < width && turnedOk; ++x) {
        const int ox = turns == 1 ? height - 1 - row : turns == 2 ? width - 1 - x : row;
        const int oy = turns == 1 ? x : turns == 2 ? height - 1 - row : width - 1 - x;
        const std::size_t to = (static_cast<std::size_t>(oy) * (turns == 2 ? width : height) + ox) * 4;
        const std::size_t from4 = (static_cast<std::size_t>(row) * width + x) * 4;
        for (int c = 0; c < 4; ++c) {
          turnedOk = turnedOk && turned[to + c] == planar[from4 + c] && turnedLinear[to + c] == planarLinear[from4 + c];
        }
      }
    }
  }
  int worst = 0;
  for (std::size_t i = 0; i < n * 4; ++i) {
    const int off = std::abs(want[i] - planar[i]);
    worst = std::max(worst, std::max(want[i], planar[i]) > 6 ? off : std::min(off, 1));
  }
  // Noise in every sample is two codes out where the curve is steepest.
  const bool ok = worst <= (wild ? 2 : 1) && planar == card && planarLinear == cardLinear && turnedOk;
  std::printf("  %-58s %s  (8-bit within %d)%s\n", name, ok ? "ok" : "FAIL", worst, turnedOk ? "" : " turned wrong");
  return ok;
}

}  // namespace

int main() {
  bool ok = true;
  std::printf("check: HDR to SDR on the processor, a row at a time\n");
  for (const Transfer transfer : {Transfer::Pq, Transfer::Hlg}) {
    for (const bool full : {false, true}) {
      Source source;
      source.transfer = transfer;
      source.fullRange = full;
      const Converter converter(source);
      const std::string name = std::string(transfer == Transfer::Pq ? "PQ" : "HLG") + (full ? ", full range" : ", limited range");
      ok = same((name + ": footage").c_str(), converter, make(1280, 720, false)) && ok;
      ok = same((name + ": any colour at all").c_str(), converter, make(1280, 720, true)) && ok;
      ok = same((name + ": 257 across").c_str(), converter, make(257, 31, true)) && ok;
      ok = same((name + ": 2 across").c_str(), converter, make(2, 2, true)) && ok;
    }
  }
  for (const int depth : {10, 12}) {
    Source small;
    small.transfer = Transfer::Hlg;
    small.bitDepth = depth;
    const std::string name = "4:2:0 at " + std::to_string(depth) + " bits: ";
    ok = same420((name + "footage").c_str(), small, 1280, 720, false) && ok;
    ok = same420((name + "any color at all").c_str(), small, 514, 38, true) && ok;
    ok = same420((name + "2 across").c_str(), small, 2, 2, true) && ok;
  }
  Source source;
  source.transfer = Transfer::Hlg;
  const Converter converter(source);
  const Picture p = make(3840, 2160, false);
  std::vector<std::uint8_t> out(p.planes[0].size() * 4);
  const auto began = std::chrono::steady_clock::now();
  for (int i = 0; i < 5; ++i) {
    converter.convert(p.planes[0].data(), p.planes[1].data(), p.planes[2].data(), p.width, p.width, p.height, out.data(),
                      p.width * 4);
  }
  auto since = [](std::chrono::steady_clock::time_point then) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - then).count() / 5;
  };
  std::printf("  a 4K HLG frame here: %.1f ms\n", since(began));
  // The same planes read as 4:2:0: what is in them is of no account here.
  Converter::Planes420 in;
  in.y = p.planes[0].data();
  in.cb = p.planes[1].data();
  in.cr = p.planes[2].data();
  in.yStride = p.width;
  in.cStride = p.width / 2;
  in.down = 6;
  const auto again = std::chrono::steady_clock::now();
  for (int i = 0; i < 5; ++i) converter.convert420(in, p.width, p.height, out.data(), p.width * 4);
  std::printf("  the same from 4:2:0, as a phone makes it: %.1f ms\n", since(again));
  const auto third = std::chrono::steady_clock::now();
  for (int i = 0; i < 5; ++i) converter.convert420(in, p.width, p.height, out.data(), p.height * 4, nullptr, 1);
  std::printf("  and turned upright on the way: %.1f ms\n", since(third));
  std::printf(ok ? "hdr convert: all pass\n" : "hdr convert: FAILED\n");
  return ok ? 0 : 1;
}
