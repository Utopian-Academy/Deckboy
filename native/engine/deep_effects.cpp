// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

#include "engine/deep_effects.hpp"

#include "engine/gpu_effects.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <memory>

namespace deckboy::deepfx {
namespace {

using effects::CueEffectKind;
constexpr float kPeak = static_cast<float>(effects::detail::kDeepPeak);

double encoded(double c) {
  const double a = std::abs(c), v = a <= 0.0031308 ? a * 12.92 : 1.055 * std::pow(a, 1.0 / 2.4) - 0.055;
  return c < 0.0 ? -v : v;
}
double decoded(double c) {
  const double a = std::abs(c), v = a <= 0.04045 ? a / 12.92 : std::pow((a + 0.055) / 1.055, 2.4);
  return c < 0.0 ? -v : v;
}

// Every half float's deep byte, and the half of a deep byte: a pow a channel
// would be 25 million of them a 4K frame.
struct Tables {
  std::unique_ptr<float[]> deep {new float[65536]};
  static constexpr int kFine = 1024, kFineTo = 16, kCoarse = 64;
  std::vector<std::uint16_t> fine, coarse;   // to 16 in steps of 1/1024, past it of 1/64
  Tables() {
    for (int i = 0; i < 65536; ++i) {
      const float v = floatOf(static_cast<std::uint16_t>(i));
      deep[i] = std::isfinite(v) ? std::clamp(static_cast<float>(encoded(v) * 255.0), -kPeak, kPeak) : 0.0f;
    }
    fine.resize(static_cast<std::size_t>(kFineTo) * kFine + 1);
    for (std::size_t i = 0; i < fine.size(); ++i) fine[i] = halfOf(static_cast<float>(decoded(static_cast<double>(i) / kFine / 255.0)));
    coarse.resize(static_cast<std::size_t>(kPeak) * kCoarse + 1);
    for (std::size_t i = 0; i < coarse.size(); ++i) coarse[i] = halfOf(static_cast<float>(decoded(static_cast<double>(i) / kCoarse / 255.0)));
  }
};
const Tables& tables() {
  static const Tables& t = *new Tables();
  return t;
}

template <typename Fn>
void inBands(std::size_t count, const Fn& fn) {
  constexpr int kBand = 8192;
  effects::detail::parallelRows(static_cast<int>((count + kBand - 1) / kBand), kBand, [&](int first, int last) {
    fn(static_cast<std::size_t>(first) * kBand, std::min(count, static_cast<std::size_t>(last) * kBand));
  });
}

}  // namespace

std::uint16_t halfOf(float v) {
  const std::uint32_t b = std::bit_cast<std::uint32_t>(v);
  const std::uint32_t sign = (b >> 16) & 0x8000u;
  const int e = static_cast<int>((b >> 23) & 255) - 127 + 15;
  std::uint32_t m = b & 0x7FFFFFu;
  if (e >= 31) return static_cast<std::uint16_t>(sign | 0x7BFFu);
  if (e <= 0) {
    if (e < -10) return static_cast<std::uint16_t>(sign);
    m |= 0x800000u;
    const int shift = 14 - e;
    return static_cast<std::uint16_t>(sign | ((m + (1u << (shift - 1))) >> shift));
  }
  return static_cast<std::uint16_t>((sign | (static_cast<std::uint32_t>(e) << 10) | (m >> 13)) + ((m >> 12) & 1u));
}

float floatOf(std::uint16_t h) {
  const int e = (h >> 10) & 31, m = h & 1023;
  const float v = e == 31 ? (m ? NAN : INFINITY)
                  : e     ? std::ldexp(static_cast<float>(m + 1024), e - 25)
                          : std::ldexp(static_cast<float>(m), -24);
  return h & 0x8000 ? -v : v;
}

bool draws(CueEffectKind kind) {
  switch (kind) {
    case CueEffectKind::TemporalDither:
    case CueEffectKind::MotionPuppet:
    case CueEffectKind::PixelSort:
    case CueEffectKind::BlockGlitch:
    case CueEffectKind::DyeAdvect:
    case CueEffectKind::ReactionBloom:
    case CueEffectKind::Caustics:
    case CueEffectKind::Feedback:
    case CueEffectKind::FeedbackBloom:
    case CueEffectKind::Schlieren:
    case CueEffectKind::Chladni:
    case CueEffectKind::Wavefront:
    case CueEffectKind::Crystallise:
    case CueEffectKind::Scotopic:
    case CueEffectKind::GrainFlow:
    case CueEffectKind::SlitScan:
    case CueEffectKind::Ferrofluid:
    case CueEffectKind::Shatter:
    case CueEffectKind::EdgeIgnite:
    case CueEffectKind::Relight:
    case CueEffectKind::DepthSplit:
    case CueEffectKind::MotionMosh:
    case CueEffectKind::Databend:
    case CueEffectKind::TimeCube:
    case CueEffectKind::Audioprint:
    case CueEffectKind::TextMode:
    case CueEffectKind::LightSweep:
    case CueEffectKind::MotionTrails:
    case CueEffectKind::Datamosh:   // done to the clip's own code, before there is a picture
      return true;
    default:
      return false;
  }
}

void fromLight(const std::uint16_t* half, std::size_t pixels, std::vector<float>& deep) {
  fromLight(half, static_cast<int>(pixels), 1, pixels * 4, deep);
}
void fromLight(const std::uint16_t* half, int w, int h, std::size_t rowHalves, std::vector<float>& deep) {
  const std::size_t row = static_cast<std::size_t>(w) * 4;
  deep.resize(row * h);
  const float* const table = tables().deep.get();
  effects::detail::parallelRows(h, w, [&](int first, int last) {
    for (int y = first; y < last; ++y) {
      const std::uint16_t* from = half + rowHalves * y;
      float* to = deep.data() + row * y;
      for (std::size_t i = 0; i < row; i += 4) {
        to[i] = table[from[i]];
        to[i + 1] = table[from[i + 1]];
        to[i + 2] = table[from[i + 2]];
        const std::uint16_t a = from[i + 3];
        to[i + 3] = a == 0x3C00 ? 255.0f : std::clamp(floatOf(a), 0.0f, 1.0f) * 255.0f;
      }
    }
  });
}

void toLight(const std::vector<float>& deep, std::vector<std::uint16_t>& half) {
  half.resize(deep.size());
  const Tables& t = tables();
  const auto light = [&t](float v) {
    const float a = std::min(std::fabs(v), kPeak - 1.0f);
    const std::uint16_t h = a < static_cast<float>(Tables::kFineTo)
                              ? t.fine[static_cast<std::size_t>(a * Tables::kFine + 0.5f)]
                              : t.coarse[static_cast<std::size_t>(a * Tables::kCoarse + 0.5f)];
    return static_cast<std::uint16_t>(v < 0.0f ? h | 0x8000u : h);
  };
  inBands(deep.size() / 4, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from * 4; i < to * 4; i += 4) {
      half[i] = light(deep[i]);
      half[i + 1] = light(deep[i + 1]);
      half[i + 2] = light(deep[i + 2]);
      half[i + 3] = deep[i + 3] >= 255.0f ? std::uint16_t {0x3C00} : halfOf(std::max(0.0f, deep[i + 3]) / 255.0f);
    }
  });
}

