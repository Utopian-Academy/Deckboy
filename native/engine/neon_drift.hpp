// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Utopian Academy
//
// NEON DRIFT: a flight through an endless neon space, in 3D.
//
// The camera flies down a winding path. Space around it is cut into cubes
// (CELLS); each cell's dice choose what floats in it, or nothing: a dark cube
// with glowing edges, a neon frame (square or triangle), a lantern (a cube of
// lit window panes in a metal grid), a spiral disc (bands of colour running
// round a slow spiral), a marbled ball, or an arrow. Each turns slowly on its
// own axis. Striped RIBBONS wind round the path in long helices, wider than
// the cells. Nothing is placed on the path itself, so the flight never hits.
//
// Every pixel is a ray marched through the distance field (sphere tracing).
// A ray only tests the cell it is in, and never steps past the cell's wall,
// so the objects can be dense and cost the same. Glowing parts add light to
// every ray that passes near them, hit or not: that is the neon haze.
//
// VIEW: flat (a lens with its field of view), or 360 (equirectangular: the
// whole sphere round the camera on one frame, for domes, VR and 360 players).
//
// Everything that moves with time is INTEGRATED (a phase that gains rate x dt
// each frame), never rate x t, so an LFO on a speed never makes it jump.
//
// Header-only and SDL-free, like the Tunneller: the engine builds the frame,
// the desk only wires controls to it. `render` takes the row-parallel helper
// as a parameter so the file stands alone (a test harness can pass a loop).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace deckboy::neondrift {

// ---------------------------------------------------------------------------
// Controls, every one 0-1 with its default where the look was approved.
// ---------------------------------------------------------------------------
struct Controls {
  int view = 0;            // 0 flat, 1 360 (equirectangular)
  double speed = 0.35;     // how fast it flies
  double density = 0.6;    // how full space is
  double size = 0.6;       // how big the things are
  double spin = 0.35;      // how fast each thing turns
  double ribbons = 0.8;    // how many ribbons wind round the path (0 none)
  double wind = 0.4;       // how much the path winds
  double look = 0.0;       // the camera's turn, round and round (0-1 = 360 deg)
  double roll = 0.25;      // how much the camera banks into the bends
  double glow = 0.5;       // the neon haze
  double fov = 0.5;        // flat view: 60 to 130 degrees across
  double hue = 0.0;        // turns every colour round the wheel
  double bright = 0.5;
  int detail = 1;          // 0 coarse, 1 normal, 2 fine (the internal raster)
  std::uint32_t seed = 0;  // the cue's own dice: which thing is where
  // SWAPPABLE (James, 2026-12-21: "this animation can be done with different
  // swappable assets?" -- all five ways). The colour set, which things fly
  // past and how many of each, and where the operator's own picture shows.
  // The picture, logo and models themselves come in an Assets (below).
  int palette = 0;         // kPaletteNames; kPaletteYours takes `colours`
  std::uint32_t colours[7] = {0x26FFE5, 0xFF33D2, 0x61F23D, 0xFF7A19, 0x801334, 0xFFCF26, 0x8D3DCC};
  int objects = 0;         // kObjectSetNames: which kinds may fly past
  double mix[17] = {0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5};
  int pictureOn = 1;       // 0 its own panels, 1 and the cubes' screens, 2 and the lanterns, 3 and the ribbons
};

// State kept between frames, one per cue.
struct State {
  bool started = false;
  double lastTime = 0.0;
  double travel = 0.0;     // distance flown along the path
  double turn = 0.0;       // every object's own turn (radians of the slowest)
  double flow = 0.0;       // the spirals' and the panes' own motion
};

// ---------------------------------------------------------------------------
// Small vector maths (float, so the card's arithmetic is the same).
// ---------------------------------------------------------------------------
struct V3 { float x, y, z; };
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline V3 mul(V3 a, V3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float len(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 norm(V3 a) { const float l = len(a); return l > 0.0f ? a * (1.0f / l) : V3{0, 0, 1}; }
inline V3 vabs(V3 a) { return {std::fabs(a.x), std::fabs(a.y), std::fabs(a.z)}; }
inline V3 vmax(V3 a, float m) { return {std::max(a.x, m), std::max(a.y, m), std::max(a.z, m)}; }
inline float fract(float x) { return x - std::floor(x); }
inline float clamp01(float x) { return std::min(1.0f, std::max(0.0f, x)); }
inline float smooth(float a, float b, float x) { const float t = clamp01((x - a) / (b - a)); return t * t * (3.0f - 2.0f * t); }
inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
inline V3 mixv(V3 a, V3 b, float t) { return a + (b - a) * t; }

inline std::uint32_t hash32(std::uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
  return x;
}
inline std::uint32_t cellHash(int ix, int iy, int iz, std::uint32_t seed) {
  std::uint32_t h = hash32(static_cast<std::uint32_t>(ix) * 0x8da6b343U ^ seed);
  h = hash32(h ^ static_cast<std::uint32_t>(iy) * 0xd8163841U);
  return hash32(h ^ static_cast<std::uint32_t>(iz) * 0xcb1ab31fU);
}
// The k-th die of a hash, 0-1.
inline float die(std::uint32_t h, std::uint32_t k) { return static_cast<float>(hash32(h + k * 0x9e3779b9U) & 0xFFFFFFu) / 16777215.0f; }

// The palette: the neon of a night club, turned by HUE. Seven colours; the
// first three are the neon (teal, magenta, lime), the rest the paint.
inline V3 hsv(float h, float s, float v) {
  h = fract(h) * 6.0f;
  const int i = static_cast<int>(h);
  const float f = h - i, p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
  switch (i % 6) {
    case 0: return {v, t, p};
    case 1: return {q, v, p};
    case 2: return {p, v, t};
    case 3: return {p, q, v};
    case 4: return {t, p, v};
    default: return {v, p, q};
  }
}
constexpr int kColours = 7;
// THE COLOUR SETS. Seven colours each, in the same parts: the first three
// light the neon, the next three are the paint, the last the accent. Your own
// is seven colours typed or picked (Controls::colours); HUE turns any of them.
constexpr int kPalettes = 7;
constexpr int kPaletteYours = 6;
inline const char* paletteName(int i) {
  static const char* kNames[kPalettes] = {"club", "ice", "sunset", "acid", "mono", "candy", "yours"};
  return kNames[std::clamp(i, 0, kPalettes - 1)];
}
inline void paletteHsv(int set, int i, float& h, float& s, float& v) {
  static const float kHsv[kPalettes - 1][kColours][3] = {
      // club: teal, magenta, lime, orange, maroon, yellow, violet
      {{0.48f, 0.85f, 1.00f}, {0.87f, 0.80f, 1.00f}, {0.30f, 0.75f, 0.95f}, {0.07f, 0.90f, 1.00f},
       {0.95f, 0.85f, 0.50f}, {0.13f, 0.85f, 1.00f}, {0.76f, 0.70f, 0.80f}},
      // ice: cyan, pale blue, mint, steel, navy, silver, lavender
      {{0.52f, 0.75f, 1.00f}, {0.58f, 0.25f, 1.00f}, {0.42f, 0.50f, 0.95f}, {0.58f, 0.55f, 0.80f},
       {0.63f, 0.80f, 0.45f}, {0.60f, 0.08f, 0.95f}, {0.72f, 0.40f, 0.90f}},
      // sunset: hot pink, coral, gold, orange, deep purple, yellow, magenta
      {{0.93f, 0.75f, 1.00f}, {0.02f, 0.65f, 1.00f}, {0.11f, 0.80f, 1.00f}, {0.06f, 0.90f, 1.00f},
       {0.78f, 0.75f, 0.50f}, {0.14f, 0.80f, 1.00f}, {0.85f, 0.70f, 0.90f}},
      // acid: lime, cyan, yellow, green, dark teal, chartreuse, magenta
      {{0.25f, 0.90f, 1.00f}, {0.50f, 0.90f, 1.00f}, {0.16f, 0.90f, 1.00f}, {0.35f, 0.85f, 0.80f},
       {0.48f, 0.85f, 0.45f}, {0.20f, 0.85f, 1.00f}, {0.88f, 0.85f, 1.00f}},
      // mono: whites and greys
      {{0.0f, 0.0f, 1.00f}, {0.0f, 0.0f, 0.90f}, {0.0f, 0.0f, 0.95f}, {0.0f, 0.0f, 0.70f},
       {0.0f, 0.0f, 0.35f}, {0.0f, 0.0f, 0.85f}, {0.0f, 0.0f, 0.60f}},
      // candy: pink, baby blue, mint, peach, lilac, lemon, rose
      {{0.92f, 0.45f, 1.00f}, {0.55f, 0.45f, 1.00f}, {0.42f, 0.45f, 0.95f}, {0.07f, 0.45f, 1.00f},
       {0.76f, 0.40f, 0.85f}, {0.15f, 0.50f, 1.00f}, {0.97f, 0.55f, 0.95f}}};
  const int k = std::clamp(set, 0, kPalettes - 2), c = ((i % kColours) + kColours) % kColours;
  h = kHsv[k][c][0];
  s = kHsv[k][c][1];
  v = kHsv[k][c][2];
}
inline void rgbToHsv(std::uint32_t rgb, float& h, float& s, float& v) {
  const float r = ((rgb >> 16) & 255) / 255.0f, g = ((rgb >> 8) & 255) / 255.0f, b = (rgb & 255) / 255.0f;
  const float mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b)), d = mx - mn;
  v = mx;
  s = mx > 0.0f ? d / mx : 0.0f;
  h = 0.0f;
  if (d > 0.0f) {
    h = mx == r ? (g - b) / d : mx == g ? (b - r) / d + 2.0f : (r - g) / d + 4.0f;
    h = fract(h / 6.0f);
  }
}
// The club set, turned by HUE (the look as first approved).
inline V3 paletteColour(int i, float hueTurn) {
  float h, s, v;
  paletteHsv(0, i, h, s, v);
  return hsv(h + hueTurn, s, v);
}
// The frame's seven colours: the set's (or your own), turned by HUE.
inline void resolvePalette(int set, const std::uint32_t* yours, float hueTurn, V3* out) {
  for (int i = 0; i < kColours; ++i) {
    float h, s, v;
    if (set == kPaletteYours) rgbToHsv(yours[i], h, s, v);
    else paletteHsv(set, i, h, s, v);
    out[i] = hsv(h + hueTurn, s, v);
  }
}

