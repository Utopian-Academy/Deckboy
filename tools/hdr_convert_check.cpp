// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// deckboy-hdr-convert-check: an HDR picture made SDR on the processor
// (core/hdr_to_sdr.hpp). Converter::row() does a stretch of a row at once and
// must come out as Converter::pixel(), the reference written one step at a
// time: PQ and HLG, limited and full range, colours a camera makes and colours
// no camera does, widths that do not fill a stretch, and the linear-light copy
// an HDR output draws. It prints what a 4K frame costs on this computer; the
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
  std::printf("  a 4K HLG frame here: %.1f ms\n",
              std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count() / 5);
  std::printf(ok ? "hdr convert: all pass\n" : "hdr convert: FAILED\n");
  return ok ? 0 : 1;
}