void grade(std::vector<float>& deep, const gpu::HdrLook& look) {
  if (!look.active()) return;
  const float bright = std::clamp(look.brightness, 0.0f, 2.0f), contrast = std::clamp(look.contrast, 0.0f, 2.0f);
  const float saturation = std::clamp(look.saturation, 0.0f, 2.0f);
  const float turn = std::clamp(look.hueShift, -180.0f, 180.0f) * 0.017453292519943295f;
  const bool turns = std::fabs(look.hueShift) > 0.001f;
  const float cosH = std::cos(turn), sinH = std::sin(turn);
  const float tolerance = std::clamp(look.keyTolerance, 0.0f, 441.0f), softness = std::clamp(look.keySoftness, 0.0f, 200.0f);
  const float inner = std::max(0.0f, tolerance - softness), span = std::max(0.0001f, tolerance + softness - inner);
  inBands(deep.size() / 4, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
      float* const p = &deep[i * 4];
      if (look.key) {   // on the colour an SDR picture would have
        float d = 0.0f;
        for (int c = 0; c < 3; ++c) {
          const float off = std::clamp(p[c], 0.0f, 255.0f) - look.keyColour[c];
          d += off * off;
        }
        p[3] *= std::clamp((std::sqrt(d) - inner) / span, 0.0f, 1.0f);
      }
      float v[3];
      for (int c = 0; c < 3; ++c) v[c] = (p[c] / 255.0f * bright - 0.5f) * contrast + 0.5f;
      const float luma = 0.2126f * v[0] + 0.7152f * v[1] + 0.0722f * v[2];
      for (float& c : v) c = luma + (c - luma) * saturation;
      if (turns) {
        const float y = 0.299f * v[0] + 0.587f * v[1] + 0.114f * v[2];
        const float a = 0.596f * v[0] - 0.274f * v[1] - 0.322f * v[2];
        const float b = 0.211f * v[0] - 0.523f * v[1] + 0.312f * v[2];
        const float ta = a * cosH - b * sinH, tb = a * sinH + b * cosH;
        v[0] = y + 0.956f * ta + 0.621f * tb;
        v[1] = y - 0.272f * ta - 0.647f * tb;
        v[2] = y - 1.106f * ta + 1.703f * tb;
      }
      for (int c = 0; c < 3; ++c) p[c] = effects::detail::put<float>(v[c] * 255.0, p[c]);
    }
  });
}

