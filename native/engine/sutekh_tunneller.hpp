// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Utopian Academy
//
// THE SUTEKH TIME TUNNELLER: a video synthesiser that travels through the
// history of video synthesisers, 1962 to 2026.
//
// One signal chain, built like the modular machines it remembers: two
// oscillators (the ramps and waves of Beck, Sandin and LZX), a mixer with sum,
// difference, product and a 4-bit logic unit (Spectre, the Jones Digitizer),
// a comparator keyer, raster deflection (the Scanimate's twist and the
// Paik/Abe's magnet), a luminous figure, displaced scan lines (Rutt/Etra), an
// X/Y beam (VIDIUM, GROOVE, the scopes), pixel sprites (Ming Mecca), a
// colouriser with quantiser (Siegel, Jones, Chromaton), mirrors (Chromascope,
// Atari Video Music), feedback (Paik/Abe, Milkymist), a frame-store echo
// (Jones Frame Buffer, Chromachron) and a composite/CRT output stage
// (Waveblitter).
//
// Each STATION is one machine's recipe for that chain: a set of numbers. The
// tunnel's position is a real number along the stations, and the picture is
// the chain run on the recipe IN BETWEEN -- every number interpolated, every
// stage faded by weight -- so travelling from one machine to the next never
// cuts. Positions move with a critically damped spring (parked) or an eased
// journey (travelling), both continuous in position AND speed: smooth as eggs.
//
// Everything that moves with time is INTEGRATED (a phase that gains rate x dt
// each frame), never rate x t: a rate that changes between two stations would
// otherwise jump every phase that depends on it.
//
// Header-only and SDL-free: the engine builds the frame, the desk only wires
// controls to it. `render` takes the row-parallel helper as a parameter so the
// file stands alone (a test harness can pass a plain loop).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