// ---------------------------------------------------------------------------
// The path the camera flies, and the space kept clear round it.
// ---------------------------------------------------------------------------
// Two grids of cells, laid through each other: big cells hold the big things
// (lanterns, discs, cubes, balls), small cells the small ones (lamps, frames,
// arrows), so near and far both have something and the sizes mix.
constexpr int kLayers = 2;
constexpr float kCellOf[kLayers] = {6.0f, 2.0f};
constexpr float kClear = 1.2f;     // nothing's centre nearer the path than this

// THE WORLD REPEATS every kPeriod units down the path, so the numbers stay
// small enough for float however long it flies (at 3600 the last digit is a
// fifth of a millimetre of a 2-unit cell): the path's waves, the ribbons'
// turns and the cells' dice all come round in step. Every wave down z is a
// whole number of turns in a period (kWave), and a cell's dice are its index
// in the period. At the default speed the world comes round in 13 minutes.
constexpr float kPeriod = 3600.0f;
constexpr float kWave = 6.2831853f / kPeriod;   // one turn a period
constexpr int kPeriodCells[kLayers] = {600, 1800};

inline void pathAt(float z, float wind, float& x, float& y) {
  const float a = 1.2f + 6.0f * wind;
  x = a * (0.62f * std::sin(z * (26.0f * kWave)) + 0.38f * std::sin(z * (63.0f * kWave) + 1.3f));
  y = a * (0.50f * std::cos(z * (21.0f * kWave) + 0.4f) + 0.30f * std::sin(z * (53.0f * kWave) + 2.1f));
}

// ---------------------------------------------------------------------------
// One cell's object, worked out once when a ray enters the cell.
// ---------------------------------------------------------------------------
enum Kind : int { Empty = 0, NeonCube, Frame, Triangle, Lantern, Disc, Marble, Arrow, Lamp,
                  Torus, Crystal, Cage, Pill, Star, Drum,
                  Screen, Logo, Model,   // the operator's own: a picture panel, the logo, a 3D model
                  kKinds };
constexpr int kMixKinds = kKinds - 1;   // one MIX control a kind
constexpr int kFirstOwn = Screen;
inline const char* kindName(int k) {
  static const char* kNames[kKinds] = {"", "cubes", "frames", "triangles", "lanterns", "discs", "balls", "arrows",
                                       "lamps", "rings", "crystals", "cages", "pills", "stars", "drums",
                                       "pictures", "logos", "models"};
  return kNames[std::clamp(k, 0, kKinds - 1)];
}
// THE OBJECT SETS: which kinds may fly past at all (MIX sets how many of each).
constexpr int kObjectSets = 5;
inline const char* objectSetName(int i) {
  static const char* kNames[kObjectSets] = {"everything", "shapes", "lights", "toys", "yours"};
  return kNames[std::clamp(i, 0, kObjectSets - 1)];
}
inline bool objectSetHas(int set, int kind) {
  switch (set) {
    case 1: return kind == NeonCube || kind == Frame || kind == Triangle || kind == Crystal || kind == Star ||
                   kind == Arrow || kind == Torus || kind >= kFirstOwn;
    case 2: return kind == Lantern || kind == Lamp || kind == Cage || kind == Disc || kind == Torus ||
                   kind == Frame || kind >= kFirstOwn;
    case 3: return kind == Marble || kind == Pill || kind == Drum || kind == Arrow || kind == Star ||
                   kind == Disc || kind >= kFirstOwn;
    case 4: return kind >= kFirstOwn;
    default: return true;
  }
}

// THE OPERATOR'S OWN, as the march reads them (engine/neon_drift_assets.hpp
// loads and makes them; the card gets the same numbers in two buffers).
// Colours are RGBA bytes in a word, red lowest. Distances are in the shape's
// own half-size, so a thing of any size reads the same field.
constexpr int kLogoN = 128;      // the logo's field, kLogoN square, over [-1, 1]
constexpr int kModelN = 48;      // a model's field, kModelN cubed, over [-1, 1]
constexpr int kMaxModels = 4;
constexpr int kPictureMax = 256; // the picture's longer side
constexpr float kModelHalf = 1.2f; // a model's half-size, in the thing's size
struct Assets {
  const std::uint32_t* picture = nullptr;   // picW x picH, the frame showing now
  int picW = 0, picH = 0;
  const std::uint32_t* logoRgba = nullptr;  // kLogoN x kLogoN
  const float* logoField = nullptr;         // kLogoN x kLogoN, negative inside
  float logoAspect = 1.0f;                  // its width over its height
  const float* models = nullptr;            // modelCount x kModelN^3, negative inside
  int modelCount = 0;
};

struct Thing {
  int kind = Empty;
  V3 centre{0, 0, 0};
  V3 ax{1, 0, 0}, ay{0, 1, 0}, az{0, 0, 1};   // its turned axes (world -> local by dot)
  float s = 1.0f;                               // its size (half side)
  V3 dim{1, 1, 1};                              // a cube's half sides: slabs and pillars too
  int c0 = 0, c1 = 1, c2 = 2;                   // its colours, palette indices
  float phase = 0.0f;                           // its own pattern's offset
  int model = 0;                                // a Model: which of the loaded ones
};

// The frame's turn and flow come round after these, with nothing jumping:
// every object turns at a whole quarter-turn rate (16 pi covers the halves of
// those too), and every motion read from the flow is a whole multiple of 0.05.
constexpr double kTurnPeriod = 16.0 * 3.14159265358979;
constexpr double kFlowPeriod = 40.0 * 3.14159265358979;

struct Frame3 {   // the frame's numbers, the same for every pixel
  float density, sizeK, wind, glowK, hueTurn, brightK, ribbonCount;
  float turn, flow;
  std::uint32_t seed;
  V3 pal[7];                 // the colour set, turned by HUE
  float cum[2][kKinds];      // each layer's kinds, as running totals to 1 (0: none at all)
  float reachOwn[3];         // how far a picture panel, the logo and a model reach
  float picHx, picHy;        // a picture panel's half sides, in its size
  float logoHx, logoHy;      // the logo's
  int pictureOn;             // -1 no picture; else Controls::pictureOn
  int models;                // models loaded
  const Assets* A;
};

inline void rotAxes(float a, float b, float c, V3& ax, V3& ay, V3& az) {
  // Yaw, pitch, roll.
  const float ca = std::cos(a), sa = std::sin(a), cb = std::cos(b), sb = std::sin(b), cc = std::cos(c), sc = std::sin(c);
  ax = {ca * cc + sa * sb * sc, cb * sc, -sa * cc + ca * sb * sc};
  ay = {-ca * sc + sa * sb * cc, cb * cc, sa * sc + ca * sb * cc};
  az = {sa * cb, -sb, ca * cb};
}

// ---------------------------------------------------------------------------
// The ribbons: flat striped bands winding round the path in helices.
// ---------------------------------------------------------------------------
constexpr int kMaxRibbons = 7;
struct RibbonHit { float d; int which; float across; };

// Each ribbon keeps to its own ring round the path: the rings are far enough
// apart, and wobble in step, that no two ribbons ever touch, and the nearest
// never comes within reach of the camera. The band lies ALONG its ring,
// tilting at most half a radian, so it never reaches across into the next.
// RIBBONS sets how many: the last one comes in by growing wider, not at once.
inline float ribbonRadius(int i, float z) {
  static const float base[kMaxRibbons] = {2.3f, 4.0f, 5.7f, 7.4f, 9.6f, 12.3f, 15.0f};
  return base[i] + 0.7f * std::sin(z * (29.0f * kWave));
}
inline float ribbonHalfWidth(int i) { return i < 4 ? 1.0f : 2.1f; }
constexpr float kRibbonHalfT = 0.16f;