void apply(std::vector<float>& deep, const effects::CueEffect& fx, const effects::CueEffectContext& ctx,
           std::vector<std::uint8_t>* state) {
  if (fx.bypassed || std::clamp(static_cast<double>(fx.amount), 0.0, 1.0) <= 0.0005) return;   // as the SDR stack's
  effects::applySampledEffect<float>(deep, fx, ctx, state);
}

void textMode(float* deep, int w, int h, int colsWanted, bool ownColour,
              const std::function<void(std::uint8_t*, int, int)>& draw) {
  if (!deep || w < 1 || h < 1 || !draw) return;
  const std::size_t count = static_cast<std::size_t>(w) * h;
  // The renderer's own cells (MediaEngine::renderTextMode).
  const int cols = std::clamp(colsWanted, 20, 200);
  const int cellW = std::max(3, w / cols), rows = std::max(1, h / std::max(4, cellW * 7 / 5));
  struct Cell {
    float real[3] = {}, shown[3] = {};
  };
  std::vector<Cell> cells(static_cast<std::size_t>(cols) * rows);
  if (ownColour) {
    effects::detail::parallelRows(rows, w * (h / rows + 1), [&](int first, int last) {
      for (int cy = first; cy < last; ++cy) {
        const int y0 = cy * h / rows, y1 = std::min(h, std::max(y0 + 1, (cy + 1) * h / rows));
        for (int cx = 0; cx < cols; ++cx) {
          const int x0 = cx * w / cols, x1 = std::min(w, std::max(x0 + 1, (cx + 1) * w / cols));
          Cell& cell = cells[static_cast<std::size_t>(cy) * cols + cx];
          double real[3] = {}, shown[3] = {};
          int n = 0;
          for (int y = y0; y < y1; ++y) {
            const float* p = deep + (static_cast<std::size_t>(y) * w + x0) * 4;
            for (int x = x0; x < x1; ++x, p += 4, ++n) {
              for (int c = 0; c < 3; ++c) {
                real[c] += p[c];
                shown[c] += std::floor(std::clamp(p[c] + 0.5f, 0.0f, 255.0f));
              }
            }
          }
          for (int c = 0; c < 3 && n; ++c) {
            cell.real[c] = static_cast<float>(real[c] / n);
            cell.shown[c] = static_cast<float>(std::floor(shown[c] / n));   // as the renderer averages
          }
        }
      }
    });
  }
  std::vector<std::uint8_t> bytes(count * 4);
  inBands(count, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from * 4; i < to * 4; ++i) bytes[i] = static_cast<std::uint8_t>(std::clamp(deep[i] + 0.5f, 0.0f, 255.0f));
  });
  draw(bytes.data(), w, h);
  effects::detail::parallelRows(rows, w * (h / rows + 1), [&](int first, int last) {
    for (int cy = first; cy < last; ++cy) {
      const int y0 = cy * h / rows, y1 = cy + 1 == rows ? h : (cy + 1) * h / rows;
      for (int cx = 0; cx < cols; ++cx) {
        const int x0 = cx * w / cols, x1 = cx + 1 == cols ? w : (cx + 1) * w / cols;
        const Cell& cell = cells[static_cast<std::size_t>(cy) * cols + cx];
        // How much of the cell's colour a pixel holds is read off its brightest
        // channel, so a channel that is 0 or below comes back too.
        const int lead = static_cast<int>(std::max_element(cell.shown, cell.shown + 3) - cell.shown);
        const bool lit = ownColour && cell.shown[lead] >= 1.0f;
        for (int y = y0; y < y1; ++y) {
          for (int x = x0; x < x1; ++x) {
            const std::size_t at = (static_cast<std::size_t>(y) * w + x) * 4;
            const float cover = lit ? bytes[at + static_cast<std::size_t>(lead)] / cell.shown[lead] : 0.0f;
            for (int c = 0; c < 3; ++c) {
              const float v = bytes[at + static_cast<std::size_t>(c)];
              // Only what really is the cell's own colour: a row that has lost
              // its sync is drawn in another, and keeps it.
              const bool own = lit && std::fabs(v - cell.shown[c] * cover) <= 1.5f && cover <= 1.02f;
              deep[at + static_cast<std::size_t>(c)] = own ? cell.real[c] * std::min(1.0f, cover) : v;
            }
            deep[at + 3] = bytes[at + 3];
          }
        }
      }
    }
  });
}

}  // namespace deckboy::deepfx