namespace deckboy::sutekh {

// ---------------------------------------------------------------------------
// The recipe. X(name, default, kind): kind 0 linear, 1 logarithmic (a
// frequency or a ratio: halfway between 2 and 32 is 8, not 17), 2 a hue
// (the short way round the wheel).
// ---------------------------------------------------------------------------
#define SUTEKH_RECIPE_FIELDS(X)                                                 \
  /* oscillators: spatial frequency, wave shape (0 sine .5 triangle 1 square), \
     the axis mix (horizontal ramp, vertical ramp, radius), drift (cycles/s) */ \
  X(fA, 3.0f, 1) X(fB, 2.0f, 1) X(shapeA, 0.0f, 0) X(shapeB, 0.0f, 0)            \
  X(hA, 1.0f, 0) X(vA, 0.0f, 0) X(rA, 0.0f, 0)                                    \
  X(hB, 0.0f, 0) X(vB, 1.0f, 0) X(rB, 0.0f, 0)                                    \
  X(driftA, 0.1f, 0) X(driftB, 0.07f, 0) X(fm, 0.0f, 0)                           \
  /* mixer weights, and the comparator */                                       \
  X(sum, 1.0f, 0) X(diff, 0.0f, 0) X(mul, 0.0f, 0) X(logic, 0.0f, 0)              \
  X(key, 0.0f, 0) X(keyLevel, 0.5f, 0) X(keySoft, 0.08f, 0)                       \
  /* raster deflection */                                                       \
  X(wobble, 0.0f, 0) X(wobbleFreq, 3.0f, 1) X(wobbleRate, 0.5f, 0)                \
  X(twist, 0.0f, 0) X(twistRate, 0.2f, 0) X(bend, 0.0f, 0) X(zoom, 1.0f, 1)       \
  X(spin, 0.0f, 0)                                                              \
  /* the luminous figure: sides (0 a disc), size, how far it wanders and how fast */                             \
  X(figure, 0.0f, 0) X(figureSides, 0.0f, 0) X(figureSize, 0.45f, 0)             \
  X(orbit, 0.0f, 0) X(orbitRate, 0.25f, 0)                                        \
  /* displaced scan lines */                                                    \
  X(lines, 0.0f, 0) X(lineCount, 60.0f, 1) X(lineLift, 0.15f, 0)                  \
  X(lineWidth, 0.35f, 0)                                                        \
  /* the X/Y beam: Lissajous ratios, its turn rate, scope (0 Lissajous, 1 a    \
     waveform trace across the screen) */                                       \
  X(beam, 0.0f, 0) X(beamA, 3.0f, 1) X(beamB, 2.0f, 1) X(beamRate, 0.2f, 0)       \
  X(scope, 0.0f, 0)                                                             \
  /* pixel sprites */                                                           \
  X(sprites, 0.0f, 0) X(spriteGrid, 12.0f, 1)                                     \
  /* the colouriser */                                                          \
  X(fill, 1.0f, 0) X(hue, 0.0f, 2) X(hueSpread, 0.6f, 0) X(hueCycle, 0.02f, 0)    \
  X(sat, 0.9f, 0) X(levels, 4.0f, 1) X(quant, 0.0f, 0) X(mono, 0.0f, 0)           \
  X(tintR, 0.6f, 0) X(tintG, 1.0f, 0) X(tintB, 0.6f, 0) X(gain, 1.0f, 0)          \
  X(contrast, 1.0f, 1)                                                          \
  /* mirrors: kaleidoscope segments (0 none), left/right, top/bottom */        \
  X(kaleido, 0.0f, 0) X(mirrorX, 0.0f, 0) X(mirrorY, 0.0f, 0)                     \
  /* feedback: amount, zoom per second (>1 tunnels in), turn (deg/s), hue */   \
  X(fb, 0.0f, 0) X(fbZoom, 1.0f, 1) X(fbRotate, 0.0f, 0) X(fbHue, 0.0f, 0)        \
  /* the frame store's echoes: amount, frames apart, hue step per echo */      \
  X(echo, 0.0f, 0) X(echoGap, 3.0f, 0) X(echoHue, 0.1f, 0)                        \
  /* the output stage */                                                        \
  X(pixel, 0.0f, 0) X(scan, 0.0f, 0) X(composite, 0.0f, 0) X(glow, 0.0f, 0)       \
  X(noise, 0.0f, 0)                                                             \
  /* how hard this machine listens to the programme sound */                   \
  X(audio, 0.3f, 0)

struct Recipe {
#define SUTEKH_DECLARE(name, def, kind) float name = def;
  SUTEKH_RECIPE_FIELDS(SUTEKH_DECLARE)
#undef SUTEKH_DECLARE
};

// One machine on the journey: the year shown, the name shown, the recipe.
struct Station {
  int year;
  const char* name;
  Recipe r;
};

inline float lerpHue(float a, float b, float w) {
  float d = b - a;
  d -= std::floor(d + 0.5f);
  return a + d * w;
}

inline Recipe mixRecipes(const Recipe& a, const Recipe& b, float w) {
  Recipe out;
#define SUTEKH_MIX(name, def, kind)                                                       \
  if constexpr ((kind) == 1) {                                                            \
    out.name = std::exp(std::log(std::max(1e-4f, a.name)) * (1.0f - w) +                 \
                        std::log(std::max(1e-4f, b.name)) * w);                           \
  } else if constexpr ((kind) == 2) {                                                     \
    out.name = lerpHue(a.name, b.name, w);                                                \
  } else {                                                                                \
    out.name = a.name + (b.name - a.name) * w;                                            \
  }
  SUTEKH_RECIPE_FIELDS(SUTEKH_MIX)
#undef SUTEKH_MIX
  return out;
}

// ---------------------------------------------------------------------------
// The stations, in the order of time. Several machines that made the same
// kind of picture share one station; the name says which.
// ---------------------------------------------------------------------------
inline const std::vector<Station>& stations() {
  static const std::vector<Station> list = [] {
    std::vector<Station> s;
    auto add = [&](int year, const char* name, auto&& set) {
      Recipe r;
      set(r);
      s.push_back({year, name, r});
    };
    // A glowing figure drawn out of scan lines, slowly bent: the hybrid
    // analogue animation computer that came before the Scanimate.
    add(1962, "ANIMAC", [](Recipe& r) {
      r.figure = 1; r.figureSides = 0; r.figureSize = 0.42f;
      r.lines = 1; r.lineCount = 48; r.lineLift = 0.06f; r.lineWidth = 0.55f;
      r.wobble = 0.07f; r.wobbleFreq = 2; r.wobbleRate = 0.35f;
      r.fA = 1.5f; r.driftA = 0.05f; r.fill = 0.25f;
      r.mono = 1; r.tintR = 0.75f; r.tintG = 1.0f; r.tintB = 0.8f;
      r.glow = 0.5f; r.scan = 0.3f; r.audio = 0.2f;
    });
    // Slit-scan corridors of light for the cinema (Dan Slater with Douglas
    // Trumbull; the Lear Siegler processor of The Andromeda Strain).
    add(1966, "Slater", [](Recipe& r) {
      r.hA = 0; r.rA = 1; r.fA = 6; r.driftA = -0.6f; r.shapeA = 0.8f;
      r.vB = 0; r.rB = 0.5f; r.hB = 0.5f; r.fB = 1.2f; r.mul = 0.6f;
      r.twist = 0.3f; r.spin = 0.02f;
      r.fb = 0.6f; r.fbZoom = 1.35f;
      r.hue = 0.62f; r.hueSpread = 0.3f; r.sat = 0.8f; r.contrast = 1.5f; r.glow = 0.4f;
    });
    // The Scanimate: a bright shape twisted, rippled and bent on the raster,
    // copied in colour.
    add(1968, "Scanimate", [](Recipe& r) {
      r.figure = 1; r.figureSides = 4; r.figureSize = 0.38f;
      r.lines = 0.9f; r.lineCount = 90; r.lineLift = 0.1f; r.lineWidth = 0.45f;
      r.twist = 0.8f; r.twistRate = 0.25f; r.wobble = 0.12f; r.wobbleFreq = 4; r.bend = 0.2f;
      r.orbit = 0.15f; r.figureSize = 0.45f;
      r.fill = 0.2f; r.mono = 0.3f; r.hue = 0.93f; r.hueSpread = 0.15f;
      r.glow = 0.7f; r.echo = 0.6f; r.echoGap = 4; r.echoHue = 0.08f; r.fb = 0.2f;
    });
    // Eric Siegel's colourisers (the PCS, then the EVS and Dual Colorizer):
    // smooth grey ramps turned into colour by their brightness.
    add(1968, "Siegel PCS", [](Recipe& r) {
      r.hA = 0.7f; r.vA = 0.7f; r.fA = 1.2f; r.rB = 1; r.vB = 0; r.fB = 2.5f;
      r.mul = 0.3f; r.hueSpread = 1.0f; r.sat = 1; r.hueCycle = 0.03f;
      r.driftA = 0.08f; r.driftB = -0.05f; r.contrast = 0.9f; r.wobble = 0.03f;
    });
    // The Paik/Abe: a magnet bending the raster, colour fed back on itself.
    add(1969, "Paik/Abe", [](Recipe& r) {
      r.wobble = 0.25f; r.wobbleFreq = 2; r.wobbleRate = 1.1f; r.bend = 0.4f;
      r.fb = 0.55f; r.fbZoom = 0.9f; r.fbRotate = 8; r.fbHue = 0.05f; r.contrast = 1.6f;
      r.fA = 4; r.vA = 0.3f; r.fB = 3; r.vB = 0; r.rB = 1; r.diff = 1; r.sum = 0.3f;
      r.sat = 1; r.hueSpread = 0.8f; r.hueCycle = 0.05f; r.noise = 0.1f; r.scan = 0.2f;
    });
    // Bill Hearn's VIDIUM: an X/Y beam drawing Lissajous figures.
    add(1969, "VIDIUM", [](Recipe& r) {
      r.beam = 1; r.beamA = 3; r.beamB = 2; r.beamRate = 0.15f;
      r.fill = 0.08f; r.glow = 0.6f; r.mono = 0.5f; r.tintR = 0.5f; r.tintG = 0.9f; r.tintB = 1.0f;
      r.hue = 0.5f; r.fb = 0.5f; r.audio = 0.5f;
    });
    // Glen Southworth's CVI Quantizer and Data Camera: colour in steps.
    add(1969, "CVI Quantizer", [](Recipe& r) {
      r.fA = 2; r.vA = 0.5f; r.fB = 1.5f; r.vB = 0; r.rB = 1; r.mul = 0.5f;
      r.quant = 1; r.levels = 6; r.hueSpread = 0.85f; r.sat = 1; r.hueCycle = 0.06f;
      r.pixel = 0.15f; r.driftA = 0.1f;
    });
    // Stephen Beck's Direct Video Synthesizer: no camera at all, shapes made
    // from oscillators meeting comparators.
    add(1970, "Beck DVS", [](Recipe& r) {
      r.shapeA = 1; r.shapeB = 0.5f; r.hA = 0.6f; r.rA = 0.6f; r.fA = 2.2f; r.fB = 1.6f; r.fm = 0.8f;
      r.key = 1; r.keyLevel = 0.5f; r.keySoft = 0.02f;
      r.hue = 0.1f; r.hueSpread = 0.5f; r.sat = 1; r.quant = 0.5f; r.levels = 3;
      r.driftA = 0.3f; r.driftB = 0.2f;
    });
    // GROOVE and VAMPIRE at Bell Labs: functions of time drawn as thin lines.
    add(1970, "GROOVE", [](Recipe& r) {
      r.beam = 1; r.beamA = 5; r.beamB = 4; r.beamRate = 0.07f;
      r.fill = 0; r.mono = 1; r.tintR = 1; r.tintG = 1; r.tintB = 1;
      r.glow = 0.2f; r.fb = 0.3f; r.echo = 0.5f; r.echoGap = 5; r.echoHue = 0;
    });
    // Dan Sandin's Image Processor, and the copies of it (Phil Morton's
    // first): sums, differences and a keyer patched together.
    add(1971, "Sandin IP", [](Recipe& r) {
      r.hA = 0; r.rA = 1; r.fA = 3; r.hB = 1; r.vB = 0.5f; r.fB = 4; r.fm = 0.3f;
      r.sum = 0; r.diff = 1; r.key = 0.6f; r.keyLevel = 0.55f; r.keySoft = 0.15f;
      r.hue = 0.3f; r.hueSpread = 0.6f; r.sat = 0.85f; r.fb = 0.3f; r.fbZoom = 1.2f;
    });
    // The Rutt/Etra: every scan line lifted by the brightness under it.
    add(1972, "Rutt/Etra", [](Recipe& r) {
      r.lines = 1; r.lineCount = 64; r.lineLift = 0.2f; r.lineWidth = 0.5f; r.fill = 0; r.gain = 1.3f;
      r.hA = 0; r.rA = 1; r.fA = 1.5f; r.hB = 1; r.vB = 0; r.fB = 2;
      r.mono = 0.9f; r.tintR = 0.4f; r.tintG = 1; r.tintB = 0.5f;
      r.twist = 0.4f; r.spin = 0.03f; r.zoom = 1.1f; r.glow = 0.3f;
    });
    // David Jones's colouriser: four grey-level keyers, four colours.
    add(1974, "Jones Colorizer", [](Recipe& r) {
      r.hA = 0.6f; r.rA = 0.8f; r.fA = 1.6f; r.rB = 1; r.vB = 0; r.fB = 1.1f;
      r.quant = 1; r.levels = 4; r.hueSpread = 0.72f; r.sat = 1; r.hue = 0.0f; r.glow = 0.15f;
    });
    // Beck's Video Weaver: woven digital stripes.
    add(1974, "Video Weaver", [](Recipe& r) {
      r.shapeA = 1; r.shapeB = 1; r.hA = 0.7f; r.vA = 0.5f; r.fA = 4; r.hB = -0.5f; r.vB = 0.7f; r.fB = 3.5f;
      r.fm = 0.4f; r.logic = 1; r.sum = 0; r.driftA = 0.25f; r.driftB = -0.2f;
      r.quant = 1; r.levels = 4; r.hueSpread = 0.4f; r.hue = 0.08f; r.sat = 0.9f; r.pixel = 0.1f;
    });
    // EMS Spectre: digital pattern generators patched through logic.
    add(1974, "EMS Spectre", [](Recipe& r) {
      r.shapeA = 1; r.shapeB = 1; r.fA = 6; r.vB = 0; r.rB = 1; r.fB = 5; r.logic = 1; r.sum = 0;
      r.driftA = 0.5f; r.driftB = -0.3f; r.quant = 1; r.levels = 2;
      r.hueSpread = 0.5f; r.sat = 1; r.hue = 0.55f; r.mirrorX = 1; r.mirrorY = 1; r.pixel = 0.1f;
    });
    // The Jones Video Digitizer's 4-bit ALU, and Don McArthur's SAID.
    add(1975, "Jones Digitizer", [](Recipe& r) {
      r.hA = 0.8f; r.rA = 0.6f; r.fA = 2.2f; r.rB = 0.7f; r.vB = 0.7f; r.fB = 1.7f;
      r.logic = 0.7f; r.sum = 0.3f; r.quant = 1; r.levels = 16; r.hueSpread = 0.9f; r.sat = 1;
      r.pixel = 0.25f; r.scan = 0.2f;
    });
    // BJA's Chromaton 14 (and Denise Gallant's machine of the same years):
    // colour quantisers, no input, symmetry.
    add(1976, "Chromaton 14", [](Recipe& r) {
      r.hA = 0; r.rA = 1; r.fA = 3; r.shapeA = 0.5f; r.fB = 2; r.hB = 1; r.vB = 0;
      r.sum = 0.3f; r.mul = 1; r.kaleido = 6; r.quant = 0.8f; r.levels = 5;
      r.hueSpread = 0.6f; r.hueCycle = 0.1f; r.sat = 1;
    });
    // Atari Video Music: chunky diamonds folded four ways, moving with the music.
    add(1976, "Atari Video Music", [](Recipe& r) {
      r.shapeA = 1; r.hA = 0.7f; r.vA = 0.7f; r.fA = 4; r.mirrorX = 1; r.mirrorY = 1;
      r.audio = 1; r.quant = 1; r.levels = 3; r.hueSpread = 0.3f; r.hueCycle = 0.15f;
      r.sat = 1; r.pixel = 0.3f;
    });
    // The Jones Frame Buffer: a low-resolution picture store, played back late.
    add(1977, "Jones Frame Buffer", [](Recipe& r) {
      r.figure = 0.8f; r.figureSides = 0; r.figureSize = 0.22f; r.orbit = 0.7f; r.orbitRate = 0.35f;
      r.echo = 1; r.echoGap = 6; r.echoHue = 0; r.pixel = 0.5f;
      r.mono = 0.6f; r.tintR = 0.9f; r.tintG = 0.9f; r.tintB = 0.9f; r.fill = 0.4f;
    });
    // Ed Tannenbaum's Chromachron: each echo of the picture in another colour.
    add(1979, "Chromachron", [](Recipe& r) {
      r.figure = 0.85f; r.figureSides = 3; r.figureSize = 0.32f; r.orbit = 0.55f; r.orbitRate = 0.45f; r.spin = 0.1f;
      r.echo = 1; r.echoGap = 3; r.echoHue = 0.15f; r.fb = 0.45f; r.fill = 0.35f;
      r.hue = 0.6f; r.hueSpread = 0.2f; r.sat = 1;
    });
    // The Chromascope: a kaleidoscope for the television.
    add(1979, "Chromascope", [](Recipe& r) {
      r.kaleido = 8; r.hA = 0; r.rA = 1; r.fA = 3; r.hB = 1; r.vB = 0; r.fB = 2.5f;
      r.mul = 1; r.sum = 0.5f; r.spin = 0.05f;
      r.hueSpread = 0.7f; r.sat = 1; r.hueCycle = 0.04f; r.contrast = 1.3f;
    });
    // The Fairlight CVI: colour cycling, mirrors and paint-box steps.
    add(1984, "Fairlight CVI", [](Recipe& r) {
      r.hueCycle = 0.4f; r.quant = 1; r.levels = 8; r.hueSpread = 1;
      r.vA = 0.6f; r.fA = 2.5f; r.rB = 1; r.vB = 0; r.mul = 0.5f; r.mirrorX = 1;
      r.pixel = 0.2f; r.scan = 0.25f; r.wobble = 0.05f;
    });
    // A games console's music visualiser: a tunnel that rides the sound.
    add(1995, "SoundScope", [](Recipe& r) {
      r.hA = 0; r.rA = 1; r.fA = 5; r.driftA = -0.8f; r.shapeA = 0.5f;
      r.fb = 0.7f; r.fbZoom = 1.6f; r.fbRotate = 20; r.fbHue = 0.02f; r.audio = 1;
      r.beam = 0.6f; r.scope = 1; r.hue = 0.6f; r.hueSpread = 0.5f; r.sat = 1; r.glow = 0.5f; r.twist = 0.5f;
    });
    // LZX's modular synthesisers: ramps, wipes and keys, a smooth colour encoder.
    add(2008, "LZX", [](Recipe& r) {
      r.shapeA = 0; r.shapeB = 1; r.fA = 1.5f; r.fB = 3; r.key = 0.5f; r.keyLevel = 0.5f; r.keySoft = 0.03f;
      r.mul = 0.5f; r.spin = 0.05f; r.hueSpread = 0.35f; r.sat = 0.9f; r.contrast = 1.2f; r.glow = 0.2f;
    });
    // Milkymist One: warped feedback with the waveform poured in.
    add(2010, "Milkymist", [](Recipe& r) {
      r.fb = 0.85f; r.fbZoom = 1.3f; r.fbRotate = 6; r.fbHue = 0.03f;
      r.wobble = 0.08f; r.wobbleRate = 0.7f; r.beam = 0.5f; r.scope = 0.6f;
      r.fill = 0.3f; r.glow = 0.3f; r.hueCycle = 0.05f; r.sat = 0.9f; r.audio = 0.8f;
    });
    // Critter & Guitari's scopes (Video Scope, Rhythm Scope, ETC, EYESY):
    // the sound's own waveform, with trails.
    add(2011, "Video Scope", [](Recipe& r) {
      r.beam = 1; r.scope = 1; r.fill = 0; r.hue = 0.3f; r.hueCycle = 0.03f;
      r.fb = 0.5f; r.fbZoom = 0.85f; r.glow = 0.5f; r.mirrorX = 1; r.audio = 1;
    });
    // Ming Mecca and Ming Micro: pixel-art sprites.
    add(2014, "Ming Mecca", [](Recipe& r) {
      r.sprites = 1; r.spriteGrid = 10; r.pixel = 0.6f; r.quant = 1; r.levels = 4;
      r.hueSpread = 0.8f; r.sat = 1; r.scan = 0.2f; r.fA = 1.2f; r.fB = 0.9f;
    });
    // CFOGE Video Equations, Paracosm Lumen, Vsynth: equations as pictures.
    add(2015, "Video Equations", [](Recipe& r) {
      r.fm = 1.5f; r.fA = 6; r.hA = 0; r.rA = 1; r.hB = 1; r.vB = 1; r.fB = 3;
      r.sum = 0; r.mul = 1; r.diff = 0.5f; r.hueSpread = 1; r.sat = 0.8f; r.twist = 0.2f; r.driftA = 0.3f;
    });
    // Blittertech Waveblitter: the sound as a composite picture, black and white.
    add(2022, "Waveblitter", [](Recipe& r) {
      r.mono = 1; r.tintR = 1; r.tintG = 1; r.tintB = 1; r.composite = 0.8f; r.scan = 0.6f; r.noise = 0.25f;
      r.audio = 1; r.fA = 8; r.shapeA = 1; r.driftA = 1; r.logic = 0.3f;
      r.beam = 0.5f; r.scope = 1; r.pixel = 0.2f;
    });
    // LZX Videomancer: everything at once, sharp.
    add(2026, "Videomancer", [](Recipe& r) {
      r.hA = 0; r.rA = 1; r.fA = 4; r.hB = 1; r.vB = 0; r.fB = 3; r.fm = 0.6f; r.key = 0.3f;
      r.fb = 0.4f; r.fbZoom = 1.15f; r.fbRotate = 4; r.kaleido = 6; r.glow = 0.4f;
      r.hueSpread = 0.8f; r.sat = 1; r.contrast = 1.2f;
      r.lines = 0.25f; r.lineCount = 120; r.echo = 0.2f;
    });
    return s;
  }();
  return list;
}

inline int stationCount() { return static_cast<int>(stations().size()); }

// ---------------------------------------------------------------------------
// EACH MACHINE'S OWN CONTROLS (James 12-19: "a short set, with unfoldable long
// settings per machine"; 12-20: in 437). Every number of a machine's recipe
// can be turned from 0 to 1, 0.5 being the machine exactly as built: below,
// towards nothing; above, towards more. A frequency or a count (a field of
// kind 1) goes from a quarter to four times; a hue half a turn either way.
// Kept per machine, so a journey blends one machine's settings into the
// next's as it blends the machines.
// ---------------------------------------------------------------------------
#define SUTEKH_COUNT_FIELD(name, def, kind) +1
inline constexpr int kRecipeFields = 0 SUTEKH_RECIPE_FIELDS(SUTEKH_COUNT_FIELD);
#undef SUTEKH_COUNT_FIELD
// The stride of a cue's stored settings, machine by machine (core/types.hpp
// kSutekhTweakStride, and the card's 80 recipe slots).
inline constexpr int kTweakStride = 80;
static_assert(kRecipeFields <= kTweakStride, "a machine's settings outgrew their stride");

struct Knob {
  const char* label;   // as the desk shows it
  float most;          // the largest it goes; from nothing, how far up it goes
};
// In SUTEKH_RECIPE_FIELDS' order.
inline const Knob* knobs() {
  static const Knob k[] = {
    {"pattern A size", 0}, {"pattern B size", 0}, {"pattern A shape", 1}, {"pattern B shape", 1},
    {"pattern A x", 1}, {"pattern A y", 1}, {"pattern A rings", 1},
    {"pattern B x", 1}, {"pattern B y", 1}, {"pattern B rings", 1},
    {"pattern A drift", 2}, {"pattern B drift", 2}, {"cross-modulation", 3},
    {"sum", 2}, {"difference", 2}, {"multiply", 2}, {"logic", 2},
    {"key", 1}, {"key level", 1}, {"key softness", 0.5f},
    {"wobble", 0.6f}, {"wobble size", 0}, {"wobble speed", 3},
    {"twist", 2}, {"twist speed", 2}, {"bend", 1.5f}, {"zoom", 0},
    {"spin", 1},
    {"figure", 1}, {"figure sides", 12}, {"figure size", 1}, {"orbit", 1}, {"orbit speed", 2},
    {"scan lines", 1}, {"line count", 0}, {"lift", 1}, {"line width", 1},
    {"trace", 1}, {"beam ratio A", 0}, {"beam ratio B", 0}, {"beam turn", 2}, {"scope", 1},
    {"sprites", 1}, {"sprite grid", 0},
    {"fill", 1}, {"hue", 1}, {"colour spread", 2}, {"colour cycle", 0.5f},
    {"saturation", 1}, {"colour steps", 0}, {"posterise", 1}, {"monochrome", 1},
    {"tint red", 2}, {"tint green", 2}, {"tint blue", 2}, {"gain", 3},
    {"contrast", 0},
    {"kaleidoscope", 16}, {"mirror left/right", 1}, {"mirror top/bottom", 1},
    {"feedback", 0.98f}, {"feedback zoom", 0}, {"feedback turn", 180}, {"feedback hue", 0.5f},
    {"echoes", 1}, {"echo gap", 5}, {"echo hue", 0.5f},
    {"pixels", 1}, {"screen lines", 1}, {"composite smear", 1}, {"glow", 2},
    {"noise", 1},
    {"listens", 1},
  };
  static_assert(sizeof(k) / sizeof(k[0]) == kRecipeFields, "one knob for each recipe field");
  return k;
}
inline const char* knobLabel(int field) {
  return field >= 0 && field < kRecipeFields ? knobs()[field].label : "";
}
// The field a desk label names, or -1.
inline int knobField(const char* label) {
  for (int f = 0; f < kRecipeFields; ++f) {
    if (std::strcmp(knobs()[f].label, label) == 0) return f;
  }
  return -1;
}
inline int fieldKind(int field) {
  static const int kinds[] = {
#define SUTEKH_KIND(name, def, kind) kind,
    SUTEKH_RECIPE_FIELDS(SUTEKH_KIND)
#undef SUTEKH_KIND
  };
  return field >= 0 && field < kRecipeFields ? kinds[field] : 0;
}
inline float* fieldOf(Recipe& r, int field) { return reinterpret_cast<float*>(&r) + field; }
inline float fieldOf(const Recipe& r, int field) { return reinterpret_cast<const float*>(&r)[field]; }
static_assert(sizeof(Recipe) == sizeof(float) * kRecipeFields, "a recipe is its fields, in order");

// A field's value with its control at `s` (0-1), the machine having built it
// at `built`. At 0.5 it IS `built`, to the bit.
inline float knobValue(int field, float built, float s) {
  if (s == 0.5f) return built;
  s = std::clamp(s, 0.0f, 1.0f);
  const float most = knobs()[field].most;
  switch (fieldKind(field)) {
    case 1:   // a frequency, a ratio, a count: a quarter to four times
      return built * std::pow(4.0f, (s - 0.5f) * 2.0f);
    case 2:   // a hue: half a turn either way
      return built + (s - 0.5f);
    default: {
      if (s < 0.5f) return built * (s * 2.0f);   // down to nothing
      const float up = (s - 0.5f) * 2.0f;
      if (built == 0.0f) return most * up;        // from nothing, up to its most
      // Up to three times what it was, or its most, whichever is nearer
      // (signed: a turn the other way stays the other way).
      // (Not called "far": windows.h defines that away.)
      const float reach = built > 0.0f ? std::min(built * 3.0f, std::max(most, built))
                                       : std::max(built * 3.0f, std::min(-most, built));
      return built + (reach - built) * up;
    }
  }
}

// A machine's recipe with its controls applied (`at` its kTweakStride values).
inline Recipe tweakedRecipe(const Recipe& built, const float* at) {
  Recipe r = built;
  for (int f = 0; f < kRecipeFields; ++f) {
    if (at[f] != 0.5f) *fieldOf(r, f) = knobValue(f, fieldOf(built, f), at[f]);
  }
  return r;
}

// THE SHORT SET: each machine's four to six controls, named for what it was
// known for (windy's list, approved with the design on 12-19).
inline const std::vector<int>& shortSet(int machine) {
  static const std::vector<std::vector<int>> sets = [] {
    static const char* const lists[][6] = {
      {"figure size", "line count", "lift", "wobble", "glow", nullptr},                           // ANIMAC
      {"feedback zoom", "twist", "spin", "colour spread", "glow", nullptr},                      // Slater
      {"bend", "twist", "wobble", "echoes", "figure size", "glow"},                              // Scanimate
      {"pattern A size", "pattern B size", "wobble", "colour cycle", "colour spread", nullptr}, // Siegel PCS
      {"feedback zoom", "feedback turn", "feedback hue", "bend", "wobble", "noise"},             // Paik/Abe
      {"beam ratio A", "beam ratio B", "beam turn", "feedback", "glow", nullptr},                // VIDIUM
      {"colour steps", "posterise", "pixels", "pattern A size", "colour cycle", nullptr},        // CVI Quantizer
      {"cross-modulation", "key level", "colour steps", "pattern A size", "colour spread", nullptr},   // Beck DVS
      {"beam ratio A", "beam ratio B", "beam turn", "echoes", "echo hue", nullptr},              // GROOVE
      {"feedback", "feedback zoom", "cross-modulation", "key level", "colour spread", nullptr},  // Sandin IP
      {"line count", "lift", "line width", "twist", "zoom", "glow"},                             // Rutt/Etra
      {"colour steps", "posterise", "hue", "colour spread", "glow", nullptr},                    // Jones Colorizer
      {"logic", "cross-modulation", "colour steps", "pixels", "pattern A drift", nullptr},       // Video Weaver
      {"logic", "mirror left/right", "mirror top/bottom", "pixels", "colour steps", nullptr},    // EMS Spectre
      {"pixels", "logic", "colour steps", "posterise", "screen lines", nullptr},                 // Jones Digitizer
      {"kaleidoscope", "colour steps", "colour cycle", "pattern A size", "pattern A shape", nullptr},  // Chromaton 14
      {"mirror left/right", "mirror top/bottom", "pixels", "colour cycle", "listens", nullptr},  // Atari Video Music
      {"echoes", "echo gap", "figure size", "orbit", "pixels", nullptr},                         // Jones Frame Buffer
      {"echoes", "echo hue", "figure sides", "orbit", "spin", nullptr},                          // Chromachron
      {"kaleidoscope", "spin", "colour cycle", "contrast", "pattern A size", nullptr},           // Chromascope
      {"pixels", "colour steps", "mirror left/right", "wobble", "screen lines", nullptr},        // Fairlight CVI
      {"trace", "feedback zoom", "feedback turn", "twist", "listens", nullptr},                  // SoundScope
      {"key level", "key softness", "contrast", "spin", "glow", nullptr},                        // LZX
      {"feedback zoom", "feedback turn", "feedback hue", "wobble", "listens", nullptr},          // Milkymist
      {"trace", "feedback zoom", "mirror left/right", "glow", "listens", nullptr},               // Video Scope
      {"sprites", "sprite grid", "pixels", "colour steps", "screen lines", nullptr},             // Ming Mecca
      {"cross-modulation", "difference", "multiply", "twist", "pattern A size", nullptr},        // Video Equations
      {"trace", "composite smear", "noise", "pixels", "logic", nullptr},                         // Waveblitter
      {"feedback zoom", "feedback turn", "kaleidoscope", "echoes", "key", "glow"},               // Videomancer
    };
    std::vector<std::vector<int>> out;
    for (const auto& list : lists) {
      std::vector<int> fields;
      for (const char* label : list) {
        if (label && knobField(label) >= 0) fields.push_back(knobField(label));
      }
      out.push_back(fields);
    }
    return out;
  }();
  static const std::vector<int> none;
  return machine >= 0 && machine < static_cast<int>(sets.size()) ? sets[static_cast<std::size_t>(machine)] : none;
}

// ALL OF A MACHINE'S SETTINGS: every field it sets differently from the
// plain recipe, in the chain's order, with its short set's fields too.
inline const std::vector<int>& machineFields(int machine) {
  static const std::vector<std::vector<int>> all = [] {
    std::vector<std::vector<int>> out;
    const Recipe plain;
    for (int m = 0; m < stationCount(); ++m) {
      const Recipe& r = stations()[static_cast<std::size_t>(m)].r;
      const auto& mine = shortSet(m);
      std::vector<int> fields;
      for (int f = 0; f < kRecipeFields; ++f) {
        if (fieldOf(r, f) != fieldOf(plain, f) || std::find(mine.begin(), mine.end(), f) != mine.end()) {
          fields.push_back(f);
        }
      }
      out.push_back(fields);
    }
    return out;
  }();
  static const std::vector<int> none;
  return machine >= 0 && machine < static_cast<int>(all.size()) ? all[static_cast<std::size_t>(machine)] : none;
}

// ---------------------------------------------------------------------------
// The operator's controls. Numbers are 0-1 so an oscillator can swing them.
// ---------------------------------------------------------------------------
struct Controls {
  double year = 0.0;      // where the tunnel stands when parked, first to last station
  double travel = 0.0;    // 0 parked; above 0 it travels by itself
  double linger = 0.5;    // how long it stays at each machine on the way
  double glide = 0.35;    // how long a parked move takes to arrive
  int from = 0;           // the journey's first station
  int to = -1;            // and its last (-1: the last there is)
  bool bounce = false;    // there and back, rather than round again
  double speed = 0.5;     // every machine's own motion, 0.25x-4x
  double scale = 0.5;     // nearer or further
  double colour = 0.0;    // turns every colour round the wheel
  double feedback = 0.5;  // 0 none, 0.5 as the machine had it, 1 more
  double listens = 0.5;   // how much the sound moves it
  double bright = 0.5;
  int detail = 1;         // 0 coarse, 1 normal, 2 fine (the internal raster)
  std::uint32_t seed = 0; // the cue's own dice: its journeys' order and each morph's flow
  // Each machine's own controls: kTweakStride values a machine, 0-1, 0.5 as
  // built (nullptr: every machine as built). Read during the call only.
  const float* tweak = nullptr;
};

// The sound, when there is some: a level and, if the caller has them, the
// latest samples for the scope (mono, -1..1).
struct Audio {
  double level = 0.0;
  const float* wave = nullptr;
  int count = 0;
};

// Where one output column reads the internal raster (offsets in floats).
struct Column {
  int i0 = 0, i1 = 0;   // the two columns either side, for the smooth picture
  int q0 = 0, q1 = 0;   // the block centres either side, for the pixel look
  float w = 0.0f;       // how far between i0 and i1
};

// ---------------------------------------------------------------------------
// State kept between frames, one per cue.
// ---------------------------------------------------------------------------
struct State {
  bool started = false;
  double lastTime = 0.0;
  // Where the tunnel is, in stations, and how fast it is moving (the spring).
  double pos = 0.0, vel = 0.0;
  // The journey, in legs; -1 while parked.
  double journey = -1.0;
  int journeyDir = 1;
  // THE ROUTE (James 12-19: "more randomized"): the machines in the order
  // this lap visits them, and one more, where the next lap starts; the range
  // it was made for; the dice it was drawn with.
  std::vector<int> route;
  int routeLo = -1, routeHi = -1;
  bool routeBounce = false;
  std::uint32_t dice = 0;
  bool diced = false;
  // Each morph's own flow: drawn afresh whenever the pair of machines the
  // picture is between changes, so no two journeys pour the same way.
  std::uint32_t legSeed = 0;
  int legA = -1, legB = -1, legDir = 0;
  // Integrated phases.
  double phA = 0, phB = 0, wob = 0, twi = 0, spinA = 0, cyc = 0, beamPh = 0, orb = 0;
  double frameNo = 0;
  float audioSmooth = 0.0f;
  int iw = 0, ih = 0;
  std::vector<float> prev;               // last frame, RGB float, for feedback
  std::vector<float> cur;                // this frame
  std::vector<float> beamBuf;            // the beam's light
  std::vector<float> tmp;                // blur scratch
  std::vector<float> lineSig;            // each scan line's signal, per column
  std::vector<float> blurTmp;            // the glow blur's other half
  std::vector<Column> colAt;             // the output's columns, where each reads the raster
  std::vector<std::uint8_t> ring;        // the frame store, RGB8 x kRing
  int ringHead = 0, ringFilled = 0;
  static constexpr int kRing = 16;
  Recipe now;                            // the recipe drawn last (for the desk)
};

// What the desk shows: the station before, the one after, how far between.
struct Where {
  int a = 0, b = 0;
  double w = 0.0;
  double pos = 0.0;
};

inline double easeLinger(double f, double linger) {
  // f^k / (f^k + (1-f)^k): k = 1 is a steady glide; larger k sits longer at
  // each end and still leaves with zero speed -- no corner anywhere.
  const double k = 1.0 + linger * 3.0;
  f = std::clamp(f, 0.0, 1.0);
  const double a = std::pow(f, k), b = std::pow(1.0 - f, k);
  return a / std::max(1e-12, a + b);
}
inline double easeLingerInverse(double e, double linger) {
  const double k = 1.0 + linger * 3.0;
  e = std::clamp(e, 1e-9, 1.0 - 1e-9);
  return 1.0 / (1.0 + std::pow((1.0 - e) / e, 1.0 / k));
}

inline void stationRange(const Controls& c, int& lo, int& hi) {
  const int n = stationCount();
  int a = std::clamp(c.from, 0, n - 1);
  int b = c.to < 0 ? n - 1 : std::clamp(c.to, 0, n - 1);
  lo = std::min(a, b);
  hi = std::max(a, b);
}

// Move the tunnel on by dt seconds; returns where it is now.
inline Where advance(State& st, const Controls& c, double dt) {
  const int n = stationCount();
  const double last = n - 1;
  const double target = std::clamp(c.year, 0.0, 1.0) * last;
  int lo = 0, hi = 0;
  stationRange(c, lo, hi);
  if (!st.started) {
    st.pos = target;
    st.vel = 0;
  }
  Where w;
  if (!st.diced) {
    st.dice = (c.seed ^ 0x9e3779b9U) | 1U;
    st.diced = true;
  }
  if (c.travel > 0.0005 && hi > lo) {
    // Machines per second: about one a minute at the bottom to one every
    // three seconds at the top, on a square so the low end is fine. Faster
    // was not smooth: at 0.5 a second with linger at 100 the middle of each
    // move took a tenth of a second. An oscillator on MACHINE goes faster if
    // wanted.
    const double rate = 0.015 + c.travel * c.travel * 0.3;
    const int count = hi - lo + 1;                       // machines on the route
    const int legs = c.bounce ? count - 1 : count;       // a lap's legs (round again: one more, to the next lap)
    // A whole number below `among`, at random.
    auto roll = [&st](int among) {
      st.dice ^= st.dice << 13; st.dice ^= st.dice >> 17; st.dice ^= st.dice << 5;
      return static_cast<int>(st.dice % static_cast<std::uint32_t>(among));
    };
    // The range's machines from `first` (and `second`, when not -1), the
    // rest shuffled, then where the next lap starts (not the last machine).
    auto drawRoute = [&](int first, int second) {
      std::vector<int> rest;
      for (int m = lo; m <= hi; ++m) {
        if (m != first && m != second) rest.push_back(m);
      }
      for (int i = static_cast<int>(rest.size()) - 1; i > 0; --i) std::swap(rest[i], rest[roll(i + 1)]);
      st.route.assign(1, first);
      if (second >= 0) st.route.push_back(second);
      st.route.insert(st.route.end(), rest.begin(), rest.end());
      int next = lo + roll(count);
      if (next == st.route.back()) next = next == hi ? lo : next + 1;
      st.route.push_back(next);
      st.routeLo = lo;
      st.routeHi = hi;
      st.routeBounce = c.bounce;
    };
    if (st.journey < 0 || st.routeLo != lo || st.routeHi != hi || st.routeBounce != c.bounce) {
      // Begin from where the picture already is: the machine it stands at,
      // or, between two, the leg to the next one with the eased point whose
      // position IS this one, so starting never jumps.
      const double p = std::clamp(st.pos, static_cast<double>(lo), static_cast<double>(hi));
      const int i = static_cast<int>(std::floor(p));
      const double frac = p - i;
      if (frac > 1e-6 && i + 1 <= hi) {
        drawRoute(i, i + 1);
        st.journey = easeLingerInverse(frac, c.linger);
      } else {
        drawRoute(std::min(i, hi), -1);
        st.journey = 0.0;
      }
      st.journeyDir = 1;
    }
    st.journey += rate * dt * st.journeyDir;
    if (c.bounce) {
      // There and back along the route; home again, a new route from here.
      if (st.journey > legs) { st.journey = 2.0 * legs - st.journey; st.journeyDir = -1; }
      if (st.journey < 0) {
        st.journey = -st.journey;
        st.journeyDir = 1;
        drawRoute(st.route.front(), -1);
      }
      st.journey = std::clamp(st.journey, 0.0, static_cast<double>(legs));
    } else {
      // Round again: each lap a new order, starting where the last one led.
      while (st.journey >= legs) {
        st.journey -= legs;
        drawRoute(st.route[static_cast<std::size_t>(legs)], -1);
      }
    }
    const int leg = std::min(legs - 1, static_cast<int>(std::floor(st.journey)));
    const double f = easeLinger(st.journey - leg, c.linger);
    int a = st.route[static_cast<std::size_t>(leg)];
    int b = st.route[static_cast<std::size_t>(leg + 1)];
    double along = f;
    // On the way back, the machine it is leaving comes first (the mix is the
    // same picture either way round; the desk says where it is going).
    if (st.journeyDir < 0) {
      std::swap(a, b);
      along = 1.0 - f;
    }
    w.a = a;
    w.b = b;
    w.w = along;
    // The spring's position follows, so stopping glides from here.
    const double p = a + (b - a) * along;
    st.vel = st.started ? (p - st.pos) / std::max(1e-3, dt) : 0.0;
    st.vel = std::clamp(st.vel, -5.0, 5.0);
    st.pos = p;
    w.pos = p;
  } else {
    st.journey = -1;
    // Critically damped spring to the year: continuous position and speed.
    const double tau = 0.08 + c.glide * c.glide * 9.0;   // about 0.1 s to 9 s
    const double omega = 2.0 / tau;
    const int steps = std::max(1, static_cast<int>(std::ceil(dt / 0.004)));
    const double h = dt / steps;
    for (int i = 0; i < steps; ++i) {
      const double acc = omega * omega * (target - st.pos) - 2.0 * omega * st.vel;
      // At most three machines a second: a long jump (1962 to 2026) rides
      // through the years (about ten seconds) instead of flashing through
      // them a third of a machine a frame. Position and speed stay continuous.
      st.vel = std::clamp(st.vel + acc * h, -3.0, 3.0);
      st.pos += st.vel * h;
    }
    if (std::fabs(target - st.pos) < 1e-5 && std::fabs(st.vel) < 1e-5) { st.pos = target; st.vel = 0; }
    st.pos = std::clamp(st.pos, 0.0, last);
    const double i = std::min(std::floor(st.pos), last - 1 < 0 ? 0.0 : last - 1);
    w.a = static_cast<int>(i);
    w.b = std::min(n - 1, w.a + 1);
    w.w = st.pos - i;
    w.pos = st.pos;
  }
  return w;
}

// ---------------------------------------------------------------------------
// Small pieces.
// ---------------------------------------------------------------------------
constexpr double kTau = 6.283185307179586;

inline float fract(float x) { return x - std::floor(x); }

// A wave in 0-1: shape 0 a sine, 0.5 a triangle, 1 a square (softened by a
// little so its edges do not shimmer), in phase with each other throughout.
inline float waveOf(float cycles, float shape) {
  const float p = fract(cycles);
  const float s = std::sin(static_cast<float>(kTau) * p);
  // Only the shapes this wave is made of are worked out: a sine needs no
  // triangle and nothing below a triangle needs the square's tanh. Each is the
  // same arithmetic as before where it is used, so the wave is unchanged
  // (a sine plus nothing times the triangle is the sine).
  if (shape == 0.0f) return 0.5f + 0.5f * s;
  const float tri = 1.0f - 4.0f * std::fabs(fract(p + 0.25f) - 0.5f);
  if (shape <= 0.5f) return 0.5f + 0.5f * (s + (tri - s) * (shape * 2.0f));
  const float sq = std::tanh(s * 9.0f) / std::tanh(9.0f);
  return 0.5f + 0.5f * (tri + (sq - tri) * ((shape - 0.5f) * 2.0f));
}

inline std::uint32_t hash32(std::uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
  return x;
}

inline void hsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
  h = fract(h) * 6.0f;
  const int i = static_cast<int>(h);
  const float f = h - i;
  const float p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
  switch (i) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
  }
}