// count: how many ribbons, the last growing in (0 to kMaxRibbons).
inline RibbonHit ribbonDistance(V3 p, float count, float wind) {
  RibbonHit best{1e9f, -1, 0.0f};
  const int n = std::min(kMaxRibbons, static_cast<int>(std::ceil(count - 0.001f)));
  if (n <= 0) return best;
  float px, py;
  pathAt(p.z, wind, px, py);
  const float dx = p.x - px, dy = p.y - py;
  for (int i = 0; i < n; ++i) {
    const float fi = static_cast<float>(i);
    const float grow = clamp01(count - fi);
    const float radius = ribbonRadius(i, p.z);
    const float w = (11.0f + 6.0f * fi) * kWave * (i % 2 ? -1.0f : 1.0f);
    // Still in the world: the flight moves them, so nothing they miss now
    // will they ever touch.
    const float ang = p.z * w + fi * 2.399f;
    const float cx = radius * std::cos(ang), cy = radius * std::sin(ang);
    const float vx = dx - cx, vy = dy - cy;
    // Across the band: along the ring, tilted by up to half a radian.
    const float tw = ang + 1.5707963f + 0.5f * std::sin(p.z * (40.0f * kWave) + fi);
    const float ux = std::cos(tw), uy = std::sin(tw);
    const float a = vx * ux + vy * uy, b = -vx * uy + vy * ux;
    const float halfW = ribbonHalfWidth(i) * grow;
    const float qa = std::fabs(a) - halfW, qb = std::fabs(b) - kRibbonHalfT * std::min(1.0f, grow * 3.0f);
    const float d2 = std::sqrt(std::max(qa, 0.0f) * std::max(qa, 0.0f) + std::max(qb, 0.0f) * std::max(qb, 0.0f)) + std::min(std::max(qa, qb), 0.0f);
    // A helix leans: its slope shrinks the true distance, so step short.
    const float slope = radius * std::fabs(w) + 0.15f;
    const float d = (d2 - 0.06f) / std::sqrt(1.0f + slope * slope) * 0.85f;
    if (d < best.d) { best = {d, i, halfW > 0.0f ? a / halfW : 0.0f}; }
  }
  return best;
}

// How far each kind reaches from its centre, in its own size, however it turns.
// The operator's own (the last three) reach as far as their shapes do: the
// frame works them out (Frame3::reachOwn).
constexpr float kReach[kKinds] = {0, 1.80f, 1.58f, 1.52f, 1.78f, 1.27f, 1.05f, 1.45f, 0.45f,
                                  1.20f, 1.31f, 1.78f, 1.27f, 1.22f, 1.00f, 0, 0, 0};
inline float reachOf(int kind, const Frame3& F) { return kind >= kFirstOwn ? F.reachOwn[kind - kFirstOwn] : kReach[kind]; }

// Which thing, by layer. Big cells: cubes, lanterns, discs, balls, cages,
// drums and the like. Small cells: lamps, frames, triangles, arrows, stars,
// rings. The operator's own join when there is one to show.
inline float baseWeight(int layer, int kind) {
  //                                  cube  frame tri  lantn disc  ball  arrow lamp  torus cryst cage  pill  star  drum  pict  logo  model
  static const float kWeights[kLayers][kKinds] = {
      {0, 0.13f, 0.05f, 0.00f, 0.11f, 0.12f, 0.09f, 0.04f, 0.00f, 0.09f, 0.08f, 0.09f, 0.06f, 0.05f, 0.09f, 0.10f, 0.08f, 0.14f},
      {0, 0.10f, 0.12f, 0.12f, 0.00f, 0.03f, 0.04f, 0.11f, 0.16f, 0.07f, 0.07f, 0.04f, 0.07f, 0.07f, 0.00f, 0.05f, 0.06f, 0.04f}};
  return kWeights[layer][kind];
}

// The thing in one cell of one layer, on its own (thingIn adds the check
// between the layers; the card has no recursion, so the two are apart).
inline Thing thingRaw(int ix, int iy, int iz, int layer, const Frame3& F) {
  Thing t;
  const float kCell = kCellOf[layer];
  const int wz = ((iz % kPeriodCells[layer]) + kPeriodCells[layer]) % kPeriodCells[layer];
  const std::uint32_t h = cellHash(ix, iy, wz, F.seed + static_cast<std::uint32_t>(layer) * 0x2545f491U);
  if (die(h, 0) > F.density * (layer == 0 ? 1.0f : 0.55f)) return t;
  // Which thing: the frame's running totals (sceneFor, from the set and MIX).
  const float pick = die(h, 1);
  int kind = Empty;
  for (int k = 1; k < kKinds; ++k) {
    if (pick <= F.cum[layer][k] && F.cum[layer][k] > F.cum[layer][k - 1]) { kind = k; break; }
  }
  if (kind == Empty) return t;
  const float reach = reachOf(kind, F);
  // A thing must stay inside its cell: a ray only looks at the cell it is in,
  // so anything reaching over the wall would be cut off by it.
  const float half = kCell * 0.5f;
  float s = kCell * (layer == 0 ? 0.13f + 0.15f * die(h, 2) : 0.12f + 0.12f * die(h, 2)) * F.sizeK *
            (kind == Lantern ? 1.15f : 1.0f);
  s = std::min(s, half * 0.98f / reach);
  const float room = std::max(0.0f, half - s * reach);
  V3 c{(ix + 0.5f) * kCell + (die(h, 3) - 0.5f) * 2.0f * room,
       (iy + 0.5f) * kCell + (die(h, 4) - 0.5f) * 2.0f * room,
       (iz + 0.5f) * kCell + (die(h, 5) - 0.5f) * 2.0f * room};
  float px, py;
  pathAt(c.z, F.wind, px, py);
  const float off = std::sqrt((c.x - px) * (c.x - px) + (c.y - py) * (c.y - py));
  if (off < kClear + s * reach) return t;
  // Nothing touches a ribbon: every ribbon there could be, at full width, so
  // turning RIBBONS up never runs one through a thing.
  if (ribbonDistance(c, static_cast<float>(kMaxRibbons), F.wind).d < s * reach + 0.15f) return t;
  t.kind = kind;
  t.centre = c;
  t.s = s;
  // A cube may be a slab or a pillar: each side its own length.
  if (kind == NeonCube) t.dim = V3{0.45f + 0.55f * die(h, 14), 0.45f + 0.55f * die(h, 15), 0.45f + 0.55f * die(h, 16)} * s;
  else t.dim = V3{s, s, s};
  // Each turns its own way, at one of nine rates, a quarter turn apart, so
  // the frame's turn can come round (kTurnPeriod) without a jump.
  const float rate = (std::floor(die(h, 6) * 8.999f) - 4.0f) * 0.25f;
  rotAxes(die(h, 7) * 6.2832f + F.turn * rate, die(h, 8) * 6.2832f + F.turn * 0.5f * rate,
          die(h, 9) * 6.2832f, t.ax, t.ay, t.az);
  // Warm, like a club lit amber: the neons lean teal, magenta and orange,
  // the paints orange, yellow and maroon.
  static const int neons[8] = {0, 0, 1, 1, 3, 3, 5, 2};
  static const int paints[8] = {3, 3, 5, 5, 4, 4, 6, 1};
  t.c0 = neons[static_cast<int>(die(h, 10) * 7.999f)];
  t.c1 = paints[static_cast<int>(die(h, 11) * 7.999f)];
  t.c2 = static_cast<int>(die(h, 12) * kColours);
  t.phase = die(h, 13) * 6.2832f;
  t.model = F.models > 0 ? std::min(F.models - 1, static_cast<int>(die(h, 17) * F.models)) : 0;
  return t;
}

// A small thing never touches the big thing whose cell it is in (a small
// cell lies inside one big cell: 6 is three 2s).
inline Thing thingIn(int ix, int iy, int iz, int layer, const Frame3& F) {
  Thing t = thingRaw(ix, iy, iz, layer, F);
  if (layer == 1 && t.kind != Empty) {
    const Thing big = thingRaw(static_cast<int>(std::floor(t.centre.x / kCellOf[0])),
                               static_cast<int>(std::floor(t.centre.y / kCellOf[0])),
                               static_cast<int>(std::floor(t.centre.z / kCellOf[0])), 0, F);
    if (big.kind != Empty && len(t.centre - big.centre) < t.s * reachOf(t.kind, F) + big.s * reachOf(big.kind, F) + 0.1f) t.kind = Empty;
  }
  return t;
}

