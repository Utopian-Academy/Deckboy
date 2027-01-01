#pragma once

// OBJECT AUDIO: a sound placed in the room, and the gain each speaker gives it.
//
// The room is a square seen from above, -1..+1 both ways: x runs from the left
// wall to the right one as the audience sees the stage, y from the back of the
// room (-1) to the stage (+1). A speaker is a point in it; so is the sound.
//
// The gains are distance-based amplitude panning (DBAP, Lossius, Baltazar and
// de la Hogue, 2009): every speaker plays the sound, louder the nearer it is,
// and the gains are scaled so their power adds up to one -- the sound is as
// loud wherever it stands, and nothing is assumed about where the audience
// sits or how the speakers are laid out. That is what makes it work for the
// rooms a show is actually in: a ring, a line along a catwalk, two stacks and
// a fill. The blur keeps a sound standing on a speaker from being only in
// that speaker; the spread widens it further, for something that should fill
// a side of the room rather than come from a point.

#include <algorithm>
#include <cmath>
#include <vector>

namespace deckboy::objectaudio {

struct Point {
  float x = 0.0f;
  float y = 0.0f;
};

// The smallest blur: the room is two units across, so 0.15 is a sound
// standing on a speaker still reaching its neighbours, softly.
constexpr float kBaseBlur = 0.15f;
// 6 dB less for each doubling of the distance: the free-field rolloff, a=1.
constexpr float kRolloff = 1.0f;

inline float clampRoom(float v) {
  return std::isfinite(v) ? std::clamp(v, -1.0f, 1.0f) : 0.0f;
}

// One gain per speaker for a sound at `at`, their squares adding up to one.
// The spread, 0..1, adds to the blur: at 1 every speaker in a small room
// plays it at nearly the same level.
//
// The room is `width` by `depth` metres (a square of two units when they are
// left out): the places are -1..+1 across it, and the distances are taken in
// metres, the blur growing with the room's size so a sound on a speaker
// reaches its neighbours alike in a club and an arena.
inline std::vector<float> gains(const std::vector<Point>& speakers, Point at, float spread = 0.0f,
                                float width = 2.0f, float depth = 2.0f) {
  std::vector<float> out(speakers.size(), 0.0f);
  if (speakers.empty()) return out;
  const float s = std::clamp(std::isfinite(spread) ? spread : 0.0f, 0.0f, 1.0f);
  const double hx = std::isfinite(width) && width > 0.0f ? width * 0.5 : 1.0;
  const double hy = std::isfinite(depth) && depth > 0.0f ? depth * 0.5 : 1.0;
  const double blur = (kBaseBlur + s * 1.2) * (hx + hy) * 0.5;
  double power = 0.0;
  for (std::size_t i = 0; i < speakers.size(); ++i) {
    const double dx = (static_cast<double>(speakers[i].x) - at.x) * hx;
    const double dy = (static_cast<double>(speakers[i].y) - at.y) * hy;
    const double d2 = dx * dx + dy * dy + blur * blur;
    const double g = 1.0 / std::pow(d2, kRolloff * 0.5);
    out[i] = static_cast<float>(g);
    power += g * g;
  }
  const double scale = power > 0.0 ? 1.0 / std::sqrt(power) : 0.0;
  for (float& g : out) g = static_cast<float>(g * scale);
  return out;
}

// Each side of a stereo cue goes to its own point, the spread apart across
// the room; at no spread both sides stand on the object.
inline Point sidePoint(Point at, int side, float spread) {
  const float s = std::clamp(std::isfinite(spread) ? spread : 0.0f, 0.0f, 1.0f);
  return Point {clampRoom(at.x + (side == 0 ? -s : s)), clampRoom(at.y)};
}

// At no spread the two sides land on the same speakers and add, so each goes
// in at -3 dB, the usual pan law: a centred mix keeps the power it has on a
// pair. As they part they stop adding, and each is back to full by a spread
// of one, where they stand on opposite walls.
inline float sideScale(float spread) {
  constexpr float kHalfPower = 0.70710678f;
  const float s = std::clamp(std::isfinite(spread) ? spread : 0.0f, 0.0f, 1.0f);
  return kHalfPower + (1.0f - kHalfPower) * s;
}

// Where a layout puts the outputs that have not been placed yet, a pair at a
// time so each pair stands symmetrically, its left on the left: the first
// pair in front of the stage, either side of it; the others round the room
// behind them, the last straight behind the audience (two more pairs: one at
// the sides, one behind). One-channel outputs stand on the middle line, from
// the front to the back. Returns the pairs' points (left, right, in turn),
// then the single outputs'.
inline std::vector<Point> layout(int pairs, int singles) {
  std::vector<Point> out;
  constexpr double kPi = 3.14159265358979323846;
  constexpr double kRadius = 0.9;
  auto at = [&](double degrees) {
    const double r = degrees * kPi / 180.0;
    // 0 degrees is the stage, 90 the right wall.
    return Point {static_cast<float>(std::sin(r) * kRadius), static_cast<float>(std::cos(r) * kRadius)};
  };
  for (int i = 0; i < pairs; ++i) {
    const double angle = i == 0 ? 30.0 : 30.0 + 120.0 * i / std::max(1, pairs - 1);
    out.push_back(at(-angle));
    out.push_back(at(angle));
  }
  for (int i = 0; i < singles; ++i) {
    const double y = singles == 1 ? kRadius : kRadius - 2.0 * kRadius * i / (singles - 1);
    out.push_back(Point {0.0f, static_cast<float>(y)});
  }
  return out;
}

}  // namespace deckboy::objectaudio