// A hue turn as a matrix (round the grey axis), for feedback and echoes.
struct HueTurn {
  float m[9];
  explicit HueTurn(float turns) {
    const float a = static_cast<float>(kTau) * turns;
    const float c = std::cos(a), s = std::sin(a), k = 1.0f / 3.0f, q = std::sqrt(k);
    m[0] = c + (1 - c) * k;       m[1] = k * (1 - c) - q * s; m[2] = k * (1 - c) + q * s;
    m[3] = k * (1 - c) + q * s;   m[4] = c + k * (1 - c);     m[5] = k * (1 - c) - q * s;
    m[6] = k * (1 - c) - q * s;   m[7] = k * (1 - c) + q * s; m[8] = c + k * (1 - c);
  }
  void apply(float& r, float& g, float& b) const {
    const float R = m[0] * r + m[1] * g + m[2] * b;
    const float G = m[3] * r + m[4] * g + m[5] * b;
    const float B = m[6] * r + m[7] * g + m[8] * b;
    r = R; g = G; b = B;
  }
};

inline void foldKaleido(float& u, float& v, float n) {
  if (n < 1.0f) return;
  const float seg = static_cast<float>(kTau) / n;
  const float r = std::sqrt(u * u + v * v);
  float a = std::atan2(v, u);
  a = a - seg * std::floor(a / seg);
  if (a > seg * 0.5f) a = seg - a;
  u = r * std::cos(a);
  v = r * std::sin(a);
}