// ---------------------------------------------------------------------------
// Reading the operator's own. Bilinear (trilinear for a model) between the
// stored samples, which sit at the centres of their cells; the card reads
// them with the same arithmetic.
// ---------------------------------------------------------------------------
inline V3 unpackRgb(std::uint32_t c) {
  return {static_cast<float>(c & 255u) / 255.0f, static_cast<float>((c >> 8) & 255u) / 255.0f,
          static_cast<float>((c >> 16) & 255u) / 255.0f};
}
inline float unpackAlpha(std::uint32_t c) { return static_cast<float>((c >> 24) & 255u) / 255.0f; }
// The picture at (u, v), each 0-1 across and down.
inline V3 pictureAt(const Frame3& F, float u, float v) {
  const int w = F.A->picW, h = F.A->picH;
  const float x = std::clamp(u * w - 0.5f, 0.0f, static_cast<float>(w - 1));
  const float y = std::clamp(v * h - 0.5f, 0.0f, static_cast<float>(h - 1));
  const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
  const int x1 = std::min(w - 1, x0 + 1), y1 = std::min(h - 1, y0 + 1);
  const float fx = x - x0, fy = y - y0;
  const std::uint32_t* P = F.A->picture;
  const V3 a = mixv(unpackRgb(P[y0 * w + x0]), unpackRgb(P[y0 * w + x1]), fx);
  const V3 b = mixv(unpackRgb(P[y1 * w + x0]), unpackRgb(P[y1 * w + x1]), fx);
  return mixv(a, b, fy);
}
// The logo's grid cell for (x, y) over [-1, 1], and the weights.
inline void logoCell(float x, float y, int& x0, int& y0, float& fx, float& fy) {
  const float gx = std::clamp((x * 0.5f + 0.5f) * kLogoN - 0.5f, 0.0f, kLogoN - 1.001f);
  const float gy = std::clamp((0.5f - y * 0.5f) * kLogoN - 0.5f, 0.0f, kLogoN - 1.001f);
  x0 = static_cast<int>(gx);
  y0 = static_cast<int>(gy);
  fx = gx - x0;
  fy = gy - y0;
}
// The logo's outline: the distance to its edge, in its half-size, at (x, y).
inline float logoFieldAt(const Frame3& F, float x, float y) {
  int x0, y0; float fx, fy;
  logoCell(x, y, x0, y0, fx, fy);
  const float* L = F.A->logoField;
  const int i = y0 * kLogoN + x0;
  const float a = mixf(L[i], L[i + 1], fx), b = mixf(L[i + kLogoN], L[i + kLogoN + 1], fx);
  // Beyond the square the field goes on as far again.
  const float ox = std::max(0.0f, std::fabs(x) - 1.0f), oy = std::max(0.0f, std::fabs(y) - 1.0f);
  return mixf(a, b, fy) + std::sqrt(ox * ox + oy * oy);
}
inline V3 logoColourAt(const Frame3& F, float x, float y) {
  int x0, y0; float fx, fy;
  logoCell(x, y, x0, y0, fx, fy);
  const std::uint32_t* L = F.A->logoRgba;
  const int i = y0 * kLogoN + x0;
  const V3 a = mixv(unpackRgb(L[i]), unpackRgb(L[i + 1]), fx), b = mixv(unpackRgb(L[i + kLogoN]), unpackRgb(L[i + kLogoN + 1]), fx);
  return mixv(a, b, fy);
}
// A model's field at q over [-1, 1] cubed, in its half-size.
inline float modelFieldAt(const Frame3& F, int m, V3 q) {
  const float n = static_cast<float>(kModelN);
  const float gx = std::clamp((q.x * 0.5f + 0.5f) * n - 0.5f, 0.0f, n - 1.001f);
  const float gy = std::clamp((q.y * 0.5f + 0.5f) * n - 0.5f, 0.0f, n - 1.001f);
  const float gz = std::clamp((q.z * 0.5f + 0.5f) * n - 0.5f, 0.0f, n - 1.001f);
  const int x0 = static_cast<int>(gx), y0 = static_cast<int>(gy), z0 = static_cast<int>(gz);
  const float fx = gx - x0, fy = gy - y0, fz = gz - z0;
  const float* M = F.A->models + static_cast<std::size_t>(m) * kModelN * kModelN * kModelN;
  auto at = [&](int x, int y, int z) { return M[(z * kModelN + y) * kModelN + x]; };
  const float c00 = mixf(at(x0, y0, z0), at(x0 + 1, y0, z0), fx), c10 = mixf(at(x0, y0 + 1, z0), at(x0 + 1, y0 + 1, z0), fx);
  const float c01 = mixf(at(x0, y0, z0 + 1), at(x0 + 1, y0, z0 + 1), fx), c11 = mixf(at(x0, y0 + 1, z0 + 1), at(x0 + 1, y0 + 1, z0 + 1), fx);
  const float inside = mixf(mixf(c00, c10, fy), mixf(c01, c11, fy), fz);
  const V3 o{std::max(0.0f, std::fabs(q.x) - 1.0f), std::max(0.0f, std::fabs(q.y) - 1.0f), std::max(0.0f, std::fabs(q.z) - 1.0f)};
  return inside + len(o);
}

// Distance functions in the thing's own frame.
inline float sdBox(V3 p, V3 b) {
  const V3 q = vabs(p) - b;
  return len(vmax(q, 0.0f)) + std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
}
// The twelve edges of a box, as round bars of radius r.
inline float sdBoxEdges(V3 p, V3 b, float r) {
  p = vabs(p) - b;
  const V3 q = vabs(p + V3{r, r, r}) - V3{r, r, r};
  return std::min(std::min(
      len(vmax(V3{p.x, q.y, q.z}, 0.0f)) + std::min(std::max(p.x, std::max(q.y, q.z)), 0.0f),
      len(vmax(V3{q.x, p.y, q.z}, 0.0f)) + std::min(std::max(q.x, std::max(p.y, q.z)), 0.0f)),
      len(vmax(V3{q.x, q.y, p.z}, 0.0f)) + std::min(std::max(q.x, std::max(q.y, p.z)), 0.0f)) - 0.0f;
}
inline float sd2Triangle(float px, float py, float r) {
  // An equilateral triangle with half side r, point up (+y).
  const float k = 1.7320508f;
  px = std::fabs(px) - r;
  py = py + r / k;
  if (px + k * py > 0.0f) { const float nx = (px - k * py) * 0.5f, ny = (-k * px - py) * 0.5f; px = nx; py = ny; }
  px -= std::min(std::max(px, -2.0f * r), 0.0f);
  const float l = std::sqrt(px * px + py * py);
  return py < 0.0f ? l : -l;
}
inline float sd2Arrow(float px, float py, float s) {
  // An arrow pointing +x: a shaft and a head.
  const float qx = std::fabs(px + s * 0.35f) - s * 0.55f, qy = std::fabs(py) - s * 0.2f;
  const float shaft = std::sqrt(std::max(qx, 0.0f) * std::max(qx, 0.0f) + std::max(qy, 0.0f) * std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f);
  const float head = sd2Triangle(py, px - s * 0.2f, s * 0.62f);
  return std::min(shaft, head);
}

inline float sd2Star(float px, float py, float r, float rf) {
  // A five-pointed star, point up: outer radius r, inner rf of it.
  const float k1x = 0.809016994f, k1y = -0.587785252f, k2x = -k1x, k2y = k1y;
  px = std::fabs(px);
  float d1 = 2.0f * std::max(k1x * px + k1y * py, 0.0f);
  px -= d1 * k1x; py -= d1 * k1y;
  float d2 = 2.0f * std::max(k2x * px + k2y * py, 0.0f);
  px -= d2 * k2x; py -= d2 * k2y;
  px = std::fabs(px);
  py -= r;
  const float bax = rf * -k1y - 0.0f, bay = rf * k1x - 1.0f;
  const float h = std::min(std::max((px * bax + py * bay) / (bax * bax + bay * bay), 0.0f), r);
  const float ex = px - bax * h, ey = py - bay * h;
  const float l = std::sqrt(ex * ex + ey * ey);
  return py * bax - px * bay < 0.0f ? -l : l;
}

struct Hit {
  float d;      // the distance to the surface
  float glow;   // the distance to the glowing part (for the haze)
};

inline V3 toLocal(const Thing& t, V3 p) {
  const V3 q = p - t.centre;
  return {dot(q, t.ax), dot(q, t.ay), dot(q, t.az)};
}

