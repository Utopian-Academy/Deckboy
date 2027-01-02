// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// cue_effects_sampled.hpp -- the picture effects the processor draws, for an
// SDR picture and for an HDR one, from one piece of code.
//
// S is what a colour is held in. std::uint8_t is every SDR picture, and each
// line below then does the same arithmetic it always did, to the byte
// (tools/check_effect_bytes.py holds that). float is an HDR picture in DEEP
// BYTES, gpu_effects_deep.hpp's scale: 255 is SDR white (203 nits), highlights
// go on above it to 1351 (10000 nits), and a colour outside BT.709 goes a
// little below 0. Nothing is cut at white and nothing is rounded.
//
// Included by cue_effects.hpp, inside its namespace. AN EFFECT WRITTEN HERE IS
// WRITTEN ONCE: put<S>, carried<S> and the other helpers are the only places
// where the two kinds of picture differ.
// ============================================================================

#pragma once

namespace detail {

inline constexpr double kDeepPeak = 1400.0;   // 10000 nits is 1351
template <typename S>
inline constexpr bool kDeep = !std::is_same_v<S, std::uint8_t>;

// A result, held in S. `was`: the colour it comes from. Black is the floor,
// except for a colour outside BT.709 that already was below it.
template <typename S>
inline S put(double v, [[maybe_unused]] double was = 0.0) {
  if constexpr (kDeep<S>) {
    return static_cast<S>(std::clamp(v, std::min(was, 0.0), kDeepPeak));
  } else {
    return clamp8(v);
  }
}
// The same for a mix or an average of colours, which can't leave the range
// they were in.
template <typename S>
inline S carried(double v) {
  if constexpr (kDeep<S>) {
    return static_cast<S>(std::clamp(v, -kDeepPeak, kDeepPeak));
  } else {
    return clamp8(v);
  }
}
inline double negative(std::uint8_t v) { return 255 - v; }
inline double negative(float v) { return std::max(0.0, 255.0 - v); }
inline float upToWhite(std::uint8_t v) { return v; }
inline float upToWhite(float v) { return std::clamp(v, 0.0f, 255.0f); }
// The brighter of an echo and the live picture. An echo that has faded to
// nothing takes no colour away from the picture.
inline std::uint8_t lighter(std::uint8_t echo, std::uint8_t live) { return echo > live ? echo : live; }
inline float lighter(float echo, float live) { return echo > std::max(live, 0.0f) ? echo : live; }
inline std::uint8_t addLight(std::uint8_t v, double light) { return clamp8(v + light); }
inline float addLight(float v, double light) { return put<float>(v + light, v); }
// A light screened over a colour: on what is brighter than white already it
// adds nothing.
inline std::uint8_t screened(std::uint8_t v, double light) {
  return clamp8(255.0 - (255.0 - v) * (255.0 - light) / 255.0 + 0.5);
}
inline float screened(float v, double light) {
  return put<float>(v + light * std::max(0.0, 255.0 - v) / 255.0, v);
}
// Whole numbers in 256ths for bytes, plain ones for floats.
template <typename S>
using SumOf = std::conditional_t<kDeep<S>, float, int>;
inline int share256(int v, int q) { return (v * q) >> 8; }
inline float share256(float v, int q) { return v * static_cast<float>(q) / 256.0f; }
inline std::uint8_t toward256(std::uint8_t from, int to, int q) {
  return static_cast<std::uint8_t>(from + (((to - from) * q) >> 8));
}
inline float toward256(float from, float to, int q) { return from + share256(to - from, q); }
inline int lifted(std::uint8_t v, int lift) { return std::min(255, v + lift); }
inline float lifted(float v, int lift) { return std::max(v, std::min(255.0f, v + static_cast<float>(lift))); }
inline int litBy(std::uint8_t v, float gain) { return std::min(255, static_cast<int>(v * gain)); }
inline float litBy(float v, float gain) { return put<float>(v * gain, v); }
// How bright a pixel is, in whole steps, for finding what moved.
template <typename S>
using ShadeOf = std::conditional_t<kDeep<S>, std::uint16_t, std::uint8_t>;
template <typename Shade, typename S>
inline Shade shadeOf(S a, S b, S c) {
  if constexpr (kDeep<S>) {
    return static_cast<Shade>(std::clamp((a * 77.0f + b * 150.0f + c * 29.0f) / 256.0f, 0.0f, 1400.0f));
  } else {
    return static_cast<Shade>((a * 77 + b * 150 + c * 29) >> 8);
  }
}

// f(cell, value) for each of N cells: a table of its 256 answers for bytes, f
// itself for floats.
template <typename S, int N>
struct PerCell {
  S lut[N][256];
  template <typename Fn>
  explicit PerCell(const Fn& f) {
    for (int cell = 0; cell < N; ++cell) {
      for (int v = 0; v < 256; ++v) lut[cell][v] = f(cell, v);
    }
  }
  template <typename Fn>
  S operator()(const Fn&, int cell, S v) const { return lut[cell][v]; }
};
template <int N>
struct PerCell<float, N> {
  template <typename Fn>
  explicit PerCell(const Fn&) {}
  template <typename Fn>
  float operator()(const Fn& f, int cell, float v) const { return f(cell, v); }
};

template <typename S>
inline const auto& textModeOf(const CueEffectContext& ctx) {
  if constexpr (kDeep<S>) {
    return ctx.textModeDeep;
  } else {
    return ctx.textMode;
  }
}

}  // namespace detail

