// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// turntable_art.hpp -- the pictures a turntable is drawn with: the record in
// the look the operator chose, the light that lies still on its grooves while
// it turns, the platter under it and the tonearm.
//
// Each is baked once, off the main thread, at about the size it is shown, and
// turned by the graphics card after that (app_turntable.ipp). All RGBA,
// straight alpha, square but for the arm. SDL-free.
// ============================================================================

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace deckboy::vinyl {

struct Rgb {
  float r = 0.0f, g = 0.0f, b = 0.0f;   // 0 to 1
};

struct Picture {
  int width = 0, height = 0;
  std::vector<std::uint8_t> rgba;
  bool empty() const { return width <= 0 || height <= 0 || rgba.size() < static_cast<std::size_t>(width) * height * 4u; }
};

enum class RecordStyle { Black, Colour, Marble, Splatter, Split, Smoke, Picture, Video };
enum class LabelStyle { Name, Rings, Target, Picture };

struct NamedRecordStyle { RecordStyle style; std::string_view id, label; };
struct NamedLabelStyle { LabelStyle style; std::string_view id, label; };
// Video is the live picture itself, drawn on the record by the app.
constexpr std::array<NamedRecordStyle, 8> kRecordStyles {{
  {RecordStyle::Black, "black", "BLACK"}, {RecordStyle::Colour, "colour", "COLOUR"},
  {RecordStyle::Marble, "marble", "MARBLE"}, {RecordStyle::Splatter, "splatter", "SPLATTER"},
  {RecordStyle::Split, "split", "SPLIT"}, {RecordStyle::Smoke, "smoke", "SMOKE"},
  {RecordStyle::Picture, "picture", "YOUR PICTURE"}, {RecordStyle::Video, "video", "THE CLIP"},
}};
constexpr std::array<NamedLabelStyle, 4> kLabelStyles {{
  {LabelStyle::Name, "name", "NAME"}, {LabelStyle::Rings, "rings", "RINGS"},
  {LabelStyle::Target, "target", "TARGET"}, {LabelStyle::Picture, "picture", "YOUR PICTURE"},
}};

inline RecordStyle recordStyleFromId(std::string_view id) {
  for (const auto& s : kRecordStyles) if (s.id == id) return s.style;
  return RecordStyle::Black;
}
inline LabelStyle labelStyleFromId(std::string_view id) {
  for (const auto& s : kLabelStyles) if (s.id == id) return s.style;
  return LabelStyle::Name;
}

// Ready-made pressings, for one press on the desk or TURNTABLE PRESSING.
struct Pressing {
  std::string_view id;
  std::string_view record, label;
  std::uint32_t colour, colour2, paper, ink;
};
constexpr std::array<Pressing, 10> kPressings {{
  {"classic", "black", "rings", 0x0a0a0c, 0xf2e8d2, 0xeb5a29, 0xfaf0cc},
  {"cherry", "colour", "name", 0xcc1a29, 0xf5f0e6, 0xf7efdb, 0x1a1a1a},
  {"ocean", "marble", "target", 0x1a4d9e, 0xe6f0f7, 0xf5f0e0, 0xd93333},
  {"confetti", "splatter", "name", 0xedebe0, 0xe61a66, 0x1f1f24, 0xf2f2f2},
  {"halves", "split", "rings", 0xfab81a, 0x1f808c, 0xf7f0db, 0x1f808c},
  {"seaglass", "smoke", "name", 0x8cd9bf, 0xf2faf7, 0xf7efdb, 0x1a1a1a},
  {"sunset", "marble", "rings", 0x591a73, 0xfa8c33, 0x1a1a1f, 0xfa8c33},
  {"lime", "colour", "target", 0x33b35f, 0x1a1a1a, 0xf7efdb, 0xd93333},
  {"midnight", "splatter", "name", 0x141a38, 0xf2c94c, 0xf2c94c, 0x141a38},
  {"clip", "video", "target", 0x0a0a0c, 0x1a1a1a, 0xf7efdb, 0xd93333},
}};

inline Rgb rgbOf(std::uint32_t v) {
  return {static_cast<float>((v >> 16) & 255u) / 255.0f, static_cast<float>((v >> 8) & 255u) / 255.0f,
          static_cast<float>(v & 255u) / 255.0f};
}

struct RecordArt {
  RecordStyle record = RecordStyle::Black;
  LabelStyle label = LabelStyle::Name;
  Rgb colour, colour2;            // the vinyl, and what is mixed into it
  Rgb labelColour, labelInk;
  Picture picture, labelPicture;  // the operator's own
};

// A 12-inch record, as parts of its radius.
constexpr float kGroovesOuter = 0.965f;
constexpr float kGroovesInner = 0.40f;
constexpr float kLabelRadius = 0.332f;
constexpr float kHoleRadius = 0.0245f;

namespace art {
inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline Rgb mix(Rgb a, Rgb b, float t) { return {mix(a.r, b.r, t), mix(a.g, b.g, t), mix(a.b, b.b, t)}; }
inline Rgb scale(Rgb c, float k) { return {c.r * k, c.g * k, c.b * k}; }
inline float smooth(float lo, float hi, float x) {
  const float t = std::clamp((x - lo) / (hi - lo), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}
inline float hash(int x, int y, std::uint32_t seed) {
  std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + seed * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return static_cast<float>((h ^ (h >> 16)) & 0xffffffu) / 16777215.0f;
}
inline float noise(float x, float y, std::uint32_t seed) {
  const float fx = std::floor(x), fy = std::floor(y);
  const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
  const float u = smooth(0.0f, 1.0f, x - fx), v = smooth(0.0f, 1.0f, y - fy);
  return mix(mix(hash(ix, iy, seed), hash(ix + 1, iy, seed), u), mix(hash(ix, iy + 1, seed), hash(ix + 1, iy + 1, seed), u), v);
}
inline float fbm(float x, float y, std::uint32_t seed) {
  float sum = 0.0f, amp = 0.5f;
  for (int o = 0; o < 4; ++o) {
    sum += amp * noise(x, y, seed + static_cast<std::uint32_t>(o));
    x = x * 2.03f + 7.1f;
    y = y * 2.03f + 3.7f;
    amp *= 0.5f;
  }
  return sum / 0.9375f;
}
inline std::uint8_t byte(float v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

// `u`, `v` from 0 to 1 across the square the picture is fitted over, filling it.
inline void sampleCover(const Picture& p, float u, float v, Rgb& c, float& alpha) {
  const float aspect = static_cast<float>(p.width) / static_cast<float>(p.height);
  if (aspect > 1.0f) u = 0.5f + (u - 0.5f) / aspect;
  else v = 0.5f + (v - 0.5f) * aspect;
  const float x = std::clamp(u * p.width - 0.5f, 0.0f, p.width - 1.0f);
  const float y = std::clamp(v * p.height - 0.5f, 0.0f, p.height - 1.0f);
  const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
  const int x1 = std::min(x0 + 1, p.width - 1), y1 = std::min(y0 + 1, p.height - 1);
  const float fx = x - x0, fy = y - y0;
  auto at = [&](int px, int py, int ch) {
    return static_cast<float>(p.rgba[(static_cast<std::size_t>(py) * p.width + px) * 4u + ch]) / 255.0f;
  };
  float out[4];
  for (int ch = 0; ch < 4; ++ch) out[ch] = mix(mix(at(x0, y0, ch), at(x1, y0, ch), fx), mix(at(x0, y1, ch), at(x1, y1, ch), fx), fy);
  c = {out[0], out[1], out[2]};
  alpha = out[3];
}
}  // namespace art

// THE RECORD, seen from above. `size` pixels square; its edge just inside.
inline Picture bakeRecord(int size, const RecordArt& look) {
  using namespace art;
  Picture out;
  out.width = out.height = size;
  out.rgba.assign(static_cast<std::size_t>(size) * size * 4u, 0);
  const float half = size * 0.5f, radius = half - 1.0f, px = 1.0f / radius;

  // SPLATTER: drops thrown outward from the middle, as they are pressed.
  struct Drop { float x, y, dx, dy, along, across; };
  std::vector<Drop> drops;
  if (look.record == RecordStyle::Splatter) {
    for (int i = 0; i < 420; ++i) {
      const float angle = hash(i, 1, 11) * 6.2831853f, r = 0.36f + 0.62f * std::sqrt(hash(i, 2, 11));
      const float big = hash(i, 3, 11);
      Drop d;
      d.dx = std::cos(angle);
      d.dy = std::sin(angle);
      d.x = d.dx * r;
      d.y = d.dy * r;
      d.across = 0.0028f + 0.022f * big * big * big * big * big;
      d.along = d.across * (1.1f + 3.0f * hash(i, 4, 11) * (1.0f - big * 0.6f));
      drops.push_back(d);
    }
  }
  // Each drop paints only round itself: 420 of them asked at every pixel
  // took a fifth of a second.
  std::vector<float> splashed(drops.empty() ? 0 : static_cast<std::size_t>(size) * size, 0.0f);
  for (const Drop& d : drops) {
    const float reach = 1.5f * std::max(d.along, d.across);
    const int x0 = std::max(0, static_cast<int>((d.x - reach) * radius + half)), x1 = std::min(size - 1, static_cast<int>((d.x + reach) * radius + half) + 1);
    const int y0 = std::max(0, static_cast<int>((d.y - reach) * radius + half)), y1 = std::min(size - 1, static_cast<int>((d.y + reach) * radius + half) + 1);
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        const float nx = (x + 0.5f - half) / radius, ny = (y + 0.5f - half) / radius;
        const float a = ((nx - d.x) * d.dx + (ny - d.y) * d.dy) / d.along, b = ((nx - d.x) * d.dy - (ny - d.y) * d.dx) / d.across;
        const float q = a * a + b * b;
        if (q > 2.2f) continue;
        const float wobble = 0.55f + 0.9f * noise(nx * 34.0f, ny * 34.0f, 3);
        float& at = splashed[static_cast<std::size_t>(y) * size + x];
        at = std::max(at, smooth(1.0f, 0.72f, q * wobble));
      }
    }
  }
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const float nx = (x + 0.5f - half) / radius, ny = (y + 0.5f - half) / radius;
      const float r = std::sqrt(nx * nx + ny * ny);
      if (r > 1.0f + px) continue;
      const float edge = std::clamp((1.0f - r) / px + 0.5f, 0.0f, 1.0f);
      const float hole = std::clamp((r - kHoleRadius) / px + 0.5f, 0.0f, 1.0f);
      float alpha = edge * hole;
      Rgb c;
      const float angle = std::atan2(ny, nx);

      // Paper on vinyl: both are painted across the pixel the label ends in.
      const float paper = std::clamp((kLabelRadius - r) / px + 0.5f, 0.0f, 1.0f);
      Rgb label;
      if (paper > 0.0f) {
        c = look.labelColour;
        const float lr = r / kLabelRadius;
        if (look.label == LabelStyle::Rings) {
          const float d = std::fabs(std::fmod(lr * 6.0f, 1.0f) - 0.5f);
          c = mix(c, look.labelInk, smooth(0.30f, 0.30f + 6.0f * px / kLabelRadius, d) * (lr > 0.24f ? 1.0f : 0.0f));
        } else if (look.label == LabelStyle::Target) {
          const float soft = px / kLabelRadius;
          auto band = [&](float lo, float hi) { return std::clamp((lr - lo) / soft + 0.5f, 0.0f, 1.0f) * std::clamp((hi - lr) / soft + 0.5f, 0.0f, 1.0f); };
          c = mix(c, look.colour2, band(0.66f, 2.0f));
          c = mix(c, look.labelInk, band(0.0f, 0.36f));
        } else if (look.label == LabelStyle::Picture && !look.labelPicture.empty()) {
          Rgb p;
          float a = 0.0f;
          sampleCover(look.labelPicture, 0.5f + nx / kLabelRadius * 0.5f, 0.5f + ny / kLabelRadius * 0.5f, p, a);
          c = mix(c, p, a);
        } else if (look.label == LabelStyle::Name) {
          const float line = std::fabs(lr - 0.93f) / (px / kLabelRadius);
          c = mix(c, look.labelInk, std::clamp(1.4f - line, 0.0f, 1.0f) * 0.8f);
        }
        // Paper: a little grain, and pressed in round the spindle.
        c = scale(c, 0.965f + 0.06f * hash(x, y, 5) - 0.10f * smooth(0.10f, 0.085f, r) + 0.08f * smooth(0.012f, 0.0f, std::fabs(r - 0.095f)));
        label = c;
      }
      if (paper < 1.0f) {
        const float swirl = angle + r * 1.6f;
        switch (look.record) {
          case RecordStyle::Black: case RecordStyle::Video: c = {0.040f, 0.040f, 0.046f}; break;
          case RecordStyle::Colour: c = look.colour; break;
          case RecordStyle::Split: {
            const float side = std::sin(angle) * r;
            c = mix(look.colour, look.colour2, std::clamp(side / px + 0.5f, 0.0f, 1.0f));
            break;
          }
          case RecordStyle::Marble: {
            const float wx = std::cos(swirl) * r, wy = std::sin(swirl) * r;
            const float warp = fbm(wx * 3.0f + 4.0f, wy * 3.0f + 9.0f, 21);
            const float vein = fbm(wx * 4.0f + warp * 3.4f, wy * 4.0f - warp * 2.6f, 47);
            c = mix(look.colour, look.colour2, smooth(0.40f, 0.62f, vein));
            c = mix(c, scale(look.colour, 0.45f), smooth(0.030f, 0.0f, std::fabs(vein - 0.40f)) * 0.55f);
            break;
          }
          case RecordStyle::Splatter: {
            c = mix(look.colour, look.colour2, splashed[static_cast<std::size_t>(y) * size + x]);
            break;
          }
          case RecordStyle::Smoke: {
            const float wx = std::cos(swirl) * r, wy = std::sin(swirl) * r;
            const float haze = fbm(wx * 3.2f + 2.0f, wy * 3.2f + 5.0f, 77);
            c = mix(look.colour, look.colour2, smooth(0.35f, 0.75f, haze));
            alpha *= 0.42f + 0.34f * smooth(0.30f, 0.78f, haze);
            break;
          }
          case RecordStyle::Picture:
            c = {0.05f, 0.05f, 0.055f};
            if (!look.picture.empty()) {
              Rgb p;
              float a = 0.0f;
              sampleCover(look.picture, 0.5f + nx * 0.5f, 0.5f + ny * 0.5f, p, a);
              c = mix(c, p, a);
            }
            break;
        }
        // THE GROOVES: fine rings, with the smooth bands between tracks, the
        // run-in at the edge and the run-out by the label.
        const float track = (r - kGroovesInner) / (kGroovesOuter - kGroovesInner);
        const bool grooved = track > 0.0f && track < 1.0f;
        float shade = 0.0f;
        if (grooved) {
          const int ring = static_cast<int>(r * radius * 0.9f);
          shade += (hash(ring, 0, 31) - 0.5f) * 0.16f;
          shade += (noise(track * 26.0f, 0.5f, 13) - 0.5f) * 0.20f;      // loud and quiet passages
          for (const float gap : {0.19f, 0.41f, 0.60f, 0.83f}) {
            const float d = std::fabs(track - gap);
            shade -= 0.30f * smooth(0.012f, 0.004f, d);
          }
        } else {
          shade += track >= 1.0f ? 0.05f : -0.06f;
        }
        const bool dark = look.record == RecordStyle::Black || look.record == RecordStyle::Video;
        const float depth = dark ? 1.35f : 0.75f;
        c = scale(c, 1.0f + shade * depth);
        c = scale(c, 1.0f - 0.35f * smooth(0.985f, 1.0f, r));             // the edge turns away
        const float bead = smooth(0.010f, 0.0f, std::fabs(r - 0.982f)) * 0.10f;
        c = {c.r + bead, c.g + bead, c.b + bead};
        c = scale(c, 1.0f - 0.45f * smooth(0.012f, 0.0f, std::max(0.0f, r - kLabelRadius)));   // the label's own shadow
      }
      c = paper >= 1.0f ? label : paper > 0.0f ? mix(c, label, paper) : c;
      alpha = std::max(alpha, paper * hole);
      std::uint8_t* p = &out.rgba[(static_cast<std::size_t>(y) * size + x) * 4u];
      p[0] = byte(c.r);
      p[1] = byte(c.g);
      p[2] = byte(c.b);
      p[3] = byte(alpha);
    }
  }
  return out;
}