inline Hit thingDistance(const Thing& t, V3 p, const Frame3& F) {
  const V3 q = toLocal(t, p);
  const float s = t.s;
  switch (t.kind) {
    case NeonCube: {
      const float d = sdBox(q, t.dim) - s * 0.04f;
      return {d, sdBoxEdges(q, t.dim, s * 0.06f)};
    }
    case Frame: {
      const float body = sdBox(q, {s * 1.1f, s * 1.1f, s * 0.06f});
      const float hole = sdBox(q, {s * 0.86f, s * 0.86f, s});
      const float d = std::max(body, -hole);
      return {d, d};
    }
    case Triangle: {
      const float outer = sd2Triangle(q.x, q.y, s * 1.3f);
      const float inner = sd2Triangle(q.x, q.y, s * 1.0f);
      const float d2 = std::max(outer, -inner);
      const float d = std::max(d2, std::fabs(q.z) - s * 0.07f);
      return {d, d};
    }
    case Lantern: {
      const float d = sdBox(q, {s, s, s}) - s * 0.03f;
      return {d, d + s * 0.15f};
    }
    case Disc: {
      const float r = std::sqrt(q.x * q.x + q.y * q.y);
      const float dr = r - s * 1.25f, dz = std::fabs(q.z) - s * 0.10f;
      const float d = std::min(std::max(dr, dz), 0.0f) + std::sqrt(std::max(dr, 0.0f) * std::max(dr, 0.0f) + std::max(dz, 0.0f) * std::max(dz, 0.0f));
      return {d, d + s * 0.2f};
    }
    case Marble: {
      const float d = len(q) - s * 1.05f;
      return {d, 1e9f};
    }
    case Lamp: {
      const float d = len(q) - s * 0.45f;
      return {d, d};
    }
    case Arrow: {
      const float d2 = sd2Arrow(q.x, q.y, s * 1.3f);
      const float d = std::max(d2, std::fabs(q.z) - s * 0.18f);
      return {d, 1e9f};
    }
    case Torus: {
      const float rx = std::sqrt(q.x * q.x + q.y * q.y) - s * 1.02f;
      const float d = std::sqrt(rx * rx + q.z * q.z) - s * 0.18f;
      return {d, d};
    }
    case Crystal: {
      const V3 a = vabs(q);
      const float d = (a.x + a.y + a.z * 0.7f - s * 1.3f) * 0.6f;
      return {d, 1e9f};
    }
    case Cage: {
      // A wire box with a lit core.
      const float bars = sdBoxEdges(q, {s, s, s}, s * 0.05f);
      const float core = len(q) - s * 0.38f;
      return {std::min(bars, core), std::min(bars + s * 0.25f, core)};
    }
    case Pill: {
      const float x = q.x - std::min(std::max(q.x, -s * 0.8f), s * 0.8f);
      const float d = std::sqrt(x * x + q.y * q.y + q.z * q.z) - s * 0.45f;
      return {d, 1e9f};
    }
    case Star: {
      const float d2 = sd2Star(q.x, q.y, s * 1.2f, 0.45f);
      const float d = std::max(d2, std::fabs(q.z) - s * 0.16f);
      return {d, d + s * 0.12f};
    }
    case Drum: {
      const float dr = std::sqrt(q.x * q.x + q.y * q.y) - s * 0.8f, dz = std::fabs(q.z) - s * 0.55f;
      const float d = std::min(std::max(dr, dz), 0.0f) + std::sqrt(std::max(dr, 0.0f) * std::max(dr, 0.0f) + std::max(dz, 0.0f) * std::max(dz, 0.0f));
      return {d, 1e9f};
    }
    case Screen: {
      // A thin panel the picture's shape, with a neon edge.
      const V3 b{F.picHx * s, F.picHy * s, s * 0.05f};
      return {sdBox(q, b) - s * 0.01f, sdBoxEdges(q, b, s * 0.05f)};
    }
    case Logo: {
      // The logo's outline, pushed out to a slab.
      const float k = std::max(F.logoHx, F.logoHy) * s;
      const float dr = logoFieldAt(F, q.x / k, q.y / k) * k, dz = std::fabs(q.z) - s * 0.16f;
      const float d = std::min(std::max(dr, dz), 0.0f) + std::sqrt(std::max(dr, 0.0f) * std::max(dr, 0.0f) + std::max(dz, 0.0f) * std::max(dz, 0.0f));
      return {d, std::max(dr, dz) + s * 0.08f};
    }
    case Model: {
      const float k = s * kModelHalf;
      const float d = modelFieldAt(F, t.model, q * (1.0f / k)) * k;
      return {d, 1e9f};
    }
    default: return {1e9f, 1e9f};
  }
}

// ---------------------------------------------------------------------------
// Shading.
// ---------------------------------------------------------------------------
inline V3 palOf(const Frame3& F, int i) { return F.pal[((i % kColours) + kColours) % kColours]; }
inline V3 stripes(float x, const int* cols, int n, const Frame3& F) {
  // Bands of colour with a thin dark line between each.
  const float f = fract(x) * n;
  const int k = static_cast<int>(f);
  const float e = f - k;
  const float line = smooth(0.0f, 0.06f, e) * smooth(1.0f, 0.94f, e);
  return palOf(F, cols[std::min(k, n - 1)]) * (0.25f + 0.75f * line);
}