// ---------------------------------------------------------------------------
// The frame.
// ---------------------------------------------------------------------------
// The per-frame numbers every pixel reads: the recipe with the operator's
// controls and the sound already applied, and the integrated phases.
struct Frame {
  Recipe r;
  float asp = 1.0f;
  float reach = 1.0f;     // sqrt(asp^2 + 1) + 0.05: beyond the corners, where a fold or mirror line starts
  float phA = 0, phB = 0, wob = 0, twi = 0, spinA = 0, cyc = 0, orb = 0;
  // The same for every pixel of the frame, so worked out once for it (in
  // render, by the very calls signalAt made for each pixel before).
  float spinCos = 1, spinSin = 0;       // cos and sin of spinA
  float twistSway = 0;                  // sin(twi)
  float orbitU = 0, orbitV = 0;         // sin(orb), sin(orb x 1.37 + 1)
  float colourTurn = 0;
  float audio = 0;
  float zoom = 1;
  float spriteFrame = 0;
  // ON THE WAY BETWEEN TWO MACHINES (James 12-17: "some of the morphing could
  // be morphier"). Each is exactly its resting value AT a machine, so no
  // machine looks any different on arrival; only the journey changes.
  // How far an overlay has grown: the mixed amount over the larger of the two
  // machines' amounts. 1 at a machine that has it; the beam and the figure
  // grow out of a point and the sprites appear cell by cell, rather than
  // fading in at full size over the picture.
  float beamGrow = 1, figureGrow = 1, spriteGrow = 1;
  float spriteFull = 0;   // the sprites' amount at the machine that has them
  // 0 at a machine, 1 halfway: a liquid warp that carries one picture into
  // the next instead of laying one over the other.
  float between = 0;
  // THE JOURNEY'S OWN FLOW (James 12-17: "more liquid/fluid and random"):
  // four drifting waves -- direction (cos, sin), size, speed, phase, strength
  // -- and a swirl's centre, seeded from the two machines travelled between, so
  // every journey pours differently and the same journey the same way.
  float flowWave[4][6] = {};
  float flowCentreU = 0, flowCentreV = 0, flowTurn = 1;
  float flowClock = 0;
};