// THE LIGHT ON THE GROOVES. It lies across the record in two bright fans and
// two faint ones and does NOT turn with it, which is what makes a record look
// like it is turning at all. White, to be added over the record.
inline Picture bakeSheen(int size) {
  using namespace art;
  Picture out;
  out.width = out.height = size;
  out.rgba.assign(static_cast<std::size_t>(size) * size * 4u, 255);
  const float half = size * 0.5f, radius = half - 1.0f;
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const float nx = (x + 0.5f - half) / radius, ny = (y + 0.5f - half) / radius;
      const float r = std::sqrt(nx * nx + ny * ny);
      float light = 0.0f;
      if (r > kLabelRadius && r < 0.995f) {
        const float angle = std::atan2(ny, nx);
        auto fan = [&](float at, float tight) { return std::pow(std::fabs(std::cos(angle - at)), tight); };
        light = 0.34f * fan(-0.92f, 46.0f) + 0.15f * fan(-0.72f, 14.0f) + 0.13f * fan(0.62f, 70.0f) + 0.035f;
        const int ring = static_cast<int>(r * radius * 0.9f);
        light *= 0.72f + 0.56f * hash(ring, 9, 31);
        light *= smooth(kLabelRadius, kGroovesInner + 0.03f, r) * (0.55f + 0.45f * r) * smooth(0.995f, 0.965f, r);
        if (r > 0.968f || r < kGroovesInner) light *= 0.45f;
      }
      out.rgba[(static_cast<std::size_t>(y) * size + x) * 4u + 3u] = byte(light);
    }
  }
  return out;
}