// The colour of a thing's surface at local point q with local normal n,
// split into what light falls on (albedo) and what it gives off (emit).
inline void thingSurface(const Thing& t, V3 q, V3 n, const Frame3& F, V3& albedo, V3& emit) {
  const float s = t.s;
  const V3 neon = palOf(F, t.c0);
  const V3 paint = palOf(F, t.c1);
  emit = {0, 0, 0};
  switch (t.kind) {
    case NeonCube: {
      const float edge = sdBoxEdges(q, t.dim, s * 0.06f);
      const float lit = smooth(s * 0.10f, 0.0f, edge);
      albedo = paint * 0.12f + V3{0.03f, 0.03f, 0.05f};
      // A face shows a smaller glowing rectangle inside it, like a screen.
      const V3 a{std::fabs(q.x) / t.dim.x, std::fabs(q.y) / t.dim.y, std::fabs(q.z) / t.dim.z};
      const float m = std::max(a.x, std::max(a.y, a.z));
      float u, v, su, sv;
      if (m == a.x) { u = a.y; v = a.z; su = q.z / t.dim.z * (q.x > 0 ? -1.0f : 1.0f); sv = q.y / t.dim.y; }
      else if (m == a.y) { u = a.x; v = a.z; su = q.x / t.dim.x; sv = q.z / t.dim.z * (q.y > 0 ? -1.0f : 1.0f); }
      else { u = a.x; v = a.y; su = q.x / t.dim.x * (q.z > 0 ? 1.0f : -1.0f); sv = q.y / t.dim.y; }
      const float inner = std::fabs(std::max(u, v) - 0.55f) * s;
      const float sq = smooth(s * 0.05f, 0.0f, inner) * 0.5f;
      emit = neon * (2.2f * lit + sq);
      // The operator's picture on the screen.
      if (F.pictureOn >= 1 && std::max(u, v) < 0.55f) {
        emit = emit + pictureAt(F, su / 1.1f + 0.5f, 0.5f - sv / 1.1f) * (1.3f * (1.0f - lit));
      }
      break;
    }
    case Frame: case Triangle: {
      const float face = std::fabs(n.z);
      albedo = paint * 0.3f;
      emit = neon * (1.6f + 0.6f * (1.0f - face));
      break;
    }
    case Lantern: {
      // A grid of window panes in a dark metal frame; each pane lit its own colour.
      const V3 a = vabs(q);
      const float m = std::max(a.x, std::max(a.y, a.z));
      float u, v; int face;
      if (m == a.x) { u = q.y; v = q.z; face = q.x > 0 ? 0 : 1; }
      else if (m == a.y) { u = q.x; v = q.z; face = q.y > 0 ? 2 : 3; }
      else { u = q.x; v = q.y; face = q.z > 0 ? 4 : 5; }
      const float N = 4.0f;
      const float gu = (u / (2.0f * s) + 0.5f) * N, gv = (v / (2.0f * s) + 0.5f) * N;
      const float fu = fract(gu), fv = fract(gv);
      const float bar = std::min(std::min(fu, 1.0f - fu), std::min(fv, 1.0f - fv));
      const float pane = smooth(0.06f, 0.14f, bar);
      const std::uint32_t ph = hash32(static_cast<std::uint32_t>(static_cast<int>(gu) + 16 * static_cast<int>(gv) + 256 * face) ^ static_cast<std::uint32_t>(t.phase * 1000.0f));
      const float on = F.pictureOn >= 2 || die(ph, 1) < 0.72f ? 1.0f : 0.15f;
      const int pc = die(ph, 2) < 0.5f ? 0 : (die(ph, 3) < 0.5f ? 5 : 1);
      V3 paneC = palOf(F, pc);
      paneC = mixv(paneC, V3{1, 1, 1}, 0.45f);   // warm white glass
      // The operator's picture across each face, like a video wall.
      const bool wall = F.pictureOn >= 2;
      if (wall) paneC = pictureAt(F, u / (2.0f * s) + 0.5f, 0.5f - v / (2.0f * s)) * 1.15f;
      const float flicker = 0.85f + 0.15f * std::sin(F.flow * 2.0f + die(ph, 4) * 6.28f);
      const float edge = sdBoxEdges(q, {s, s, s}, s * 0.07f);
      const float gold = smooth(s * 0.04f, 0.0f, edge);
      albedo = mixv(V3{0.10f, 0.09f, 0.08f} * (1.0f - pane), V3{0.95f, 0.65f, 0.2f}, gold);
      emit = paneC * (pane * on * (1.0f - gold) * 1.5f * flicker);
      break;
    }
    case Disc: {
      const float r = std::sqrt(q.x * q.x + q.y * q.y) / (s * 1.25f);
      const float ang = std::atan2(q.y, q.x) / 6.2832f;
      static const int cols[5] = {3, 4, 5, 0, 1};
      const float sp = r * 4.0f + ang * 1.0f - F.flow * 0.25f + t.phase;
      const bool rim = std::fabs(n.z) < 0.5f;
      albedo = rim ? paint * 0.5f : stripes(sp, cols, 5, F);
      const float ring = smooth(0.06f, 0.0f, std::fabs(r - 0.93f));
      emit = neon * (ring * 1.6f) + albedo * 0.35f;
      break;
    }
    case Marble: {
      // Bands warped by slow waves: a marbled, psychedelic ball.
      const V3 p = q * (1.0f / s);
      const float w = p.y * 3.0f + 1.4f * std::sin(p.x * 3.1f + t.phase + F.flow * 0.3f)
                    + 0.9f * std::sin(p.z * 4.3f - p.y * 2.0f);
      static const int cols[4] = {6, 0, 1, 2};
      albedo = stripes(w * 0.35f, cols, 4, F) * 1.1f;
      emit = albedo * 0.25f;
      break;
    }
    case Arrow: {
      static const int cols[4] = {5, 3, 4, 3};
      albedo = std::fabs(n.z) > 0.5f ? stripes(q.x / (s * 2.6f) + 0.5f + t.phase, cols, 4, F) : paint * 0.4f;
      emit = albedo * 0.15f;
      break;
    }
    case Torus: {
      // A neon ring, brightest on its outer edge, with bands running round.
      const float ang = std::atan2(q.y, q.x) / 6.2832f;
      const float band = smooth(0.35f, 0.5f, std::fabs(fract(ang * 6.0f + F.flow * 0.1f) - 0.5f) * 2.0f);
      albedo = paint * 0.3f;
      emit = mixv(neon, palOf(F, t.c2), band * 0.6f) * 1.5f;
      break;
    }
    case Crystal: {
      // Each face its own colour, lit from inside a little.
      const int face = (q.x > 0 ? 1 : 0) + (q.y > 0 ? 2 : 0) + (q.z > 0 ? 4 : 0);
      albedo = palOf(F, t.c2 + face) * 0.85f;
      emit = albedo * 0.3f;
      break;
    }
    case Cage: {
      const float core = len(q) - s * 0.38f;
      if (core < s * 0.05f) {
        albedo = {0.1f, 0.1f, 0.1f};
        emit = mixv(neon, V3{1, 1, 1}, 0.4f) * 2.4f;
      } else {
        albedo = V3{0.95f, 0.62f, 0.18f};   // brass
        emit = neon * 0.25f;
      }
      break;
    }
    case Pill: {
      static const int cols[4] = {3, 5, 4, 1};
      albedo = stripes(q.x / (s * 1.25f) * 1.5f + t.phase * 0.2f, cols, 4, F) * 1.05f;
      emit = albedo * 0.15f;
      break;
    }
    case Star: {
      const float face = std::fabs(n.z);
      albedo = mixv(palOf(F, 5), palOf(F, 3), clamp01(len(V3{q.x, q.y, 0}) / (s * 1.2f)));
      emit = face > 0.5f ? albedo * 0.35f : neon * 1.6f;
      break;
    }
    case Drum: {
      static const int cols[5] = {4, 3, 5, 3, 6};
      const bool side = std::fabs(n.z) < 0.5f;
      albedo = side ? stripes(q.z / (s * 1.1f) + 0.5f, cols, 5, F) : paint * 0.5f;
      const float r = std::sqrt(q.x * q.x + q.y * q.y) / (s * 0.8f);
      emit = side ? albedo * 0.1f : neon * (smooth(0.08f, 0.0f, std::fabs(r - 0.75f)) * 1.6f);
      break;
    }
    case Screen: {
      const float edge = sdBoxEdges(q, {F.picHx * s, F.picHy * s, s * 0.05f}, s * 0.05f);
      const float lit = smooth(s * 0.06f, 0.0f, edge);
      albedo = paint * 0.15f;
      if (std::fabs(n.z) > 0.5f) {
        const float u = q.x / (2.0f * F.picHx * s) + 0.5f, v = 0.5f - q.y / (2.0f * F.picHy * s);
        emit = pictureAt(F, q.z > 0.0f ? u : 1.0f - u, v) * (1.3f * (1.0f - lit)) + neon * (2.0f * lit);
      } else {
        emit = neon * (2.0f * lit);
      }
      break;
    }
    case Logo: {
      const float k = std::max(F.logoHx, F.logoHy) * s;
      if (std::fabs(n.z) > 0.5f) {
        const V3 c = logoColourAt(F, (q.z > 0.0f ? q.x : -q.x) / k, q.y / k);
        albedo = c * 0.6f;
        emit = c * 0.9f;
      } else {
        albedo = paint * 0.3f;
        emit = neon * 1.5f;
      }
      break;
    }
    case Model: {
      // Painted, with neon contour lines that climb it slowly.
      const float c = fract(q.y / (s * kModelHalf) * 2.5f - F.flow * 0.1f);
      const float contour = smooth(0.08f, 0.0f, std::min(c, 1.0f - c));
      albedo = mixv(paint, palOf(F, t.c2), 0.3f) * 0.75f;
      emit = neon * (contour * 1.8f) + albedo * 0.08f;
      break;
    }
    case Lamp: {
      albedo = {0.1f, 0.1f, 0.1f};
      emit = mixv(neon, V3{1, 1, 1}, 0.55f) * 2.6f;
      break;
    }
    default: albedo = {0, 0, 0}; break;
  }
}

// ---------------------------------------------------------------------------
// The march.
// ---------------------------------------------------------------------------
struct Scene {
  Frame3 F;
  V3 eye;
  V3 right, up, fwd;
  float tanHalf;        // flat view
  int view;
  float aspect;
};

// The scene's distance at p, given the things of the two cells p is in: the
// nearest of them and the ribbons. `what` says which: 0 or 1 a cell's thing,
// 2 a ribbon.
inline float sceneDistance(V3 p, const Thing* th, const Frame3& F, Hit* hits, int& what, RibbonHit& rh) {
  rh = ribbonDistance(p, F.ribbonCount, F.wind);
  float best = rh.d;
  what = 2;
  for (int l = 0; l < kLayers; ++l) {
    hits[l] = thingDistance(th[l], p, F);
    if (hits[l].d < best) { best = hits[l].d; what = l; }
  }
  return best;
}