// The signal before the scan lines: deflection, oscillators, mixer, figure,
// keyer. Also gives the sprite's hue offset. kSprites false is the signal
// under a sprite (the chain without its sprite stage); keeping that a
// separate instance keeps this function out of its own call, so the compiler
// can put it inline in the per-pixel loops.
template <bool kSprites = true>
inline float signalAt(const Frame& F, float u, float v, float& hueOff) {
  const Recipe& r = F.r;
  hueOff = 0.0f;
  // Turn, fold, mirror.
  if (F.spinA != 0.0f) {
    const float c = F.spinCos, s = F.spinSin;
    const float x = u * c - v * s, y = u * s + v * c;
    u = x; v = y;
  }
  // Between two fold counts the ANGLES blend at the same radius, and below
  // one fold the fold line sweeps in from beyond the edge. Blending the folded
  // COORDINATES crushed part of the plane onto a line on the way (a slab of
  // streaks halfway into Chromaton 14 and Videomancer). At whole numbers both
  // are exactly foldKaleido.
  if (r.kaleido >= 1.0f) {
    const float lo = std::floor(r.kaleido), w = r.kaleido - lo;
    if (w > 1e-4f) {
      auto folded = [](float a, float n) {
        const float seg = static_cast<float>(kTau) / n;
        a = a - seg * std::floor(a / seg);
        return a > seg * 0.5f ? seg - a : a;
      };
      const float rad = std::sqrt(u * u + v * v), a0 = std::atan2(v, u);
      const float a1 = folded(a0, lo), a2 = folded(a0, lo + 1.0f);
      const float a = a1 + (a2 - a1) * w;
      u = rad * std::cos(a);
      v = rad * std::sin(a);
    } else {
      foldKaleido(u, v, lo);
    }
  } else if (r.kaleido > 0.0f) {
    // One fold is a mirror across the horizontal axis (v -> |v|).
    const float edge = F.reach * (1.0f - r.kaleido);
    if (v < -edge) v = -2.0f * edge - v;
  }
  // THE MIRROR LINE SWEEPS IN from beyond the edge to the centre. A blend of
  // u and |u| crushed every point of the left half onto the centre line at
  // 0.5: a slab of horizontal streaks with a hard edge, halfway between a
  // mirrored machine and one that is not. At 0 and 1 this is exactly the old
  // mirror (identity, |u|).
  {
    const float reach = F.reach;
    if (r.mirrorX > 0.0f) {
      const float edge = reach * (1.0f - std::min(1.0f, r.mirrorX));
      if (u < -edge) u = -2.0f * edge - u;
    }
    if (r.mirrorY > 0.0f) {
      const float edge = reach * (1.0f - std::min(1.0f, r.mirrorY));
      if (v < -edge) v = -2.0f * edge - v;
    }
  }
  // On the way between two machines, the picture melts from one into the
  // next: a swirl and a slow ripple, strongest halfway, none at a machine.
  if (F.between > 0.0f) {
    const float k = F.between;
    // A swirl around the journey's own centre, turning its own way...
    const float du = u - F.flowCentreU, dv = v - F.flowCentreV;
    const float ang = F.flowTurn * k * 1.1f * std::exp(-(du * du + dv * dv) * 0.5f);
    const float ca = std::cos(ang), sa = std::sin(ang);
    u = F.flowCentreU + du * ca - dv * sa;
    v = F.flowCentreV + du * sa + dv * ca;
    // ...then the picture poured along four drifting waves, twice over, each
    // pass bending the next: liquid, not a fixed ripple. Each wave pushes
    // ACROSS its own direction, so the flow folds rather than squeezes.
    for (int pass = 0; pass < 2; ++pass) {
      for (const auto& w : F.flowWave) {
        const float along = u * w[0] + v * w[1];
        const float push = k * w[5] * std::sin(along * w[2] + F.flowClock * w[3] + w[4] + pass * 1.7f);
        u += -w[1] * push;
        v += w[0] * push;
      }
    }
  }
  // Deflection: the magnet, the twist, the bend, the zoom.
  u += r.wobble * std::sin(v * r.wobbleFreq * 3.14159f + F.wob);
  // The twist turns each line round the upright axis by an angle that grows
  // down the screen and rocks with time. The ANGLE scales with the twist, so
  // a machine without one is not squashed: cos(phase) on its own made the
  // last moment before arriving somewhere a different picture from the
  // arrival (a 0.28 jump in one frame, measured).
  if (r.twist != 0.0f) u *= std::cos(r.twist * (v * 2.0f + 0.8f * F.twistSway));
  v += r.bend * (u * u - 0.3f);
  u *= F.zoom;
  v *= F.zoom;
  const float rad = std::sqrt(u * u + v * v);
  // Oscillators.
  const float b = waveOf(r.fB * (r.hB * u + r.vB * v + r.rB * rad) + F.phB, r.shapeB);
  const float a = waveOf(r.fA * (r.hA * u + r.vA * v + r.rA * rad) + F.phA + r.fm * (b - 0.5f), r.shapeA);
  // Mixer.
  const float total = r.sum + r.diff + r.mul + r.logic;
  float s;
  if (total < 1e-4f) {
    s = a;
  } else {
    float acc = r.sum * (a + b) * 0.5f + r.diff * std::fabs(a - b) * 1.6f + r.mul * a * b * 1.8f;
    if (r.logic > 0.0f) {
      const int qa = static_cast<int>(a * 15.99f), qb = static_cast<int>(b * 15.99f);
      acc += r.logic * static_cast<float>(qa ^ qb) / 15.0f;
    }
    s = acc / total;
  }
  // The figure: a disc or polygon of light, its edge glowing.
  if (r.figure > 0.0f) {
    // It wanders on a slow Lissajous path, so the frame store has a trail
    // to show.
    const float fu = u - r.orbit * F.orbitU, fv = v - r.orbit * 0.6f * F.orbitV;
    const float frad = std::sqrt(fu * fu + fv * fv);
    // THE SHAPE MORPHS, NOT SNAPS (12-20): a disc below 3 sides, a polygon
    // from 3. On the way between a disc and a triangle the sides crossed 3 in
    // one frame and the figure jumped from one to the other, and between whole
    // numbers of sides the polygon's segments did not meet (James: "a weird
    // skip/jump" around 22 s). Now the disc turns into the triangle as the
    // sides go from 0 to 3, and n sides turns into n + 1 between them; at a
    // whole number it is exactly the shape it always was.
    const float size = r.figureSize * F.figureGrow;
    const float sides = std::max(0.0f, r.figureSides);
    const float ang0 = std::atan2(fv, fu) + 1.5708f;
    auto polygon = [&](float n) {
      const float seg = static_cast<float>(kTau) / n;
      const float ang = ang0 - seg * std::floor(ang0 / seg) - seg * 0.5f;
      return frad * std::cos(ang) / std::cos(seg * 0.5f) - size;
    };
    float d;
    if (sides >= 3.0f) {
      const float lo = std::floor(sides), t = sides - lo;
      const float fewer = polygon(lo);
      d = t > 0.0f ? fewer + (polygon(lo + 1.0f) - fewer) * t : fewer;
    } else {
      const float disc = frad - size;
      d = sides > 0.0f ? disc + (polygon(3.0f) - disc) * (sides / 3.0f) : disc;
    }
    const float core = std::clamp(0.5f - d * 25.0f, 0.0f, 1.0f);
    const float halo = std::exp(-std::fabs(d) * 9.0f) * 0.55f;
    const float f = std::clamp(core * (0.55f + 0.45f * s) + halo, 0.0f, 1.0f);
    s = s + (f - s) * r.figure;
  }
  // The keyer.
  if (r.key > 0.0f) {
    const float soft = std::max(0.005f, r.keySoft);
    const float k = std::clamp((s - (r.keyLevel - soft)) / (2.0f * soft), 0.0f, 1.0f);
    const float kk = k * k * (3.0f - 2.0f * k);
    s = s + (kk - s) * r.key;
  }
  // Sprites: 8x8 left-right symmetric pixel figures, chosen by the cell's
  // hash, shown where the signal under the cell is bright, two frames each.
  if (kSprites && r.sprites > 0.0f) {
    const float cell = 2.0f / std::max(2.0f, r.spriteGrid);
    const float gx = (u + F.asp) / cell, gy = (v + 1.0f) / cell;
    const float cx = std::floor(gx), cy = std::floor(gy);
    const int px = std::clamp(static_cast<int>((gx - cx) * 10.0f) - 1, -1, 8);
    const int py = std::clamp(static_cast<int>((gy - cy) * 10.0f) - 1, -1, 8);
    const std::uint32_t hc = hash32(static_cast<std::uint32_t>(static_cast<int>(cx) * 7919 + static_cast<int>(cy) * 104729 + 13));
    // Two frames: the second changes some rows of the first, as a sprite's
    // walk does.
    const std::uint32_t bits = hash32(hc) & 0x7ffffffeU;
    const std::uint32_t frameBits = (static_cast<int>(F.spriteFrame) & 1) ? bits ^ (hash32(hc + 7) & 0x00ff0ff0U) : bits;
    float val = 0.0f;
    if (px >= 0 && px < 8 && py >= 0 && py < 8) {
      const int col = px < 4 ? px : 7 - px;
      if ((frameBits >> (py * 4 + col)) & 1U) {
        float dummy;
        const float under = signalAt<false>(F, (cx + 0.5f) * cell - F.asp, (cy + 0.5f) * cell - 1.0f, dummy);
        val = under > 0.42f ? 0.55f + 0.45f * under : 0.0f;
      }
    }
    // Each cell arrives on its own, at its own moment of the journey.
    const float due = static_cast<float>(hash32(hc + 3) & 0xffffU) / 65535.0f * 0.9f;
    const float here = std::clamp((F.spriteGrow - due) * 10.0f, 0.0f, 1.0f) * F.spriteFull;
    hueOff = static_cast<float>(hc % 7) / 7.0f * here;
    s = s + (val - s) * here;
  }
  return std::clamp(s, 0.0f, 1.0f);
}

// Plot the beam: a Lissajous figure, a waveform trace, or between.
template <typename Par>
inline void drawBeam(State& st, const Frame& F, const Audio& audio, Par&& par) {
  const int W = st.iw, H = st.ih;
  const Recipe& r = F.r;
  // Without a beam the buffer is not read (the frame tests the same amount).
  if (r.beam <= 0.001f) return;
  std::fill(st.beamBuf.begin(), st.beamBuf.end(), 0.0f);
  const int M = 3000;
  const float ph = static_cast<float>(st.beamPh);
  const float amp = 0.55f + 0.6f * F.audio;
  for (int i = 0; i < M; ++i) {
    const float t = static_cast<float>(i) / (M - 1);
    const float lx = std::sin(static_cast<float>(kTau) * (r.beamA * t) + ph) * 0.92f;
    const float ly = std::sin(static_cast<float>(kTau) * (r.beamB * t) + ph * 1.3f + 0.5f) * 0.88f;
    float sy;
    if (audio.wave && audio.count > 1) {
      const float at = t * (audio.count - 1);
      const int i0 = static_cast<int>(at);
      const int i1 = std::min(audio.count - 1, i0 + 1);
      sy = (audio.wave[i0] + (audio.wave[i1] - audio.wave[i0]) * (at - i0)) * 1.6f;
    } else {
      // No samples: a trace of the oscillators, opened up by the level.
      sy = (std::sin(static_cast<float>(kTau) * (t * r.beamA * 2.0f) + ph * 3.0f) * 0.5f +
            std::sin(static_cast<float>(kTau) * (t * r.beamB * 5.0f) - ph * 2.0f) * 0.25f) * amp;
    }
    const float sx = (t * 2.0f - 1.0f) * 0.96f;
    // Grown from the centre on the way to a machine with a beam (1 there).
    const float grow = std::sqrt(F.beamGrow);
    const float x = (lx + (sx - lx) * r.scope) * grow;
    const float y = (ly + (std::clamp(sy, -0.95f, 0.95f) - ly) * r.scope) * grow;
    // x and y are in half-heights from the centre, so a circle stays round.
    const float px = W * 0.5f + x * H * 0.5f;
    const float py = H * 0.5f - y * H * 0.5f;
    const int x0 = static_cast<int>(std::floor(px)), y0 = static_cast<int>(std::floor(py));
    const float wx = px - x0, wy = py - y0;
    auto put = [&](int xx, int yy, float wgt) {
      if (xx >= 0 && yy >= 0 && xx < W && yy < H) st.beamBuf[static_cast<std::size_t>(yy) * W + xx] += wgt;
    };
    const float e = 0.9f * (360.0f / H);
    put(x0, y0, (1 - wx) * (1 - wy) * e);
    put(x0 + 1, y0, wx * (1 - wy) * e);
    put(x0, y0 + 1, (1 - wx) * wy * e);
    put(x0 + 1, y0 + 1, wx * wy * e);
  }
  // Soften it once, so the line has a little width at every size.
  st.tmp.assign(st.beamBuf.size(), 0.0f);
  par(H, W * 9, [&](int y0, int y1) {
  for (int y = y0; y < y1; ++y) {
    for (int x = 0; x < W; ++x) {
      float acc = 0, n = 0;
      for (int dy = -1; dy <= 1; ++dy) {
        const int yy = y + dy;
        if (yy < 0 || yy >= H) continue;
        for (int dx = -1; dx <= 1; ++dx) {
          const int xx = x + dx;
          if (xx < 0 || xx >= W) continue;
          const float k = (dx == 0 && dy == 0) ? 4.0f : ((dx == 0 || dy == 0) ? 2.0f : 1.0f);
          acc += st.beamBuf[static_cast<std::size_t>(yy) * W + xx] * k;
          n += k;
        }
      }
      st.tmp[static_cast<std::size_t>(y) * W + x] = acc / std::max(1.0f, n) * 2.2f;
    }
  }
  });
  st.beamBuf.swap(st.tmp);
}

template <typename Par>
inline void boxBlurRgb(std::vector<float>& img, std::vector<float>& tmp, int W, int H, int rad, Par&& par) {
  if (rad < 1) return;
  tmp.resize(img.size());
  const float inv = 1.0f / (2 * rad + 1);
  par(H, W * 6, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      const float* row = img.data() + static_cast<std::size_t>(y) * W * 3;
      float* out = tmp.data() + static_cast<std::size_t>(y) * W * 3;
      // The three channels' running sums move along the row together, each
      // the same sum in the same order as one channel at a time; only the
      // two ends need the edge clamped.
      float acc[3] = {0, 0, 0};
      for (int k = -rad; k <= rad; ++k) {
        const float* p = row + std::clamp(k, 0, W - 1) * 3;
        for (int c = 0; c < 3; ++c) acc[c] += p[c];
      }
      const int midLo = std::min(W, rad), midHi = std::max(midLo, W - rad - 1);
      auto step = [&](int x, int addAt, int subAt) {
        const float* a = row + addAt * 3;
        const float* s = row + subAt * 3;
        float* o = out + x * 3;
        for (int c = 0; c < 3; ++c) {
          o[c] = acc[c] * inv;
          acc[c] += a[c] - s[c];
        }
      };
      int x = 0;
      for (; x < midLo; ++x) step(x, std::min(W - 1, x + rad + 1), std::max(0, x - rad));
      for (; x < midHi; ++x) step(x, x + rad + 1, x - rad);
      for (; x < W; ++x) step(x, std::min(W - 1, x + rad + 1), std::max(0, x - rad));
    }
  });
  // Columns, in bands of columns (the helper splits by its first number).
  // Every column of the band runs down the picture together, a row at a
  // time, each with its own running sum: the same sums in the same order as
  // one column at a time, but reading memory along the rows instead of a
  // whole row apart at every step (that was most of the glow's time).
  par(W, H * 6, [&](int x0, int x1) {
    const std::size_t n = static_cast<std::size_t>(x1 - x0) * 3;
    std::vector<float> acc(n, 0.0f);
    for (int k = -rad; k <= rad; ++k) {
      const float* src = tmp.data() + (static_cast<std::size_t>(std::clamp(k, 0, H - 1)) * W + x0) * 3;
      for (std::size_t i = 0; i < n; ++i) acc[i] += src[i];
    }
    for (int y = 0; y < H; ++y) {
      float* dst = img.data() + (static_cast<std::size_t>(y) * W + x0) * 3;
      const float* add = tmp.data() + (static_cast<std::size_t>(std::min(H - 1, y + rad + 1)) * W + x0) * 3;
      const float* sub = tmp.data() + (static_cast<std::size_t>(std::max(0, y - rad)) * W + x0) * 3;
      for (std::size_t i = 0; i < n; ++i) {
        dst[i] = acc[i] * inv;
        acc[i] += add[i] - sub[i];
      }
    }
  });
}