// THE PLATTER: a machined rim with the strobe dots round it, and a mat. The
// record covers all but the rim. `mat` is the slipmat, seen through a clear
// record and when there is no record on.
inline Picture bakePlatter(int size, Rgb mat) {
  using namespace art;
  Picture out;
  out.width = out.height = size;
  out.rgba.assign(static_cast<std::size_t>(size) * size * 4u, 0);
  const float half = size * 0.5f, radius = half - 1.0f, px = 1.0f / radius;
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const float nx = (x + 0.5f - half) / radius, ny = (y + 0.5f - half) / radius;
      const float r = std::sqrt(nx * nx + ny * ny);
      if (r > 1.0f + px) continue;
      const float angle = std::atan2(ny, nx);
      Rgb c;
      if (r > 0.930f) {
        const float g = 0.40f + 0.16f * smooth(0.93f, 0.99f, r) - 0.24f * smooth(0.985f, 1.0f, r);
        c = {g, g, g * 1.03f};
        // Three rows of dots: at the right speed one of them stands still.
        const int rows[3] = {180, 189, 198};
        for (int row = 0; row < 3; ++row) {
          const float at = 0.946f + 0.0165f * row;
          const float step = 6.2831853f / rows[row];
          const float a = std::fmod(angle + 6.2831853f, step) - step * 0.5f;
          const float d = std::sqrt(a * a * at * at + (r - at) * (r - at));
          const float dot = std::clamp((0.0062f - d) / px + 0.5f, 0.0f, 1.0f);
          c = mix(c, {0.93f, 0.93f, 0.95f}, dot);
        }
      } else {
        const float weave = 0.92f + 0.16f * hash(x / 2, y / 2, 3);
        c = scale(mat, weave);
      }
      std::uint8_t* p = &out.rgba[(static_cast<std::size_t>(y) * size + x) * 4u];
      p[0] = byte(c.r);
      p[1] = byte(c.g);
      p[2] = byte(c.b);
      p[3] = byte(std::clamp((1.0f - r) / px + 0.5f, 0.0f, 1.0f));
    }
  }
  return out;
}