inline V3 shadeRay(const Scene& S, V3 ro, V3 rd, int maxSteps) {
  const Frame3& F = S.F;
  const float maxT = 48.0f;
  float t = 0.05f;
  V3 haze{0, 0, 0};
  int cell[kLayers][3];
  Thing thing[kLayers];
  for (int l = 0; l < kLayers; ++l) cell[l][0] = 1 << 30;
  int what = -1;
  RibbonHit rh{};
  Hit hits[kLayers];
  bool hit = false;
  const V3 inv{rd.x != 0 ? 1.0f / rd.x : 1e30f, rd.y != 0 ? 1.0f / rd.y : 1e30f, rd.z != 0 ? 1.0f / rd.z : 1e30f};
  for (int i = 0; i < maxSteps && t < maxT; ++i) {
    const V3 p = ro + rd * t;
    float wall = 1e9f;
    for (int l = 0; l < kLayers; ++l) {
      const float kc = kCellOf[l];
      const int ix = static_cast<int>(std::floor(p.x / kc));
      const int iy = static_cast<int>(std::floor(p.y / kc));
      const int iz = static_cast<int>(std::floor(p.z / kc));
      if (ix != cell[l][0] || iy != cell[l][1] || iz != cell[l][2]) {
        cell[l][0] = ix; cell[l][1] = iy; cell[l][2] = iz;
        thing[l] = thingIn(ix, iy, iz, l, F);
      }
      // Never step past a cell's wall: the next cell may hold something.
      const float wx = ((rd.x > 0 ? (ix + 1) * kc : ix * kc) - p.x) * inv.x;
      const float wy = ((rd.y > 0 ? (iy + 1) * kc : iy * kc) - p.y) * inv.y;
      const float wz = ((rd.z > 0 ? (iz + 1) * kc : iz * kc) - p.z) * inv.z;
      wall = std::min(wall, std::min(wx, std::min(wy, wz)));
    }
    const float d = sceneDistance(p, thing, F, hits, what, rh);
    // Glowing parts light the air the ray passes through.
    for (int l = 0; l < kLayers; ++l) {
      const Thing& th = thing[l];
      if (th.kind == Empty || hits[l].glow >= 1e8f) continue;
      const float g = 1.0f / (1.0f + hits[l].glow * hits[l].glow * 60.0f / (th.s * th.s));
      const V3 gc = th.kind == Lantern ? V3{1.0f, 0.85f, 0.6f} : palOf(F, th.c0);
      haze = haze + gc * (g * (th.kind == Lamp || th.kind == Cage ? 0.09f : 0.035f) * F.glowK);
    }
    if (d < 0.002f * t + 0.002f) { hit = true; break; }
    t += std::max(std::min(d, wall + 0.01f), 0.004f);
  }
  const V3 bg{0.020f, 0.008f, 0.016f};
  V3 col = bg;
  if (hit) {
    const V3 p = ro + rd * t;
    // The normal from the field's slope.
    const float e = 0.0015f + 0.0005f * t;
    Hit hh[kLayers]; int wh; RibbonHit r2;
    const V3 n = norm({sceneDistance(p + V3{e, 0, 0}, thing, F, hh, wh, r2) - sceneDistance(p - V3{e, 0, 0}, thing, F, hh, wh, r2),
                       sceneDistance(p + V3{0, e, 0}, thing, F, hh, wh, r2) - sceneDistance(p - V3{0, e, 0}, thing, F, hh, wh, r2),
                       sceneDistance(p + V3{0, 0, e}, thing, F, hh, wh, r2) - sceneDistance(p - V3{0, 0, e}, thing, F, hh, wh, r2)});
    V3 albedo{0, 0, 0}, emit{0, 0, 0};
    if (what < kLayers) {
      const Thing& th = thing[what];
      const V3 q = toLocal(th, p);
      const V3 nl{dot(n, th.ax), dot(n, th.ay), dot(n, th.az)};
      thingSurface(th, q, nl, F, albedo, emit);
    } else {
      static const int sets[kMaxRibbons][4] = {{3, 4, 5, 4}, {5, 4, 3, 0}, {1, 6, 0, 6}, {3, 5, 3, 4},
                                               {5, 3, 4, 3}, {3, 4, 0, 4}, {6, 1, 3, 4}};
      const int* cols = sets[rh.which % kMaxRibbons];
      albedo = stripes(rh.across * 0.5f + 0.5f, cols, 4, F);
      emit = albedo * 0.12f;
      if (F.pictureOn >= 3) {
        // The operator's picture runs along the ribbon, tile after tile.
        const float hw = ribbonHalfWidth(rh.which);
        const float aspect = static_cast<float>(F.A->picW) / static_cast<float>(F.A->picH);
        const V3 pc = pictureAt(F, fract(p.z / (2.0f * hw * aspect)), rh.across * 0.5f + 0.5f);
        albedo = pc * 0.5f;
        emit = pc * 0.9f;
      }
    }
    // Light: a lamp on the camera and a coloured key from above.
    const V3 toEye = rd * -1.0f;
    const float head = std::max(0.0f, dot(n, toEye));
    const V3 key = norm({0.4f, 0.8f, -0.3f});
    const float diff = std::max(0.0f, dot(n, key));
    const V3 h = norm(key + toEye);
    const float spec = std::pow(std::max(0.0f, dot(n, h)), 40.0f);
    const float rim = std::pow(1.0f - head, 3.0f);
    V3 lit = mul(albedo, V3{0.20f, 0.15f, 0.18f} + V3{1.0f, 0.82f, 0.62f} * (0.55f * head + 0.45f * diff))
           + V3{1, 1, 1} * (spec * 0.35f) + palOf(F, 6) * (rim * 0.25f);
    col = lit + emit;
    // Far things fade into the dark.
    const float fog = std::exp(-t * 0.075f);
    col = mixv(bg, col, fog);
  }
  col = col + haze;
  return col * F.brightK;
}

inline std::uint8_t toByte(float v) {
  // A soft knee: bright neon rolls off to white instead of clipping flat.
  v = v < 0.8f ? v : 0.8f + 0.2f * (1.0f - std::exp(-(v - 0.8f) * 5.0f));
  const float g = std::pow(clamp01(v), 1.0f / 1.1f);
  return static_cast<std::uint8_t>(g * 255.0f + 0.5f);
}

// Advance the state to animTime. Speeds are integrated, never multiplied by t.
inline void advance(State& st, const Controls& c, double animTime) {
  double dt = st.started ? animTime - st.lastTime : 0.0;
  if (dt < 0.0 || dt > 0.5) dt = st.started ? 0.0 : 0.0;   // a jump back or a long gap: no lurch
  st.started = true;
  st.lastTime = animTime;
  const double speed = std::clamp(c.speed, 0.0, 1.0);
  st.travel += dt * (speed * speed * 30.0 + speed * 2.0);   // 0 to 32 units a second
  st.turn += dt * std::clamp(c.spin, 0.0, 1.0) * 1.6;
  st.flow += dt;
}

// An empty Assets, for a frame with none of the operator's own.
inline const Assets& noAssets() {
  static const Assets kNone;
  return kNone;
}

// The colour set, the running totals of the kinds and the reach and shape of
// the operator's own: the part of the frame the controls and assets decide.
inline void ownFor(Frame3& F, const Controls& c, const Assets* A) {
  F.A = A ? A : &noAssets();
  resolvePalette(std::clamp(c.palette, 0, kPalettes - 1), c.colours, F.hueTurn, F.pal);
  const bool picture = F.A->picture && F.A->picW > 0 && F.A->picH > 0;
  const bool logo = F.A->logoField && F.A->logoRgba;
  F.models = F.A->models ? std::clamp(F.A->modelCount, 0, kMaxModels) : 0;
  F.pictureOn = picture ? std::clamp(c.pictureOn, 0, 3) : -1;
  const float pa = picture ? static_cast<float>(F.A->picW) / static_cast<float>(F.A->picH) : 1.0f;
  F.picHx = pa >= 1.0f ? 1.3f : 1.3f * pa;
  F.picHy = pa >= 1.0f ? 1.3f / pa : 1.3f;
  const float la = std::clamp(F.A->logoAspect, 0.05f, 20.0f);
  F.logoHx = la >= 1.0f ? 1.3f : 1.3f * la;
  F.logoHy = la >= 1.0f ? 1.3f / la : 1.3f;
  F.reachOwn[0] = std::sqrt(F.picHx * F.picHx + F.picHy * F.picHy + 0.06f * 0.06f);
  F.reachOwn[1] = std::sqrt(F.logoHx * F.logoHx + F.logoHy * F.logoHy + 0.16f * 0.16f);
  F.reachOwn[2] = kModelHalf * 0.95f * 1.7321f;
  for (int l = 0; l < kLayers; ++l) {
    float w[kKinds] = {};
    float total = 0.0f;
    const int set = std::clamp(c.objects, 0, kObjectSets - 1);
    for (int k = 1; k < kKinds; ++k) {
      const bool have = k == Screen ? picture : k == Logo ? logo : k == Model ? F.models > 0 : true;
      w[k] = have && objectSetHas(set, k) ? baseWeight(l, k) * static_cast<float>(std::clamp(c.mix[k - 1], 0.0, 1.0) * 2.0) : 0.0f;
      total += w[k];
    }
    float acc = 0.0f;
    F.cum[l][0] = 0.0f;
    for (int k = 1; k < kKinds; ++k) {
      acc += total > 0.0f ? w[k] / total : 0.0f;
      F.cum[l][k] = acc;
    }
    if (total > 0.0f) {   // the last kind with any share ends at exactly 1
      for (int k = kKinds - 1; k >= 1; --k) {
        if (w[k] > 0.0f) {
          for (int j = k; j < kKinds; ++j) F.cum[l][j] = 1.0f;
          break;
        }
      }
    }
  }
}

inline Scene sceneFor(const State& st, const Controls& c, int w, int h, const Assets* A = nullptr) {
  Scene S;
  Frame3& F = S.F;
  F.density = static_cast<float>(0.08 + 0.72 * std::clamp(c.density, 0.0, 1.0));
  F.sizeK = static_cast<float>(0.55 + 0.9 * std::clamp(c.size, 0.0, 1.0));
  F.wind = static_cast<float>(std::clamp(c.wind, 0.0, 1.0));
  F.glowK = static_cast<float>(std::clamp(c.glow, 0.0, 1.0) * 2.0);
  F.hueTurn = static_cast<float>(c.hue - std::floor(c.hue));
  F.brightK = static_cast<float>(0.4 + 1.2 * std::clamp(c.bright, 0.0, 1.0));
  F.ribbonCount = static_cast<float>(std::clamp(c.ribbons, 0.0, 1.0) * kMaxRibbons);
  F.turn = static_cast<float>(std::fmod(st.turn, kTurnPeriod));
  F.flow = static_cast<float>(std::fmod(st.flow, kFlowPeriod));
  F.seed = hash32(c.seed + 0x51ed270bU);
  ownFor(F, c, A);
  const float z = static_cast<float>(std::fmod(st.travel, static_cast<double>(kPeriod)));
  float x0, y0, x1, y1;
  pathAt(z, F.wind, x0, y0);
  pathAt(z + 2.0f, F.wind, x1, y1);
  S.eye = {x0, y0, z};
  S.fwd = norm({x1 - x0, y1 - y0, 2.0f});
  // Bank into the bend: the path's sideways curve tilts the horizon.
  float x2, y2;
  pathAt(z + 4.0f, F.wind, x2, y2);
  const float bendX = (x2 - 2 * x1 + x0);
  const float bank = static_cast<float>(-bendX * 1.5 * std::clamp(c.roll, 0.0, 1.0));
  const float look = static_cast<float>(c.look * 6.283185307);
  // Turn the view round the path's direction (look), then bank.
  V3 worldUp{std::sin(bank), std::cos(bank), 0.0f};
  V3 right = norm(cross(worldUp, S.fwd));
  V3 up = cross(S.fwd, right);
  const float cl = std::cos(look), sl = std::sin(look);
  const V3 fwd2 = S.fwd * cl + right * sl;
  right = norm(cross(up, fwd2));
  S.fwd = fwd2;
  S.right = right;
  S.up = cross(S.fwd, S.right);
  const float fovDeg = static_cast<float>(60.0 + 70.0 * std::clamp(c.fov, 0.0, 1.0));
  S.tanHalf = std::tan(fovDeg * 0.5f * 3.14159265f / 180.0f);
  S.view = c.view;
  S.aspect = static_cast<float>(w) / static_cast<float>(std::max(1, h));
  return S;
}