// ---------------------------------------------------------------------------
// ONE MOMENT, WITHOUT ITS PIXELS. stepFrame moves the tunnel on and works out
// every number the frame's pixels read; render (the CPU) and the graphics
// card's plan (MediaEngine::planGpuSource) both start from it, so the two
// travel, swing and listen the same way.
// ---------------------------------------------------------------------------
struct Step {
  Where where;
  Frame F;
  double dt = 0.0;
  bool reset = false;        // start the picture afresh (a jump in time, the first frame)
  int IW = 0, IH = 0;        // the internal raster
  float fbAmount = 0.0f;
  float brightK = 1.0f;
};

inline Step stepFrame(State& st, const Controls& c, double animTime, const Audio& audio, int outW, int outH) {
  Step out;
  // The time step. A jump back or a long gap (a restart, a scrub) starts
  // clean rather than integrating a minute in one frame.
  double dt = animTime - st.lastTime;
  bool reset = !st.started;
  if (!st.started || dt < -0.25 || dt > 2.0) { dt = 1.0 / 60.0; reset = true; }
  dt = std::clamp(dt, 0.0, 0.1);
  st.lastTime = animTime;

  // Where in time, and the recipe there.
  const Where where = advance(st, c, dt);
  out.where = where;
  st.started = true;
  const auto& list = stations();
  Frame& F = out.F;
  // Each machine with its own controls applied, before the two are mixed, so
  // a journey blends one machine's settings into the next's.
  Recipe tweakA, tweakB;
  const Recipe* pa = &list[static_cast<std::size_t>(where.a)].r;
  const Recipe* pb = &list[static_cast<std::size_t>(where.b)].r;
  if (c.tweak) {
    tweakA = tweakedRecipe(*pa, c.tweak + static_cast<std::ptrdiff_t>(where.a) * kTweakStride);
    tweakB = tweakedRecipe(*pb, c.tweak + static_cast<std::ptrdiff_t>(where.b) * kTweakStride);
    pa = &tweakA;
    pb = &tweakB;
  }
  const Recipe& ra = *pa;
  const Recipe& rb = *pb;
  F.r = mixRecipes(ra, rb, static_cast<float>(where.w));
  Recipe& r = F.r;
  // The journey (Frame::between and the grows): resting values at a machine.
  {
    const float w = static_cast<float>(std::clamp(where.w, 0.0, 1.0));
    F.between = where.a == where.b ? 0.0f : 4.0f * w * (1.0f - w);
    // The journey's flow: its own each time the picture sets off between
    // two machines (James 12-19: "more randomized, particularly direction"),
    // drawn while it is still at a machine, where the flow has no strength.
    {
      // (Turning back along the same two, there and back, is a journey too.)
      if (where.a != st.legA || where.b != st.legB || st.journeyDir != st.legDir) {
        st.dice ^= st.dice << 13; st.dice ^= st.dice >> 17; st.dice ^= st.dice << 5;
        st.legSeed = st.dice;
        st.legA = where.a;
        st.legB = where.b;
        st.legDir = st.journeyDir;
      }
      std::uint32_t seed = st.legSeed | 1U;
      auto next01 = [&seed]() {
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        return static_cast<float>(seed % 100000u) / 100000.0f;
      };
      for (int i = 0; i < 8; ++i) next01();
      for (auto& wave : F.flowWave) {
        const float dir = next01() * static_cast<float>(kTau);
        wave[0] = std::cos(dir);
        wave[1] = std::sin(dir);
        wave[2] = 1.3f + next01() * 2.6f;              // size: broad folds to finer ripples
        // Drift, either way, in hundredths: the clock wraps at 100 x 2 pi s,
        // where every wave has then turned a whole number of times.
        wave[3] = std::round((next01() - 0.5f) * 320.0f) / 100.0f;
        wave[4] = next01() * static_cast<float>(kTau);
        wave[5] = 0.06f + next01() * 0.08f;            // strength
      }
      F.flowCentreU = (next01() - 0.5f) * 1.2f;
      F.flowCentreV = (next01() - 0.5f) * 0.8f;
      F.flowTurn = next01() < 0.5f ? -1.0f : 1.0f;
    }
    F.flowClock = static_cast<float>(std::fmod(animTime, 100.0 * kTau));
    // How grown the beam, the figure and the sprites are. Parked at a
    // machine each has its size as built: the amount there over the larger
    // of that machine's and the next one's (the last machine: the one before),
    // worked out from that pair exactly as when parked.
    const int last = static_cast<int>(list.size()) - 1;
    auto atRest = [&](int s, float Recipe::*f) {
      const int p = std::min(s, std::max(0, last - 1));
      const float x = list[static_cast<std::size_t>(p)].r.*f;
      const float y = list[static_cast<std::size_t>(std::min(last, p + 1))].r.*f;
      const float there = x + (y - x) * (s > p ? 1.0f : 0.0f);
      const float most = std::max(x, y);
      return most > 1e-4f ? std::clamp(there / most, 0.0f, 1.0f) : 1.0f;
    };
    // Between two machines it runs from the one's size to the other's. It
    // was the amount over the larger of the two it was between, which jumped
    // where a journey left a machine by another pair than it came by: at
    // Waveblitter the trace arrived from VIDIUM at half the size it set off
    // with towards Chromascope (James 12-20: "a weird jump cut"). Now what it
    // is measured against glides from the one machine's to the other's; a
    // machine without it takes the other's, so it still grows from the centre.
    auto grow = [&](float Recipe::*f) {
      const float x = ra.*f, y = rb.*f;
      const bool hasX = x > 1e-4f, hasY = y > 1e-4f;
      if (!hasX && !hasY) return 1.0f;
      const float gx = hasX ? atRest(where.a, f) : 0.0f;
      const float gy = hasY ? atRest(where.b, f) : 0.0f;
      if (w <= 0.0f && hasX) return gx;
      if (w >= 1.0f && hasY) return gy;
      const float dx = hasX ? x / gx : y / gy;
      const float dy = hasY ? y / gy : dx;
      return std::clamp(r.*f / (dx + (dy - dx) * w), 0.0f, 1.0f);
    };
    F.beamGrow = grow(&Recipe::beam);
    F.figureGrow = std::sqrt(grow(&Recipe::figure));
    F.spriteGrow = grow(&Recipe::sprites);
    F.spriteFull = std::max(ra.sprites, rb.sprites);
  }

  // The sound, smoothed a little so a beat swells rather than flickers.
  const float lvl = static_cast<float>(std::clamp(audio.level, 0.0, 1.0));
  st.audioSmooth += (lvl - st.audioSmooth) * static_cast<float>(1.0 - std::exp(-dt / 0.06));
  F.audio = st.audioSmooth * r.audio * static_cast<float>(std::clamp(c.listens, 0.0, 1.0) * 2.0);

  // The operator's hand on every machine.
  const double speed = std::pow(2.0, (std::clamp(c.speed, 0.0, 1.0) - 0.5) * 4.0);   // 0.25x - 4x
  const double sdt = dt * speed;
  st.phA += r.driftA * sdt * (1.0 + F.audio * 1.5);
  st.phB += r.driftB * sdt;
  st.wob += r.wobbleRate * kTau * sdt;
  st.twi += r.twistRate * kTau * sdt;
  st.spinA += r.spin * kTau * sdt;
  st.cyc += r.hueCycle * sdt;
  st.beamPh += r.beamRate * kTau * sdt;
  st.orb += r.orbitRate * kTau * sdt;
  st.frameNo += 1;
  auto wrap = [](double& p, double m) { p = std::fmod(p, m); };
  wrap(st.phA, 4096.0); wrap(st.phB, 4096.0); wrap(st.wob, 4096.0 * kTau); wrap(st.twi, 4096.0 * kTau);
  // The orbit is also read at 1.37x and the beam at 1.3x: wrapped at 4096
  // turns those jumped by part of a turn (a one-frame skip every few hours).
  // At 4000 turns every multiple lands on a whole turn (5480, 5200).
  wrap(st.spinA, kTau); wrap(st.cyc, 1.0); wrap(st.beamPh, 4000.0 * kTau); wrap(st.orb, 4000.0 * kTau);
  F.phA = static_cast<float>(st.phA);
  F.phB = static_cast<float>(st.phB);
  F.wob = static_cast<float>(st.wob);
  F.twi = static_cast<float>(st.twi);
  F.spinA = static_cast<float>(st.spinA);
  F.cyc = static_cast<float>(st.cyc);
  F.orb = static_cast<float>(st.orb);
  F.spinCos = std::cos(F.spinA);
  F.spinSin = std::sin(F.spinA);
  F.twistSway = std::sin(F.twi);
  F.orbitU = std::sin(F.orb);
  F.orbitV = std::sin(F.orb * 1.37f + 1.0f);
  F.colourTurn = static_cast<float>(c.colour);
  F.spriteFrame = static_cast<float>(std::floor(animTime * speed * 1.6));
  const double scaleK = std::pow(2.0, (0.5 - std::clamp(c.scale, 0.0, 1.0)) * 2.0);   // 0.5x - 2x
  F.zoom = static_cast<float>(r.zoom * scaleK) * (1.0f - 0.18f * F.audio);
  const float fbAmount = std::clamp(r.fb * static_cast<float>(c.feedback <= 0.5 ? c.feedback * 2.0 : 1.0 + (c.feedback - 0.5) * 1.2), 0.0f, 0.96f);
  const float brightK = static_cast<float>(0.35 + std::clamp(c.bright, 0.0, 1.0) * 1.3);

  // The internal raster.
  const int detail = std::clamp(c.detail, 0, 2);
  // Never more rows than the picture it feeds (a row picture is 180 high).
  const int IH = std::min(detail == 0 ? 240 : (detail == 1 ? 360 : 540), std::max(90, outH));
  const int IW = std::max(16, static_cast<int>(std::lround(static_cast<double>(IH) * outW / outH)));
  F.asp = static_cast<float>(IW) / IH;
  F.reach = std::sqrt(F.asp * F.asp + 1.0f) + 0.05f;
  out.dt = dt;
  out.reset = reset;
  out.IW = IW;
  out.IH = IH;
  out.fbAmount = fbAmount;
  out.brightK = brightK;
  return out;
}

// The rest of the frame's own numbers: the feedback's turn and zoom, the scan
// lines, the echoes, the beam's colour, the blocks and the snow.
struct Numbers {
  float fzc = 1, fzs = 0;
  HueTurn fbTurn {0.0f};
  float lineDy = 0.5f, lineHalf = 0.1f;
  int lineRows = 0;
  int gap = 1;
  // THE ECHOES' DELAY IN FRAMES, NOT ROUNDED (12-20): on the way between two
  // machines with different gaps, a rounded gap stepped from 5 frames to 4 in
  // one frame and every echo jumped (James: "the transition and morph around
  // 22 to 24 seconds had a weird skip/jump"). Each echo now reads the two
  // stored frames either side of its delay and mixes them, so the echoes
  // slide in as smoothly as the rest of the journey.
  float gapF = 1.0f;
  HueTurn echoTurns[3] = {HueTurn {0.0f}, HueTurn {0.0f}, HueTurn {0.0f}};
  float beamR = 0, beamG = 0, beamB = 0;
  float blockF = 1, b0 = 1, b1 = 2, bw = 0, blockMix = 0;
  float noiseK = 0;
};

// Which stored frames echo k reads (0, 1, 2: a delay of 1, 2, 3 gaps):
// `first` the one at the delay rounded down, `second` the next older, `mix`
// how far toward it. -1 for one not stored yet. The store's slot being
// written (ringHead) is never one read, so the oldest kept is kRing - 1 back.
struct EchoSlots { int first = -1, second = -1; float mix = 0.0f; };
inline EchoSlots echoSlots(float gapF, int k, int ringHead, int ringFilled, int ring) {
  EchoSlots out;
  const float delay = std::clamp(gapF, 1.0f, 5.0f) * static_cast<float>(k + 1);
  const int back = static_cast<int>(std::floor(delay));
  if (back > ringFilled || back >= ring) return out;
  const int next = std::min({back + 1, ringFilled, ring - 1});
  out.first = ((ringHead - back) % ring + ring) % ring;
  out.second = ((ringHead - next) % ring + ring) % ring;
  out.mix = next > back ? delay - static_cast<float>(back) : 0.0f;
  return out;
}