// One of these effects, on the whole picture. `state`: the bytes this effect
// may remember things in, or null; what it keeps there is in S too, so a cue
// that goes from one kind of picture to the other starts it afresh.
template <typename S>
inline void applySampledEffect(std::vector<S>& pixels, const CueEffect& fx, const CueEffectContext& ctx,
                               std::vector<std::uint8_t>* state) {
  using Sum = detail::SumOf<S>;
  using Shade = detail::ShadeOf<S>;
  const std::size_t count = static_cast<std::size_t>(ctx.width) * ctx.height;
  const double amt = std::clamp(static_cast<double>(fx.amount), 0.0, 1.0);
  const double pA = std::clamp(static_cast<double>(fx.paramA), 0.0, 1.0);
  const double pB = std::clamp(static_cast<double>(fx.paramB), 0.0, 1.0);
  const double pC = std::clamp(static_cast<double>(fx.paramC), 0.0, 1.0);
  const double pD = std::clamp(static_cast<double>(fx.paramD), 0.0, 1.0);
  const double pE = std::clamp(static_cast<double>(fx.paramE), 0.0, 1.0);
  const double pF = std::clamp(static_cast<double>(fx.paramF), 0.0, 1.0);
  if (count == 0 || pixels.size() < count * 4) return;
  switch (fx.kind) {
    case CueEffectKind::FlowMosh: {
      if(fx.flowMoshOperator.mode==FlowMoshOperatorMode::Rack) {
        (void)deckboy::moshrack::apply(pixels,ctx.width,ctx.height,ctx.frameIndex,ctx.stateHold,
          state,fx.flowMoshOperator.rack,float(amt),float(pA),float(pB),float(pC),float(pD),
          float(pE),float(pF),fx.flowMoshOperator.strength);
      }
      break;
    }
    case CueEffectKind::TemporalDither: {
      // A pixel-art idea on a video substrate. Quantise hard to a tiny
      // palette, but ADVANCE THE DITHER PATTERN EVERY FRAME: at 60Hz the eye
      // integrates shades that are not in the palette at all, so a four
      // colour picture reads as continuous tone -- and freezes into visible
      // checkerboard the moment the deck is paused. The still and the moving
      // image are deliberately different pictures.
      // palette: scales the surviving shade count. At 0.5 the scale is 1
      // and the count is what amount alone decided, as before.
      // hold: how many frames a dither phase lasts. At 0 it advances every
      // frame -- which is the whole trick, because the eye integrates it --
      // and winding it up freezes the checkerboard into visibility.
      const double paletteScale = 0.5 + pA;
      const int levels = std::max(2, static_cast<int>(std::lround(
        (2.0 + (1.0 - amt) * 6.0) * paletteScale)));
      const double step = 255.0 / (levels - 1);
      // Rotate the matrix through its four phases, one per frame.
      const int holdFrames = 1 + static_cast<int>(std::lround(pB * 15.0));
      const int phase = static_cast<int>((ctx.frameIndex / holdFrames) & 3);
      const auto shade = [&](int cell, double v) {
        const double bias = (cell / 16.0 - 0.5) * step;
        const double q = std::round((v + bias) / step) * step;
        return detail::put<S>(v * (1.0 - amt) + q * amt, v);
      };
      const detail::PerCell<S, 16> lut(shade);
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          S* p = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          for (int x = 0; x < ctx.width; ++x, p += 4) {
            const int cell = detail::bayer4(x + phase, y + (phase >> 1));
            p[0] = lut(shade, cell, p[0]);
            p[1] = lut(shade, cell, p[1]);
            p[2] = lut(shade, cell, p[2]);
          }
        }
      });
      break;
    }
    case CueEffectKind::MotionPuppet: {
      // ONE CLIP'S MOTION, ANOTHER'S PIXELS.
      //
      // The driver clip is decoded only for the per-macroblock vectors its
      // codec already computed -- its pictures are thrown away. Those vectors
      // displace THIS cue's pixels, so a camera feed can be puppeteered by a
      // crowd scene, or a synth by a dancer.
      //
      // The field is coarse by nature: a macroblock is 16 pixels, so it is
      // sampled bilinearly rather than pretending to per-pixel precision the
      // data does not have. Rewriting vectors offline is mature practice;
      // doing it live, across two sources, is the part a file-based
      // toolchain cannot put on a cue.
      if (!ctx.motion || ctx.motion->empty()) {
        break;   // an I-frame, or no driver armed: leave the picture alone
      }
      const auto& mf = *ctx.motion;
      // Vectors are in the DRIVER's pixels; this cue may be a different size.
      const double sx = mf.sourceWidth > 0
        ? static_cast<double>(ctx.width) / mf.sourceWidth : 1.0;
      const double sy = mf.sourceHeight > 0
        ? static_cast<double>(ctx.height) / mf.sourceHeight : 1.0;
      const double gain = amt * 4.0;   // 1.0 reads as a shove, not a nudge

      const detail::PictureCopy<S> source(pixels, count * 4);
      // Split across cores: every pixel reads the untouched source copy.
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const double gy = (static_cast<double>(y) / std::max(1, ctx.height)) * mf.rows;
          const int r0 = std::clamp(static_cast<int>(gy), 0, mf.rows - 1);
          const int r1 = std::min(r0 + 1, mf.rows - 1);
          const double fy = gy - r0;
          S* dstRow = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          for (int x = 0; x < ctx.width; ++x) {
            const double gx = (static_cast<double>(x) / std::max(1, ctx.width)) * mf.cols;
            const int c0 = std::clamp(static_cast<int>(gx), 0, mf.cols - 1);
            const int c1 = std::min(c0 + 1, mf.cols - 1);
            const double fx2 = gx - c0;
            auto at = [&](int r, int c, bool wantX) {
              const std::size_t i = static_cast<std::size_t>(r) * mf.cols + c;
              return static_cast<double>(wantX ? mf.dx[i] : mf.dy[i]);
            };
            const double dxv =
              (at(r0, c0, true) * (1 - fx2) + at(r0, c1, true) * fx2) * (1 - fy) +
              (at(r1, c0, true) * (1 - fx2) + at(r1, c1, true) * fx2) * fy;
            const double dyv =
              (at(r0, c0, false) * (1 - fx2) + at(r0, c1, false) * fx2) * (1 - fy) +
              (at(r1, c0, false) * (1 - fx2) + at(r1, c1, false) * fx2) * fy;
            // MINUS: the vector says where the block came FROM, so sampling
            // backwards along it moves the picture the way the driver moved.
            const int srcX = std::clamp(
              static_cast<int>(std::lround(x - dxv * sx * gain)), 0, ctx.width - 1);
            const int srcY = std::clamp(
              static_cast<int>(std::lround(y - dyv * sy * gain)), 0, ctx.height - 1);
            const S* sp =
              source.data() + (static_cast<std::size_t>(srcY) * ctx.width + srcX) * 4;
            S* dp = dstRow + static_cast<std::size_t>(x) * 4;
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2];
          }
        }
      });
      break;
    }
    case CueEffectKind::PixelSort:
      applyPixelSort<S>(pixels.data(), ctx.width, ctx.height, amt, pA, pB > 0.5);
      break;
    case CueEffectKind::BlockGlitch:
      // Seeded from the FRAME, not a running generator, so the same frame
      // always glitches the same way -- scrubbing back gives you the picture
      // you saw, not a new one.
      applyBlockGlitch<S>(pixels.data(), ctx.width, ctx.height, amt,
                       static_cast<std::uint32_t>(ctx.frameIndex * 2654435761u),
                       pA, pB, ctx.pixelScale);
      break;
    case CueEffectKind::DyeAdvect: {
      // The picture treated as dye in a fluid, and carried along the flow of
      // its own structure.
      //
      // The velocity field is the PERPENDICULAR of the luma gradient, which
      // is the part that matters: a gradient points across an edge, so its
      // perpendicular runs ALONG one. Advecting down the gradient would only
      // smear the picture into mush across its own boundaries; advecting
      // along it makes colour orbit the shapes instead, and edges survive as
      // the banks of a river. paramA bleeds the field back toward the raw
      // gradient for when that is wanted.
      //
      // Each output pixel walks BACKWARD through the field for several steps
      // and fetches from where it ends up -- semi-Lagrangian advection, the
      // standard way to move a quantity through a velocity field without it
      // diffusing away. Several short steps rather than one long one, because
      // a single jump follows a straight line and the curl is the whole point.
      //
      // No state is kept between frames. A persistent dye buffer drifts
      // toward its own fixed point and stops being about the picture;
      // re-deriving the field every frame means the flow always describes
      // what is on screen NOW, and it moves because the picture does.
      // Sized from the picture this stands for, so a reduced copy flows the same.
      const int gw = std::clamp(static_cast<int>(ctx.width / ctx.pixelScale) / 8, 8, 256);
      const int gh = std::clamp(static_cast<int>(ctx.height / ctx.pixelScale) / 8, 8, 256);
      std::vector<float> luma(static_cast<std::size_t>(gw) * gh, 0.0f);
      for (int gy = 0; gy < gh; ++gy) {
        const int sy = std::min(ctx.height - 1, gy * ctx.height / gh);
        for (int gx = 0; gx < gw; ++gx) {
          const int sx = std::min(ctx.width - 1, gx * ctx.width / gw);
          const S* p =
            pixels.data() + (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
          luma[static_cast<std::size_t>(gy) * gw + gx] =
            static_cast<float>(p[0] * 0.299 + p[1] * 0.587 + p[2] * 0.114) / 255.0f;
        }
      }
      const double bleed = pA;
      // swirl: rotates the whole flow field, which turns orbiting into
      // spiralling inward or outward. At 0 the field is untouched.
      const double swirl = pC * 6.283185307179586;
      const double swirlCos = std::cos(swirl);
      const double swirlSin = std::sin(swirl);
      std::vector<float> vx(static_cast<std::size_t>(gw) * gh, 0.0f);
      std::vector<float> vy(static_cast<std::size_t>(gw) * gh, 0.0f);
      for (int gy = 0; gy < gh; ++gy) {
        const int ym = std::max(0, gy - 1), yp = std::min(gh - 1, gy + 1);
        for (int gx = 0; gx < gw; ++gx) {
          const int xm = std::max(0, gx - 1), xp = std::min(gw - 1, gx + 1);
          const float gxv = luma[static_cast<std::size_t>(gy) * gw + xp] -
                            luma[static_cast<std::size_t>(gy) * gw + xm];
          const float gyv = luma[static_cast<std::size_t>(yp) * gw + gx] -
                            luma[static_cast<std::size_t>(ym) * gw + gx];
          const std::size_t i = static_cast<std::size_t>(gy) * gw + gx;
          // Perpendicular at bleed 0, straight down the gradient at bleed 1.
          const double fieldX = -gyv * (1.0 - bleed) + gxv * bleed;
          const double fieldY =  gxv * (1.0 - bleed) + gyv * bleed;
          vx[i] = static_cast<float>(fieldX * swirlCos - fieldY * swirlSin);
          vy[i] = static_cast<float>(fieldX * swirlSin + fieldY * swirlCos);
        }
      }
      const int steps = 3 + static_cast<int>(pB * 13.0);
      // Total travel is what the operator set; the step count only decides
      // how CURVED the path is. Otherwise raising the detail would also raise
      // the strength and neither control would mean anything on its own.
      const double travel = amt * std::max(ctx.width, ctx.height) * 0.09;
      const double stepLen = travel / steps;
      // Fold the step length into the field once rather than multiplying by
      // it inside the walk. The walk runs `steps` times per pixel -- twenty
      // million multiplies on a 1080p frame at the default detail -- and the
      // product is the same every time.
      for (std::size_t i = 0; i < vx.size(); ++i) {
        vx[i] = static_cast<float>(vx[i] * stepLen);
        vy[i] = static_cast<float>(vy[i] * stepLen);
      }
      const detail::PictureCopy<S> source(pixels, count * 4);
      // Scale factors, not divisions. The inner loop runs once per step per
      // pixel -- eleven million times on a 4K frame at the default detail --
      // and two integer divides in there were most of the cost.
      const double gxScale = static_cast<double>(gw) / ctx.width;
      const double gyScale = static_cast<double>(gh) / ctx.height;
      // Split across cores: every pixel reads the untouched source copy.
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          S* dstRow = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          for (int x = 0; x < ctx.width; ++x) {
            double px = x;
            double py = y;
            for (int step = 0; step < steps; ++step) {
              const int gx = std::clamp(static_cast<int>(px * gxScale), 0, gw - 1);
              const int gy = std::clamp(static_cast<int>(py * gyScale), 0, gh - 1);
              const std::size_t i = static_cast<std::size_t>(gy) * gw + gx;
              px -= vx[i];
              py -= vy[i];
            }
            const int sx = std::clamp(static_cast<int>(std::lround(px)), 0, ctx.width - 1);
            const int sy = std::clamp(static_cast<int>(std::lround(py)), 0, ctx.height - 1);
            const S* sp =
              source.data() + (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
            S* dp = dstRow + static_cast<std::size_t>(x) * 4;
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2];
          }
        }
      });
      break;
    }
    case CueEffectKind::ReactionBloom: {
      // Gray-Scott reaction-diffusion, seeded by the picture and grown for a
      // few dozen iterations every frame.
      //
      // Two notional chemicals: U is everywhere, V is dropped wherever the
      // picture is bright. V consumes U, both diffuse, and that single rule
      // is enough to produce the coral, veins and dividing cells Turing
      // predicted in 1952. The pattern is not drawn -- it GROWS, and it grows
      // out of whatever is on screen.
      //
      // Re-seeded from the frame each time rather than carried forward. A
      // persistent grid settles into its own attractor and stops having
      // anything to do with the video; re-seeding means the growth tracks the
      // picture, and a cut to a new shot grows a new organism.
      // The grid stays small and the ITERATION COUNT is what the operator
      // buys with it. Gray-Scott needs hundreds of steps before anything
      // grows -- at a few dozen it has only blurred the seed, which is what
      // the first version of this did, and it looked like a coloured haze
      // because that is all it was. Cells are cheap; steps are the effect.
      const int gw = std::clamp(static_cast<int>(ctx.width / ctx.pixelScale) / 6, 32, 192);
      const int gh = std::clamp(static_cast<int>(ctx.height / ctx.pixelScale) / 6, 32, 192);
      const std::size_t cells = static_cast<std::size_t>(gw) * gh;
      const float seedDensity = static_cast<float>(0.30 + pC * 0.55);
      std::vector<float> u(cells, 1.0f), v(cells, 0.0f);
      for (int gy = 0; gy < gh; ++gy) {
        const int sy = std::min(ctx.height - 1, gy * ctx.height / gh);
        for (int gx = 0; gx < gw; ++gx) {
          const int sx = std::min(ctx.width - 1, gx * ctx.width / gw);
          const S* p =
            pixels.data() + (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
          const float l =
            static_cast<float>(p[0] * 0.299 + p[1] * 0.587 + p[2] * 0.114) / 255.0f;
          // SPARSE seeds in a full field of U, which is what Gray-Scott
          // needs and the reason a first attempt grew nothing. Seeding V
          // across every bright pixel leaves those cells with no U around
          // them to consume: U is eaten in one step, V then decays 9% a step
          // while feed replenishes U at 3%, and the whole field is dead long
          // before it could organise. (It was also four times SLOWER that
          // way -- a field decaying toward zero spends its last few hundred
          // steps in denormal arithmetic.)
          //
          // Scattered seeds in a full reservoir is the arrangement every
          // working Gray-Scott uses: each one eats outward into the U around
          // it, and the front is the pattern.
          const std::size_t ci = static_cast<std::size_t>(gy) * gw + gx;
          // Seeded in 2x2 BLOCKS, not single cells. A lone cell of V is
          // mostly boundary: it diffuses into the surrounding U faster than
          // the reaction can consume it, and the gentler presets (solitons,
          // mitosis, worms) all died on contact. A block has an interior and
          // survives long enough to organise.
          std::uint32_t h = static_cast<std::uint32_t>(gx >> 1) * 374761393u +
                            static_cast<std::uint32_t>(gy >> 1) * 668265263u;
          h = (h ^ (h >> 13)) * 1274126177u;
          const float pick = static_cast<float>(h >> 8) / 16777216.0f;
          // seed density: how much of the picture is seeded. At 0 it is
          // the 0.30 this was fixed at.
          v[ci] = pick < l * l * seedDensity ? 1.0f : 0.0f;
          u[ci] = 1.0f;
        }
      }
      // Feed and kill are NOT independent knobs here, and that is deliberate.
      // Gray-Scott only produces anything over a thin curved sliver of the
      // (F,k) plane; almost everywhere else the reaction dies out flat or
      // floods solid, and a first attempt at this shipped a pair sitting in
      // the dead zone -- 500 iterations of nothing, which looked like a
      // coloured haze because that is all it was. So paramA walks ALONG the
      // living region instead of across it: one knob, and every position on
      // it grows something.
      // paramA walks a curve through PRESETS THAT ARE KNOWN TO LIVE, rather
      // than interpolating F and k independently. Two earlier attempts picked
      // plausible-looking pairs and both died: one showed nothing at all, the
      // other grew for a hundred steps and had vanished by nine hundred. The
      // living region is a thin sliver and it does not run along either axis,
      // so the only reliable way to stay inside it is to steer between points
      // that are documented to work.
      static const struct { float feed, kill; } kLiving[] = {
        {0.0390f, 0.0580f},   // waves
        {0.0460f, 0.0594f},   // labyrinth
        {0.0545f, 0.0620f},   // coral
        {0.0580f, 0.0650f},   // worms
        {0.0620f, 0.0610f},   // holes, on the edge of chaos
      };
      const int kLivingCount = static_cast<int>(sizeof(kLiving) / sizeof(kLiving[0]));
      const double along = pA * (kLivingCount - 1);
      const int lo = std::min(kLivingCount - 1, static_cast<int>(along));
      const int hi = std::min(kLivingCount - 1, lo + 1);
      const float blend = static_cast<float>(along - lo);
      const float feed = kLiving[lo].feed + blend * (kLiving[hi].feed - kLiving[lo].feed);
      const float kill = kLiving[lo].kill + blend * (kLiving[hi].kill - kLiving[lo].kill);
      // Karl Sims' weights and rates, which are the ones known to actually
      // evolve: a 9-point laplacian normalised to a -1 centre, and diffusion
      // an order of magnitude faster than a naive 5-point stencil can carry.
      // The earlier 5-point version was stable but so slow that hundreds of
      // steps moved nothing.
      const int iters = 60 + static_cast<int>(pB * 440.0);
      std::vector<float> un(cells), vn(cells);
      // Hundreds of small DEPENDENT steps, so the threads are created once
      // and parked on a barrier between them. Handing the work out per step
      // instead -- which is what suits a single pass over a frame -- made
      // this 1.8x SLOWER than one core, measured.
      //
      // Row pointers, too: recomputing gy*gw+gx nine times a cell was most
      // of what was left after the threading.
      detail::iteratedBands(iters, gh, 24,
        [&](int, int firstRow, int lastRow) {
        for (int gy = firstRow; gy < lastRow; ++gy) {
          const int ym = std::max(0, gy - 1), yp = std::min(gh - 1, gy + 1);
          const float* uMid = u.data() + static_cast<std::size_t>(gy) * gw;
          const float* uUp  = u.data() + static_cast<std::size_t>(ym) * gw;
          const float* uDn  = u.data() + static_cast<std::size_t>(yp) * gw;
          const float* vMid = v.data() + static_cast<std::size_t>(gy) * gw;
          const float* vUp  = v.data() + static_cast<std::size_t>(ym) * gw;
          const float* vDn  = v.data() + static_cast<std::size_t>(yp) * gw;
          float* uOut = un.data() + static_cast<std::size_t>(gy) * gw;
          float* vOut = vn.data() + static_cast<std::size_t>(gy) * gw;
          for (int gx = 0; gx < gw; ++gx) {
            const int xm = gx > 0 ? gx - 1 : 0;
            const int xp = gx + 1 < gw ? gx + 1 : gw - 1;
            const float lapU = (uMid[xm] + uMid[xp] + uUp[gx] + uDn[gx]) * 0.2f +
                               (uUp[xm] + uUp[xp] + uDn[xm] + uDn[xp]) * 0.05f - uMid[gx];
            const float lapV = (vMid[xm] + vMid[xp] + vUp[gx] + vDn[gx]) * 0.2f +
                               (vUp[xm] + vUp[xp] + vDn[xm] + vDn[xp]) * 0.05f - vMid[gx];
            const float uvv = uMid[gx] * vMid[gx] * vMid[gx];
            uOut[gx] = std::clamp(
              uMid[gx] + (1.0f * lapU - uvv + feed * (1.0f - uMid[gx])), 0.0f, 1.0f);
            const float nv = vMid[gx] + (0.5f * lapV + uvv - (feed + kill) * vMid[gx]);
            // Flushed rather than merely clamped: a value decaying toward
            // zero goes denormal and denormal arithmetic costs an order of
            // magnitude, which showed up as the effect getting slower the
            // less it had to say.
            vOut[gx] = nv < 1e-7f ? 0.0f : std::clamp(nv, 0.0f, 1.0f);
          }
        }
        },
        [&](int) {
          // Between steps, with every band stopped: the swap is the one
          // moment the grid is not safe to read.
          u.swap(un);
          v.swap(vn);
        });
      // V is where the reaction ran, and that is what gets drawn: the picture
      // folds through its own negative wherever the growth reached, so the
      // veins read as light coming THROUGH the image rather than paint on it.
      // Sampled bilinearly on the way out. The reaction grid is a fraction
      // of the raster, and reading it nearest-neighbour drew the pattern as
      // visible rectangles -- the growth is organic and it should not arrive
      // looking like a spreadsheet.
      // Split across cores: the reaction grid is read-only here.
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const double fy = std::clamp((y + 0.5) * gh / ctx.height - 0.5, 0.0, gh - 1.0);
          const int gy0 = static_cast<int>(fy);
          const int gy1 = std::min(gh - 1, gy0 + 1);
          const double wy = fy - gy0;
          S* row = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          for (int x = 0; x < ctx.width; ++x) {
            const double fxs = std::clamp((x + 0.5) * gw / ctx.width - 0.5, 0.0, gw - 1.0);
            const int gx0 = static_cast<int>(fxs);
            const int gx1 = std::min(gw - 1, gx0 + 1);
            const double wx = fxs - gx0;
            const double top =
              v[static_cast<std::size_t>(gy0) * gw + gx0] * (1.0 - wx) +
              v[static_cast<std::size_t>(gy0) * gw + gx1] * wx;
            const double bot =
              v[static_cast<std::size_t>(gy1) * gw + gx0] * (1.0 - wx) +
              v[static_cast<std::size_t>(gy1) * gw + gx1] * wx;
            const double grown =
              std::clamp((top * (1.0 - wy) + bot * wy) * 3.2, 0.0, 1.0);
            if (grown <= 0.002) continue;
            const double mix = grown * amt;
            S* p = row + static_cast<std::size_t>(x) * 4;
            for (int c = 0; c < 3; ++c) {
              // glow: at 0 the growth folds the picture through its own
              // negative, which is what this always did. Wound up, it lifts
              // toward white instead, so the veins read as light on top of the
              // picture rather than through it.
              const double target = detail::negative(p[c]) * (1.0 - pD) + std::max<double>(255.0, p[c]) * pD;
              p[c] = detail::put<S>(p[c] * (1.0 - mix) + target * mix, p[c]);
            }
          }
        }
      });
      break;
    }
    case CueEffectKind::Caustics: {
      // The picture seen through moving water -- and unlike every other
      // "water" effect, the LIGHT is computed rather than only the bend.
      //
      // A refracting surface does two things at once: it displaces what you
      // see through it, and it concentrates or spreads the light doing so.
      // Where neighbouring rays are pushed TOWARD each other the brightness
      // piles up, and those bright filaments are caustics -- the moving net
      // of light on the floor of a swimming pool. Displacement alone is a
      // wobble; the wobble plus the focusing is what the eye reads as water.
      //
      // The focusing term is the DIVERGENCE of the displacement field. Where
      // it is negative the rays converge and the pixel brightens, where it is
      // positive they spread and it dims. One finite difference per cell, and
      // it is the whole difference between this and a ripple.
      const int gw = std::clamp(ctx.width / 6, 16, 320);
      const int gh = std::clamp(ctx.height / 6, 16, 320);
      const double phase = static_cast<double>(ctx.frameIndex) * 0.05 *
                           (0.35 + pB * 2.4);
      // Four crossed waves at different angles and rates, which is what stops
      // it reading as a regular grid. paramA is how fine the chop is: long
      // ocean swell at one end, rain on a puddle at the other.
      const double chop = 3.0 + pA * 26.0;
      std::vector<float> height(static_cast<std::size_t>(gw) * gh, 0.0f);
      for (int gy = 0; gy < gh; ++gy) {
        const double v = static_cast<double>(gy) / gh;
        for (int gx = 0; gx < gw; ++gx) {
          const double u = static_cast<double>(gx) / gw;
          double h = std::sin((u * chop) + phase);
          h += std::sin((v * chop * 0.87) - phase * 1.31);
          h += std::sin((u * 0.7 + v * 0.7) * chop * 1.19 + phase * 0.63);
          h += std::sin((u * 0.6 - v * 0.8) * chop * 1.53 - phase * 0.41);
          height[static_cast<std::size_t>(gy) * gw + gx] = static_cast<float>(h * 0.25);
        }
      }
      // Slope gives the bend; the change in slope gives the focusing.
      const double bend = amt * std::max(ctx.width, ctx.height) * 0.045;
      std::vector<float> dxField(static_cast<std::size_t>(gw) * gh, 0.0f);
      std::vector<float> dyField(static_cast<std::size_t>(gw) * gh, 0.0f);
      std::vector<float> light(static_cast<std::size_t>(gw) * gh, 1.0f);
      for (int gy = 0; gy < gh; ++gy) {
        const int ym = std::max(0, gy - 1), yp = std::min(gh - 1, gy + 1);
        for (int gx = 0; gx < gw; ++gx) {
          const int xm = std::max(0, gx - 1), xp = std::min(gw - 1, gx + 1);
          const std::size_t i = static_cast<std::size_t>(gy) * gw + gx;
          dxField[i] = height[static_cast<std::size_t>(gy) * gw + xp] -
                       height[static_cast<std::size_t>(gy) * gw + xm];
          dyField[i] = height[static_cast<std::size_t>(yp) * gw + gx] -
                       height[static_cast<std::size_t>(ym) * gw + gx];
        }
      }
      for (int gy = 0; gy < gh; ++gy) {
        const int ym = std::max(0, gy - 1), yp = std::min(gh - 1, gy + 1);
        for (int gx = 0; gx < gw; ++gx) {
          const int xm = std::max(0, gx - 1), xp = std::min(gw - 1, gx + 1);
          const std::size_t i = static_cast<std::size_t>(gy) * gw + gx;
          const double divergence =
            (dxField[static_cast<std::size_t>(gy) * gw + xp] -
             dxField[static_cast<std::size_t>(gy) * gw + xm]) +
            (dyField[static_cast<std::size_t>(yp) * gw + gx] -
             dyField[static_cast<std::size_t>(ym) * gw + gx]);
          // Converging rays brighten, spreading rays dim.
          //
          // The scaling matters more than it looks. A steep tanh saturates
          // on almost every cell, which turns the water into hard black and
          // white bands -- it stops being light and becomes a stencil. A
          // gentler curve, a smaller amplitude and a floor above zero keep
          // the filaments bright while the troughs stay picture rather than
          // going to nothing.
          light[i] = static_cast<float>(std::clamp(
            1.0 + std::tanh(-divergence * 5.0) * (0.10 + pC * 0.55),
            0.35, 1.85));
        }
      }
      // The picture it samples from: a copy, since the pass writes in place.
      // Kept per thread and reused -- a fresh 33 MB allocation at 4K every
      // frame was a few milliseconds by itself.
      // (Read through `src` below: the rows run on the effect workers, and a
      // thread_local named inside the loop would be each worker's own, empty.)
      static thread_local std::vector<S> source;
      source.assign(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(count * 4));
      const S* const src = source.data();
      const double gxScale = static_cast<double>(gw) / ctx.width;
      const double gyScale = static_cast<double>(gh) / ctx.height;
      // EACH CELL'S BEND AS WHOLE PIXELS, worked out once per cell. The pass
      // did two std::lround calls per pixel for a value that is the same for
      // every pixel of the cell: lround(x + c) is x + floor(c + 0.5) wherever
      // x + c >= 0, and below zero both clamp to column 0 -- so the same
      // bytes for a fraction of the work (4K: 23 ms -> see check, 2026-11-13).
      std::vector<int> cellDx(static_cast<std::size_t>(gw) * gh);
      std::vector<int> cellDy(static_cast<std::size_t>(gw) * gh);
      for (std::size_t i = 0; i < cellDx.size(); ++i) {
        cellDx[i] = static_cast<int>(std::floor(dxField[i] * bend + 0.5));
        cellDy[i] = static_cast<int>(std::floor(dyField[i] * bend + 0.5));
      }
      // Which cell each column falls in, once per frame rather than per row.
      std::vector<int> columnCell(static_cast<std::size_t>(ctx.width));
      for (int x = 0; x < ctx.width; ++x) {
        columnCell[static_cast<std::size_t>(x)] = std::clamp(static_cast<int>(x * gxScale), 0, gw - 1);
      }
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          S* dstRow = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          const int gy = std::clamp(static_cast<int>(y * gyScale), 0, gh - 1);
          const std::size_t rowBase = static_cast<std::size_t>(gy) * gw;
          for (int x = 0; x < ctx.width; ++x) {
            const std::size_t i = rowBase + static_cast<std::size_t>(columnCell[static_cast<std::size_t>(x)]);
            const int sx = std::clamp(x + cellDx[i], 0, ctx.width - 1);
            const int sy = std::clamp(y + cellDy[i], 0, ctx.height - 1);
            const S* sp = src + (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
            S* dp = dstRow + static_cast<std::size_t>(x) * 4;
            const double gain = light[i];
            dp[0] = detail::put<S>(sp[0] * gain, sp[0]);
            dp[1] = detail::put<S>(sp[1] * gain, sp[1]);
            dp[2] = detail::put<S>(sp[2] * gain, sp[2]);
          }
        }
      });
      break;
    }
    case CueEffectKind::Feedback: {
      // Video feedback: a camera pointed at its own monitor, except the
      // transform between passes is chosen rather than accidental.
      //
      // The whole character of feedback is what happens to the picture on its
      // way round the loop. Scale it slightly up and the echo walks toward
      // you as a tunnel; scale it down and it retreats; add a turn and the
      // tunnel becomes a spiral; slide it and it smears into a comet. Those
      // are the controls, because they are the loop.
      //
      // CONTROLLED, which is what makes it usable on a stage: the echo is
      // always mixed at LESS than one, so each pass is strictly dimmer than
      // the last and the loop cannot run away. Real feedback blows out to
      // white the moment the gain passes unity and there is no getting it
      // back during a show; here the worst case is a long trail.
      if (!state) {
        break;   // no buffer from this caller: do nothing rather than pretend
      }
      // TWO planes and a cursor byte, all inside the one buffer the caller
      // carries. The obvious version allocated a whole frame every pass and
      // copied it back afterwards -- at 1080p that is eight megabytes of
      // allocation plus eight of memcpy per frame, and it was most of the
      // cost. Here the previous frame is READ from one plane while the new
      // one is written to the other and to the picture at the same time, so
      // there is no allocation, no copy back, and the read and the write can
      // never alias.
      std::vector<std::uint8_t>& store = *state;
      const std::size_t bytes = count * 4 * sizeof(S);
      const std::size_t wanted = bytes * 2 + 1;
      if (store.size() != wanted) {
        // First frame, or the raster changed. Both planes start as the
        // current picture, so the effect fades UP rather than flashing black.
        store.assign(wanted, 0);
        std::memcpy(store.data(), pixels.data(), bytes);
        std::memcpy(store.data() + bytes, pixels.data(), bytes);
        break;
      }
      // The cursor names the plane holding the newest frame. Stepping reads
      // that one and writes the other, then moves the cursor; holding reads
      // the plane the step already read, which is the one the cursor does not
      // name, and writes nothing.
      const bool secondPlaneIsLatest = store[bytes * 2] != 0;
      S* const planes = reinterpret_cast<S*>(store.data());
      const bool hold = ctx.stateHold;
      const S* previous =
        planes + ((secondPlaneIsLatest != hold) ? count * 4 : 0);
      S* record =
        hold ? nullptr : planes + (secondPlaneIsLatest ? 0 : count * 4);
      if (!hold) {
        store[bytes * 2] = secondPlaneIsLatest ? 0 : 1;
      }

      // Capped below 1: at amount 1.0 the echo is 0.92 per pass, which is a
      // very long trail and still strictly decaying.
      const double echo = amt * 0.92;
      const double zoom = 1.0 + (pA - 0.5) * 0.24;      // 0.5 holds still
      const double spin = (pB - 0.5) * 0.12;            // radians per pass
      const double drift = (pC - 0.5) * 0.06 * ctx.width;
      // Per-channel decay, so a trail can change colour as it fades instead
      // of only going dim.
      const double bleed = pD * 0.35;
      const double chanEcho[3] = {echo, echo * (1.0 - bleed * 0.5),
                                  echo * (1.0 - bleed)};
      const double cx = ctx.width * 0.5;
      const double cy = ctx.height * 0.5;
      const double cosSpin = std::cos(spin);
      const double sinSpin = std::sin(spin);
      // The echo is a fixed function of one byte, so it is three tables
      // rather than three multiplies and a clamp per pixel -- the same trick
      // the channel effects use, for the same reason.
      const auto fade = [&](int c, double v) { return detail::put<S>(v * chanEcho[c], v); };
      const detail::PerCell<S, 3> echoLut(fade);
      // The source coordinate is affine in x, so it is a start and a step
      // per row in fixed point instead of two rotations and two lrounds per
      // pixel. Rounding is floor(v + 0.5), which agrees with lround
      // everywhere except an exact -0.5, and that lands outside the frame.
      //
      // 32 fractional bits, not 16: at 16 the step's own rounding error
      // accumulates to about four thousandths of a pixel across a 1080p row,
      // which is enough to flip a sample that sits near a half and moved a
      // few dozen pixels of a colour bar. At 32 the drift across a row is
      // under a millionth of a pixel and the result matches the plain double
      // version byte for byte.
      const std::int64_t kOne = static_cast<std::int64_t>(1) << 32;
      const std::int64_t stepX =
        static_cast<std::int64_t>(std::llround((cosSpin / zoom) * 4294967296.0));
      const std::int64_t stepY =
        static_cast<std::int64_t>(std::llround((sinSpin / zoom) * 4294967296.0));
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const double ny = (y - cy) / zoom;
          std::int64_t accX = static_cast<std::int64_t>(std::llround(
            (cx - cx * cosSpin / zoom - ny * sinSpin + drift) * 4294967296.0)) +
            kOne / 2;
          std::int64_t accY = static_cast<std::int64_t>(std::llround(
            (cy - cx * sinSpin / zoom + ny * cosSpin) * 4294967296.0)) + kOne / 2;
          const std::size_t rowBase = static_cast<std::size_t>(y) * ctx.width * 4;
          S* live = pixels.data() + rowBase;
          S* keep = record ? record + rowBase : nullptr;
          for (int x = 0; x < ctx.width; ++x, accX += stepX, accY += stepY) {
            const int sx = static_cast<int>(accX >> 32);
            const int sy = static_cast<int>(accY >> 32);
            S* lp = live + static_cast<std::size_t>(x) * 4;
            S* kp = keep ? keep + static_cast<std::size_t>(x) * 4 : nullptr;
            if (sx < 0 || sy < 0 || sx >= ctx.width || sy >= ctx.height) {
              // Off the edge is not black: there is simply no echo there, so
              // the live picture stands alone and the frame keeps its border.
              if (kp) {
                kp[0] = lp[0]; kp[1] = lp[1]; kp[2] = lp[2]; kp[3] = 255;
              }
              continue;
            }
            const S* pp =
              previous + (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
            for (int c = 0; c < 3; ++c) {
              // LIGHTEN, not add. This is the whole safety argument, and it
              // was arrived at by watching the additive version turn a colour
              // bar to white in twenty frames -- a third of a second, on
              // stage. Adding has a fixed point at L/(1-echo), several times
              // the input and therefore clipped white; taking the brighter of
              // the two has its fixed point at L, so the picture can never
              // come out brighter than the picture went in. The echo is
              // strictly dimmer each pass, so trails decay to nothing and the
              // loop is bounded however long it runs.
              const S echoed = echoLut(fade, c, pp[c]);
              const S v = detail::lighter(echoed, lp[c]);
              lp[c] = v;
              if (kp) kp[c] = v;
            }
            lp[3] = 255;
            if (kp) kp[3] = 255;
          }
        }
      });
      break;
    }
    case CueEffectKind::FeedbackBloom: {
      // THE OIL-SLICK LOOP. Feedback moves the echo; this one also turns its
      // colour and distorts it, on every pass, so both compound.
      //
      // The buffer is Feedback's: two planes and a cursor byte in the one
      // allocation the caller carries, read from one and written to the
      // other so nothing aliases and nothing is allocated per frame.
      if (!state) {
        break;   // no buffer from this caller: do nothing rather than pretend
      }
      std::vector<std::uint8_t>& store = *state;
      const std::size_t bytes = count * 4 * sizeof(S);
      const std::size_t wanted = bytes * 2 + 1;
      if (store.size() != wanted) {
        store.assign(wanted, 0);
        std::memcpy(store.data(), pixels.data(), bytes);
        std::memcpy(store.data() + bytes, pixels.data(), bytes);
        break;
      }
      const bool secondPlaneIsLatest = store[bytes * 2] != 0;
      S* const planes = reinterpret_cast<S*>(store.data());
      const bool hold = ctx.stateHold;
      const S* previous =
        planes + ((secondPlaneIsLatest != hold) ? count * 4 : 0);
      S* record =
        hold ? nullptr : planes + (secondPlaneIsLatest ? 0 : count * 4);
      if (!hold) {
        store[bytes * 2] = secondPlaneIsLatest ? 0 : 1;
      }

      const double echo = amt * 0.92;
      const double turn = (pA - 0.5) * 0.55;          // radians of hue, per pass
      const double melt = pB * 0.05 * ctx.width;      // pixels of warp, per pass
      const double zoom = 1.0 + (pC - 0.5) * 0.20;    // 0.5 holds still
      const double spin = (pD - 0.5) * 0.10;

      // HUE ROTATION, as a 3x3 on RGB. The standard construction: the grey
      // axis is fixed and the plane orthogonal to it turns.
      const double cosH = std::cos(turn), sinH = std::sin(turn);
      const double third = 1.0 / 3.0;
      const double rt3 = std::sqrt(1.0 / 3.0);
      double m[3][3];
      for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
          const double same = (i == j) ? 1.0 : 0.0;
          // The cross-product term's sign depends on which way round the
          // pair is; (i + 1) % 3 == j is the "next" direction.
          const double cross = (i == j) ? 0.0
                             : (((i + 1) % 3 == j) ? -rt3 : rt3);
          m[i][j] = third + cosH * (same - third) + sinH * cross;
        }
      }
      // NON-AMPLIFYING, which is the whole safety argument. Each row sums to
      // one, so white stays white, but the rows carry negative coefficients
      // and the POSITIVE ones can sum past one -- a channel then comes back
      // brighter than it went in, and in a loop that is a ratchet to white.
      // Scaling by the largest positive row sum makes every pass strictly
      // non-amplifying at any angle.
      double gain = 1.0;
      for (int i = 0; i < 3; ++i) {
        double positive = 0.0;
        for (int j = 0; j < 3; ++j) {
          if (m[i][j] > 0.0) positive += m[i][j];
        }
        if (positive > gain) gain = positive;
      }
      for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) m[i][j] *= echo / gain;
      }

      // THE WARP IS SEPARABLE: the horizontal offset depends only on the row
      // and the vertical only on the column, so it is two tables built once
      // rather than two sines per pixel -- four million of each at 1080p.
      // The phase walks with the frame index so the melt keeps moving on a
      // held still.
      const double phase = static_cast<double>(ctx.frameIndex) * 0.031;
      std::vector<double> warpX(static_cast<std::size_t>(ctx.height));
      std::vector<double> warpY(static_cast<std::size_t>(ctx.width));
      for (int y = 0; y < ctx.height; ++y) {
        const double v = static_cast<double>(y) / std::max(1, ctx.height);
        warpX[static_cast<std::size_t>(y)] =
          melt * (std::sin(v * 11.0 + phase) * 0.6 +
                  std::sin(v * 4.3 - phase * 0.7) * 0.4);
      }
      for (int x = 0; x < ctx.width; ++x) {
        const double u = static_cast<double>(x) / std::max(1, ctx.width);
        warpY[static_cast<std::size_t>(x)] =
          melt * (std::sin(u * 9.0 - phase * 1.3) * 0.6 +
                  std::sin(u * 3.7 + phase * 0.5) * 0.4);
      }

      const double cx = ctx.width * 0.5;
      const double cy = ctx.height * 0.5;
      const double cosSpin = std::cos(spin);
      const double sinSpin = std::sin(spin);
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const double ny = (y - cy) / zoom;
          const double dx = warpX[static_cast<std::size_t>(y)];
          const std::size_t rowBase = static_cast<std::size_t>(y) * ctx.width * 4;
          S* live = pixels.data() + rowBase;
          S* keep = record ? record + rowBase : nullptr;
          for (int x = 0; x < ctx.width; ++x) {
            const double nx = (x - cx);
            const double sxf = cx + (nx * cosSpin / zoom - ny * sinSpin) + dx;
            const double syf = cy + (nx * sinSpin / zoom + ny * cosSpin)
                             + warpY[static_cast<std::size_t>(x)];
            const int sx = static_cast<int>(std::lround(sxf));
            const int sy = static_cast<int>(std::lround(syf));
            S* lp = live + static_cast<std::size_t>(x) * 4;
            S* kp = keep ? keep + static_cast<std::size_t>(x) * 4 : nullptr;
            if (sx < 0 || sy < 0 || sx >= ctx.width || sy >= ctx.height) {
              // Off the edge is not black: there is no echo there, so the
              // live picture stands alone and the frame keeps its border.
              if (kp) { kp[0] = lp[0]; kp[1] = lp[1]; kp[2] = lp[2]; kp[3] = 255; }
              continue;
            }
            const S* pp =
              previous + (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
            const double pr = pp[0], pg = pp[1], pb = pp[2];
            for (int c = 0; c < 3; ++c) {
              const double turned = m[c][0] * pr + m[c][1] * pg + m[c][2] * pb;
              const S echoed = detail::put<S>(turned);
              // LIGHTEN, not add: the fixed point is the input rather than
              // input/(1-echo), so the loop cannot climb to white however
              // long it runs.
              const S v = detail::lighter(echoed, lp[c]);
              lp[c] = v;
              if (kp) kp[c] = v;
            }
            lp[3] = 255;
            if (kp) kp[3] = 255;
          }
        }
      });
      break;
    }
    case CueEffectKind::Schlieren: {
      // SCHLIEREN — the instrument physicists use to photograph air.
      //
      // You cannot see a shockwave, a candle's plume or the heat off a road,
      // because air is transparent. Schlieren photography makes them visible
      // anyway: light bent by a density gradient is either passed or blocked
      // by a knife edge at the focus, so a gradient the eye could never see
      // becomes brightness. It is how every photograph of a bullet's shockwave
      // was taken.
      //
      // Here the PICTURE is the density field. What comes out is not the
      // image and not its edges: it is the rate at which the image is
      // changing, in one chosen direction, with everything flat turned to
      // mid-grey. Rotating the knife swaps which features exist and which
      // disappear entirely, which is the part that reads as an instrument
      // rather than as a filter.
      const double knife = pA * 6.283185307179586;   // the edge's angle
      const double kx = std::cos(knife), ky = std::sin(knife);
      // A real bench has a sensitivity set by focal length and knife
      // position. This is that knob.
      const double gain = 0.6 + pB * 14.0;
      const double tint = pC;
      const detail::PictureCopy<S> source(pixels, count * 4);
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const int ym = std::max(0, y - 1), yp = std::min(ctx.height - 1, y + 1);
          S* dst = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          for (int x = 0; x < ctx.width; ++x) {
            const int xm = std::max(0, x - 1), xp = std::min(ctx.width - 1, x + 1);
            auto lumaAt = [&](int px, int py) {
              const S* p =
                source.data() + (static_cast<std::size_t>(py) * ctx.width + px) * 4;
              return (p[0] * 0.299 + p[1] * 0.587 + p[2] * 0.114) / 255.0;
            };
            // The gradient, projected onto the knife's normal. Only the
            // component ACROSS the edge is passed -- light bent along it
            // misses the knife entirely and contributes nothing, which is
            // exactly why turning the knife changes what you can see.
            const double gx = lumaAt(xp, y) - lumaAt(xm, y);
            const double gy = lumaAt(x, yp) - lumaAt(x, ym);
            const double cut = (gx * kx + gy * ky) * gain;
            // Mid-grey is "no deflection", which is what an undisturbed
            // schlieren image looks like: a flat grey field with only the
            // disturbances in it.
            const double lit = 0.5 + cut * 0.5;
            S* dp = dst + static_cast<std::size_t>(x) * 4;
            const S* sp =
              source.data() + (static_cast<std::size_t>(y) * ctx.width + x) * 4;
            // Colour schlieren replaces the knife with a filter, so the
            // direction of bending reads as hue rather than as brightness.
            const double warm = lit + cut * tint * 0.6;
            const double cool = lit - cut * tint * 0.6;
            const double out[3] = {warm, lit, cool};
            for (int c = 0; c < 3; ++c) {
              double v = sp[c] * (1.0 - amt) + out[c] * 255.0 * amt;
              // Its screen is lit up to white, as an SDR one: an HDR picture's
              // steps would light it at 10000 nits.
              if constexpr (!std::is_same_v<S, std::uint8_t>) v = std::min(v, std::max(255.0, static_cast<double>(sp[c])));
              dp[c] = detail::put<S>(v, sp[c]);
            }
          }
        }
      });
      break;
    }

    case CueEffectKind::Chladni: {
      if (chladniStyle(fx) == 1 || chladniStyle(fx) == 2) {
        // Sand and Fluid: the plate carried from frame to frame.
        const bool sand = chladniStyle(fx) == 1;
        const int W = ctx.width;
        const int H = ctx.height;
        const double m = 1.0 + pA * 8.0;
        const double n = 1.0 + pB * 8.0;
        const double kPi = 3.141592653589793;
        // sin(k.pi.t) for t in [0, 1], tabled finely and read linearly: the
        // grains and the waves sample the plate at arbitrary places.
        constexpr int kTab = 4096;
        static thread_local std::vector<float> sinM, sinN;
        sinM.resize(kTab + 2);
        sinN.resize(kTab + 2);
        for (int i = 0; i <= kTab + 1; ++i) {
          const double t = static_cast<double>(i) / kTab;
          sinM[static_cast<std::size_t>(i)] = static_cast<float>(std::sin(m * kPi * t));
          sinN[static_cast<std::size_t>(i)] = static_cast<float>(std::sin(n * kPi * t));
        }
        const float* tm = sinM.data();
        const float* tn = sinN.data();
        auto lookup = [](const float* tab, float t) {
          t = std::clamp(t, 0.0f, 1.0f) * static_cast<float>(kTab);
          const int i = static_cast<int>(t);
          const float f = t - static_cast<float>(i);
          return tab[i] + (tab[i + 1] - tab[i]) * f;
        };
        // The plate: sin(m.pi.u)sin(n.pi.v) - sin(n.pi.u)sin(m.pi.v), as Original.
        auto plate = [&](float u, float v) {
          return lookup(tm, u) * lookup(tn, v) - lookup(tn, u) * lookup(tm, v);
        };
        if (!state) break;   // no memory from this caller: nothing to carry
        std::vector<std::uint8_t>& store = *state;
        const bool hold = ctx.stateHold;
        if (sand) {
          // SAND. Every grain is a cell of the picture `grain` pixels across,
          // and keeps the colour of where it began, read from the picture as
          // it is NOW -- so a video plays on through the sand. Each frame
          // moves it a step downhill on |plate| (towards the still lines) and
          // throws it a little where the plate moves; then the grains are
          // dropped onto the dark plate in order, and a cell where several
          // pile up is lit.
          const int grainOut = 1 + static_cast<int>(std::lround(pF * 15.0));
          const int grain = std::max(1, static_cast<int>(std::lround(grainOut * ctx.pixelScale)));
          const int GW = (W + grain - 1) / grain;
          const int GH = (H + grain - 1) / grain;
          const std::size_t N = static_cast<std::size_t>(GW) * GH;
          // [GW, GH, frame] then u[N], v[N], all floats.
          const std::size_t bytes = (3 + 2 * N) * sizeof(float);
          float* head = nullptr;
          if (store.size() != bytes ||
              reinterpret_cast<const float*>(store.data())[0] != static_cast<float>(GW) ||
              reinterpret_cast<const float*>(store.data())[1] != static_cast<float>(GH)) {
            store.assign(bytes, 0);
            head = reinterpret_cast<float*>(store.data());
            head[0] = static_cast<float>(GW);
            head[1] = static_cast<float>(GH);
            float* u0 = head + 3;
            float* v0 = u0 + N;
            for (std::size_t i = 0; i < N; ++i) {
              u0[i] = (static_cast<float>(i % static_cast<std::size_t>(GW)) + 0.5f) / GW;
              v0[i] = (static_cast<float>(i / static_cast<std::size_t>(GW)) + 0.5f) / GH;
            }
          }
          head = reinterpret_cast<float*>(store.data());
          float* gu = head + 3;
          float* gv = gu + N;
          if (!hold) {
            const float flowK = static_cast<float>((0.15 + pC * 1.6) * 1.8e-4);
            const float shakeK = static_cast<float>(pD * 2.2 * 0.011);
            const std::uint32_t frame = static_cast<std::uint32_t>(ctx.frameIndex);
            constexpr float kH = 0.003f;
            detail::parallelRows(GH, GW * 8, [&](int firstRow, int lastRow) {
              for (std::size_t i = static_cast<std::size_t>(firstRow) * GW;
                   i < static_cast<std::size_t>(lastRow) * GW; ++i) {
                const float u = gu[i], v = gv[i];
                const float a = std::fabs(plate(u, v));
                const float du = (std::fabs(plate(u + kH, v)) - std::fabs(plate(u - kH, v))) / (2.0f * kH);
                const float dv = (std::fabs(plate(u, v + kH)) - std::fabs(plate(u, v - kH))) / (2.0f * kH);
                // The throw, a fixed hash of the grain and the frame, so two
                // runs of one frame agree.
                std::uint32_t h = static_cast<std::uint32_t>(i) * 0x9E3779B1u ^ frame * 0x85EBCA77u;
                h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
                const float r1 = static_cast<float>(h & 0xFFFF) / 65535.0f - 0.5f;
                const float r2 = static_cast<float>(h >> 16) / 65535.0f - 0.5f;
                // Downhill on |plate| at the board's speed, in plate units, so
                // the sand travels as fast whatever the grain size.
                // Plus a small throw everywhere, so a line is a few grains
                // thick rather than one: real sand keeps bouncing on it.
                const float t = shakeK * (a + 0.06f) + 0.0008f;
                gu[i] = std::clamp(u - du * flowK + r1 * t, 0.0f, 0.99999f);
                gv[i] = std::clamp(v - dv * flowK + r2 * t, 0.0f, 0.99999f);
              }
            });
          }
          // Drop the grains, in order (so the last one in a cell is always
          // the same one), counting the piles.
          static thread_local std::vector<std::int32_t> owner;
          static thread_local std::vector<std::uint16_t> pile;
          owner.assign(N, -1);
          pile.assign(N, 0);
          for (std::size_t i = 0; i < N; ++i) {
            const std::size_t cell = static_cast<std::size_t>(gv[i] * GH) * GW +
                                     static_cast<std::size_t>(gu[i] * GW);
            owner[cell] = static_cast<std::int32_t>(i);
            if (pile[cell] < 60000) ++pile[cell];
          }
          // Each grain's colour: the picture at the centre of its own cell.
          static thread_local std::vector<std::array<S, 4>> colour;
          colour.resize(N);
          for (std::size_t i = 0; i < N; ++i) {
            const int cx = std::min(W - 1, static_cast<int>(i % static_cast<std::size_t>(GW)) * grain + grain / 2);
            const int cy = std::min(H - 1, static_cast<int>(i / static_cast<std::size_t>(GW)) * grain + grain / 2);
            std::memcpy(colour[i].data(), pixels.data() + (static_cast<std::size_t>(cy) * W + cx) * 4, 4 * sizeof(S));
          }
          const std::int32_t* own = owner.data();
          const std::uint16_t* piles = pile.data();
          const std::array<S, 4>* col = colour.data();
          const int a256 = static_cast<int>(std::lround(amt * 256.0));
          detail::parallelRows(H, W, [&](int firstRow, int lastRow) {
            for (int y = firstRow; y < lastRow; ++y) {
              S* row = pixels.data() + static_cast<std::size_t>(y) * W * 4;
              const std::size_t base = static_cast<std::size_t>(y / grain) * GW;
              for (int x = 0; x < W; ++x) {
                const std::size_t cell = base + static_cast<std::size_t>(x / grain);
                Sum r = 10, g = 18, b = 10;   // the bare plate
                if (own[cell] >= 0) {
                  const std::array<S, 4>& c = col[static_cast<std::size_t>(own[cell])];
                  // A deep pile catches the light, but never so much that
                  // the grain loses its colour to white.
                  const int lift = piles[cell] > 2 ? std::min(60, (piles[cell] - 2) * 8) : 0;
                  r = detail::lifted(c[0], lift);
                  g = detail::lifted(c[1], lift);
                  b = detail::lifted(c[2], lift);
                }
                S* d = row + static_cast<std::size_t>(x) * 4;
                d[0] = detail::toward256(d[0], r, a256);
                d[1] = detail::toward256(d[1], g, a256);
                d[2] = detail::toward256(d[2], b, a256);
              }
            }
          });
          break;
        }
        // FLUID. The picture under water on the plate: the wave equation on a
        // fixed grid (the same behaviour at any raster), driven in the
        // plate's own pattern at that pattern's own frequency so it rings in
        // that shape, then the picture seen through the surface -- bent by
        // its slope and lit where it focuses the light. A new note drives a
        // new pattern and the water reorganises; settle is how long the old
        // waves last.
        constexpr int FW = 256;
        const int FH = std::max(16, static_cast<int>(std::lround(FW * static_cast<double>(H) / W)));
        const std::size_t cells = static_cast<std::size_t>(FW) * FH;
        // [FW, FH, step] then h[cells], vel[cells].
        const std::size_t bytes = (3 + 2 * cells) * sizeof(float);
        if (store.size() != bytes || reinterpret_cast<const float*>(store.data())[1] != static_cast<float>(FH)) {
          store.assign(bytes, 0);
          float* head = reinterpret_cast<float*>(store.data());
          head[0] = static_cast<float>(FW);
          head[1] = static_cast<float>(FH);
        }
        float* head = reinterpret_cast<float*>(store.data());
        float* hgt = head + 3;
        float* vel = hgt + cells;
        if (!hold) {
          constexpr float c2 = 0.22f;
          const float damp = static_cast<float>(1.0 - (0.004 + (1.0 - pF) * 0.06));
          const double w = std::sqrt(static_cast<double>(c2)) * kPi * std::hypot(m / FW, n / FH);
          // Drive so the ringing settles near unit height whatever the mode
          // and the settle time: a damped oscillator driven at resonance
          // holds vel ~ drive / loss, and height ~ vel / w.
          const double driveK = w * (1.0 - static_cast<double>(damp));
          static thread_local std::vector<float> drivePattern;
          drivePattern.resize(cells);
          for (int y = 0; y < FH; ++y)
            for (int x = 0; x < FW; ++x)
              drivePattern[static_cast<std::size_t>(y) * FW + x] =
                plate(static_cast<float>(x) / FW, static_cast<float>(y) / FH);
          for (int sub = 0; sub < 4; ++sub) {
            head[2] += 1.0f;
            const float drive = static_cast<float>(driveK * std::sin(w * head[2]));
            for (int y = 1; y < FH - 1; ++y) {
              for (int x = 1; x < FW - 1; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * FW + x;
                const float lap = hgt[i - 1] + hgt[i + 1] + hgt[i - FW] + hgt[i + FW] - 4.0f * hgt[i];
                vel[i] = (vel[i] + c2 * lap + drive * drivePattern[i]) * damp;
              }
            }
            for (std::size_t i = 0; i < cells; ++i) hgt[i] += vel[i];
          }
        }
        // Slope and curvature per cell, then read bilinearly per pixel.
        static thread_local std::vector<float> slopeX, slopeY, curve;
        slopeX.assign(cells, 0.0f);
        slopeY.assign(cells, 0.0f);
        curve.assign(cells, 0.0f);
        for (int y = 1; y < FH - 1; ++y) {
          for (int x = 1; x < FW - 1; ++x) {
            const std::size_t i = static_cast<std::size_t>(y) * FW + x;
            slopeX[i] = hgt[i + 1] - hgt[i - 1];
            slopeY[i] = hgt[i + FW] - hgt[i - FW];
            curve[i] = hgt[i - 1] + hgt[i + 1] + hgt[i - FW] + hgt[i + FW] - 4.0f * hgt[i];
          }
        }
        static thread_local std::vector<S> under;
        under.assign(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(count * 4));
        const S* src = under.data();
        const float* sx = slopeX.data();
        const float* sy = slopeY.data();
        const float* cv = curve.data();
        // The surface's own scale: a unit wave of this mode has slope
        // (over two cells) about 2k and curvature about k^2. Dividing by
        // those makes wave height and light mean the same at every note.
        const float kCell = static_cast<float>(kPi * std::hypot(m / FW, n / FH));
        const float slopeNorm = 1.0f / (2.0f * kCell);
        const float curveNorm = 1.0f / (kCell * kCell);
        // Bend in output pixels: up to ~3% of the width at full wave height.
        const float refr = static_cast<float>(W * (0.002 + pC * 0.03));
        const float light = static_cast<float>(pD * 0.75);
        const int a256 = static_cast<int>(std::lround(amt * 256.0));
        detail::parallelRows(H, W, [&](int firstRow, int lastRow) {
          for (int y = firstRow; y < lastRow; ++y) {
            const float gy = (static_cast<float>(y) + 0.5f) * FH / H - 0.5f;
            const int y0 = std::clamp(static_cast<int>(std::floor(gy)), 0, FH - 2);
            const float fy = std::clamp(gy - static_cast<float>(y0), 0.0f, 1.0f);
            S* row = pixels.data() + static_cast<std::size_t>(y) * W * 4;
            for (int x = 0; x < W; ++x) {
              const float gx = (static_cast<float>(x) + 0.5f) * FW / W - 0.5f;
              const int x0 = std::clamp(static_cast<int>(std::floor(gx)), 0, FW - 2);
              const float fx2 = std::clamp(gx - static_cast<float>(x0), 0.0f, 1.0f);
              const std::size_t i = static_cast<std::size_t>(y0) * FW + x0;
              auto bil = [&](const float* f) {
                const float top = f[i] + (f[i + 1] - f[i]) * fx2;
                const float bot = f[i + FW] + (f[i + FW + 1] - f[i + FW]) * fx2;
                return top + (bot - top) * fy;
              };
              // tanh: a wave that rings up past unit height bends and lights
              // a little more, never without limit.
              const int rx = std::clamp(static_cast<int>(std::lround(x + std::tanh(bil(sx) * slopeNorm) * refr)), 0, W - 1);
              const int ry = std::clamp(static_cast<int>(std::lround(y + std::tanh(bil(sy) * slopeNorm) * refr)), 0, H - 1);
              const float gain = 1.0f - std::tanh(bil(cv) * curveNorm) * light;
              const S* s = src + (static_cast<std::size_t>(ry) * W + rx) * 4;
              S* d = row + static_cast<std::size_t>(x) * 4;
              for (int ch = 0; ch < 3; ++ch) {
                const Sum lit = detail::litBy(s[ch], gain);
                d[ch] = detail::toward256(d[ch], lit, a256);
              }
            }
          }
        });
        break;
      }
      // CHLADNI -- the shape a sound makes.
      //
      // Bow the edge of a metal plate with sand on it and the sand runs away
      // from everywhere that is moving, piling up along the lines that happen
      // to be standing still. Those lines are the nodes of the plate's
      // vibration; Chladni catalogued them in 1787, and they are why violins
      // are the shape they are.
      //
      // The picture is the sand. Every pixel walks DOWN the slope of the
      // plate's amplitude until it is standing somewhere that is not moving,
      // so the image gathers itself into the figure of whichever note the
      // plate is being played at.
      //
      // The mode numbers are the note. Whole numbers give the clean classical
      // figures; between them the plate is being driven at a frequency it
      // does not want and the pattern is correspondingly unresolved -- which
      // is what a real plate does, and worth keeping rather than quantising
      // away.
      const double m = 1.0 + pA * 8.0;
      const double n = 1.0 + pB * 8.0;
      const double pull = amt * std::max(ctx.width, ctx.height) * 0.06 * (0.2 + pC);
      const double glow = pD;
      const double kPi = 3.141592653589793;
      // SEPARABLE, so the sines are tables rather than per-pixel work.
      //
      // The plate is sin(m.pi.u).sin(n.pi.v) - sin(n.pi.u).sin(m.pi.v), and
      // the first attempt evaluated that five times per pixel to get the
      // value and its slope: twenty sines per pixel, which cost 24ms at 1080p
      // and was the entire effect. But u depends only on x and v only on y,
      // so two tables of width and three rows of constants replace all of it,
      // and the inner loop does no trigonometry at all.
      std::vector<double> sinMu(static_cast<std::size_t>(ctx.width));
      std::vector<double> sinNu(static_cast<std::size_t>(ctx.width));
      const double invW = 1.0 / std::max(1, ctx.width - 1);
      const double invH = 1.0 / std::max(1, ctx.height - 1);
      for (int x = 0; x < ctx.width; ++x) {
        const double u = x * invW;
        sinMu[static_cast<std::size_t>(x)] = std::sin(m * kPi * u);
        sinNu[static_cast<std::size_t>(x)] = std::sin(n * kPi * u);
      }
      const detail::PictureCopy<S> source(pixels, count * 4);
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const int yUp = std::max(0, y - 1);
          const int yDn = std::min(ctx.height - 1, y + 1);
          // Three rows of constants: this row and the two the vertical
          // difference needs.
          const double sinMv = std::sin(m * kPi * (y * invH));
          const double sinNv = std::sin(n * kPi * (y * invH));
          const double sinMvUp = std::sin(m * kPi * (yUp * invH));
          const double sinNvUp = std::sin(n * kPi * (yUp * invH));
          const double sinMvDn = std::sin(m * kPi * (yDn * invH));
          const double sinNvDn = std::sin(n * kPi * (yDn * invH));
          S* dst = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          for (int x = 0; x < ctx.width; ++x) {
            const int xm = std::max(0, x - 1);
            const int xp = std::min(ctx.width - 1, x + 1);
            const double su = sinMu[static_cast<std::size_t>(x)];
            const double sn = sinNu[static_cast<std::size_t>(x)];
            const double a = su * sinNv - sn * sinMv;
            const double mag = std::fabs(a);
            // Downhill on |amplitude|, by one finite difference each way. A
            // grain of sand does not know where the node is; it only knows
            // which way is quieter, and that is enough to find it.
            const double dx =
              std::fabs(sinMu[static_cast<std::size_t>(xp)] * sinNv -
                        sinNu[static_cast<std::size_t>(xp)] * sinMv) -
              std::fabs(sinMu[static_cast<std::size_t>(xm)] * sinNv -
                        sinNu[static_cast<std::size_t>(xm)] * sinMv);
            const double dy = std::fabs(su * sinNvDn - sn * sinMvDn) -
                              std::fabs(su * sinNvUp - sn * sinMvUp);
            const double len = std::sqrt(dx * dx + dy * dy) + 1e-6;
            // Scaled by how far from a node it is: pixels already on a line
            // stay put and ones out in the middle of a moving region travel
            // furthest, which is what makes the lines sharpen rather than the
            // whole picture sliding sideways.
            const double travel = pull * std::min(1.0, mag * 2.0);
            const int sx = std::clamp(
              static_cast<int>(std::lround(x - dx / len * travel)), 0, ctx.width - 1);
            const int sy = std::clamp(
              static_cast<int>(std::lround(y - dy / len * travel)), 0, ctx.height - 1);
            const S* sp =
              source.data() + (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
            S* dp = dst + static_cast<std::size_t>(x) * 4;
            // The lines themselves lit, the way a ridge of sand catches a
            // raking light.
            const double onNode = 1.0 - std::min(1.0, mag * 3.0);
            const double onLine = glow * onNode * onNode * onNode;
            for (int c = 0; c < 3; ++c) {
              dp[c] = detail::put<S>(sp[c] + onLine * 200.0, sp[c]);
            }
          }
        }
      });
      break;
    }
    case CueEffectKind::Wavefront: {
      // WAVEFRONT — the wave equation, not a wobble.
      //
      // Every "ripple" in every video app is a sine function of distance from
      // a point: it looks like a wave and behaves like nothing. This solves
      // the actual equation, d2u/dt2 = c^2 * laplacian(u), on a grid seeded
      // from the picture's own brightness. Which means it has INERTIA -- the
      // thing sine displacement has not got.
      //
      // What inertia buys you: waves that leave their source and keep going;
      // that pass THROUGH each other and interfere, adding where crests meet
      // and cancelling where a crest meets a trough; and that reflect off the
      // edges of the frame and come back. None of that can be faked with a
      // sine, and all of it is what a real surface does.
      // A coarse field on purpose: this is a WAVE, and the fronts are large
      // compared with a pixel. A quarter-resolution grid cost 17ms at 1080p
      // to resolve detail the wave does not have.
      const int gw = std::clamp(ctx.width / 6, 32, 360);
      const int gh = std::clamp(ctx.height / 6, 32, 360);
      const std::size_t cells = static_cast<std::size_t>(gw) * gh;
      // Courant limit: above ~0.5 for a 2D grid the integration goes
      // unstable and the whole field explodes into noise within a few steps.
      // This is a hard ceiling, not a taste decision.
      const double c2 = 0.06 + pA * 0.36;
      const int iters = 6 + static_cast<int>(pB * 54.0);
      const double damp = 1.0 - (0.0005 + pC * 0.02);
      std::vector<float> u(cells, 0.0f), uPrev(cells, 0.0f), uNext(cells, 0.0f);
      // Seeded from brightness, AVERAGED over the cell it stands for and
      // mean-removed.
      //
      // Point-sampling one pixel per cell seeds the plate with the picture's
      // highest frequencies, and a wave equation handed noise gives noise
      // back -- correctly, which is the trap. Averaging the block makes the
      // initial displacement smooth enough that what propagates is a
      // wavefront rather than the aliasing. Removing the mean matters too:
      // leave it in and the whole plate starts displaced the same way and
      // sloshes as one lump instead of rippling.
      double mean = 0.0;
      for (int gy = 0; gy < gh; ++gy) {
        const int y0 = gy * ctx.height / gh;
        const int y1 = std::max(y0 + 1, (gy + 1) * ctx.height / gh);
        for (int gx = 0; gx < gw; ++gx) {
          const int x0 = gx * ctx.width / gw;
          const int x1 = std::max(x0 + 1, (gx + 1) * ctx.width / gw);
          double sum = 0.0;
          int n = 0;
          for (int sy = y0; sy < y1; ++sy) {
            const S* row =
              pixels.data() + static_cast<std::size_t>(sy) * ctx.width * 4;
            for (int sx = x0; sx < x1; ++sx) {
              const S* p = row + static_cast<std::size_t>(sx) * 4;
              sum += p[0] * 0.299 + p[1] * 0.587 + p[2] * 0.114;
              ++n;
            }
          }
          const double l = sum / (std::max(1, n) * 255.0);
          u[static_cast<std::size_t>(gy) * gw + gx] = static_cast<float>(l);
          mean += l;
        }
      }
      mean /= static_cast<double>(cells);
      for (float& value : u) value -= static_cast<float>(mean);
      uPrev = u;
      // Persistent threads on a barrier, as reaction-diffusion learned: many
      // small DEPENDENT steps, and dispatching each one was 1.8x slower than
      // a single core.
      detail::iteratedBands(iters, gh, 24, [&](int, int firstRow, int lastRow) {
        for (int gy = firstRow; gy < lastRow; ++gy) {
          const int ym = std::max(0, gy - 1), yp = std::min(gh - 1, gy + 1);
          const float* mid = u.data() + static_cast<std::size_t>(gy) * gw;
          const float* up  = u.data() + static_cast<std::size_t>(ym) * gw;
          const float* dn  = u.data() + static_cast<std::size_t>(yp) * gw;
          const float* old = uPrev.data() + static_cast<std::size_t>(gy) * gw;
          float* out = uNext.data() + static_cast<std::size_t>(gy) * gw;
          for (int gx = 0; gx < gw; ++gx) {
            const int xm = std::max(0, gx - 1), xp = std::min(gw - 1, gx + 1);
            const float lap = mid[xm] + mid[xp] + up[gx] + dn[gx] - 4.0f * mid[gx];
            // The two-step form: the new displacement depends on the
            // previous TWO, which is where the memory of motion lives.
            out[gx] = static_cast<float>(
              (2.0 * mid[gx] - old[gx] + c2 * lap) * damp);
          }
        }
      }, [&](int) { u.swap(uPrev); u.swap(uNext); });
      // Slope displaces the picture; height lights it.
      //
      // The scale is small ON PURPOSE. The first version used half the frame
      // width per unit of slope, and since the grid slopes are order 0.1 that
      // is a hundred-pixel jump between neighbouring cells: the picture came
      // out as speckle and looked like an unstable solver rather than what it
      // was, an enormous displacement of a perfectly good wave.
      const double bend = amt * std::max(ctx.width, ctx.height) * 0.02;
      const double relief = pD;
      const double gxScale = static_cast<double>(gw) / ctx.width;
      const double gyScale = static_cast<double>(gh) / ctx.height;
      const detail::PictureCopy<S> source(pixels, count * 4);
      // The field is read BILINEARLY, not per grid cell.
      //
      // Taking the nearest cell put visible square blocks across the picture
      // — the grid showing through, which is the one thing a wave must not
      // look like. Interpolating costs four reads instead of one and the
      // blocks go away entirely; the wave is smooth by nature, so this is
      // reconstructing it rather than smoothing it over.
      // sampleX / sampleY, not fx / fy: `fx` is the CueEffect being applied,
      // in scope for this whole function.
      auto fieldAt = [&](double sampleX, double sampleY) {
        sampleX = std::clamp(sampleX, 0.0, gw - 1.0);
        sampleY = std::clamp(sampleY, 0.0, gh - 1.0);
        const int x0 = static_cast<int>(sampleX), y0 = static_cast<int>(sampleY);
        const int x1 = std::min(gw - 1, x0 + 1), y1 = std::min(gh - 1, y0 + 1);
        const double tx = sampleX - x0, ty = sampleY - y0;
        const double a = u[static_cast<std::size_t>(y0) * gw + x0];
        const double b = u[static_cast<std::size_t>(y0) * gw + x1];
        const double c = u[static_cast<std::size_t>(y1) * gw + x0];
        const double e = u[static_cast<std::size_t>(y1) * gw + x1];
        return (a * (1.0 - tx) + b * tx) * (1.0 - ty) +
               (c * (1.0 - tx) + e * tx) * ty;
      };
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const double fy = y * gyScale;
          S* dst = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          for (int x = 0; x < ctx.width; ++x) {
            const double sampleX = x * gxScale;
            const double here = fieldAt(sampleX, fy);
            const double sx = fieldAt(sampleX + 1.0, fy) - fieldAt(sampleX - 1.0, fy);
            const double sy = fieldAt(sampleX, fy + 1.0) - fieldAt(sampleX, fy - 1.0);
            const int px = std::clamp(
              static_cast<int>(std::lround(x + sx * bend)), 0, ctx.width - 1);
            const int py = std::clamp(
              static_cast<int>(std::lround(y + sy * bend)), 0, ctx.height - 1);
            const S* sp =
              source.data() + (static_cast<std::size_t>(py) * ctx.width + px) * 4;
            S* dp = dst + static_cast<std::size_t>(x) * 4;
            const double lift = 1.0 + here * relief * 3.0;
            for (int c = 0; c < 3; ++c) {
              dp[c] = detail::put<S>(sp[c] * std::max(0.0, lift), sp[c]);
            }
          }
        }
      });
      break;
    }
    case CueEffectKind::Crystallise: {
      // CRYSTALLISE — grain growth, not a mosaic.
      //
      // A mosaic filter divides the frame into a grid. Metal does not
      // solidify on a grid: crystals NUCLEATE at scattered points and grow
      // outward until they run into each other, and where they meet is a
      // grain boundary. The cell each pixel ends up in is the one whose seed
      // reached it first, which is a Voronoi diagram — and if the seeds grow
      // at different speeds it stops being Voronoi and starts being the
      // irregular, shard-like structure you see in a polished metal section.
      //
      // Each grain then gets a facet NORMAL from the direction back to its
      // own seed, so the light catches it. That is what separates this from
      // a blur into blobs: the grains have faces, and faces have angles.
      const int cell = std::max(2, static_cast<int>(std::lround(
        std::max(4, static_cast<int>(6 + pA * 90.0)) * ctx.pixelScale)));
      const double facet = pB;
      const double wobble = pC;
      const double edgeDark = pD;
      // Seeds on a jittered lattice: one per cell, displaced inside it. A
      // regular lattice gives a honeycomb, full jitter gives natural
      // scattering, and the difference between those is what "irregularity"
      // means here.
      const int cols = std::max(1, ctx.width / cell + 2);
      const int rows = std::max(1, ctx.height / cell + 2);
      struct Seed { float x, y, speed; };
      std::vector<Seed> seeds(static_cast<std::size_t>(cols) * rows);
      for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
          std::uint32_t h = static_cast<std::uint32_t>(c) * 374761393u + static_cast<std::uint32_t>(r) * 668265263u;
          h = (h ^ (h >> 13)) * 1274126177u;
          const double jx = ((h >> 8) & 0xFFFF) / 65535.0 - 0.5;
          const double jy = ((h >> 20) & 0x7FF) / 2047.0 - 0.5;
          const double js = ((h >> 3) & 0x1F) / 31.0;
          Seed& s = seeds[static_cast<std::size_t>(r) * cols + c];
          s.x = static_cast<float>((c - 0.5) * cell + jx * cell * wobble);
          s.y = static_cast<float>((r - 0.5) * cell + jy * cell * wobble);
          // Different growth RATES are what make it crystals rather than
          // Voronoi cells: a fast grain swallows its slower neighbours and
          // comes out long and angular.
          s.speed = static_cast<float>(1.0 - js * wobble * 0.75);
        }
      }
      const detail::PictureCopy<S> source(pixels, count * 4);
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          S* dst = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          const int r0 = std::clamp(y / cell, 0, rows - 1);
          for (int x = 0; x < ctx.width; ++x) {
            const int c0 = std::clamp(x / cell, 0, cols - 1);
            // Only the neighbouring lattice cells can own this pixel, so the
            // search is nine seeds rather than all of them -- which is the
            // difference between real time and not.
            double best = 1e30, second = 1e30;
            int bestIdx = -1;
            for (int dr = 0; dr <= 2; ++dr) {
              const int rr = std::clamp(r0 + dr - 1, 0, rows - 1);
              for (int dc = 0; dc <= 2; ++dc) {
                const int cc = std::clamp(c0 + dc - 1, 0, cols - 1);
                const std::size_t si = static_cast<std::size_t>(rr) * cols + cc;
                const double ddx = x - seeds[si].x;
                const double ddy = y - seeds[si].y;
                // Divided by growth rate: "when did this grain arrive
                // here", not "how far away is the seed".
                //
                // Compared SQUARED. The ordering is identical because both
                // are positive, and it takes nine square roots per pixel out
                // of the inner loop -- eighteen million a frame at 1080p,
                // which was most of what this cost.
                const double sp2 = std::max(0.15f, seeds[si].speed);
                const double t = (ddx * ddx + ddy * ddy) / (sp2 * sp2);
                if (t < best) { second = best; best = t; bestIdx = static_cast<int>(si); }
                else if (t < second) { second = t; }
              }
            }
            if (bestIdx < 0) continue;
            const Seed& s = seeds[static_cast<std::size_t>(bestIdx)];
            const int sx = std::clamp(static_cast<int>(std::lround(s.x)), 0, ctx.width - 1);
            const int sy = std::clamp(static_cast<int>(std::lround(s.y)), 0, ctx.height - 1);
            const S* sp =
              source.data() + (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
            // The facet: the direction from the seed out to this pixel IS
            // the surface normal of that face, so one dot product with a
            // fixed light gives the shading.
            const double nx = (x - s.x) / std::max(1.0, static_cast<double>(cell));
            const double ny = (y - s.y) / std::max(1.0, static_cast<double>(cell));
            const double lit = 1.0 + (nx * 0.7 + ny * -0.7) * facet;
            // Where the two nearest arrival times are close, the pixel is on
            // a boundary -- the standard way to find a Voronoi edge without
            // tracing one.
            // Back to real distances for the boundary test, which is the
            // only place the actual arrival TIME matters rather than its
            // order. Two roots per pixel instead of nine.
            const double edge = 1.0 - edgeDark *
              std::exp(-std::fabs(std::sqrt(best) - std::sqrt(second)) * 0.55);
            S* dp = dst + static_cast<std::size_t>(x) * 4;
            for (int ch = 0; ch < 3; ++ch) {
              const double crystal = sp[ch] * lit * edge;
              const S* orig =
                source.data() + (static_cast<std::size_t>(y) * ctx.width + x) * 4;
              dp[ch] = detail::put<S>(orig[ch] * (1.0 - amt) + crystal * amt, std::min(orig[ch], sp[ch]));
            }
          }
        }
      });
      break;
    }

    case CueEffectKind::Scotopic: {
      // SCOTOPIC — your own eyes, as an effect.
      //
      // The retina has two systems. Rods are fast, sensitive, and completely
      // colour-blind. Cones see colour and are slow and need light. In the
      // dark the rods take over, which is why night has no colour, why you
      // see faint things better by not looking straight at them, and why
      // moonlight photographs blue but never looks blue at the time.
      //
      // So: the brightness runs at full speed and the COLOUR lags behind it.
      // Move something and it goes grey as it moves, its colour catching up
      // a moment later. Nothing else in any effects rack does this, and
      // everybody has experienced it.
      //
      // The Purkinje shift is the other half — as the rods take over, peak
      // sensitivity slides from yellow-green toward blue-green, which is the
      // real reason night reads as blue.
      if (!state) {
        break;   // no memory from this caller: do nothing rather than pretend
      }
      std::vector<std::uint8_t>& lag = *state;
      const std::size_t bytes = count * 4 * sizeof(S);
      if (lag.size() != bytes) {
        // Seed and CARRY ON, rather than seeding and returning.
        //
        // Only the lag needs a previous frame; the rod/cone mix is a property
        // of this frame alone and has no reason to wait. Returning here meant
        // the first call left the picture untouched -- and on a PAUSED clip
        // there is no second call, so the one unchanged upload was all you
        // ever saw. The effect read as completely dead while being perfectly
        // correct on the second frame it never got.
        lag.resize(bytes);
        std::memcpy(lag.data(), pixels.data(), bytes);
      }
      // How far behind the cones run. At full lag the colour takes about a
      // second to arrive, which is roughly true of dark adaptation and is
      // also about as long as looks intentional rather than broken.
      const double follow = 1.0 - amt * (0.5 + pA * 0.46);
      // How dark it has to be before the rods win.
      const double threshold = 0.15 + pB * 0.7;
      const double purkinje = pC;
      const bool hold = ctx.stateHold;
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const std::size_t row = static_cast<std::size_t>(y) * ctx.width * 4;
          S* live = pixels.data() + row;
          S* slow = reinterpret_cast<S*>(lag.data()) + row;
          for (int x = 0; x < ctx.width; ++x) {
            S* lp = live + static_cast<std::size_t>(x) * 4;
            S* mp = slow + static_cast<std::size_t>(x) * 4;
            // The rod signal: fast, achromatic, and weighted toward the
            // green-blue the rods are actually most sensitive to rather than
            // the broadcast luma curve.
            const double rod = (lp[0] * 0.18 + lp[1] * 0.55 + lp[2] * 0.27) / 255.0;
            // How much this pixel is being seen by rods rather than cones.
            // Smooth rather than a hard cut, so the rods take over
            // gradually the way they actually do -- a step here would make
            // an edge appear across the picture at one brightness.
            const double t01 = std::clamp(rod / std::max(1e-6, threshold), 0.0, 1.0);
            const double dark = 1.0 - t01 * t01 * (3.0 - 2.0 * t01);
            for (int c = 0; c < 3; ++c) {
              // The cone signal chases the live one and is what carries
              // colour. Held rather than stepped for any consumer after the
              // first, so two outputs cannot advance it twice.
              const double chased = hold ? mp[c]
                : mp[c] + (lp[c] - mp[c]) * (1.0 - follow);
              if (!hold) mp[c] = detail::carried<S>(chased);
              // Toward the blue-green end as the rods take over: peak
              // sensitivity really does move about 40nm.
              const double tilt = (c == 2 ? 1.0 + purkinje * 0.5
                                 : c == 1 ? 1.0 + purkinje * 0.15
                                          : 1.0 - purkinje * 0.35);
              const double seen = rod * 255.0 * tilt;
              const double mixed = chased * (1.0 - dark) + seen * dark;
              lp[c] = detail::carried<S>(lp[c] * (1.0 - amt) + mixed * amt);
            }
          }
        }
      });
      break;
    }

    case CueEffectKind::GrainFlow: {
      // GRAIN FLOW -- smeared along the picture's own grain.
      //
      // Line integral convolution is how a vector field gets drawn in
      // scientific visualisation: smear noise along the field lines and the
      // flow becomes visible. Point it at an IMAGE's own structure instead of
      // at a fluid and every stroke follows the direction that part of the
      // picture is already running -- along a hair, around a jaw, down the
      // length of a shadow.
      //
      // The direction comes from the STRUCTURE TENSOR, which is the standard
      // way to ask "which way is this bit of picture going": average the
      // gradient outer product over a neighbourhood and take the eigenvector
      // of the smaller eigenvalue. That is the direction of least change --
      // along the feature rather than across it -- and a plain gradient
      // cannot give it, because a gradient says which way is uphill, not
      // which way the ridge runs.
      //
      // The result looks painted rather than filtered, and it comes out of
      // the picture's own content rather than a texture laid over the top.
      //
      // COMPUTED AT HALF RESOLUTION. Measured at full raster this was 119ms
      // at 1080p, and 20ms even with the stroke length turned all the way
      // down -- so the floor alone was over a frame before any smearing
      // happened. The stroke is a SMEAR: its whole job is to destroy detail
      // along one axis, so computing it at half resolution and scaling the
      // result back up loses almost nothing, while the expensive part (a
      // scattered gather per pixel, which is what actually costs) drops by
      // four. The same answer caustics and the video synth reached.
      const double reach = 2.0 + pA * 22.0;
      const double across = pB * 1.5707963267948966;   // rotate the strokes
      const double coherence = pC;
      const int workW = std::max(64, ctx.width / 3);
      const int workH = std::max(64, ctx.height / 3);
      const std::size_t workCount = static_cast<std::size_t>(workW) * workH;
      const detail::PictureCopy<S> source(pixels, count * 4);
      // The working picture, box-averaged down. Averaged rather than
      // point-sampled so the gradients below are of the picture and not of
      // its aliasing.
      std::vector<S> small(workCount * 4, 255);
      detail::parallelRows(workH, workW, [&](int firstRow, int lastRow) {
        for (int wy = firstRow; wy < lastRow; ++wy) {
          const int y0 = wy * ctx.height / workH;
          const int y1 = std::max(y0 + 1, (wy + 1) * ctx.height / workH);
          S* out = small.data() + static_cast<std::size_t>(wy) * workW * 4;
          for (int wx = 0; wx < workW; ++wx) {
            const int x0 = wx * ctx.width / workW;
            const int x1 = std::max(x0 + 1, (wx + 1) * ctx.width / workW);
            Sum acc[3] = {0, 0, 0};
            int n = 0;
            for (int sy = y0; sy < y1; ++sy) {
              const S* row =
                source.data() + static_cast<std::size_t>(sy) * ctx.width * 4;
              for (int sx = x0; sx < x1; ++sx) {
                const S* p = row + static_cast<std::size_t>(sx) * 4;
                acc[0] += p[0]; acc[1] += p[1]; acc[2] += p[2];
                ++n;
              }
            }
            S* dp = out + static_cast<std::size_t>(wx) * 4;
            n = std::max(1, n);
            dp[0] = static_cast<S>(acc[0] / static_cast<Sum>(n));
            dp[1] = static_cast<S>(acc[1] / static_cast<Sum>(n));
            dp[2] = static_cast<S>(acc[2] / static_cast<Sum>(n));
          }
        }
      });
      // Luma and both gradients, ONCE.
      //
      // Written the obvious way -- a lambda converting RGB to luma, called
      // from inside the 3x3 tensor loop -- each pixel converted thirty-six
      // neighbours out of RGB, every one of which a neighbouring pixel had
      // already converted. Two cheap passes first, and the per-pixel work
      // drops to nine reads.
      std::vector<float> luma(workCount), gradX(workCount), gradY(workCount);
      detail::parallelRows(workH, workW, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const S* row = small.data() + static_cast<std::size_t>(y) * workW * 4;
          float* out = luma.data() + static_cast<std::size_t>(y) * workW;
          for (int x = 0; x < workW; ++x) {
            const S* p = row + static_cast<std::size_t>(x) * 4;
            out[x] = static_cast<float>(
              (p[0] * 0.299 + p[1] * 0.587 + p[2] * 0.114) / 255.0);
          }
        }
      });
      detail::parallelRows(workH, workW, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const int ym = std::max(0, y - 1), yp = std::min(workH - 1, y + 1);
          const float* mid = luma.data() + static_cast<std::size_t>(y) * workW;
          const float* up  = luma.data() + static_cast<std::size_t>(ym) * workW;
          const float* dn  = luma.data() + static_cast<std::size_t>(yp) * workW;
          float* gx = gradX.data() + static_cast<std::size_t>(y) * workW;
          float* gy = gradY.data() + static_cast<std::size_t>(y) * workW;
          for (int x = 0; x < workW; ++x) {
            const int xm = std::max(0, x - 1), xp = std::min(workW - 1, x + 1);
            gx[x] = mid[xp] - mid[xm];
            gy[x] = dn[x] - up[x];
          }
        }
      });
      // Half the reach, because the raster is half the size and the stroke
      // is measured in pictures rather than in pixels.
      const int steps = std::clamp(static_cast<int>(reach) / 3, 1, 9);
      const double spacing = 1.5;
      // Hoisted: constant for the whole frame, and computing them per pixel
      // was four million trig calls.
      const double turn = std::cos(across), lift = std::sin(across);
      std::vector<double> taper(static_cast<std::size_t>(steps) * 2 + 1);
      double taperTotal = 0.0;
      for (int s = -steps; s <= steps; ++s) {
        const double t = static_cast<double>(s) / steps;
        const double w = 1.0 - t * t;
        taper[static_cast<std::size_t>(s + steps)] = w;
        taperTotal += w;
      }
      const double taperInv = 1.0 / std::max(1e-9, taperTotal);
      // The coherence curve as a table: std::pow with a runtime exponent,
      // once per pixel, is a lot of calls to a function only ever asked
      // about a value between 0 and 1.
      double anisLut[257];
      for (int i = 0; i <= 256; ++i) {
        anisLut[i] = std::pow(i / 256.0, 1.0 + coherence * 4.0);
      }
      std::vector<S> stroked(workCount * 4, 255);
      std::vector<float> weightField(workCount, 0.0f);
      detail::parallelRows(workH, workW, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const int ym = std::max(0, y - 1), yp = std::min(workH - 1, y + 1);
          S* dst = stroked.data() + static_cast<std::size_t>(y) * workW * 4;
          float* wOut = weightField.data() + static_cast<std::size_t>(y) * workW;
          for (int x = 0; x < workW; ++x) {
            const int xm = std::max(0, x - 1), xp = std::min(workW - 1, x + 1);
            double jxx = 0.0, jyy = 0.0, jxy = 0.0;
            for (int wy = ym; wy <= yp; ++wy) {
              const float* gxRow = gradX.data() + static_cast<std::size_t>(wy) * workW;
              const float* gyRow = gradY.data() + static_cast<std::size_t>(wy) * workW;
              for (int wx = xm; wx <= xp; ++wx) {
                const double gx = gxRow[wx], gy = gyRow[wx];
                jxx += gx * gx;
                jyy += gy * gy;
                jxy += gx * gy;
              }
            }
            const double diff = jxx - jyy;
            const double root = std::sqrt(diff * diff + 4.0 * jxy * jxy);
            const double lambdaBig = 0.5 * (jxx + jyy + root);
            const double lambdaSmall = 0.5 * (jxx + jyy - root);
            double dirX = jxy;
            double dirY = lambdaBig - jxx;
            const double len = std::sqrt(dirX * dirX + dirY * dirY);
            if (len < 1e-9) {
              dirX = 1.0;
              dirY = 0.0;
            } else {
              dirX /= len;
              dirY /= len;
            }
            // flowX / flowY: the stroke direction, not the effect.
            const double flowX = dirX * turn - dirY * lift;
            const double flowY = dirX * lift + dirY * turn;
            // How ANISOTROPIC this neighbourhood is. A flat area has no
            // direction worth following, and stroking it anyway is what makes
            // a naive version look like a plain blur.
            const double sum = lambdaBig + lambdaSmall + 1e-9;
            const double anis = (lambdaBig - lambdaSmall) / sum;
            wOut[x] = static_cast<float>(
              anisLut[std::clamp(static_cast<int>(anis * 256.0), 0, 256)]);
            double acc[3] = {0.0, 0.0, 0.0};
            for (int s = -steps; s <= steps; ++s) {
              const double w = taper[static_cast<std::size_t>(s + steps)];
              const int px = std::clamp(
                static_cast<int>(std::lround(x + flowX * s * spacing)), 0, workW - 1);
              const int py = std::clamp(
                static_cast<int>(std::lround(y + flowY * s * spacing)), 0, workH - 1);
              const S* sp =
                small.data() + (static_cast<std::size_t>(py) * workW + px) * 4;
              acc[0] += sp[0] * w;
              acc[1] += sp[1] * w;
              acc[2] += sp[2] * w;
            }
            S* dp = dst + static_cast<std::size_t>(x) * 4;
            for (int c = 0; c < 3; ++c) {
              dp[c] = detail::carried<S>(acc[c] * taperInv);
            }
          }
        }
      });
      // Back up to full size, bilinear, and blended against the original by
      // how much structure there was to follow. Bilinear rather than nearest
      // because a stroke scaled up with nearest gets a staircase along its
      // own length, which is the one direction it must be smooth in.
      const double sxScale = static_cast<double>(workW) / ctx.width;
      const double syScale = static_cast<double>(workH) / ctx.height;
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const double fy = std::clamp(y * syScale - 0.5, 0.0, workH - 1.0);
          const int y0 = static_cast<int>(fy);
          const int y1 = std::min(workH - 1, y0 + 1);
          const double ty = fy - y0;
          S* dst = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          const S* src = source.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          for (int x = 0; x < ctx.width; ++x) {
            const double fx2 = std::clamp(x * sxScale - 0.5, 0.0, workW - 1.0);
            const int x0 = static_cast<int>(fx2);
            const int x1 = std::min(workW - 1, x0 + 1);
            const double tx = fx2 - x0;
            const std::size_t i00 = (static_cast<std::size_t>(y0) * workW + x0);
            const std::size_t i01 = (static_cast<std::size_t>(y0) * workW + x1);
            const std::size_t i10 = (static_cast<std::size_t>(y1) * workW + x0);
            const std::size_t i11 = (static_cast<std::size_t>(y1) * workW + x1);
            const double w00 = (1.0 - tx) * (1.0 - ty), w01 = tx * (1.0 - ty);
            const double w10 = (1.0 - tx) * ty,         w11 = tx * ty;
            const double weight = weightField[i00] * w00 + weightField[i01] * w01 +
                                  weightField[i10] * w10 + weightField[i11] * w11;
            const double blend = amt * weight;
            S* dp = dst + static_cast<std::size_t>(x) * 4;
            const S* here = src + static_cast<std::size_t>(x) * 4;
            for (int c = 0; c < 3; ++c) {
              const double s = stroked[i00 * 4 + c] * w00 + stroked[i01 * 4 + c] * w01 +
                               stroked[i10 * 4 + c] * w10 + stroked[i11 * 4 + c] * w11;
              dp[c] = detail::carried<S>(here[c] * (1.0 - blend) + s * blend);
            }
          }
        }
      });
      break;
    }
    case CueEffectKind::SlitScan: {
      // SLIT SCAN — one frame holding many different moments.
      //
      // A film camera with a slit instead of a shutter records a different
      // instant in every column. Here the same thing: the output is a stored
      // frame, and only a narrow band of it is refreshed from the live
      // picture each time, sweeping across. Everything the band has already
      // passed is a photograph of when it passed.
      //
      // Move in front of it and you smear across the frame; hold still and
      // it resolves back into an ordinary picture. That is the whole trick,
      // and it costs one frame of memory rather than a queue of them.
      if (!state) {
        break;   // no memory from this caller: leave the picture alone
      }
      std::vector<std::uint8_t>& kept = *state;
      const std::size_t bytes = count * 4 * sizeof(S);
      if (kept.size() != bytes) {
        kept.resize(bytes);
        std::memcpy(kept.data(), pixels.data(), bytes);
      }
      S* const held = reinterpret_cast<S*>(kept.data());
      const bool vertical = pC > 0.5;
      const bool backwards = std::fmod(pC, 0.5) > 0.25;
      const int span = vertical ? ctx.height : ctx.width;
      // The slit is at least one line wide however low the parameter goes:
      // a zero-width slit refreshes nothing and the picture freezes solid.
      const int slit = std::max(1, static_cast<int>(span * (0.02 + pB * 0.35)));
      const double rate = 0.15 + pA * 2.5;
      int head = static_cast<int>(std::llround(ctx.frameIndex * rate)) % std::max(1, span);
      if (backwards) head = span - 1 - head;
      if (!ctx.stateHold) {
        // Refresh the band, then hand back the whole stored frame.
        for (int k = 0; k < slit; ++k) {
          const int line = ((head + k) % span + span) % span;
          if (vertical) {
            const std::size_t row = static_cast<std::size_t>(line) * ctx.width * 4;
            std::copy(pixels.begin() + row, pixels.begin() + row + ctx.width * 4,
                      held + row);
          } else {
            for (int y = 0; y < ctx.height; ++y) {
              const std::size_t at = (static_cast<std::size_t>(y) * ctx.width + line) * 4;
              held[at] = pixels[at];
              held[at + 1] = pixels[at + 1];
              held[at + 2] = pixels[at + 2];
            }
          }
        }
      }
      detail::parallelRows(ctx.height, ctx.width, [&](int y0, int y1) {
        const std::size_t from = static_cast<std::size_t>(y0) * ctx.width * 4;
        const std::size_t to = static_cast<std::size_t>(y1) * ctx.width * 4;
        for (std::size_t i = from; i < to; i += 4) {
          pixels[i] = detail::carried<S>(pixels[i] * (1.0 - amt) + held[i] * amt);
          pixels[i + 1] = detail::carried<S>(pixels[i + 1] * (1.0 - amt) + held[i + 1] * amt);
          pixels[i + 2] = detail::carried<S>(pixels[i + 2] * (1.0 - amt) + held[i + 2] * amt);
        }
      });
      break;
    }

    case CueEffectKind::Ferrofluid: {
      // FERROFLUID — the bright parts stand up in spikes.
      //
      // A magnetised fluid over a magnet breaks into a field of cones,
      // because the field pulls the surface up and gravity pulls it back and
      // the two settle into spikes. Brightness is the field here: the lit
      // parts of the picture lift away from the surface along spokes, the
      // dark parts stay flat, and the whole field turns slowly.
      const double lift = amt * (2.0 + pA * 60.0);
      const int spikes = 3 + static_cast<int>(std::lround(pB * 21.0));
      const double floorLuma = pC * 0.9;
      const double turn = ctx.frameIndex * 0.004;
      const detail::PictureCopy<S> src(pixels);
      const double cx = ctx.width * 0.5, cy = ctx.height * 0.5;
      detail::parallelRows(ctx.height, ctx.width, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
          for (int x = 0; x < ctx.width; ++x) {
            const std::size_t at = (static_cast<std::size_t>(y) * ctx.width + x) * 4;
            const double l = (src[at] * 0.114 + src[at + 1] * 0.587 + src[at + 2] * 0.299) / 255.0;
            double pull = (l - floorLuma) / std::max(0.05, 1.0 - floorLuma);
            if (pull <= 0.0) { continue; }
            pull = std::min(1.0, pull);
            const double dx = x - cx, dy = y - cy;
            const double ang = std::atan2(dy, dx);
            // Along the nearest spoke, so the surface gathers into cones
            // instead of blooming evenly outward.
            const double spoke = std::cos(ang * spikes + turn) * 0.5 + 0.5;
            const double d = lift * pull * spoke;
            // The direction to pull along is the radius vector we already
            // have, normalised -- cos(atan2(dy,dx)) IS dx/r. Two of the three
            // trig calls per pixel were computing a number already in hand,
            // which at 1080p is four million of them a frame.
            const double r = std::sqrt(dx * dx + dy * dy);
            const double ux = r > 0.0001 ? dx / r : 0.0;
            const double uy = r > 0.0001 ? dy / r : 0.0;
            const int sx = std::clamp(static_cast<int>(std::lround(x - ux * d)), 0, ctx.width - 1);
            const int sy = std::clamp(static_cast<int>(std::lround(y - uy * d)), 0, ctx.height - 1);
            const std::size_t from = (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
            pixels[at] = src[from];
            pixels[at + 1] = src[from + 1];
            pixels[at + 2] = src[from + 2];
          }
        }
      });
      break;
    }

    case CueEffectKind::Shatter: {
      // SHATTER — the picture as a dropped pane.
      //
      // A grid of shards, each sliding and turning about its own centre and
      // sampling the picture from where it USED to be. The seams are the
      // point: a shard that has moved shows a piece of somewhere else, so
      // the image stays readable while visibly coming apart.
      const int shard = std::max(2, static_cast<int>(std::lround(
        std::max(4, static_cast<int>(8 + (1.0 - pA) * 120.0)) * ctx.pixelScale)));
      // A DROPPED PANE IS BROKEN BEFORE ANYTHING IS ASKED OF IT. Drift and
      // spin used to be pB and pC outright, so an effect added with its
      // arriving values -- A=0.5, B=0, C=0 -- computed a grid of shards and
      // then moved none of them: the operator got a picture that had not
      // changed, and the shard size control could not do anything either,
      // because a shard that has not moved looks the same at any size.
      // MEASURED: shard size changed 0.00% of bytes at B=C=0 and 40.61% once
      // something moved. The usual rule is that B=0/C=0 must reproduce what
      // the effect did before those parameters existed -- here that was
      // nothing at all, so there is nothing to preserve.
      const double drift = amt * (0.18 + pB * 0.82) * shard * 1.2;
      const double spin = amt * (0.06 + pC * 0.94) * 0.9;
      const double t = ctx.frameIndex * 0.02;
      const detail::PictureCopy<S> src(pixels);
      detail::parallelRows(ctx.height, ctx.width, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
          for (int x = 0; x < ctx.width; ++x) {
            const int gx = x / shard, gy = y / shard;
            // A cheap stable hash per shard: the same shard must move the
            // same way every frame or the pane boils instead of breaking.
            const std::uint32_t h = static_cast<std::uint32_t>(gx * 73856093) ^
                                    static_cast<std::uint32_t>(gy * 19349663);
            const double r1 = ((h >> 8) & 0xff) / 255.0 - 0.5;
            const double r2 = ((h >> 16) & 0xff) / 255.0 - 0.5;
            const double r3 = ((h >> 3) & 0xff) / 255.0 - 0.5;
            const double ox = r1 * drift * (0.6 + 0.4 * std::sin(t + r3 * 6.0));
            const double oy = r2 * drift * (0.6 + 0.4 * std::cos(t + r1 * 6.0));
            const double a = r3 * spin * (0.6 + 0.4 * std::sin(t * 0.7 + r2 * 6.0));
            const double ccx = gx * shard + shard * 0.5;
            const double ccy = gy * shard + shard * 0.5;
            const double rx = x - ccx, ry = y - ccy;
            const double ca = std::cos(a), sa = std::sin(a);
            const int sx = std::clamp(static_cast<int>(std::lround(ccx + rx * ca - ry * sa + ox)), 0, ctx.width - 1);
            const int sy = std::clamp(static_cast<int>(std::lround(ccy + rx * sa + ry * ca + oy)), 0, ctx.height - 1);
            const std::size_t at = (static_cast<std::size_t>(y) * ctx.width + x) * 4;
            const std::size_t from = (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
            pixels[at] = src[from];
            pixels[at + 1] = src[from + 1];
            pixels[at + 2] = src[from + 2];
          }
        }
      });
      break;
    }

    case CueEffectKind::EdgeIgnite: {
      // EDGE IGNITE — the outlines catch fire.
      //
      // A Sobel gradient finds the edges, and everything above the catch
      // threshold is added back as heat: dull red at the threshold, through
      // orange, to white where the edge is hardest. The picture underneath
      // survives, so it reads as the drawing burning rather than as an edge
      // detector with a colour map on it.
      const detail::PictureCopy<S> src(pixels);
      // MEASURED, not guessed. A Sobel over 0-1 luma scaled by 0.25 put an
      // ordinary edge around 0.1-0.3, so a threshold that started at 0.04 and
      // ran to 0.59 never caught anything on real material -- the sweep
      // reported the effect as doing nothing at all, which it was.
      const double catchAt = 0.015 + pA * 0.22;
      const double heat = 0.4 + pB * 2.2;
      // Always guttering a little. At pC = 0 this is a candle in a still
      // room rather than a frozen picture, which is what the animates flag
      // says it is; the parameter takes it up to a draught.
      const double gutter = 0.10 + pC * 0.5;
      // A DRAUGHT FLARES AS WELL AS GUTTERS. The swing used to hang off a
      // mean of 1 - gutter/2, which made every setting of this control
      // identical at the top of the cycle -- the flame reached full
      // brightness whatever the draught, so at that instant the parameter
      // did nothing, and a sweep that happened to sample there reported it
      // DEAD. Letting the mean rise a little with the draught keeps the
      // control readable at every phase and is the truer flame: more air is
      // a brighter peak and a deeper dip, not just a deeper dip.
      const double flick = 1.0 - gutter * 0.35
                         + gutter * 0.5 * std::sin(ctx.frameIndex * 0.31);
      auto luma = [&](int x, int y) {
        const std::size_t at = (static_cast<std::size_t>(std::clamp(y, 0, ctx.height - 1)) * ctx.width
                              + std::clamp(x, 0, ctx.width - 1)) * 4;
        return (src[at] * 0.114 + src[at + 1] * 0.587 + src[at + 2] * 0.299) / 255.0;
      };
      detail::parallelRows(ctx.height, ctx.width, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
          for (int x = 0; x < ctx.width; ++x) {
            const double gx = -luma(x - 1, y - 1) - 2 * luma(x - 1, y) - luma(x - 1, y + 1)
                            + luma(x + 1, y - 1) + 2 * luma(x + 1, y) + luma(x + 1, y + 1);
            const double gy = -luma(x - 1, y - 1) - 2 * luma(x, y - 1) - luma(x + 1, y - 1)
                            + luma(x - 1, y + 1) + 2 * luma(x, y + 1) + luma(x + 1, y + 1);
            double e = std::sqrt(gx * gx + gy * gy) * 0.5;
            if (e < catchAt) { continue; }
            e = std::min(1.0, (e - catchAt) / std::max(0.05, 1.0 - catchAt)) * heat * flick * amt;
            const std::size_t at = (static_cast<std::size_t>(y) * ctx.width + x) * 4;
            // Blue last and least, so the hot core goes white while the
            // cooler edges stay in the reds -- a flame's own ramp.
            pixels[at + 2] = detail::addLight(pixels[at + 2], e * 255.0);
            pixels[at + 1] = detail::addLight(pixels[at + 1], e * e * 210.0);
            pixels[at] = detail::addLight(pixels[at], e * e * e * 180.0);
          }
        }
      });
      break;
    }

    case CueEffectKind::Relight: {
      // RELIGHT — read the picture as a surface and light it from the side.
      //
      // Brightness is treated as height, the slope of that height gives a
      // normal, and the normal is lit by a lamp that can walk around the
      // frame. Flat areas go mid-grey and detail springs into relief, so a
      // picture becomes an object with a light on it.
      const detail::PictureCopy<S> src(pixels);
      const double relief = 0.5 + pA * 8.0;
      // The lamp always drifts a little; pC is how fast it walks. A zero
      // there used to freeze the effect outright while the header claimed it
      // animated.
      const double ang = pB * 6.28318530718
                       + ctx.frameIndex * (0.0015 + 0.02 * pC);
      const double lx = std::cos(ang), ly = std::sin(ang), lz = 0.65;
      auto luma = [&](int x, int y) {
        const std::size_t at = (static_cast<std::size_t>(std::clamp(y, 0, ctx.height - 1)) * ctx.width
                              + std::clamp(x, 0, ctx.width - 1)) * 4;
        return (src[at] * 0.114 + src[at + 1] * 0.587 + src[at + 2] * 0.299) / 255.0;
      };
      detail::parallelRows(ctx.height, ctx.width, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
          for (int x = 0; x < ctx.width; ++x) {
            const double dzdx = (luma(x + 1, y) - luma(x - 1, y)) * relief;
            const double dzdy = (luma(x, y + 1) - luma(x, y - 1)) * relief;
            // Normal of the height field, normalised, then dotted with the
            // lamp direction.
            const double len = std::sqrt(dzdx * dzdx + dzdy * dzdy + 1.0);
            const double nx = -dzdx / len, ny = -dzdy / len, nz = 1.0 / len;
            const double lit = std::clamp(nx * lx + ny * ly + nz * lz, 0.0, 1.0);
            const std::size_t at = (static_cast<std::size_t>(y) * ctx.width + x) * 4;
            for (int c = 0; c < 3; ++c) {
              // Keeps the original colour and re-shades it, rather than
              // replacing the picture with a grey relief map.
              const double shaded = src[at + c] * (0.35 + 1.15 * lit);
              pixels[at + c] = detail::carried<S>(src[at + c] * (1.0 - amt) + shaded * amt);
            }
          }
        }
      });
      break;
    }

    case CueEffectKind::DepthSplit: {
      // DEPTH SPLIT — brightness read as nearness, and the eyes disagreeing.
      //
      // Bright is near, dark is far, and the two colour channels are shifted
      // apart by how near each pixel is. Everything at the convergence
      // distance sits ON the screen; nearer things come forward and further
      // things fall behind. The slow sway is what sells it without glasses --
      // parallax is a stronger depth cue than the colour split is.
      const detail::PictureCopy<S> src(pixels);
      const double par = amt * (1.0 + pA * 40.0);
      const double conv = pB;
      // Parallax is the depth cue that actually works without glasses, so
      // there is always a little of it.
      const double sway = std::sin(ctx.frameIndex * 0.013) * (0.08 + pC);
      detail::parallelRows(ctx.height, ctx.width, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
          const std::size_t row = static_cast<std::size_t>(y) * ctx.width;
          for (int x = 0; x < ctx.width; ++x) {
            const std::size_t at = (row + x) * 4;
            const double l = (src[at] * 0.114 + src[at + 1] * 0.587 + src[at + 2] * 0.299) / 255.0;
            const double d = (l - conv) * par * (1.0 + sway);
            const int xr = std::clamp(static_cast<int>(std::lround(x - d)), 0, ctx.width - 1);
            const int xb = std::clamp(static_cast<int>(std::lround(x + d)), 0, ctx.width - 1);
            pixels[at + 2] = src[(row + xr) * 4 + 2];   // R from one eye
            pixels[at] = src[(row + xb) * 4];           // B from the other
          }
        }
      });
      break;
    }

    case CueEffectKind::MotionMosh: {
      // Datamosh as an EFFECT rather than as a codec trick.
      //
      // A codec mosh works by deleting the keyframe at a cut: the decoder
      // then applies the incoming shot's motion vectors to the outgoing
      // shot's pixels, and the old picture gets dragged around by the new
      // one's movement until a keyframe arrives. That needs a transcode, so
      // it only ever works on a file, and it cannot be dialled while it runs.
      //
      // Everything in that description is reproducible here. The vectors the
      // codec would have supplied are estimated instead, by matching blocks
      // between the previous input and this one; the "old picture" is a held
      // frame in this effect's state slot; and the missing keyframe becomes a
      // knob rather than an accident.
      if (!state) {
        break;   // no scratch from this caller — do nothing rather than pretend
      }
      std::vector<std::uint8_t>& store = *state;
      const std::size_t bytes = count * 4 * sizeof(S);
      // Layout: [held picture][previous input luma, downsampled]
      // The luma plane is what the matcher reads, so the previous frame is
      // kept SMALL rather than as a second full RGBA copy — at 1080p that is
      // 130KB instead of 8MB, and the matcher wants it downsampled anyway.
      const int mw = std::max(1, ctx.width / detail::kMoshScale);
      const int mh = std::max(1, ctx.height / detail::kMoshScale);
      const std::size_t lumaCount = static_cast<std::size_t>(mw) * mh;
      const std::size_t lumaBytes = lumaCount * sizeof(Shade);
      const std::size_t wanted = bytes + lumaBytes;
      auto sampleLuma = [&](int mx, int my) -> Shade {
        const int sx = std::min(ctx.width - 1, mx * detail::kMoshScale);
        const int sy = std::min(ctx.height - 1, my * detail::kMoshScale);
        const std::size_t at = (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
        // Rec.601-ish, integer: the matcher only needs a consistent ordering,
        // not colourimetry, and this is two million samples a frame.
        return detail::shadeOf<Shade>(pixels[at], pixels[at + 1], pixels[at + 2]);
      };
      if (store.size() != wanted) {
        // First frame, or the raster changed. Hold the current picture and
        // its luma, and let the picture through untouched: an effect that
        // flashes black on its first frame is unusable on a take.
        store.assign(wanted, 0);
        std::memcpy(store.data(), pixels.data(), bytes);
        for (int my = 0; my < mh; ++my) {
          for (int mx = 0; mx < mw; ++mx) {
            reinterpret_cast<Shade*>(store.data() + bytes)[static_cast<std::size_t>(my) * mw + mx] = sampleLuma(mx, my);
          }
        }
        break;
      }
      S* held = reinterpret_cast<S*>(store.data());
      Shade* prevLuma = reinterpret_cast<Shade*>(store.data() + bytes);

      // THE CURRENT LUMA PLANE, ONCE.
      //
      // The matcher below reads a candidate block's luma for every offset it
      // tries — call it twenty million reads a frame. Computing that luma
      // from RGBA at each read costs three multiplies and a shift per read
      // and produces the same 130KB of answers over and over; this is the
      // grain-flow mistake, which was converting the same neighbours out of
      // RGB after the neighbours had already done it. Built once here, the
      // matcher then reads two flat byte arrays.
      std::vector<Shade> curLuma(lumaCount);
      for (int my = 0; my < mh; ++my) {
        for (int mx = 0; mx < mw; ++mx) {
          curLuma[static_cast<std::size_t>(my) * mw + mx] = sampleLuma(mx, my);
        }
      }

      // pB picks the block: coarse blocks give the hard square edges people
      // picture when they say datamosh, fine ones flow. In DOWNSAMPLED
      // pixels, so a block of 4 here is 16 across the real picture.
      const int block = 2 + static_cast<int>(pB * 6.0 + 0.5);          // 2..8
      const int blocksX = std::max(1, (mw + block - 1) / block);
      const int blocksY = std::max(1, (mh + block - 1) / block);
      std::vector<std::int8_t> motion(static_cast<std::size_t>(blocksX) * blocksY * 2, 0);

      // Block match: for each block, the offset that best explains where it
      // went.
      //
      // THREE-STEP SEARCH rather than exhaustive. Exhaustive over ±6 is 169
      // candidates a block and measured 88% of a 60fps frame on its own,
      // which is most of the budget for an effect that will usually be
      // sharing it. A three-step search starts at a coarse stride, keeps the
      // best of nine, halves the stride and repeats — 25 candidates for the
      // same reach. This is what real encoders do, for the same reason.
      //
      // It can settle into a local minimum where exhaustive would not. For a
      // motion estimator driving a SMEAR that is not a defect: the wrong
      // vector drags the picture somewhere slightly different, which is the
      // texture of the effect rather than an error in it.
      detail::parallelRows(blocksY, blocksX * 64, [&](int firstBlockRow, int lastBlockRow) {
        for (int by = firstBlockRow; by < lastBlockRow; ++by) {
          for (int bx = 0; bx < blocksX; ++bx) {
            // SAD for one candidate offset, with a bias toward standing
            // still: a tie between "nothing moved" and some offset should
            // read as nothing moved, or flat areas pick a direction at
            // random and the smear boils.
            auto costAt = [&](int dx, int dy) -> long {
              long cost = 0;
              for (int y = 0; y < block; ++y) {
                const int cy2 = by * block + y;
                if (cy2 >= mh) break;
                const int py = std::clamp(cy2 + dy, 0, mh - 1);
                const Shade* curRow = &curLuma[static_cast<std::size_t>(cy2) * mw];
                const Shade* oldRow = &prevLuma[static_cast<std::size_t>(py) * mw];
                for (int x = 0; x < block; ++x) {
                  const int cx2 = bx * block + x;
                  if (cx2 >= mw) break;
                  const int px = std::clamp(cx2 + dx, 0, mw - 1);
                  cost += std::abs(static_cast<int>(curRow[cx2]) - static_cast<int>(oldRow[px]));
                }
              }
              return cost + (std::abs(dx) + std::abs(dy)) * block;
            };
            int bestDx = 0, bestDy = 0;
            long bestCost = costAt(0, 0);
            for (int stride = (detail::kMoshSearch + 1) / 2; stride >= 1; stride /= 2) {
              const int centreX = bestDx, centreY = bestDy;
              for (int oy = -1; oy <= 1; ++oy) {
                for (int ox = -1; ox <= 1; ++ox) {
                  if (ox == 0 && oy == 0) continue;   // centre already held
                  const int dx = std::clamp(centreX + ox * stride,
                                            -detail::kMoshSearch, detail::kMoshSearch);
                  const int dy = std::clamp(centreY + oy * stride,
                                            -detail::kMoshSearch, detail::kMoshSearch);
                  const long cost = costAt(dx, dy);
                  if (cost < bestCost) {
                    bestCost = cost;
                    bestDx = dx;
                    bestDy = dy;
                  }
                }
              }
            }
            const std::size_t at = (static_cast<std::size_t>(by) * blocksX + bx) * 2;
            motion[at] = static_cast<std::int8_t>(bestDx);
            motion[at + 1] = static_cast<std::int8_t>(bestDy);
          }
        }
      });

      // pA is how strongly the held picture refuses to be replaced, pC how
      // often the real one is let back in. Refresh is per-frame probability
      // expressed as a blend, so it recovers smoothly rather than snapping.
      const double hold = 0.35 + pA * 0.64;                  // 0.35..0.99
      const double refresh = (1.0 - hold) + pC * 0.25;
      const int holdQ = static_cast<int>(std::clamp(hold - refresh, 0.0, 1.0) * 255.0);

      // Drag the held picture along the motion, then let a little of the
      // live picture back in. Reading the HELD buffer while writing a fresh
      // one would need a second full frame; instead each output pixel is
      // computed from held[] at its source position and written to pixels[],
      // and held[] is refreshed from pixels[] afterwards.
      detail::parallelRows(ctx.height, ctx.width, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const int my = std::min(mh - 1, y / detail::kMoshScale);
          const int by = std::min(blocksY - 1, my / block);
          for (int x = 0; x < ctx.width; ++x) {
            const int mx = std::min(mw - 1, x / detail::kMoshScale);
            const int bx = std::min(blocksX - 1, mx / block);
            const std::size_t mAt = (static_cast<std::size_t>(by) * blocksX + bx) * 2;
            // The motion is in downsampled pixels; scale it back up.
            const int sx = std::clamp(x - motion[mAt] * detail::kMoshScale, 0, ctx.width - 1);
            const int sy = std::clamp(y - motion[mAt + 1] * detail::kMoshScale, 0, ctx.height - 1);
            const std::size_t from = (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
            const std::size_t to = (static_cast<std::size_t>(y) * ctx.width + x) * 4;
            for (int c = 0; c < 3; ++c) {
              const Sum dragged = held[from + c];
              const Sum live = pixels[to + c];
              pixels[to + c] = static_cast<S>(
                (dragged * holdQ + live * (255 - holdQ)) / 255);
            }
          }
        }
      });

      // Hold the result and this frame's luma for the next pass — unless a
      // second consumer is drawing the same deck this frame, in which case it
      // must see the same picture rather than advance the smear twice.
      if (!ctx.stateHold) {
        std::memcpy(held, pixels.data(), bytes);
        // The luma of what the matcher SAW this frame, which is the picture
        // before the smear was applied — that is what the next frame must
        // difference against. curLuma was built from exactly that.
        std::memcpy(prevLuma, curLuma.data(), lumaBytes);
      }
      break;
    }

    case CueEffectKind::Databend: {
      // THE PICTURE, PLAYED THROUGH AN AUDIO CHAIN.
      //
      // Not an imitation of one: the frame's colour planes are read out as a
      // signal, sample by sample in scan order, and pushed through the same
      // things a sound goes through -- a delay with feedback, a one-pole
      // filter, a wavefolder -- and what comes back is painted. The look
      // people chase by opening a JPEG in an audio editor, except it is a
      // knob on a live cue rather than a file that has to be corrupted first.
      //
      // ON A REDUCED RASTER, and what is kept is the DIFFERENCE. A serial
      // chain cannot be split across rows (that is the whole point: each
      // sample depends on the ones before it), so at 1080p it would be eight
      // million dependent steps a frame. Run small, the bend costs a
      // millisecond; scaling the bent picture back up would soften the
      // original, so the bend's DIFFERENCE is what gets scaled and added.
      // The frame keeps its own detail and gains the damage.
      // Sized from the picture this stands for: a reduced copy is the same signal.
      const int bw = std::clamp(static_cast<int>(ctx.width / ctx.pixelScale) / 4, 8, 480);
      const int bh = std::clamp(static_cast<int>(ctx.height / ctx.pixelScale) / 4, 8, 270);
      const std::size_t plane = static_cast<std::size_t>(bw) * bh;
      std::vector<float> dry(plane * 3);
      for (int y = 0; y < bh; ++y) {
        const int sy = y * ctx.height / bh;
        for (int x = 0; x < bw; ++x) {
          const int sx = x * ctx.width / bw;
          const std::size_t at = (static_cast<std::size_t>(sy) * ctx.width + sx) * 4;
          const std::size_t to = static_cast<std::size_t>(y) * bw + x;
          for (int c = 0; c < 3; ++c) {
            // Byte to signal: 0..255 becomes -1..1, because every audio
            // process here is built around a signal that swings through zero.
            // Whole steps in HDR too: the folds and the delay multiply a
            // hundredth of a step into another pattern, and it should be the
            // SDR picture's. Only the damage is made of it, not the picture.
            float level = static_cast<float>(detail::upToWhite(pixels[at + c]));
            if constexpr (!std::is_same_v<S, std::uint8_t>) level = std::floor(level + 0.5f);
            dry[plane * c + to] = level / 127.5f - 1.0f;
          }
        }
      }
      std::vector<float> wet = dry;

      // Delay in SAMPLES, which on a picture is a distance along the scan --
      // a short one smears within a line, a long one drags the damage down
      // the frame. Offset by the frame index so a held still keeps bending
      // instead of freezing on one pattern.
      const std::size_t maxDelay = std::max<std::size_t>(2, plane / 2);
      const double smear = 2.0 + pA * pA * static_cast<double>(maxDelay - 2);
      const std::size_t delay = std::max<std::size_t>(
        2, static_cast<std::size_t>(smear) +
           static_cast<std::size_t>(ctx.frameIndex % 17));
      const double feedback = std::clamp(pB, 0.0, 1.0) * 0.95;
      // Tone: one pole, swept from heavy lag (dark, slow damage) at 0 to
      // almost none (all edges and grain) at 1.
      const double pole = 1.0 - (0.02 + pC * 0.97);
      const double drive = 1.0 + pD * 6.0;
      auto fold = [](double v) {
        // Triangle fold: past full scale it comes back rather than flattening,
        // which is why a folded signal keeps its detail where a clipped one
        // turns to mush.
        v = std::fmod(v + 1.0, 4.0);
        if (v < 0.0) v += 4.0;
        return (v < 2.0 ? v : 4.0 - v) - 1.0;
      };
      for (int c = 0; c < 3; ++c) {
        float* s = wet.data() + plane * c;
        double lp = 0.0;
        for (std::size_t i = 0; i < plane; ++i) {
          double v = s[i];
          if (i >= delay) {
            v += feedback * static_cast<double>(s[i - delay]);
          }
          lp = lp * pole + v * (1.0 - pole);
          v = pC >= 0.5 ? v - lp * (pC - 0.5) * 2.0 : lp + (v - lp) * (pC * 2.0);
          if (drive > 1.0) {
            v = fold(v * drive) ;
          }
          s[i] = static_cast<float>(std::clamp(v, -1.0, 1.0));
        }
      }

      // Back up, bilinearly, as a difference. Sampling the small buffer per
      // output pixel rather than per cell is what keeps this from drawing
      // visible squares -- the mistake wavefront shipped with.
      const double mix = amt;
      detail::parallelRows(ctx.height, ctx.width * 3, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          const double fy = (static_cast<double>(y) + 0.5) * bh / ctx.height - 0.5;
          const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, bh - 1);
          const int y1 = std::min(bh - 1, y0 + 1);
          const double wy = std::clamp(fy - y0, 0.0, 1.0);
          for (int x = 0; x < ctx.width; ++x) {
            const double fxp = (static_cast<double>(x) + 0.5) * bw / ctx.width - 0.5;
            const int x0 = std::clamp(static_cast<int>(std::floor(fxp)), 0, bw - 1);
            const int x1 = std::min(bw - 1, x0 + 1);
            const double wx = std::clamp(fxp - x0, 0.0, 1.0);
            const std::size_t at = (static_cast<std::size_t>(y) * ctx.width + x) * 4;
            for (int c = 0; c < 3; ++c) {
              const float* w = wet.data() + plane * c;
              const float* d = dry.data() + plane * c;
              auto diff = [&](int px, int py) {
                const std::size_t k = static_cast<std::size_t>(py) * bw + px;
                return static_cast<double>(w[k] - d[k]);
              };
              const double top = diff(x0, y0) * (1.0 - wx) + diff(x1, y0) * wx;
              const double bot = diff(x0, y1) * (1.0 - wx) + diff(x1, y1) * wx;
              const double delta = (top * (1.0 - wy) + bot * wy) * 127.5 * mix;
              pixels[at + c] = detail::put<S>(pixels[at + c] + delta, pixels[at + c]);
            }
          }
        }
      });
      break;
    }

    case CueEffectKind::TimeCube: {
      // TIME CUBE -- time as a third dimension.
      //
      // The last few seconds are kept as a block: width, height, and time
      // running back from the face towards you. The block is drawn turning
      // in space. Its front is now; its top and sides are every moment at
      // once, seen edge-on, so a person who walked across the picture is a
      // streak through time. See-through draws the whole block as a volume.
      //
      // The history lives in this effect's state slot at a reduced size,
      // and the block is ray-traced at a reduced size too, then scaled up
      // bilinearly: a smear of time needs no more than that, and it keeps
      // the effect inside a frame. With no state from the caller (a
      // headless dump) the block is built from this frame alone.
      const int W = ctx.width, H = ctx.height;
      const int sw = std::max(16, std::min(240, W / 6));
      const int sh = std::max(9, static_cast<int>(std::lround(sw * static_cast<double>(H) / W)));
      const int depth = 12 + static_cast<int>(std::lround(pB * 84.0));
      const std::size_t texels = static_cast<std::size_t>(sw) * sh * 3;
      const std::size_t slice = texels * sizeof(S);
      const std::size_t header = 16;
      std::vector<std::uint8_t> scratch;
      std::vector<std::uint8_t>& vol = state ? *state : scratch;
      auto readU32 = [&](std::size_t at) {
        std::uint32_t v = 0;
        std::memcpy(&v, vol.data() + at, 4);
        return v;
      };
      auto writeU32 = [&](std::size_t at, std::uint32_t v) { std::memcpy(vol.data() + at, &v, 4); };
      auto shrink = [&](S* out) {
        for (int y = 0; y < sh; ++y) {
          const int sy = std::min(H - 1, static_cast<int>((y + 0.5) * H / sh));
          for (int x = 0; x < sw; ++x) {
            const int sx = std::min(W - 1, static_cast<int>((x + 0.5) * W / sw));
            const S* s = pixels.data() + (static_cast<std::size_t>(sy) * W + sx) * 4;
            S* o = out + (static_cast<std::size_t>(y) * sw + x) * 3;
            o[0] = s[0]; o[1] = s[1]; o[2] = s[2];
          }
        }
      };
      const bool fresh = vol.size() != header + slice * depth || readU32(0) != static_cast<std::uint32_t>(sw)
                         || readU32(4) != static_cast<std::uint32_t>(sh) || readU32(8) != static_cast<std::uint32_t>(depth);
      if (fresh) {
        // A new block starts full of the present, so it has a shape at once.
        vol.assign(header + slice * depth, 0);
        writeU32(0, sw); writeU32(4, sh); writeU32(8, depth); writeU32(12, 0);
        shrink(reinterpret_cast<S*>(vol.data() + header));
        for (int k = 1; k < depth; ++k) {
          std::memcpy(vol.data() + header + slice * k, vol.data() + header, slice);
        }
      } else if (!ctx.stateHold) {
        // One writer per frame: a second output showing this deck reads.
        const std::uint32_t head = readU32(12);
        shrink(reinterpret_cast<S*>(vol.data() + header + slice * head));
        writeU32(12, (head + 1) % depth);
      }
      const int newest = (static_cast<int>(readU32(12)) + depth - 1) % depth;
      const S* frames = reinterpret_cast<const S*>(vol.data() + header);

      // The block: x across the picture, y up it, z from now (front) back
      // through time. Aspect as the picture; depth set by the time held.
      const double ax = 0.5 * W / static_cast<double>(H), ay = 0.5;
      const double az = 0.18 + pB * 0.62;
      const double yaw = (pA - 0.5) * 6.2831853 + 0.62;
      const double pitch = 0.38;
      const double zoom = 1.0 + pD * 1.3;
      const double cyw = std::cos(yaw), syw = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
      const double see = pC;
      const int rw = std::max(32, std::min(480, W / 3));
      const int rh = std::max(18, static_cast<int>(std::lround(rw * static_cast<double>(H) / W)));
      std::vector<S> lowres(static_cast<std::size_t>(rw) * rh * 3, 0);

      // Colour at a point of the block, (u, v) across the picture from the
      // top left and t from now (0) to oldest (1), blending neighbouring
      // moments so the time axis is smooth.
      auto sampleVol = [&](double u, double v, double tt, double* rgb) {
        const double vx = std::clamp(u, 0.0, 1.0) * (sw - 1);
        const double vy = std::clamp(v, 0.0, 1.0) * (sh - 1);
        const double vt = std::clamp(tt, 0.0, 1.0) * (depth - 1);
        const int x0 = static_cast<int>(vx), y0 = static_cast<int>(vy), t0 = static_cast<int>(vt);
        const int x1 = std::min(sw - 1, x0 + 1), y1 = std::min(sh - 1, y0 + 1), t1 = std::min(depth - 1, t0 + 1);
        const double wx = vx - x0, wy = vy - y0, wt = vt - t0;
        const S* s0 = frames + texels * ((newest - t0 + depth) % depth);
        const S* s1 = frames + texels * ((newest - t1 + depth) % depth);
        for (int c = 0; c < 3; ++c) {
          auto at = [&](const S* s, int x, int y) {
            return static_cast<double>(s[(static_cast<std::size_t>(y) * sw + x) * 3 + c]);
          };
          const double a = (at(s0, x0, y0) * (1 - wx) + at(s0, x1, y0) * wx) * (1 - wy)
                         + (at(s0, x0, y1) * (1 - wx) + at(s0, x1, y1) * wx) * wy;
          const double b = (at(s1, x0, y0) * (1 - wx) + at(s1, x1, y0) * wx) * (1 - wy)
                         + (at(s1, x0, y1) * (1 - wx) + at(s1, x1, y1) * wx) * wy;
          rgb[c] = a * (1 - wt) + b * wt;
        }
      };

      // Every pixel here is a ray, many times the work of a pixel copy, so
      // tell the splitter so: at 720p the raster alone is under its
      // threshold and the march ran on one core.
      detail::parallelRows(rh, rw * 16, [&](int y0, int y1) {
        for (int py = y0; py < y1; ++py) {
          for (int px = 0; px < rw; ++px) {
            // A pinhole camera looking down -z at the block, then the block's
            // turn undone so the ray is in the block's own frame.
            const double sx = ((px + 0.5) / rw - 0.5) * 2.0 * (static_cast<double>(W) / H) * 0.62 / zoom;
            const double sy = (0.5 - (py + 0.5) / rh) * 2.0 * 0.62 / zoom;
            double ox = 0, oy = 0, oz = 3.2;
            double dx = sx, dy = sy, dz = -1.6;
            const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
            dx /= len; dy /= len; dz /= len;
            auto unturn = [&](double& x, double& y, double& z) {
              const double y2 = y * cp + z * sp, z2 = -y * sp + z * cp;   // undo pitch
              const double x3 = x * cyw - z2 * syw, z3 = x * syw + z2 * cyw;  // undo yaw
              x = x3; y = y2; z = z3;
            };
            unturn(ox, oy, oz);
            unturn(dx, dy, dz);
            // Slab intersection with the block.
            double tn = -1e9, tf = 1e9;
            const double o[3] = {ox, oy, oz}, d[3] = {dx, dy, dz}, e[3] = {ax, ay, az};
            bool hit = true;
            for (int k = 0; k < 3 && hit; ++k) {
              if (std::fabs(d[k]) < 1e-9) {
                if (o[k] < -e[k] || o[k] > e[k]) hit = false;
              } else {
                double t1 = (-e[k] - o[k]) / d[k], t2 = (e[k] - o[k]) / d[k];
                if (t1 > t2) std::swap(t1, t2);
                tn = std::max(tn, t1);
                tf = std::min(tf, t2);
              }
            }
            S* out = lowres.data() + (static_cast<std::size_t>(py) * rw + px) * 3;
            if (!hit || tf < std::max(tn, 0.0)) {
              continue;   // outside the block: black, like the space around it
            }
            auto toUVT = [&](double t, double* u, double* v, double* tt) {
              const double x = ox + dx * t, y = oy + dy * t, z = oz + dz * t;
              *u = (x + ax) / (2 * ax);
              *v = (ay - y) / (2 * ay);
              *tt = (az - z) / (2 * az);
            };
            double col[3] = {0, 0, 0};
            if (see < 0.999) {
              // The face the ray meets, shaded a little by which face it is.
              double u, v, tt, rgb[3];
              toUVT(tn, &u, &v, &tt);
              sampleVol(u, v, tt, rgb);
              const bool front = tt < 0.004;
              const double shade = front ? 1.0 : (v < 0.004 ? 0.92 : 0.8);
              for (int c = 0; c < 3; ++c) col[c] = rgb[c] * shade * (1.0 - see);
            }
            if (see > 0.001) {
              // Through the block: front-to-back, brighter moments more solid.
              // Each step reads the nearest stored texel -- a dark scene never
              // turns opaque, so every ray runs all the way through, and eight
              // reads a step did not fit in a frame. A fixed per-pixel offset
              // on the first step turns the banding that leaves into fine
              // noise, which the scale back up smooths away.
              const int steps = 28;
              double acc[3] = {0, 0, 0}, alpha = 0;
              const double t0 = std::max(tn, 0.0), step = (tf - t0) / steps;
              const double jitter = static_cast<double>((px * 7 + py * 13) % 16) / 16.0;
              for (int k = 0; k < steps && alpha < 0.97; ++k) {
                double u, v, tt, rgb[3];
                toUVT(t0 + (k + jitter) * step, &u, &v, &tt);
                const int nx = static_cast<int>(std::clamp(u, 0.0, 1.0) * (sw - 1) + 0.5);
                const int ny = static_cast<int>(std::clamp(v, 0.0, 1.0) * (sh - 1) + 0.5);
                const int nt = static_cast<int>(std::clamp(tt, 0.0, 1.0) * (depth - 1) + 0.5);
                const S* s = frames + texels * ((newest - nt + depth) % depth) + (static_cast<std::size_t>(ny) * sw + nx) * 3;
                rgb[0] = s[0]; rgb[1] = s[1]; rgb[2] = s[2];
                const double lum = (rgb[0] + rgb[1] + rgb[2]) / 765.0;
                const double a = std::min(1.0, (0.035 + lum * 0.09) * 28.0 / steps);
                for (int c = 0; c < 3; ++c) acc[c] += (1 - alpha) * a * rgb[c];
                alpha += (1 - alpha) * a;
              }
              for (int c = 0; c < 3; ++c) col[c] += acc[c] * see;
            }
            out[0] = detail::carried<S>(col[0]);
            out[1] = detail::carried<S>(col[1]);
            out[2] = detail::carried<S>(col[2]);
          }
        }
      });
      // The block's twelve edges as fine lines, the far ones fainter: the
      // corners are turned back into the camera and projected, then each
      // edge is laid down with its brightness split between neighbouring
      // pixels, so it stays a continuous line at the reduced size.
      {
        auto project = [&](double bx, double by, double bz, double* px, double* py, double* depthOut) {
          const double x = bx * cyw + bz * syw, z2 = -bx * syw + bz * cyw;   // redo yaw
          const double y = by * cp - z2 * sp, z = by * sp + z2 * cp;          // redo pitch
          const double k = 1.6 / std::max(0.05, 3.2 - z);
          const double sx = x * k, sy = y * k;
          *px = (sx / (2.0 * (static_cast<double>(W) / H) * 0.62 / zoom) + 0.5) * rw - 0.5;
          *py = (0.5 - sy / (2.0 * 0.62 / zoom)) * rh - 0.5;
          *depthOut = z;
        };
        const double cx[2] = {-ax, ax}, cyy[2] = {-ay, ay}, cz[2] = {-az, az};
        const int corners[12][2][3] = {
          {{0, 0, 0}, {1, 0, 0}}, {{0, 1, 0}, {1, 1, 0}}, {{0, 0, 1}, {1, 0, 1}}, {{0, 1, 1}, {1, 1, 1}},
          {{0, 0, 0}, {0, 1, 0}}, {{1, 0, 0}, {1, 1, 0}}, {{0, 0, 1}, {0, 1, 1}}, {{1, 0, 1}, {1, 1, 1}},
          {{0, 0, 0}, {0, 0, 1}}, {{1, 0, 0}, {1, 0, 1}}, {{0, 1, 0}, {0, 1, 1}}, {{1, 1, 0}, {1, 1, 1}}};
        for (const auto& e : corners) {
          double x0, y0, d0, x1, y1, d1;
          project(cx[e[0][0]], cyy[e[0][1]], cz[e[0][2]], &x0, &y0, &d0);
          project(cx[e[1][0]], cyy[e[1][1]], cz[e[1][2]], &x1, &y1, &d1);
          const double ink = (d0 + d1) * 0.5 > 0.0 ? 185.0 : 95.0;   // nearer half brighter
          const int n = std::max(2, static_cast<int>(std::ceil(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)) * 2.0)));
          for (int s = 0; s <= n; ++s) {
            const double f = static_cast<double>(s) / n;
            const double lx = x0 + (x1 - x0) * f, ly = y0 + (y1 - y0) * f;
            const int ix = static_cast<int>(std::floor(lx)), iy = static_cast<int>(std::floor(ly));
            const double gx = lx - ix, gy = ly - iy;
            const double w4[4] = {(1 - gx) * (1 - gy), gx * (1 - gy), (1 - gx) * gy, gx * gy};
            const int dx4[4] = {0, 1, 0, 1}, dy4[4] = {0, 0, 1, 1};
            for (int q = 0; q < 4; ++q) {
              const int qx = ix + dx4[q], qy = iy + dy4[q];
              if (qx < 0 || qy < 0 || qx >= rw || qy >= rh) continue;
              S* o = lowres.data() + (static_cast<std::size_t>(qy) * rw + qx) * 3;
              const double cover = std::min(1.0, w4[q] * 1.4);
              for (int c = 0; c < 3; ++c) {
                if (ink > o[c]) o[c] = detail::carried<S>(o[c] + (ink - o[c]) * cover);
              }
            }
          }
        }
      }
      // Back up to full size, bilinearly, and over the picture by amount.
      detail::parallelRows(H, W, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
          const double uy = std::clamp((y + 0.5) * rh / H - 0.5, 0.0, rh - 1.0);
          const int ya = static_cast<int>(uy), yb = std::min(rh - 1, ya + 1);
          const double wy = uy - ya;
          for (int x = 0; x < W; ++x) {
            const double ux = std::clamp((x + 0.5) * rw / W - 0.5, 0.0, rw - 1.0);
            const int xa = static_cast<int>(ux), xb = std::min(rw - 1, xa + 1);
            const double wx = ux - xa;
            S* p = pixels.data() + (static_cast<std::size_t>(y) * W + x) * 4;
            for (int c = 0; c < 3; ++c) {
              auto s = [&](int xx, int yy) {
                return static_cast<double>(lowres[(static_cast<std::size_t>(yy) * rw + xx) * 3 + c]);
              };
              const double v = (s(xa, ya) * (1 - wx) + s(xb, ya) * wx) * (1 - wy)
                             + (s(xa, yb) * (1 - wx) + s(xb, yb) * wx) * wy;
              p[c] = detail::carried<S>(p[c] * (1.0 - amt) + v * amt);
            }
          }
        }
      });
      break;
    }

    case CueEffectKind::Audioprint: {
      // THE SOUND, DRAWN THROUGH THE PICTURE.
      //
      // The other direction of the same idea. The deck's recently PLAYED
      // audio is laid down the frame -- one slice of it per row -- and each
      // row is thrown sideways by what that slice is doing, and tinted by how
      // loud it is. A drum hits and the picture tears on the beat, because it
      // is the same signal that made the sound.
      //
      // Played audio, not decoded audio: that is what the operator is
      // hearing, so what the picture does matches what the room does.
      if (ctx.audioSamples == nullptr || ctx.audioSampleCount < 2) {
        break;   // no sound offered — pass the picture through, don't invent one
      }
      const std::size_t have = ctx.audioSampleCount;
      // Span: how much of the recent sound is spread down the frame. Short is
      // one syllable stretched over the whole picture; long draws bars.
      const std::size_t span = std::max<std::size_t>(
        64, static_cast<std::size_t>(have * (0.03 + pB * 0.97)));
      const std::size_t first = have - std::min(span, have);
      const double throwPx = (0.5 + pA * pA * 24.0) * ctx.width / 640.0 * amt;
      const double ink = pC * amt;
      // A ROW AT A TIME, NOT A FRAME AT A TIME. Every row is displaced by
      // one constant, so the only scratch this needs is ONE ROW -- and the
      // first version copied the whole picture instead. At a 4K output that
      // is a 33MB allocation and a 33MB copy every frame, which took the
      // recorder 112 frames behind on a cue it should not have troubled.
      detail::parallelRows(ctx.height, ctx.width * 2, [&](int firstRow, int lastRow) {
        std::vector<S> row(static_cast<std::size_t>(ctx.width) * 4);
        for (int y = firstRow; y < lastRow; ++y) {
          const std::size_t at =
            first + static_cast<std::size_t>(
                      static_cast<double>(y) / std::max(1, ctx.height - 1) *
                      static_cast<double>(have - first - 1));
          const double sample = static_cast<double>(ctx.audioSamples[std::min(at, have - 1)]);
          const int shift = static_cast<int>(std::lround(sample * throwPx));
          const double lift = std::fabs(sample) * ink;
          // The tint follows the SIGN of the sample, so the picture leans warm
          // on one half of the waveform and cold on the other -- the shape of
          // the sound, not just its size.
          const double warm = sample > 0.0 ? lift : 0.0;
          const double cool = sample < 0.0 ? lift : 0.0;
          S* dst = pixels.data() + static_cast<std::size_t>(y) * ctx.width * 4;
          std::memcpy(row.data(), dst, row.size() * sizeof(S));
          for (int x = 0; x < ctx.width; ++x) {
            const int sx = std::clamp(x + shift, 0, ctx.width - 1);
            const S* src = row.data() + static_cast<std::size_t>(sx) * 4;
            S* out = dst + static_cast<std::size_t>(x) * 4;
            out[0] = detail::put<S>(src[0] * (1.0 + warm) - cool * 40.0, src[0]);
            out[1] = detail::put<S>(src[1] * (1.0 + lift * 0.25), src[1]);
            out[2] = detail::put<S>(src[2] * (1.0 + cool) - warm * 40.0, src[2]);
          }
        }
      });
      break;
    }

    case CueEffectKind::TextMode: {
      // The character grid, on any picture at all.
      //
      // The renderer is supplied by the caller (ctx.textMode) because it
      // needs the cue's own text-mode settings -- the glyph set, the ink,
      // the custom characters, the phrases -- and there are far more of
      // those than four effect parameters. So the four here are the ones
      // worth reaching for mid-set, the caller folds them into the settings
      // it hands over, and everything else stays in the inspector next to
      // the glyph set where it can be read.
      //
      // Nothing supplied means pass the picture through untouched. An
      // effect that blacked the frame out because its host had not wired
      // something up would be worse than one that does nothing.
      const auto& drawText = detail::textModeOf<S>(ctx);
      if (!drawText) {
        break;
      }
      // AMOUNT IS A MIX, not a switch. Text mode at 1.0 destroys the
      // picture, which is the point of it; part way it sits over the
      // original like a screen door, and that turns out to be where most of
      // the good-looking settings are.
      if (amt >= 0.999) {
        drawText(pixels.data(), ctx.width, ctx.height);
        break;
      }
      std::vector<S> celled(pixels);
      drawText(celled.data(), ctx.width, ctx.height);
      detail::parallelRows(ctx.height, ctx.width, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
          S* dst = pixels.data() +
            (static_cast<std::size_t>(y) * ctx.width) * 4;
          const S* src = celled.data() +
            (static_cast<std::size_t>(y) * ctx.width) * 4;
          for (int x = 0; x < ctx.width; ++x) {
            S* dp = dst + static_cast<std::size_t>(x) * 4;
            const S* sp = src + static_cast<std::size_t>(x) * 4;
            for (int ch = 0; ch < 3; ++ch) {
              dp[ch] = detail::carried<S>(dp[ch] * (1.0 - amt) + sp[ch] * amt);
            }
          }
        }
      });
      break;
    }

    case CueEffectKind::LightSweep: {
      // LIGHT SWEEP (see the enum). Each pixel's place along the direction
      // of travel, from 0 at the corner the band starts from to 1 at the far
      // one; the band's centre crosses from just before 0 to just past 1 in
      // one pass. Its light is screened over the colour, so it brightens
      // toward the light's colour and never past white, and the alpha is
      // left alone: what is clear stays clear, so it lights only the letters
      // or the shape.
      const int W = ctx.width, H = ctx.height;
      if (W < 1 || H < 1) break;
      const double t = ctx.seconds >= 0.0 ? ctx.seconds : static_cast<double>(ctx.frameIndex) / 30.0;
      const double pass = 4.0 * std::pow(0.4 / 4.0, pA);   // 4 s at the left, 0.4 s at the right
      const double wait = pE * 6.0;
      double along;   // where the band's centre is in its pass, 0-1; outside it, no light
      if (fx.choiceA == 1) {
        // Once, from the take (lfoTakeSecondsHere, set while this cue's
        // stack runs); with no take known, from the clock's start.
        const double taken = lfoTakeSecondsHere();
        const double since = std::isfinite(taken) ? t - taken : t;
        along = since / pass;
      } else {
        along = std::fmod(std::max(0.0, t), pass + wait) / pass;
      }
      if (along < 0.0 || along > 1.0) break;
      const double width = 0.02 + pB * 0.5;
      const double angle = pC * 6.283185307179586;
      const double ux = std::cos(angle), uy = std::sin(angle);
      // The picture's corners along the direction, so the band starts and
      // ends just off the picture whichever way it travels.
      const double lo = std::min(0.0, ux * (W - 1)) + std::min(0.0, uy * (H - 1));
      const double hi = std::max(0.0, ux * (W - 1)) + std::max(0.0, uy * (H - 1));
      const double span = std::max(1.0, hi - lo);
      const double centre = -width + along * (1.0 + 2.0 * width);
      const double half = width * 0.5;
      const double inner = half * (1.0 - std::clamp(pD, 0.0, 1.0));
      const double tint = std::clamp(pF, 0.0, 1.0);
      double light[3];
      for (int k = 0; k < 3; ++k) {
        const double c = ((fx.colour >> (16 - 8 * k)) & 0xFF) / 255.0;
        light[k] = 255.0 * (1.0 + (c - 1.0) * tint);
      }
      detail::parallelRows(H, W, [&](int firstRow, int lastRow) {
        for (int y = firstRow; y < lastRow; ++y) {
          S* p = pixels.data() + static_cast<std::size_t>(y) * W * 4;
          for (int x = 0; x < W; ++x, p += 4) {
            if (p[3] == 0) continue;
            const double pos = (ux * x + uy * y - lo) / span;
            const double d = std::fabs(pos - centre);
            if (d >= half) continue;
            const double f = d <= inner ? 1.0 : detail::smoothstep01(half, inner, d);
            const double k = amt * f;
            for (int c = 0; c < 3; ++c) {
              const double l = light[c] * k;
              p[c] = detail::screened(p[c], l);
            }
          }
        }
      });
      break;
    }

    case CueEffectKind::MotionTrails: {
      // MOTION TRAILS, the melter. A grid of cells, each the average
      // brightness of its patch; a cell that changed since the last frame
      // by more than the sensitivity is MOVING, and its pixels are drawn
      // from the live picture. Every other pixel keeps what it held, eased
      // toward the live picture only as fast as "let go" allows.
      if (!state) break;
      const int w = ctx.width, h = ctx.height;
      // Columns: a quarter of the width at the left, 40 (the patch) at the
      // right; rows keep the cells square.
      const int fine = std::max(40, w / 4);
      const int gw = std::clamp(static_cast<int>(std::lround(fine + (40 - fine) * pC)), 8, w);
      const int gh = std::clamp(static_cast<int>(std::lround(static_cast<double>(gw) * h / std::max(1, w))), 4, h);
      const std::size_t bytes = count * 4 * sizeof(S);
      const std::size_t cells = static_cast<std::size_t>(gw) * static_cast<std::size_t>(gh);
      std::vector<std::uint8_t>& store = *state;
      const std::size_t cellBytes = cells * sizeof(Shade);
      const std::size_t wanted = bytes + cellBytes + 8;
      // The cell means of this frame.
      std::vector<Shade> luma(cells);
      for (int cy = 0; cy < gh; ++cy) {
        const int y0 = cy * h / gh, y1 = std::max(y0 + 1, (cy + 1) * h / gh);
        for (int cx = 0; cx < gw; ++cx) {
          const int x0 = cx * w / gw, x1 = std::max(x0 + 1, (cx + 1) * w / gw);
          // Two samples a side at most: enough to notice a change, a quarter of
          // the reads of every pixel on a 4K frame.
          const int sx = std::max(2, (x1 - x0) / 2), sy = std::max(2, (y1 - y0) / 2);
          unsigned sum = 0, n = 0;
          for (int y = y0; y < y1; y += sy) {
            const S* row = pixels.data() + (static_cast<std::size_t>(y) * w) * 4;
            for (int x = x0; x < x1; x += sx) {
              const S* p = row + static_cast<std::size_t>(x) * 4;
              sum += detail::shadeOf<Shade>(p[0], p[1], p[2]);
              ++n;
            }
          }
          luma[static_cast<std::size_t>(cy) * gw + cx] = static_cast<Shade>(n ? sum / n : 0);
        }
      }
      const bool sized = store.size() == wanted &&
                         store[bytes + cellBytes] == static_cast<std::uint8_t>(gw & 0xFF) &&
                         store[bytes + cellBytes + 1] == static_cast<std::uint8_t>(gh & 0xFF);
      if (!sized) {
        // First frame, or the raster or grid changed: hold the picture as it
        // is, so the effect starts from what is on screen.
        store.assign(wanted, 0);
        std::memcpy(store.data(), pixels.data(), bytes);
        std::memcpy(store.data() + bytes, luma.data(), cellBytes);
        store[bytes + cellBytes] = static_cast<std::uint8_t>(gw & 0xFF);
        store[bytes + cellBytes + 1] = static_cast<std::uint8_t>(gh & 0xFF);
        break;
      }
      S* held = reinterpret_cast<S*>(store.data());
      Shade* lastLuma = reinterpret_cast<Shade*>(store.data() + bytes);
      // 4 (right) to 60 (left) levels of change count as movement.
      const int threshold = static_cast<int>(std::lround(60.0 - 56.0 * pA));
      std::vector<std::uint8_t> moving(cells);
      for (std::size_t i = 0; i < cells; ++i) {
        moving[i] = std::abs(static_cast<int>(luma[i]) - static_cast<int>(lastLuma[i])) > threshold ? 1 : 0;
      }
      // Squared, so the useful slow end of "let go" has room.
      const double letGo = pB * pB * 0.5;
      // 0 light trails, 1 the melt, 2 dark trails (D in thirds).
      const int trail = pD < 1.0 / 3.0 ? 0 : pD < 2.0 / 3.0 ? 1 : 2;
      // A second output showing this cue reads what the first one built and
      // changes nothing, so the two stay identical.
      const bool hold = ctx.stateHold;
      // Whole numbers in 256ths: this runs on every pixel of a 4K frame.
      const int letQ = static_cast<int>(std::lround(letGo * 256.0));
      const int amtQ = static_cast<int>(std::lround(amt * 256.0));
      std::vector<int> cellOfX(static_cast<std::size_t>(w));
      for (int x = 0; x < w; ++x) cellOfX[static_cast<std::size_t>(x)] = std::min(gw - 1, x * gw / w);
      detail::parallelRows(h, w, [&](int ya, int yb) {
        for (int y = ya; y < yb; ++y) {
          const std::uint8_t* moveRow = moving.data() + static_cast<std::size_t>(std::min(gh - 1, y * gh / h)) * gw;
          S* live = pixels.data() + (static_cast<std::size_t>(y) * w) * 4;
          S* was = held + (static_cast<std::size_t>(y) * w) * 4;
          for (int x = 0; x < w; ++x, live += 4, was += 4) {
            const bool fresh = moveRow[cellOfX[static_cast<std::size_t>(x)]] != 0;
            for (int ch = 0; ch < 3; ++ch) {
              const Sum l = live[ch], o = was[ch];
              // Where it moved: the live picture, or the lighter or darker
              // of it and what was held, so a passing thing is left behind.
              Sum k;
              if (fresh) {
                k = trail == 0 ? std::max(l, o) : trail == 2 ? std::min(l, o) : l;
              } else {
                k = o + detail::share256(l - o, letQ);
              }
              if (!hold) was[ch] = static_cast<S>(k);
              live[ch] = static_cast<S>(detail::share256(l * (256 - amtQ) + k * amtQ, 1));
            }
          }
        }
      });
      if (!hold) std::memcpy(lastLuma, luma.data(), cellBytes);
      break;
    }

    default:
      break;
  }
}