// The ray for raster point (u, v), each 0-1 across and down.
inline V3 rayFor(const Scene& S, float u, float v) {
  if (S.view == 1) {
    const float lon = (u - 0.5f) * 6.2831853f, lat = (0.5f - v) * 3.14159265f;
    const float cl = std::cos(lat);
    const V3 local{cl * std::sin(lon), std::sin(lat), cl * std::cos(lon)};
    return norm(S.right * local.x + S.up * local.y + S.fwd * local.z);
  }
  const float x = (u * 2.0f - 1.0f) * S.tanHalf;
  const float y = (1.0f - v * 2.0f) * S.tanHalf / S.aspect;
  return norm(S.fwd + S.right * x + S.up * y);
}

// The march's steps for a detail.
inline int stepsFor(int detail) { return detail <= 0 ? 72 : detail == 1 ? 96 : 128; }

// THE CARD'S NUMBERS (gpu_effects.hlsl neonMain): the frame's, laid out as
// the kernel reads them. The cue's dice go apart, in Params.frame (a float
// cannot hold them).
// 25-45 the colour set (rgb), 46-63 and 64-81 the layers' running totals,
// 82 the picture's width, 83 its height, 84 where it shows (-1: none), 85 the
// logo (0: none), 86-87 a picture panel's half sides, 88-89 the logo's,
// 90-92 how far the operator's own reach, 93 models loaded, 94 where the
// logo's colours start in the word buffer (after the picture).
constexpr int kCardFloats = 95;
inline void packForCard(const Scene& S, int detail, float* tab) {
  const V3 v[4] = {S.eye, S.right, S.up, S.fwd};
  for (int k = 0; k < 4; ++k) {
    tab[k * 3] = v[k].x;
    tab[k * 3 + 1] = v[k].y;
    tab[k * 3 + 2] = v[k].z;
  }
  tab[12] = S.tanHalf;
  tab[13] = S.aspect;
  tab[14] = S.view == 1 ? 1.0f : 0.0f;
  const Frame3& F = S.F;
  tab[15] = F.density;
  tab[16] = F.sizeK;
  tab[17] = F.wind;
  tab[18] = F.glowK;
  tab[19] = F.hueTurn;
  tab[20] = F.brightK;
  tab[21] = F.ribbonCount;
  tab[22] = F.turn;
  tab[23] = F.flow;
  tab[24] = static_cast<float>(stepsFor(detail));
  for (int i = 0; i < kColours; ++i) {
    tab[25 + i * 3] = F.pal[i].x;
    tab[26 + i * 3] = F.pal[i].y;
    tab[27 + i * 3] = F.pal[i].z;
  }
  for (int l = 0; l < kLayers; ++l)
    for (int k = 0; k < kKinds; ++k) tab[46 + l * kKinds + k] = F.cum[l][k];
  tab[82] = static_cast<float>(F.pictureOn >= 0 ? F.A->picW : 0);
  tab[83] = static_cast<float>(F.pictureOn >= 0 ? F.A->picH : 0);
  tab[84] = static_cast<float>(F.pictureOn);
  tab[85] = F.A->logoField ? 1.0f : 0.0f;
  tab[86] = F.picHx;
  tab[87] = F.picHy;
  tab[88] = F.logoHx;
  tab[89] = F.logoHy;
  tab[90] = F.reachOwn[0];
  tab[91] = F.reachOwn[1];
  tab[92] = F.reachOwn[2];
  tab[93] = static_cast<float>(F.models);
  tab[94] = static_cast<float>(F.pictureOn >= 0 ? F.A->picW * F.A->picH : 0);
}

// The internal raster for an output size and detail.
inline int rasterAcross(int detail) { return detail <= 0 ? 480 : detail == 1 ? 800 : 1280; }
inline void rasterFor(int outW, int outH, int detail, int& iw, int& ih, int across = 0) {
  if (across <= 0) across = rasterAcross(detail);
  iw = std::max(1, std::min(outW, across));
  ih = std::max(1, (outH * iw + outW / 2) / outW);
}

// GPU raster selection is now explicit. The legacy cap and its exact aspect
// are held even when the Detail raster's integer dimensions round differently.
struct GpuRaster { int w, h, sceneW, sceneH; };
inline GpuRaster gpuRasterFor(int width, int height, int detail, bool nativeRaster) {
  while (height > 1200 && width % 2 == 0 && height % 2 == 0 &&
         width / 2 >= 320 && height / 2 >= 180) {
    width /= 2;
    height /= 2;
  }
  GpuRaster out {width, height, width, height};
  if (!nativeRaster && width > 0 && height > 0) {
    int iw = 0, ih = 0;
    rasterFor(width, height, detail, iw, ih);
    if (iw >= 2 && ih >= 2) { out.w = iw; out.h = ih; }
  }
  return out;
}

// Draw the moment `st` holds, outW x outH, into rgba. Par is the
// row-parallel helper: par(rows, work, [&](int y0, int y1) { ... }).
template <typename Par>
inline void renderAt(const State& st, const Controls& c, int outW, int outH, std::uint8_t* rgba, Par&& par,
                     std::vector<float>* scratch = nullptr, const Assets* assets = nullptr, int across = 0) {
  if (outW <= 0 || outH <= 0) return;
  int iw, ih;
  rasterFor(outW, outH, c.detail, iw, ih, across);
  const Scene S = sceneFor(st, c, outW, outH, assets);
  const int steps = stepsFor(c.detail);
  std::vector<float> local;
  std::vector<float>& img = scratch ? *scratch : local;
  img.assign(static_cast<std::size_t>(iw) * ih * 3, 0.0f);
  par(ih, iw * 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      for (int x = 0; x < iw; ++x) {
        const V3 rd = rayFor(S, (x + 0.5f) / iw, (y + 0.5f) / ih);
        const V3 col = shadeRay(S, S.eye, rd, steps);
        float* o = img.data() + (static_cast<std::size_t>(y) * iw + x) * 3;
        o[0] = col.x; o[1] = col.y; o[2] = col.z;
      }
    }
  });
  // Scale to the output (bilinear), with the knee.
  par(outH, outW * 4, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      const float fy = std::clamp((y + 0.5f) * ih / outH - 0.5f, 0.0f, static_cast<float>(ih - 1));
      const int y0i = static_cast<int>(fy), y1i = std::min(ih - 1, y0i + 1);
      const float wy = fy - y0i;
      std::uint8_t* row = rgba + static_cast<std::size_t>(y) * outW * 4;
      for (int x = 0; x < outW; ++x) {
        const float fx = std::clamp((x + 0.5f) * iw / outW - 0.5f, 0.0f, static_cast<float>(iw - 1));
        const int x0i = static_cast<int>(fx), x1i = std::min(iw - 1, x0i + 1);
        const float wx = fx - x0i;
        for (int k = 0; k < 3; ++k) {
          auto at = [&](int xx, int yy) { return img[(static_cast<std::size_t>(yy) * iw + xx) * 3 + k]; };
          const float v = (at(x0i, y0i) * (1 - wx) + at(x1i, y0i) * wx) * (1 - wy) + (at(x0i, y1i) * (1 - wx) + at(x1i, y1i) * wx) * wy;
          row[x * 4 + k] = toByte(v);
        }
        row[x * 4 + 3] = 255;
      }
    }
  });
}

// Move `st` on to animTime, then draw it (a test harness's way; the engine
// keeps its own clock, one a cue, so every picture of a cue shows one place).
template <typename Par>
inline void render(State& st, const Controls& c, double animTime, int outW, int outH, std::uint8_t* rgba, Par&& par,
                   std::vector<float>* scratch = nullptr, const Assets* assets = nullptr) {
  advance(st, c, animTime);
  renderAt(st, c, outW, outH, rgba, par, scratch, assets);
}

}  // namespace deckboy::neondrift