inline Numbers numbersFor(const Step& sp) {
  Numbers n;
  const Recipe& r = sp.F.r;
  const double dt = sp.dt;
  const int IH = sp.IH;
  // Feedback's per-frame transform: zoom and turn per SECOND, taken per frame.
  const float fz = static_cast<float>(std::pow(static_cast<double>(r.fbZoom), dt));
  const float fr = static_cast<float>(r.fbRotate * dt * kTau / 360.0);
  n.fzc = std::cos(fr) / fz;
  n.fzs = std::sin(fr) / fz;
  n.fbTurn = HueTurn(r.fbHue * static_cast<float>(dt * 60.0));
  n.lineDy = 2.0f / std::max(4.0f, r.lineCount);
  // Never thinner than about a pixel of the raster, or lines break up.
  n.lineHalf = std::max(n.lineDy * std::max(0.08f, r.lineWidth) * 0.5f, 1.1f / IH);
  n.lineRows = static_cast<int>(std::ceil(2.0f / n.lineDy)) + 4;   // k from -1 to the last + 2
  // The echoes' delays and colours.
  n.gap = std::clamp(static_cast<int>(std::lround(r.echoGap)), 1, 5);
  n.gapF = std::clamp(r.echoGap, 1.0f, 5.0f);
  n.echoTurns[0] = HueTurn(r.echoHue);
  n.echoTurns[1] = HueTurn(r.echoHue * 2);
  n.echoTurns[2] = HueTurn(r.echoHue * 3);
  // The beam's own colour is one colour for the whole frame.
  if (r.beam > 0.001f) {
    hsvToRgb(r.hue + sp.F.colourTurn + r.hueSpread * 0.5f + sp.F.cyc, std::clamp(r.sat, 0.0f, 1.0f) * (1.0f - r.mono), 1.0f,
             n.beamR, n.beamG, n.beamB);
    if (r.mono > 0.0f) {
      n.beamR += (r.tintR - n.beamR) * r.mono; n.beamG += (r.tintG - n.beamG) * r.mono; n.beamB += (r.tintB - n.beamB) * r.mono;
    }
  }
  // Up to the output: bilinear, or blocks for the pixel look, faded between
  // the two block sizes either side so growing pixels never snap.
  n.blockF = 1.0f + r.pixel * r.pixel * 14.0f;
  n.b0 = std::floor(n.blockF);
  n.b1 = n.b0 + 1.0f;
  n.bw = n.blockF - n.b0;
  n.blockMix = std::clamp(r.pixel * 5.0f, 0.0f, 1.0f);
  n.noiseK = r.noise * 0.35f;
  return n;
}

// Block sizes are positive integers. Sample the centre of the block which
// contains the output pixel's rational centre, (2*x+1)*inSize/(2*outSize).
// Using exact integer division makes a pixel exactly on the block boundary
// belong to the next block on every CPU/GPU, rather than occasionally the
// preceding block due to a rounded float reciprocal or fused multiply-add.
// The half-block centre is intentionally truncated, as in the original scale.
constexpr int blockSampleCoordinate(int coordinate, int outSize, int inSize,
                                    int blockSize) {
  const std::uint64_t n = (2u * static_cast<std::uint64_t>(coordinate) + 1u) *
                         static_cast<std::uint64_t>(inSize);
  const std::uint64_t d = 2u * static_cast<std::uint64_t>(outSize) *
                         static_cast<std::uint64_t>(blockSize);
  const std::uint64_t centre = (n / d) * static_cast<std::uint64_t>(blockSize) +
                               static_cast<std::uint64_t>(blockSize / 2);
  return static_cast<int>(std::min(centre, static_cast<std::uint64_t>(inSize - 1)));
}