// THE TONEARM, laid out straight down: its pivot at (kArmPivotX, kArmPivotY)
// of the picture and the needle at (kArmNeedleX, kArmNeedleY). `shadow` bakes its
// shadow instead, drawn a little below and to the right of it.
constexpr float kArmAspect = 0.34f;     // width over height
constexpr float kArmPivotX = 0.62f, kArmPivotY = 0.20f;
constexpr float kArmNeedleX = 0.40f, kArmNeedleY = 0.955f;

inline Picture bakeArm(int height, Rgb accent, bool shadow) {
  using namespace art;
  Picture out;
  out.height = height;
  out.width = std::max(1, static_cast<int>(height * kArmAspect));
  out.rgba.assign(static_cast<std::size_t>(out.width) * out.height * 4u, 0);
  struct Bone { float x0, y0, x1, y1, r; int part; };
  // In units of the height, x from the left. An S-shaped tube, as on a
  // broadcast deck: straight from the pivot, two bends, the headshell turned in.
  const float w = kArmAspect;
  const float pivotX = kArmPivotX * w, needleX = kArmNeedleX * w;
  std::vector<Bone> bones;
  bones.push_back({pivotX, 0.035f, pivotX, 0.115f, 0.034f, 2});            // counterweight
  bones.push_back({pivotX, 0.115f, pivotX, kArmPivotY, 0.010f, 1});
  bones.push_back({pivotX, kArmPivotY, pivotX, 0.54f, 0.0095f, 0});        // the tube
  const float bendX = pivotX + 0.030f;
  float lastX = pivotX, lastY = 0.54f;
  for (int i = 1; i <= 24; ++i) {
    const float t = static_cast<float>(i) / 24.0f;
    const float yy = 0.54f + (0.845f - 0.54f) * t;
    const float s = t * t * (3.0f - 2.0f * t);
    const float xx = mix(pivotX, needleX + 0.012f, s) + (bendX - pivotX) * std::sin(t * 3.14159f) * (1.0f - t);
    bones.push_back({lastX, lastY, xx, yy, 0.0095f, 0});
    lastX = xx;
    lastY = yy;
  }
  bones.push_back({lastX, lastY - 0.004f, lastX - 0.002f, lastY + 0.018f, 0.0135f, 2});   // the collar
  const float half = 0.5f / static_cast<float>(height);
  for (int y = 0; y < out.height; ++y) {
    for (int x = 0; x < out.width; ++x) {
      const float fx = (x + 0.5f) / height, fy = (y + 0.5f) / height;
      Rgb c;
      float alpha = 0.0f;
      auto lay = [&](Rgb paint, float cover) {
        if (cover <= 0.0f) return;
        c = mix(c, paint, alpha <= 0.0f ? 1.0f : cover);
        alpha = std::max(alpha, cover);
      };
      auto cover = [&](float d) { return shadow ? smooth(0.016f, -0.010f, d) : std::clamp(0.5f - d / (2.0f * half), 0.0f, 1.0f); };
      // the bearing
      const float pd = std::sqrt((fx - pivotX) * (fx - pivotX) + (fy - kArmPivotY) * (fy - kArmPivotY));
      const float ring = 0.40f + 0.25f * smooth(0.050f, 0.036f, pd);
      lay({ring, ring, ring * 1.04f}, cover(pd - 0.050f));
      // the headshell: a flat plate, with the cartridge on it
      {
        const float tilt = 0.30f;
        const float ox = fx - lastX, oy = fy - (lastY + 0.018f);
        const float along = oy * std::cos(tilt) - ox * std::sin(tilt), across = ox * std::cos(tilt) + oy * std::sin(tilt);
        const float width = 0.020f - 0.004f * smooth(0.0f, 0.02f, 0.02f - along);
        const float d = std::max({std::fabs(across) - width, -along, along - 0.088f});
        lay({0.10f, 0.10f, 0.11f}, cover(d));
        const float cart = std::max({std::fabs(across) - 0.0135f, 0.030f - along, along - 0.080f});
        lay(accent, cover(cart));
        const float lift = std::sqrt((along - 0.045f) * (along - 0.045f) + (across - 0.032f) * (across - 0.032f)) - 0.006f;
        const float stem = std::max({std::fabs(along - 0.045f) - 0.0028f, 0.018f - across, across - 0.032f});
        lay({0.75f, 0.75f, 0.78f}, cover(std::min(lift, stem)));
      }
      for (const Bone& b : bones) {
        const float ex = b.x1 - b.x0, ey = b.y1 - b.y0;
        const float len2 = std::max(1e-9f, ex * ex + ey * ey);
        const float t = std::clamp(((fx - b.x0) * ex + (fy - b.y0) * ey) / len2, 0.0f, 1.0f);
        const float cx = b.x0 + ex * t, cy = b.y0 + ey * t;
        float d = std::sqrt((fx - cx) * (fx - cx) + (fy - cy) * (fy - cy)) - b.r;
        if (b.part == 2) d = std::max(std::fabs(fx - (b.x0 + b.x1) * 0.5f) - b.r, std::max(b.y0 - fy, fy - b.y1)) - 0.002f;
        const float k = cover(d);
        if (k <= 0.0f) continue;
        // Round metal: a bright line a third of the way across.
        const float across = std::clamp((fx - cx) / std::max(1e-6f, b.r), -1.0f, 1.0f);
        const float shine = 0.42f + 0.50f * std::exp(-std::pow((across + 0.30f) * 2.6f, 2.0f)) - 0.18f * std::max(0.0f, across);
        const float g = b.part == 2 ? shine * 0.62f : shine;
        lay({g, g, g * 1.03f}, k);
      }
      if (!shadow) {
        const float cap = pd - 0.021f;
        const float g = 0.80f - 0.35f * smooth(0.0f, 0.021f, pd);
        lay({g, g, g * 1.03f}, cover(cap));
      }
      std::uint8_t* p = &out.rgba[(static_cast<std::size_t>(y) * out.width + x) * 4u];
      if (shadow) c = {0.0f, 0.0f, 0.0f};
      p[0] = byte(c.r);
      p[1] = byte(c.g);
      p[2] = byte(c.b);
      p[3] = byte(alpha * (shadow ? 0.45f : 1.0f));
    }
  }
  return out;
}

// The arm's angle, in turns clockwise, for a needle `radius` from the
// spindle (parts of the record's radius), with the pivot `reach` from the
// spindle and the arm `length` long, both in the same parts. The law of
// cosines at the pivot, measured from the line pivot to spindle.
inline double armAngle(double radius, double reach, double length) {
  const double c = (reach * reach + length * length - radius * radius) / std::max(1e-9, 2.0 * reach * length);
  return std::acos(std::clamp(c, -1.0, 1.0)) / 6.283185307179586;
}

}  // namespace deckboy::vinyl