// Build one frame into `rgba` (outW x outH, RGBA8). `par(height, width, fn)`
// runs fn(firstRow, endRow) over bands, as detail::parallelRows does.
template <typename Par>
inline Where render(State& st, const Controls& c, double animTime, const Audio& audio, int outW, int outH,
                    std::uint8_t* rgba, Par&& par) {
  if (outW <= 0 || outH <= 0) return {};
  Step sp = stepFrame(st, c, animTime, audio, outW, outH);
  const Where where = sp.where;
  Frame& F = sp.F;
  const Recipe& r = F.r;
  bool reset = sp.reset;
  const int IW = sp.IW, IH = sp.IH;
  const float fbAmount = sp.fbAmount, brightK = sp.brightK;
  if (st.iw != IW || st.ih != IH) {
    st.iw = IW; st.ih = IH;
    const std::size_t n = static_cast<std::size_t>(IW) * IH;
    st.prev.assign(n * 3, 0.0f);
    st.cur.assign(n * 3, 0.0f);
    st.beamBuf.assign(n, 0.0f);
    st.ring.assign(n * 3 * State::kRing, 0);
    st.ringHead = 0;
    st.ringFilled = 0;
    reset = true;
  }
  if (reset) {
    std::fill(st.prev.begin(), st.prev.end(), 0.0f);
    st.ringFilled = 0;
  }
  st.now = r;

  drawBeam(st, F, audio, par);

  const Numbers nums = numbersFor(sp);
  const float fzc = nums.fzc, fzs = nums.fzs;
  const HueTurn& fbTurn = nums.fbTurn;
  const float lineDy = nums.lineDy;
  const float lineHalf = nums.lineHalf;
  // A scan line's signal depends only on its column, so each is worked out
  // once per column here rather than four times per pixel below (Videomancer
  // and Scanimate: about half their frame).
  const int lineRows = nums.lineRows;
  if (r.lines > 0.001f) {
    st.lineSig.resize(static_cast<std::size_t>(lineRows) * IW);
    par(lineRows, IW * 24, [&](int k0, int k1) {
      for (int k = k0; k < k1; ++k) {
        const float yk = 1.0f - ((k - 1) + 0.5f) * lineDy;
        float* row = st.lineSig.data() + static_cast<std::size_t>(k) * IW;
        for (int x = 0; x < IW; ++x) {
          float ho;
          row[x] = signalAt(F, ((x + 0.5f) * 2.0f / IH) - F.asp, yk, ho);
        }
      }
    });
  }

  // The echoes' delays and colours: each echo between the two stored frames
  // either side of its delay (echoSlots), mixed by how far between it is.
  const HueTurn* echoTurns = nums.echoTurns;
  const std::uint8_t* echoFrames[3] = {nullptr, nullptr, nullptr};
  const std::uint8_t* echoNext[3] = {nullptr, nullptr, nullptr};
  float echoMix[3] = {0.0f, 0.0f, 0.0f};
  if (r.echo > 0.001f) {
    for (int k = 0; k < 3; ++k) {
      const EchoSlots e = echoSlots(nums.gapF, k, st.ringHead, st.ringFilled, State::kRing);
      if (e.first < 0) continue;
      echoFrames[k] = st.ring.data() + static_cast<std::size_t>(e.first) * IW * IH * 3;
      echoNext[k] = st.ring.data() + static_cast<std::size_t>(e.second) * IW * IH * 3;
      echoMix[k] = e.mix;
    }
  }

  const float colourTurn = F.colourTurn;
  const float beamR = nums.beamR, beamG = nums.beamG, beamB = nums.beamB;
  std::uint8_t* const ringSlot = st.ring.data() + static_cast<std::size_t>(st.ringHead) * IW * IH * 3;
  par(IH, IW * 12, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      const float v = 1.0f - (y + 0.5f) * 2.0f / IH;
      for (int x = 0; x < IW; ++x) {
        const float u = ((x + 0.5f) * 2.0f / IH) - F.asp;
        float hueOff = 0.0f;
        float s = signalAt(F, u, v, hueOff);
        float sv = s * r.fill;
        // Scan lines lifted by what is under them.
        if (r.lines > 0.001f) {
          const int k0 = static_cast<int>(std::floor((1.0f - v) / lineDy));
          float best = 0.0f;
          for (int k = -1; k <= 2; ++k) {
            const int kk = std::clamp(k0 + k + 1, 0, lineRows - 1);
            const float yk = 1.0f - ((kk - 1) + 0.5f) * lineDy;
            const float sk = st.lineSig[static_cast<std::size_t>(kk) * IW + x];
            const float lifted = yk + r.lineLift * (sk - 0.3f) * 2.0f;
            const float d = (v - lifted) / lineHalf;
            best = std::max(best, (0.35f + 0.65f * sk) * std::exp(-d * d));
          }
          sv = sv + (best - sv) * r.lines;
        }
        // Quantise and colour.
        // A staircase with short ramps, not a hard floor: the logic unit makes
        // only sixteen values, so whole areas sit on one, and a hard step
        // sliding past it (the step count glides between machines) flipped the
        // whole area in one frame. The ramp is a quarter of a step.
        const float L = std::max(2.0f, r.levels);
        const float xs = sv * L;
        const float xi = std::floor(xs), xf = xs - xi;
        const float ramp = std::clamp((xf - 0.75f) / 0.25f, 0.0f, 1.0f);
        const float q = std::clamp((xi + ramp * ramp * (3.0f - 2.0f * ramp) + 0.5f) / L, 0.0f, 1.0f);
        const float sq = sv + (q - sv) * r.quant;
        // pow(x, 1) is x, and most machines leave the contrast at 1.
        const float base = std::clamp(sq, 0.0f, 1.0f);
        const float value = (r.contrast == 1.0f ? base : std::pow(base, r.contrast)) * r.gain;
        float R, G, B;
        hsvToRgb(r.hue + colourTurn + r.hueSpread * sq + F.cyc + hueOff, std::clamp(r.sat, 0.0f, 1.0f), value, R, G, B);
        if (r.mono > 0.0f) {
          const float lum = value;
          R += (r.tintR * lum - R) * r.mono;
          G += (r.tintG * lum - G) * r.mono;
          B += (r.tintB * lum - B) * r.mono;
        }
        // The beam, in its own colour.
        if (r.beam > 0.001f) {
          const float bv = std::min(1.5f, st.beamBuf[static_cast<std::size_t>(y) * IW + x]) * r.beam;
          if (bv > 0.0f) {
            R += beamR * bv; G += beamG * bv; B += beamB * bv;
          }
        }
        {
          // The frame store keeps this frame as it is now, before feedback
          // and the echoes. Its slot (the oldest) is never one an echo reads.
          std::uint8_t* d = ringSlot + (static_cast<std::size_t>(y) * IW + x) * 3;
          d[0] = static_cast<std::uint8_t>(std::clamp(R, 0.0f, 1.0f) * 255.0f + 0.5f);
          d[1] = static_cast<std::uint8_t>(std::clamp(G, 0.0f, 1.0f) * 255.0f + 0.5f);
          d[2] = static_cast<std::uint8_t>(std::clamp(B, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
        // Feedback: the last frame, turned, zoomed and tinted, screened under.
        if (fbAmount > 0.001f) {
          const float px = u * fzc - v * fzs, py = u * fzs + v * fzc;
          const float fx = (px + F.asp) * IH * 0.5f - 0.5f;
          const float fy = (1.0f - py) * IH * 0.5f - 0.5f;
          const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
          const float wx = fx - ix, wy = fy - iy;
          float pr = 0, pg = 0, pb = 0;
          auto tap = [&](int xx, int yy, float wgt) {
            xx = std::clamp(xx, 0, IW - 1);
            yy = std::clamp(yy, 0, IH - 1);
            const float* p = st.prev.data() + (static_cast<std::size_t>(yy) * IW + xx) * 3;
            pr += p[0] * wgt; pg += p[1] * wgt; pb += p[2] * wgt;
          };
          tap(ix, iy, (1 - wx) * (1 - wy));
          tap(ix + 1, iy, wx * (1 - wy));
          tap(ix, iy + 1, (1 - wx) * wy);
          tap(ix + 1, iy + 1, wx * wy);
          fbTurn.apply(pr, pg, pb);
          pr *= fbAmount; pg *= fbAmount; pb *= fbAmount;
          R = R + pr - R * pr; G = G + pg - G * pg; B = B + pb - B * pb;
        }
        // Echoes from the frame store.
        if (r.echo > 0.001f) {
          float fall = 0.62f * r.echo;
          for (int k = 0; k < 3; ++k) {
            if (!echoFrames[k]) break;
            const std::size_t at = (static_cast<std::size_t>(y) * IW + x) * 3;
            const std::uint8_t* e = echoFrames[k] + at;
            const std::uint8_t* e2 = echoNext[k] + at;
            const float t = echoMix[k];
            float er = (e[0] + (e2[0] - e[0]) * t) / 255.0f * fall, eg = (e[1] + (e2[1] - e[1]) * t) / 255.0f * fall,
                  eb = (e[2] + (e2[2] - e[2]) * t) / 255.0f * fall;
            echoTurns[k].apply(er, eg, eb);
            er = std::max(0.0f, er); eg = std::max(0.0f, eg); eb = std::max(0.0f, eb);
            R = R + er - R * er; G = G + eg - G * eg; B = B + eb - B * eb;
            fall *= 0.6f;
          }
        }
        float* out = st.cur.data() + (static_cast<std::size_t>(y) * IW + x) * 3;
        out[0] = std::clamp(R, 0.0f, 1.0f);
        out[1] = std::clamp(G, 0.0f, 1.0f);
        out[2] = std::clamp(B, 0.0f, 1.0f);
      }
    }
  });

  // Feedback keeps the picture BEFORE the glow and the output stage, as the
  // machines' loops took it. The frame store keeps it before feedback and
  // its own echoes too: an echo of an echo screened back each frame ran
  // away to white.
  st.prev = st.cur;
  st.ringHead = (st.ringHead + 1) % State::kRing;
  st.ringFilled = std::min(State::kRing - 1, st.ringFilled + 1);

  // Glow: the bright parts, blurred, screened back over.
  if (r.glow > 0.001f) {
    std::vector<float>& bright = st.tmp;
    bright.resize(st.cur.size());
    par(IH, IW * 3, [&](int y0, int y1) {
      for (std::size_t i = static_cast<std::size_t>(y0) * IW * 3; i < static_cast<std::size_t>(y1) * IW * 3; ++i) {
        bright[i] = std::max(0.0f, st.cur[i] - 0.25f) * 1.4f;
      }
    });
    const int rad = std::max(1, IH / 90);
    boxBlurRgb(bright, st.blurTmp, IW, IH, rad, par);
    boxBlurRgb(bright, st.blurTmp, IW, IH, rad * 2, par);
    par(IH, IW * 3, [&](int y0, int y1) {
      for (std::size_t i = static_cast<std::size_t>(y0) * IW * 3; i < static_cast<std::size_t>(y1) * IW * 3; ++i) {
        const float g = std::min(1.0f, bright[i] * r.glow * 1.6f);
        st.cur[i] = st.cur[i] + g - st.cur[i] * g;
      }
    });
  }

  // Composite: the colour smeared sideways and crawling into the brightness.
  if (r.composite > 0.001f) {
    const float cmp = r.composite;
    const int smear = 1 + static_cast<int>(cmp * 3.0f);
    const float crawlPhase = static_cast<float>(std::fmod(st.frameNo, 2.0)) * 3.14159f;
    par(IH, IW * 4, [&](int y0, int y1) {
      std::vector<float> iq(static_cast<std::size_t>(IW) * 3);
      for (int y = y0; y < y1; ++y) {
        float* row = st.cur.data() + static_cast<std::size_t>(y) * IW * 3;
        for (int x = 0; x < IW; ++x) {
          const float R = row[x * 3], G = row[x * 3 + 1], B = row[x * 3 + 2];
          iq[x * 3] = 0.299f * R + 0.587f * G + 0.114f * B;
          iq[x * 3 + 1] = 0.596f * R - 0.274f * G - 0.322f * B;
          iq[x * 3 + 2] = 0.211f * R - 0.523f * G + 0.312f * B;
        }
        for (int x = 0; x < IW; ++x) {
          float I = 0, Q = 0, n = 0;
          for (int k = -smear; k <= smear; ++k) {
            const int xx = std::clamp(x + k - smear / 2, 0, IW - 1);
            I += iq[xx * 3 + 1]; Q += iq[xx * 3 + 2]; n += 1;
          }
          I /= n; Q /= n;
          float Y = iq[x * 3];
          Y += cmp * 0.18f * (std::fabs(I) + std::fabs(Q)) * std::sin(1.5708f * (x + y) + crawlPhase);
          row[x * 3] = std::clamp(Y + 0.956f * I + 0.621f * Q, 0.0f, 1.0f);
          row[x * 3 + 1] = std::clamp(Y - 0.272f * I - 0.647f * Q, 0.0f, 1.0f);
          row[x * 3 + 2] = std::clamp(Y - 1.106f * I + 1.703f * Q, 0.0f, 1.0f);
        }
      }
    });
  }

  // Up to the output: bilinear, or blocks for the pixel look, faded between
  // the two block sizes either side so growing pixels never snap; then the
  // CRT's lines and the snow.
  const int b0 = static_cast<int>(nums.b0), b1 = static_cast<int>(nums.b1);
  const float bw = nums.bw;
  const float blockMix = nums.blockMix;
  const float sxK = static_cast<float>(IW) / outW, syK = static_cast<float>(IH) / outH;
  const float scanPeriod = std::max(2.0f, static_cast<float>(outH) / std::min(IH, 288));
  const std::uint32_t frameSeed = static_cast<std::uint32_t>(st.frameNo) * 0x9e3779b9U;
  const float noiseK = nums.noiseK;
  // Where each output column reads the raster depends only on the column, so
  // it is worked out once per frame here, not once per pixel below: the same
  // arithmetic, a sixth of the work of this stage. (At 1080p this stage, two
  // million pixels, was as long as drawing the raster itself.)
  st.colAt.resize(static_cast<std::size_t>(outW));
  for (int x = 0; x < outW; ++x) {
    Column& col = st.colAt[static_cast<std::size_t>(x)];
    const float sx = (x + 0.5f) * sxK - 0.5f;
    const int ix = std::clamp(static_cast<int>(std::floor(sx)), 0, IW - 1);
    col.i0 = ix * 3;
    col.i1 = std::min(IW - 1, ix + 1) * 3;
    col.w = std::clamp(sx - std::floor(sx), 0.0f, 1.0f);
    col.q0 = blockSampleCoordinate(x, outW, IW, b0) * 3;
    col.q1 = blockSampleCoordinate(x, outW, IW, b1) * 3;
  }
  const Column* cols = st.colAt.data();
  // The pixel look and the snow are decided once for the frame, so the loop
  // over two million pixels carries no test it does not need.
  auto scaleUp = [&](auto blocks, auto snow) {
    par(outH, outW, [&](int y0, int y1) {
      // Inside the band's own lambda: MSVC takes a constexpr local of the
      // outer one, read only in here, for an unused variable (C4189).
      constexpr bool kBlocks = decltype(blocks)::value, kSnow = decltype(snow)::value;
      // A raster row smoothed out to the output's width depends only on the
      // row, and about three output rows in a row read the same pair (1080
      // from 360), so each is made once and kept while it is still wanted:
      // the same sums, a third as many.
      const std::size_t rowLen = static_cast<std::size_t>(outW) * 3;
      std::vector<float> wideA(rowLen), wideB(rowLen);
      float* wideTop = wideA.data();
      float* wideBot = wideB.data();
      int topRow = -1, botRow = -1;
      auto widen = [&](int row, float* dst) {
        const float* src = st.cur.data() + static_cast<std::size_t>(row) * IW * 3;
        for (int x = 0; x < outW; ++x) {
          const Column& col = cols[x];
          const float wx = col.w;
          const float* a = src + col.i0;
          const float* b = src + col.i1;
          float* d = dst + static_cast<std::size_t>(x) * 3;
          for (int k = 0; k < 3; ++k) d[k] = a[k] + (b[k] - a[k]) * wx;
        }
      };
      for (int y = y0; y < y1; ++y) {
        const float sy = (y + 0.5f) * syK - 0.5f;
        const int iy = std::clamp(static_cast<int>(std::floor(sy)), 0, IH - 1);
        const int iy1 = std::min(IH - 1, iy + 1);
        const float wy = std::clamp(sy - std::floor(sy), 0.0f, 1.0f);
        const float scanK = 1.0f - r.scan * 0.55f * (0.5f - 0.5f * std::cos(static_cast<float>(kTau) * (y + 0.5f) / scanPeriod));
        const int qy0 = blockSampleCoordinate(y, outH, IH, b0);
        const int qy1 = blockSampleCoordinate(y, outH, IH, b1);
        if (iy != topRow) {
          if (iy == botRow) {
            std::swap(wideTop, wideBot);
            botRow = -1;
          } else {
            widen(iy, wideTop);
          }
          topRow = iy;
        }
        if (iy1 != botRow) {
          if (iy1 == topRow) std::memcpy(wideBot, wideTop, rowLen * sizeof(float));
          else widen(iy1, wideBot);
          botRow = iy1;
        }
        const float* rq0 = st.cur.data() + static_cast<std::size_t>(qy0) * IW * 3;
        const float* rq1 = st.cur.data() + static_cast<std::size_t>(qy1) * IW * 3;
        const std::uint32_t rowSeed = static_cast<std::uint32_t>(y * 8191);
        const float* top = wideTop;
        const float* bot = wideBot;
        std::uint8_t* out = rgba + static_cast<std::size_t>(y) * outW * 4;
        for (int x = 0; x < outW; ++x) {
          float px[3];
          for (int k = 0; k < 3; ++k) {
            const float t = top[x * 3 + k], b = bot[x * 3 + k];
            px[k] = t + (b - t) * wy;
          }
          if constexpr (kBlocks) {
            const Column& col = cols[x];
            const float* a = rq0 + col.q0;
            const float* b = rq1 + col.q1;
            for (int k = 0; k < 3; ++k) {
              const float blk = a[k] + (b[k] - a[k]) * bw;
              px[k] += (blk - px[k]) * blockMix;
            }
          }
          float nz = 0.0f;
          if constexpr (kSnow) {
            nz = (static_cast<float>(hash32((rowSeed + static_cast<std::uint32_t>(x)) ^ frameSeed) & 0xffff) / 65535.0f - 0.5f) * noiseK;
          }
          std::uint8_t pix[4];
          for (int k = 0; k < 3; ++k) {
            const float vv = (px[k] * scanK + nz) * brightK;
            pix[k] = static_cast<std::uint8_t>(std::clamp(vv, 0.0f, 1.0f) * 255.0f + 0.5f);
          }
          pix[3] = 255;
          std::memcpy(out + static_cast<std::size_t>(x) * 4, pix, 4);
        }
      }
    });
  };
  using Yes = std::true_type;
  using No = std::false_type;
  if (blockMix > 0.0f) {
    if (noiseK > 0.0f) scaleUp(Yes {}, Yes {}); else scaleUp(Yes {}, No {});
  } else {
    if (noiseK > 0.0f) scaleUp(No {}, Yes {}); else scaleUp(No {}, No {});
  }
  return where;
}

// ---------------------------------------------------------------------------
// FOR THE GRAPHICS CARD (gpu_effects.hlsl sutekh*Main, gpu_effects.metal line
// for line). The frame's numbers as 256 floats, in the layout the kernels
// read (SUTEKH_T_* below, and the same numbers in both shader files): the
// recipe first, in SUTEKH_RECIPE_FIELDS order, then the frame's own.
//
// Two phases the CPU keeps as large numbers are passed turned back into one
// turn (the wobble's, and each flow wave's), because a graphics card's sine
// of a number in the thousands is not the CPU's. That moves them by less
// than the float rounding the CPU itself has at those sizes.
// ---------------------------------------------------------------------------
constexpr int kCardRecipe = 0;      // 73 recipe fields
constexpr int kCardFrame = 80;      // asp, reach, phA, phB, wobble (one turn), spin, cyc, spin cos/sin,
                                    // twist sway, orbit u/v, colour turn, audio, zoom, sprite frame,
                                    // beam/figure/sprite grow, sprite full, between, flow centre u/v, turn
constexpr int kCardFlow = 104;      // 4 waves x 6: cos, sin, size, phase (one turn), 0, strength
constexpr int kCardPass = 128;      // fb amount, bright, fzc, fzs, fb turn (9), line dy, half, rows, gap,
                                    // echo turns (27), beam rgb, b0, b1, bw, block mix, noise, crawl, glow radius
constexpr int kCardRunner = 183;    // the runner's own: echo slots (3), ring head, raster w, h, beam on,
                                    // then (190) the echoes' next-older slots (3) and how far toward them (3)
constexpr int kCardGap = kCardPass + 16;   // the echoes' gap, unrounded (Numbers::gapF)

inline void packForCard(const Step& sp, const Numbers& n, const State& st, float* tab) {
  std::fill(tab, tab + 256, 0.0f);
  const Frame& F = sp.F;
  const Recipe& r = F.r;
  {
    int i = kCardRecipe;
#define SUTEKH_PACK(name, def, kind) tab[i++] = r.name;
    SUTEKH_RECIPE_FIELDS(SUTEKH_PACK)
#undef SUTEKH_PACK
  }
  const float frame[] = {F.asp, F.reach, F.phA, F.phB, static_cast<float>(std::fmod(st.wob, kTau)), F.spinA, F.cyc,
                         F.spinCos, F.spinSin, F.twistSway, F.orbitU, F.orbitV, F.colourTurn, F.audio, F.zoom,
                         F.spriteFrame, F.beamGrow, F.figureGrow, F.spriteGrow, F.spriteFull, F.between,
                         F.flowCentreU, F.flowCentreV, F.flowTurn};
  std::copy(std::begin(frame), std::end(frame), tab + kCardFrame);
  for (int w = 0; w < 4; ++w) {
    float* d = tab + kCardFlow + w * 6;
    const float* wave = F.flowWave[w];
    d[0] = wave[0];
    d[1] = wave[1];
    d[2] = wave[2];
    d[3] = static_cast<float>(std::fmod(static_cast<double>(F.flowClock) * wave[3] + wave[4], kTau));
    d[4] = 0.0f;
    d[5] = wave[5];
  }
  float* q = tab + kCardPass;
  *q++ = sp.fbAmount;
  *q++ = sp.brightK;
  *q++ = n.fzc;
  *q++ = n.fzs;
  for (float m : n.fbTurn.m) *q++ = m;
  *q++ = n.lineDy;
  *q++ = n.lineHalf;
  *q++ = static_cast<float>(n.lineRows);
  *q++ = n.gapF;   // the runner reads it here (gpu_effects.cpp sutekhPasses)
  for (const HueTurn& t : n.echoTurns) {
    for (float m : t.m) *q++ = m;
  }
  *q++ = n.beamR;
  *q++ = n.beamG;
  *q++ = n.beamB;
  *q++ = n.b0;
  *q++ = n.b1;
  *q++ = n.bw;
  *q++ = n.blockMix;
  *q++ = n.noiseK;
  *q++ = std::fmod(st.frameNo, 2.0) != 0.0 ? 3.14159f : 0.0f;   // the composite's crawl
  *q++ = static_cast<float>(std::max(1, sp.IH / 90));          // the glow's blur radius
}

// The noise's seed for this frame (Params.frame on the card).
inline std::uint32_t noiseSeed(const State& st) { return static_cast<std::uint32_t>(st.frameNo) * 0x9e3779b9U; }

}  // namespace deckboy::sutekh
