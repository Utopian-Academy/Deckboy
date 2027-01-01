// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "engine/shared_picture.hpp"
#include "gpu_effects.hpp"
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
#include "liquid_gpu_runtime.hpp"
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
#include "tape_physical_gpu.hpp"
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
#include "rsmps_gpu_runtime.hpp"
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
#include "pickup_gpu_dispatch.hpp"
#include <new>
#endif
#include "core/output_cache_lifecycle.hpp"
#include <set>
#include "d3d11_timing.hpp"
#include "gpu_timing.hpp"
#include "optical_lab_gpu.hpp"
#include "deep_effects.hpp"
#include "engine/isf_audio.hpp"
#include "isf_cache.hpp"

#include <algorithm>
#include <memory>
#include <atomic>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include <functional>
#include "gpu_effects_deep.hpp"
#include <deque>
#include <filesystem>
#include <fstream>

#include "../core/sdl_compat.hpp"
#include "../core/music_engine.hpp"

#ifdef _WIN32
#include <d3d11_3.h>
// Windows' own headers call a char "small", and pictures here have small ones.
#ifdef small
#undef small
#endif
#endif

namespace deckboy::gpu {
namespace fx = deckboy::effects;
using fx::CueEffectKind;

namespace {
// The shader in every form (see gpu_effects.hlsl).
#include "gpu_effects_shaders.inc"
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
#include "liquid_source_shaders.inc"
namespace lg = deckboy::liquid::gpu;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
#include "filament_source_shaders.inc"
namespace fg = lg::filament;
#endif
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
#include "tape_physical_shaders.inc"
namespace tg = deckboy::tape_physical::gpu;
constexpr int kTapePhysicalEntries=3;
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
#include "pickup_gpu_shaders.inc"
namespace pg=deckboy::pickup_gpu;
constexpr int kPickupEntries=3;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
#include "rsmps_effects_shaders.inc"
namespace rg = deckboy::rsmps::gpu;
constexpr int kRsmpsEntries=4;
#endif

// gpu_effects.hlsl's cbuffer, field for field. Rows of four, so HLSL, MSL
// and C++ all lay it out the same way.
struct alignas(16) Params {
  std::uint32_t kind = 0, width = 0, height = 0, frame = 0;
  std::uint32_t srcW = 0, srcH = 0, auxW = 0, auxH = 0;
  std::int32_t i0 = 0, i1 = 0, i2 = 0, i3 = 0;
  float amt = 0, pA = 0, pB = 0, pC = 0;
  float pD = 0, f0 = 0, f1 = 0, f2 = 0;
  float f3 = 0, f4 = 0, f5 = 0, f6 = 0;
  float f7 = 0, f8 = 0, f9 = 0, f10 = 0;
  float f11 = 0, f12 = 0, f13 = 0, f14 = 0;
  std::uint8_t lut[768] = {};
  float tab[256] = {};
};
static_assert(sizeof(Params) == 128 + 768 + 1024, "Params must match gpu_effects.hlsl");

enum GpuKind : std::uint32_t {
  K_LUT = 1, K_THRESHOLD, K_COLOUR, K_COLOUR_REPLACE, K_VIGNETTE, K_GRAIN, K_CHANNEL_OFFSET,
  K_MIRROR, K_LUMA_KEY, K_EDGES, K_WARP, K_MOSAIC, K_MIX, K_BREATH
};
enum Entry { E_POINT = 0, E_DOWN, E_BOX, E_STREAK, E_TILE, E_NV12, E_TRANS, E_STEREO, E_TAPE,
             E_MELT_INIT, E_MELT_STEP, E_MELT_SHOW, E_SOURCE,
             E_LUMIA_CLEAR, E_LUMIA_WATER, E_LUMIA_PRISM, E_LUMIA_RESOLVE, E_LUMIA_BLUR, E_LUMIA_TRAIL,
             E_BEND, E_ILLUSION, E_SWIRL_ECHO, E_SWIRL_STRATA, E_SWIRL_PAINT,
             // Mega Ripple's three, with a THIRD texture (its water grid). Built
             // apart from the rest: their failure leaves Mega Ripple on the CPU and
             // nothing else (kCoreEntries is where the shared build loops stop).
             E_MRIP_INIT, E_MRIP_STEP, E_MRIP_SHOW,
             // The Sutekh Time Tunneller's (sutekhPasses), apart too: their
             // failure leaves the Tunneller on the CPU and nothing else. Direct3D
             // 11 compiles them (the biggest kernels here) only when a Tunneller
             // first asks for the card, and builds them when one first runs.
             E_SUTEKH_CLEAR, E_SUTEKH_LINES, E_SUTEKH_MAIN, E_SUTEKH_BRIGHT, E_SUTEKH_BLUR, E_SUTEKH_GLOW,
             E_SUTEKH_COMPOSITE, E_SUTEKH_DRAW,
             // NEON DRIFT's march (neonMain), apart as well: its failure leaves
             // Neon Drift on the CPU and nothing else, and Direct3D 11 compiles
             // it only when a Neon Drift first asks for the card (gpuNeonReady).
             E_NEON,
             E_MOSH_INIT, E_MOSH_STEP, E_MOSH_SHOW, E_MOSH_EXPERIMENT, E_COUNT };
constexpr int kCoreEntries = E_MRIP_INIT;
// The live app: nothing waits for a shader build (setGpuShadersCompileInBackground).
std::atomic<bool> gBuildInBackground {false};
// The optional kernels, apart from the core's (attachD3dFamilies).
enum Family : unsigned {
  kFamilyMosh = 1u, kFamilyTapePhysical = 2u, kFamilyPickup = 4u, kFamilyRsmps = 8u,
  kFamilyLiquid = 16u, kFamilyFilament = 32u
};
constexpr int kSutekhFirst = E_SUTEKH_CLEAR;
constexpr int kNeonFirst = E_NEON;
constexpr int kMoshFirst = E_MOSH_INIT;
std::atomic<bool> gMoshGpuOk{true};
// False once a device could not build the three: Mega Ripple then has no GPU version.
std::atomic<bool> gMripGpuOk {true};
// False once a device could not build the Tunneller's eight: it stays on the CPU.
std::atomic<bool> gSutekhGpuOk {true};
// Direct3D 11: true once the Tunneller's eight have been compiled (gpuSutekhReady starts it).
std::atomic<bool> gSutekhCodeDone {false};
// False once a device could not build Neon Drift's march: it stays on the CPU.
std::atomic<bool> gNeonGpuOk {true};
// Direct3D 11: true once Neon Drift's march has been compiled (gpuNeonReady starts it).
std::atomic<bool> gNeonCodeDone {false};
const char* const kEntryNames[E_COUNT] = {"pointMain", "downMain", "boxMain", "streakMain", "tileMain", "nv12Main",
                                          "transMain", "stereoMain", "tapeMain", "meltInitMain", "meltStepMain",
                                          "meltShowMain", "sourceMain", "lumiaClearMain", "lumiaWaterMain",
                                          "lumiaPrismMain", "lumiaResolveMain", "lumiaBlurMain",
                                          "lumiaTrailMain", "bendMain", "illusionMain", "swirlEchoMain", "swirlStrataMain",
                                          "swirlPaintMain", "mripInitMain",
                                          "mripStepMain",
                                          "mripShowMain", "sutekhClearMain", "sutekhLinesMain", "sutekhMainMain",
                                          "sutekhBrightMain", "sutekhBlurMain", "sutekhGlowMain",
                                          "sutekhCompositeMain", "sutekhDrawMain", "neonMain",
                                          "flowMoshInitMain", "flowMoshStepMain", "flowMoshShowMain", "flowMoshExperimentStepMain"};
// Threads per group: 8 x 8 for every kernel but the stereogram's, which is
// one row of 64 (stereoMain in gpu_effects.hlsl).
constexpr int kStereoThreads = 64;
constexpr int kStereoMaxWidth = 3840;   // its row buffers (STEREO_MAX)

// A transition's flat `aux` array as RGBA32F texels, kAuxRow to a row
// (transMain's auxAt reads it back the same way).
constexpr int kAuxRow = 4096;
void auxShape(std::size_t floats, int& tw, int& th) {
  const std::size_t texels = std::max<std::size_t>(1, (floats + 3) / 4);
  tw = static_cast<int>(std::min<std::size_t>(texels, kAuxRow));
  th = static_cast<int>((texels + kAuxRow - 1) / kAuxRow);
}
// `aux` padded to the whole texture; `aux` itself when it already fills it.
const float* auxPadded(const std::vector<float>& aux, int tw, int th, std::vector<float>& pad) {
  const std::size_t want = static_cast<std::size_t>(tw) * th * 4;
  if (aux.size() == want) return aux.data();
  pad.resize(want);
  std::copy(aux.begin(), aux.end(), pad.begin());
  std::fill(pad.begin() + static_cast<std::ptrdiff_t>(aux.size()), pad.end(), 0.0f);
  return pad.data();
}

// The NV12 kernel's constants for a frame's colour space: its matrix (BT.601,
// 709 or 2020) and its range, as SDL's own YCbCr conversion takes them.
// tenBit: P010, whose 10-bit codes sit in the top of 16-bit samples, so
// normalised black, white and mid-chroma land a little off 8-bit's.
void nv12Constants(unsigned colorspace, int width, Params& p, bool tenBit = false) {
  const SDL_Colorspace cs = static_cast<SDL_Colorspace>(colorspace);
  double kr = 0.2126, kb = 0.0722;   // BT.709
  switch (SDL_COLORSPACEMATRIX(cs)) {
    case SDL_MATRIX_COEFFICIENTS_BT601:
    case SDL_MATRIX_COEFFICIENTS_BT470BG:
      kr = 0.299; kb = 0.114; break;
    case SDL_MATRIX_COEFFICIENTS_BT2020_NCL:
      kr = 0.2627; kb = 0.0593; break;
    case SDL_MATRIX_COEFFICIENTS_BT709:
      break;
    default:
      if (width < 1280) { kr = 0.299; kb = 0.114; }   // unspecified: SD is 601
      break;
  }
  const bool full = SDL_COLORSPACERANGE(cs) == SDL_COLOR_RANGE_FULL;
  const double kg = 1.0 - kr - kb;
  // The sample as read (0-1) back to code values, then the range.
  const double codeMax = tenBit ? 65535.0 / 64.0 : 255.0;   // 1023.98 or 255
  const double black = tenBit ? 64.0 : 16.0, lumaSpan = tenBit ? 876.0 : 219.0;
  const double mid = tenBit ? 512.0 : 128.0, chromaSpan = tenBit ? 896.0 : 224.0;
  const double fullMax = tenBit ? 1023.0 : 255.0;
  const double yScale = full ? codeMax / fullMax : codeMax / lumaSpan;
  const double cScale = full ? codeMax / fullMax : codeMax / chromaSpan;
  p.f0 = static_cast<float>(full ? 0.0 : -black / codeMax);
  p.f1 = static_cast<float>(-mid / codeMax);
  p.f2 = static_cast<float>(yScale);
  p.f3 = static_cast<float>(cScale * (2.0 - 2.0 * kr));
  p.f4 = static_cast<float>(cScale * (2.0 * kb * (1.0 - kb) / kg));
  p.f5 = static_cast<float>(cScale * (2.0 * kr * (1.0 - kr) / kg));
  p.f6 = static_cast<float>(cScale * (2.0 - 2.0 * kb));
}

// The buffers a plan reads and writes. CUR/ALT ping-pong at full size and
// hold the picture; F1/F2 are full-size scratch; S1/S2 are scratch at up to
// half size (every reduced copy is at least 2x smaller).
// K0/K1: Melt's kept picture, half size, ALIVE ACROSS FRAMES (the only
// buffers that are), made only while a stack has a Melt in it.
enum Buf { CUR = 0, ALT, F1, F2, S1, S2, K0, K1, BUF_COUNT };

struct Pass {
  Entry entry = E_POINT;
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  tg::Request tapePhysical;
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  pg::Request pickup;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  rg::RuntimeRequest rsmps;
#endif
  Params params;
  int src = CUR;   // a Buf, or CUR/ALT meaning "the picture as it stands"
  int aux = CUR;
  int dst = ALT;
  int w = 0, h = 0;
  // Groups to dispatch; 0 = one 8 x 8 group per 8 x 8 pixels.
  int groupsX = 0, groupsY = 0;
  // Melt: 1 = a step of the kept picture, 2 = shown from it (src/aux/dst
  // are then decided by the run loop), with what the kept picture was made
  // for -- a different key starts it again.
  int kept = 0;
  std::uint32_t keptKey = 0;
  std::uint64_t moshOwner = 0;  // cue/effect state identity, never video data
  bool moshReset = false;
  // A kept pass's start kernel, and whether it steps on the frame it starts
  // (Melt: start, then step; Mega Ripple: the pool starts as the picture).
  Entry init = E_MELT_INIT;
  bool stepAfterInit = true;
  // A float table (RGBA32F, tableW x tableH) bound as the THIRD texture: Mega
  // Ripple's water grid (slope x, slope y, light, glow), worked out on the CPU.
  std::shared_ptr<const std::vector<float>> table;
  int tableW = 0, tableH = 0;
};

// ---------------------------------------------------------------------------
// THE PLAN: a stack as a list of dispatches. Everything an effect works out
// once per frame is worked out here by the CPU code's own expressions, so the
// shader does the per-pixel part only.

void common(Params& p, const fx::CueEffect& e, double amt, int w, int h, const fx::CueEffectContext& ctx) {
  p.width = static_cast<std::uint32_t>(w);
  p.height = static_cast<std::uint32_t>(h);
  p.srcW = p.width;
  p.srcH = p.height;
  p.frame = static_cast<std::uint32_t>(ctx.frameIndex);
  p.amt = static_cast<float>(amt);
  p.pA = static_cast<float>(std::clamp(static_cast<double>(e.paramA), 0.0, 1.0));
  p.pB = static_cast<float>(std::clamp(static_cast<double>(e.paramB), 0.0, 1.0));
  p.pC = static_cast<float>(std::clamp(static_cast<double>(e.paramC), 0.0, 1.0));
  p.pD = static_cast<float>(std::clamp(static_cast<double>(e.paramD), 0.0, 1.0));
}

// An effect that maps each channel through a table, independent of where the
// pixel is: its table is what the CPU effect does to a 256-pixel grey ramp.
// Exact by construction -- the CPU code made every entry.
void rampLut(const fx::CueEffect& e, const fx::CueEffectContext& ctx, std::uint8_t lut[768], bool alpha = false) {
  std::vector<std::uint8_t> ramp(256 * 4);
  for (int v = 0; v < 256; ++v) {
    ramp[v * 4] = ramp[v * 4 + 1] = ramp[v * 4 + 2] = static_cast<std::uint8_t>(v);
    ramp[v * 4 + 3] = 255;
  }
  fx::CueEffectContext c = ctx;
  c.width = 256;
  c.height = 1;
  c.effectState = nullptr;
  c.audioSamples = nullptr;
  c.audioSampleCount = 0;
  fx::applyCueEffectStack(ramp, {e}, c);
  for (int v = 0; v < 256; ++v) {
    if (alpha) {
      lut[v] = ramp[v * 4 + 3];
    } else {
      for (int k = 0; k < 3; ++k) lut[k * 256 + v] = ramp[v * 4 + k];
    }
  }
}

bool isRampLutKind(CueEffectKind k) {
  return k == CueEffectKind::Invert || k == CueEffectKind::Posterise || k == CueEffectKind::Solarise ||
         k == CueEffectKind::Levels || k == CueEffectKind::Curves || k == CueEffectKind::Strobe;
}

// AN HDR PICTURE'S TABLE EFFECTS (gpu_effects_deep.hpp): 256 entries would put
// its 1024 steps back into 256, so the kernel works out the effect's own
// formula at every value. These are its numbers, core/cue_effects.hpp's.
enum DeepKind : std::uint32_t { K_DEEP_INVERT = 21, K_DEEP_POSTERISE, K_DEEP_SOLARISE, K_DEEP_LEVELS, K_DEEP_CURVES,
                                K_DEEP_STROBE, K_DEEP_SCANLINES };
void deepRamp(Params& p, const fx::CueEffect& e, const fx::CueEffectContext& ctx) {
  const double amt = p.amt, pA = p.pA, pB = p.pB, pC = p.pC, pD = p.pD;
  switch (e.kind) {
    case CueEffectKind::Invert:
      p.kind = K_DEEP_INVERT;
      p.f0 = static_cast<float>(pA * 255.0);
      break;
    case CueEffectKind::Posterise: {
      p.kind = K_DEEP_POSTERISE;
      const int levels = std::max(2, static_cast<int>(std::lround(2 + (1.0 - amt) * 30)));
      float* steps[3] = {&p.f0, &p.f1, &p.f2};
      for (int c = 0; c < 3; ++c) {
        const int own = std::max(2, levels - static_cast<int>(std::lround(pB * c * (levels - 2) * 0.5)));
        *steps[c] = static_cast<float>(255.0 / (own - 1));
      }
      p.f3 = static_cast<float>(std::pow(2.0, (pA - 0.5) * 2.0));
      break;
    }
    case CueEffectKind::Solarise:
      p.kind = K_DEEP_SOLARISE;
      p.f0 = static_cast<float>(255.0 * std::clamp(pA, 0.05, 0.95));
      p.f1 = static_cast<float>(pB * 96.0);
      break;
    case CueEffectKind::Levels: {
      p.kind = K_DEEP_LEVELS;
      const double inBlack = pB * 128.0, inWhite = 255.0 - pC * 128.0;
      p.f0 = static_cast<float>(inBlack);
      p.f1 = static_cast<float>(std::max(1.0, inWhite - inBlack));
      p.f2 = static_cast<float>(std::pow(3.0, (0.5 - pA) * 2.0));
      p.f3 = static_cast<float>(pD * 128.0);
      break;
    }
    case CueEffectKind::Curves:
      p.kind = K_DEEP_CURVES;
      p.f0 = static_cast<float>((pA - 0.5) * 2.0);
      p.i0 = pB < 0.125 ? -1 : pB < 0.375 ? 0 : pB < 0.625 ? 1 : 2;
      break;
    case CueEffectKind::Strobe: {
      p.kind = K_DEEP_STROBE;
      const double rate = 0.5 * std::pow(20.0, pA);
      const double t = ctx.seconds >= 0.0 ? ctx.seconds : static_cast<double>(ctx.frameIndex) / 30.0;
      const double phase = t * rate - std::floor(t * rate);
      p.i0 = phase >= 0.2 + pC * 0.6 ? 0 : 1;
      p.f0 = static_cast<float>(((e.colour >> 16) & 0xFF) * (1.0 - pB));
      p.f1 = static_cast<float>(((e.colour >> 8) & 0xFF) * (1.0 - pB));
      p.f2 = static_cast<float>((e.colour & 0xFF) * (1.0 - pB));
      break;
    }
    case CueEffectKind::Scanlines:
      p.kind = K_DEEP_SCANLINES;   // i0 is set
      p.f0 = static_cast<float>(1.0 - amt * (0.7 + pB * 0.3));
      break;
    case CueEffectKind::LumaKey:   // keeps its kind; its table's two cuts and their softness
      p.f0 = static_cast<float>(pA * 0.5);
      p.f1 = static_cast<float>(1.0 - pC * 0.5);
      p.f2 = static_cast<float>(0.01 + pB * 0.25);
      break;
    default: break;
  }
}

Pass point(const Params& p, int w, int h, int aux = CUR) {
  Pass pass;
  pass.entry = E_POINT;
  pass.params = p;
  pass.src = CUR;
  pass.aux = aux;
  pass.dst = ALT;
  pass.w = w;
  pass.h = h;
  return pass;
}

// Box passes as detail::boxBlurRgb: `passes` of horizontal then vertical,
// each a pass of its own here. Reads `from` first, then alternates a/b.
// Returns the buffer holding the result.
int boxPasses(std::vector<Pass>& plan, int from, int a, int b, int w, int h, int radius, int passes) {
  radius = std::clamp(radius, 0, std::max(w, h));
  int at = from;
  for (int pass = 0; pass < passes; ++pass) {
    for (int axis = 0; axis < 2; ++axis) {
      const int r = std::min(radius, axis == 0 ? w : h);
      if (r <= 0) continue;
      Pass box;
      box.entry = E_BOX;
      box.params.width = box.params.srcW = static_cast<std::uint32_t>(w);
      box.params.height = box.params.srcH = static_cast<std::uint32_t>(h);
      box.params.i0 = r;
      box.params.i1 = axis;
      box.src = at;
      box.aux = at;
      box.dst = at == a ? b : a;
      box.w = w;
      box.h = h;
      plan.push_back(box);
      at = box.dst;
    }
  }
  return at;
}

Pass down(int from, int to, int w, int h, int factor, int& ow, int& oh) {
  ow = std::max(1, (w + factor - 1) / factor);
  oh = std::max(1, (h + factor - 1) / factor);
  Pass d;
  d.entry = E_DOWN;
  d.params.width = static_cast<std::uint32_t>(ow);
  d.params.height = static_cast<std::uint32_t>(oh);
  d.params.srcW = static_cast<std::uint32_t>(w);
  d.params.srcH = static_cast<std::uint32_t>(h);
  d.params.i0 = factor;
  d.src = from;
  d.aux = from;
  d.dst = to;
  d.w = ow;
  d.h = oh;
  return d;
}

Pass mix(int mode, int aux, int auxW, int auxH, int w, int h, double amt) {
  Pass m;
  m.entry = E_POINT;
  m.params.kind = K_MIX;
  m.params.width = m.params.srcW = static_cast<std::uint32_t>(w);
  m.params.height = m.params.srcH = static_cast<std::uint32_t>(h);
  m.params.auxW = static_cast<std::uint32_t>(auxW);
  m.params.auxH = static_cast<std::uint32_t>(auxH);
  m.params.i0 = mode;
  m.params.amt = static_cast<float>(amt);
  m.src = CUR;
  m.aux = aux;
  m.dst = ALT;
  m.w = w;
  m.h = h;
  return m;
}

// One effect, appended to `plan`. False: no GPU version (the caller then
// leaves the whole stack to the CPU).
bool planEffect(std::vector<Pass>& plan, const fx::CueEffect& e, int w, int h, const fx::CueEffectContext& ctx,
                std::vector<std::uint8_t>* state, bool experimentAvailable, bool rsmpsAvailable, bool tapePhysicalAvailable, bool pickupAvailable) {
  const double amt = std::clamp(static_cast<double>(e.amount), 0.0, 1.0);
  if (e.kind == CueEffectKind::None || e.bypassed || amt <= 0.0005) return true;   // nothing to do
  const double pA = std::clamp(static_cast<double>(e.paramA), 0.0, 1.0);
  const double pB = std::clamp(static_cast<double>(e.paramB), 0.0, 1.0);
  const double pC = std::clamp(static_cast<double>(e.paramC), 0.0, 1.0);
  const double pD = std::clamp(static_cast<double>(e.paramD), 0.0, 1.0);
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  if(e.kind==CueEffectKind::PickupTube){
    if(!pickupAvailable||!ctx.pickupOwner||w<=0||h<=0||!std::isfinite(amt))return false;
    Pass pass;pass.w=w;pass.h=h;auto& r=pass.pickup;
    r.source={static_cast<unsigned>(w),static_cast<unsigned>(h)};r.owner=ctx.pickupOwner;r.frame=ctx.frameIndex;r.seconds=ctx.seconds;r.sourceSeconds=ctx.pickupSourceSeconds;
    // History is private to this renderer's slot, not the shared CPU effect
    // state. The per-slot moment fence prevents duplicate advancement; a
    // different output/device may seed and advance its own slot once.
    r.hold=false;
    r.params={static_cast<float>(amt),static_cast<float>(pA),static_cast<float>(pB),static_cast<float>(pC),static_cast<float>(pD)};
    if(!pg::validExtent(r.source)||!pg::finiteParams(r.params))return false;
    plan.push_back(pass);return true;
  }
#else
  (void)pickupAvailable;
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  if (e.kind == CueEffectKind::TapePhysical) {
    if (!tapePhysicalAvailable || w<=0 || h<=0 || w>8192 || h>8192 || !std::isfinite(amt)) return false;
    Pass pass;pass.w=w;pass.h=h;auto& r=pass.tapePhysical;
    r.active=true;r.amount=amt;
    r.time=std::isfinite(ctx.seconds)&&ctx.seconds>=0 ? ctx.seconds : double(ctx.frameIndex)/60.;
    r.settings={pA,pB,pC,pD,double(e.paramE),double(e.paramF),e.choiceA,e.choiceB};
    plan.push_back(pass);return true;
  }
#else
  (void)tapePhysicalAvailable;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  if(e.kind==CueEffectKind::Kuwahara||e.kind==CueEffectKind::Droste){
    if(!rsmpsAvailable||!rg::runtimeSize(w,h)||!std::isfinite(amt)||!std::isfinite(pA))return false;
    Pass pass;pass.w=w;pass.h=h;auto& r=pass.rsmps;r.frame=ctx.frameIndex;r.amount=amt;
    if(e.kind==CueEffectKind::Kuwahara){
      if(!std::isfinite(ctx.pixelScale))return false;
      r.mode=rg::RuntimeRequest::Mode::Kuwahara;
      r.radius=std::min(12,static_cast<int>(std::lround(16.*pA*std::clamp(ctx.pixelScale,0.,1.))));
      if(r.radius<=0)return true;
    }else{
      if(!std::isfinite(pB)||!std::isfinite(pC)||!std::isfinite(pD)||!std::isfinite(e.paramE)||!std::isfinite(e.paramF))return false;
      r.mode=rg::RuntimeRequest::Mode::Droste;r.droste.scale=.15+.53*pA;
      r.droste.centerX=pC;r.droste.centerY=pD;r.droste.rotation=(std::clamp(double(e.paramE),0.,1.)-.5)*3.14159265358979323846;
      r.droste.delay=static_cast<int>(std::lround(2.*std::clamp(double(e.paramF),0.,1.)));
      r.droste.mix=amt;const double clock=std::isfinite(ctx.seconds)&&ctx.seconds>=0?ctx.seconds:double(ctx.frameIndex)/30.;
      r.droste.phase=clock*(pB-.5)*2.;
      // Existing per-effect state ownership token is cleared on take/seek.
      // Each renderer slot independently advances at most once per frame.
      if(r.droste.delay>0&&state){
        constexpr std::uint64_t magic=0x4452535445475055ull;
        static std::atomic<std::uint64_t> nextOwner{1};
        std::uint64_t tag=0;
        if(state->size()==16){std::memcpy(&tag,state->data(),8);std::memcpy(&r.owner,state->data()+8,8);}
        if(tag!=magic||!r.owner){
          r.owner=0;
          if(!ctx.stateHold){
            r.owner=nextOwner.fetch_add(1,std::memory_order_relaxed);
            state->resize(16);std::memcpy(state->data(),&magic,8);std::memcpy(state->data()+8,&r.owner,8);
          }
        }
      }
      if(!r.owner)r.droste.delay=0;
    }
    plan.push_back(pass);return true;
  }
#else
  (void)rsmpsAvailable;
#endif
  Params p;
  common(p, e, amt, w, h, ctx);
  if (isRampLutKind(e.kind)) {
    p.kind = K_LUT;
    rampLut(e, ctx, p.lut);
    plan.push_back(point(p, w, h));
    return true;
  }
  switch (e.kind) {
    case CueEffectKind::Scanlines: {
      p.kind = K_LUT;
      p.i0 = std::max(2, static_cast<int>(std::lround(2.0 + pA * 10.0)));
      const double lineDark = 0.7 + pB * 0.3;
      for (int v = 0; v < 256; ++v) {
        const std::uint8_t out = fx::detail::clamp8(v * (1.0 - amt * lineDark));
        p.lut[v] = p.lut[256 + v] = p.lut[512 + v] = out;
      }
      plan.push_back(point(p, w, h));
      return true;
    }
    case CueEffectKind::Threshold:
      p.kind = K_THRESHOLD;
      p.f0 = static_cast<float>(255.0 * std::clamp(pA, 0.02, 0.98));
      p.f1 = static_cast<float>(pB * 110.0);
      plan.push_back(point(p, w, h));
      return true;
    case CueEffectKind::Colour: {
      p.kind = K_COLOUR;
      const double angle = (pA - 0.5) * 2.0 * 3.14159265358979;
      const double cosA = std::cos(angle), sinA = std::sin(angle);
      const double m[9] = {
        0.2126 + cosA * 0.7874 - sinA * 0.2126, 0.7152 - cosA * 0.7152 - sinA * 0.7152,
        0.0722 - cosA * 0.0722 + sinA * 0.9278,
        0.2126 - cosA * 0.2126 + sinA * 0.1430, 0.7152 + cosA * 0.2848 + sinA * 0.1400,
        0.0722 - cosA * 0.0722 - sinA * 0.2830,
        0.2126 - cosA * 0.2126 - sinA * 0.7874, 0.7152 - cosA * 0.7152 + sinA * 0.7152,
        0.0722 + cosA * 0.9278 + sinA * 0.0722,
      };
      const double sector = pC * 6.0;
      const double f = sector - std::floor(sector);
      double tr = 1.0, tg = 0.0, tb = 0.0;
      switch (static_cast<int>(std::floor(sector)) % 6) {
        case 0: tr = 1.0; tg = f; tb = 0.0; break;
        case 1: tr = 1.0 - f; tg = 1.0; tb = 0.0; break;
        case 2: tr = 0.0; tg = 1.0; tb = f; break;
        case 3: tr = 0.0; tg = 1.0 - f; tb = 1.0; break;
        case 4: tr = f; tg = 0.0; tb = 1.0; break;
        default: tr = 1.0; tg = 0.0; tb = 1.0 - f; break;
      }
      const double tintLuma = 0.2126 * tr + 0.7152 * tg + 0.0722 * tb;
      float* mf[9] = {&p.f0, &p.f1, &p.f2, &p.f3, &p.f4, &p.f5, &p.f6, &p.f7, &p.f8};
      for (int i = 0; i < 9; ++i) *mf[i] = static_cast<float>(m[i]);
      p.f9 = static_cast<float>(tr - tintLuma);
      p.f10 = static_cast<float>(tg - tintLuma);
      p.f11 = static_cast<float>(tb - tintLuma);
      p.f12 = static_cast<float>(1.0 - pD);
      p.f13 = static_cast<float>(pB);
      plan.push_back(point(p, w, h));
      return true;
    }
    case CueEffectKind::ColourReplace:
      p.kind = K_COLOUR_REPLACE;
      p.f0 = static_cast<float>(pA);
      p.f1 = static_cast<float>(pC - pA);
      p.f2 = static_cast<float>(0.03 + pB * 0.22);
      p.f3 = static_cast<float>(0.02 + pD * 0.2);
      plan.push_back(point(p, w, h));
      return true;
    case CueEffectKind::Vignette: {
      p.kind = K_VIGNETTE;
      const double cx = w * 0.5, cy = h * 0.5;
      p.f0 = static_cast<float>(cx);
      p.f1 = static_cast<float>(cy);
      p.f2 = static_cast<float>(std::sqrt(cx * cx + cy * cy));
      p.f3 = static_cast<float>(std::max(0.05, pA * 2.0));
      p.f4 = static_cast<float>(2.0 + pB * 6.0);
      plan.push_back(point(p, w, h));
      return true;
    }
    case CueEffectKind::Grain: {
      p.kind = K_GRAIN;
      const std::uint32_t seed = static_cast<std::uint32_t>(ctx.frameIndex * 2654435761u) | 1u;
      std::memcpy(&p.i0, &seed, sizeof(seed));
      p.i1 = 1 + static_cast<int>(std::max(0.0, pA - 0.5) * 2.0 * 7.0);
      p.f0 = static_cast<float>(amt * 64.0);
      plan.push_back(point(p, w, h));
      return true;
    }
    case CueEffectKind::ChannelOffset: {
      p.kind = K_CHANNEL_OFFSET;
      const int shift = std::max(1, static_cast<int>(std::lround(amt * w * 0.02)));
      const double angle = (pA - 0.5) * 2.0 * 3.14159265358979323846;
      const bool horizontal = std::fabs(angle) < 1e-6;
      const int greenShift = static_cast<int>(std::lround(shift * pB));
      p.i0 = shift;
      p.i1 = greenShift;
      p.i2 = (horizontal && greenShift == 0) ? 1 : 0;
      p.f0 = static_cast<float>(std::cos(angle) * shift);
      p.f1 = static_cast<float>(std::sin(angle) * shift);
      plan.push_back(point(p, w, h));
      return true;
    }
    case CueEffectKind::Stereogram: {
      // The CPU effect's own numbers (core/cue_effects.hpp), one row a group.
      if (w > kStereoMaxWidth) return false;
      const double strips = 12.0 - 6.0 * pB;
      const double farSeparation = std::max(16.0, w / strips);
      const std::uint64_t interval = static_cast<std::uint64_t>(std::max(8L, std::lround(64.0 - 56.0 * pD)));
      p.i0 = std::max(1, static_cast<int>(std::lround(w / 480.0)));
      p.i1 = pD > 0.001 ? static_cast<std::int32_t>(1u + static_cast<std::uint32_t>(ctx.frameIndex / interval)) : 0;
      p.f0 = static_cast<float>(pA / 3.0);
      p.f1 = static_cast<float>(farSeparation * 2.0);
      p.f2 = static_cast<float>(pC);
      Pass s;
      s.entry = E_STEREO;
      s.params = p;
      s.src = CUR;
      s.aux = CUR;
      s.dst = ALT;
      s.w = w;
      s.h = h;
      s.groupsX = 1;
      s.groupsY = h;
      plan.push_back(s);
      return true;
    }
    case CueEffectKind::Tape: {
      // The CPU effect's own per-frame numbers (core/cue_effects.hpp), then
      // one pass: tapeMain does the per-pixel part line for line.
      const double s = w / 480.0;
      const double t = static_cast<double>(ctx.frameIndex) / 60.0;
      const double pE = std::clamp(static_cast<double>(e.paramE), 0.0, 1.0);
      const double pF = std::clamp(static_cast<double>(e.paramF), 0.0, 1.0);
      const double age = pA, wear = pB, track = pC, deck = pD, colour = pE;
      const int gens = static_cast<int>(std::lround(pF * 4.0));
      const int speedMode = std::clamp(e.choiceA, 0, 2);
      const int interference = std::clamp(e.choiceB, 0, 3);
      const double speedK = speedMode == 0 ? 1.0 : speedMode == 1 ? 1.35 : 1.75;
      const double gen = 1.0 + gens * 0.45;
      const double hue = colour * 0.25 * std::sin(t * 0.37) + gens * 0.05;
      p.i0 = static_cast<std::int32_t>(std::lround((1 + (wear * 2 + (speedK - 1) * 2) * gen * 0.8) * s));
      p.i1 = std::max(1, static_cast<int>(std::lround(3 * s)));
      p.i2 = static_cast<std::int32_t>(std::lround((4 + (speedK * 3 + gens * 3) * (0.6 + colour)) * s));
      p.i3 = static_cast<std::int32_t>(std::lround((2 + colour * 4 + gens) * s));
      p.f0 = static_cast<float>(0.35 + wear * 0.2);
      p.f1 = static_cast<float>((0.008 + wear * 0.05 + age * 0.03) * speedK * gen);
      p.f2 = static_cast<float>(std::cos(hue));
      p.f3 = static_cast<float>(std::sin(hue));
      p.f4 = static_cast<float>((std::fmod(t * 0.08 + 0.45, 1.3) - 0.15) * h);
      p.f5 = static_cast<float>(h * (0.03 + track * 0.05));
      p.f6 = static_cast<float>(deck * 0.08);
      p.f7 = static_cast<float>(t);
      p.f8 = static_cast<float>(s);
      p.f9 = static_cast<float>(deck);
      p.f10 = static_cast<float>(wear);
      p.f11 = static_cast<float>(speedK);
      p.f12 = static_cast<float>(age);
      p.f13 = static_cast<float>(gen);
      p.f14 = static_cast<float>(track);
      p.tab[0] = static_cast<float>(gens);
      p.tab[1] = static_cast<float>(interference);
      p.tab[2] = static_cast<float>(std::max(1, static_cast<int>(std::lround(8 * s))));
      p.tab[3] = static_cast<float>(std::max(1, static_cast<int>(std::lround(2 * s))));
      Pass tp;
      tp.entry = E_TAPE;
      tp.params = p;
      tp.src = CUR;
      tp.aux = CUR;
      tp.dst = ALT;
      tp.w = w;
      tp.h = h;
      plan.push_back(tp);
      return true;
    }
    case CueEffectKind::CircuitBend: {
      // The CPU effect's own per-frame numbers (fx::detail::circuitBendSetup),
      // then one pass: bendMain does the per-pixel part line for line.
      const double pE = std::clamp(static_cast<double>(e.paramE), 0.0, 1.0);
      const fx::detail::CircuitBendSetup cb = fx::detail::circuitBendSetup(w, h, ctx.frameIndex, pA, pB, pC, pD, pE);
      p.i0 = cb.steps;
      p.i1 = cb.block;
      p.i2 = cb.stride;
      p.i3 = cb.bandH;
      p.f0 = static_cast<float>(cb.phase);
      p.f1 = static_cast<float>(cb.ringAmt);
      p.f2 = static_cast<float>(cb.ringHue);
      p.f3 = static_cast<float>(cb.tearP);
      p.f4 = static_cast<float>(cb.tearPx);
      for (int k = 0; k < fx::detail::kBendTaps; ++k) p.tab[k] = static_cast<float>(cb.taps[k]);
      Pass bp;
      bp.entry = E_BEND;
      bp.params = p;
      bp.src = CUR;
      bp.aux = CUR;
      bp.dst = ALT;
      bp.w = w;
      bp.h = h;
      plan.push_back(bp);
      return true;
    }
    case CueEffectKind::Melt: {
      // The CPU effect's own per-frame numbers (core/cue_effects.hpp).
      const int KW = std::max(2, w / 2), KH = std::max(2, h / 2);
      const int dir = std::clamp(e.choiceA, 0, 2);
      const int along = dir == 2 ? KW : KH, across = dir == 2 ? KH : KW;
      const double t = static_cast<double>(ctx.frameIndex) / 60.0;
      const double pE = std::clamp(static_cast<double>(e.paramE), 0.0, 1.0);
      p.width = static_cast<std::uint32_t>(KW);
      p.height = static_cast<std::uint32_t>(KH);
      p.srcW = static_cast<std::uint32_t>(w);
      p.srcH = static_cast<std::uint32_t>(h);
      p.i0 = dir;
      p.i1 = std::clamp(e.choiceB, 0, 2);   // 0 bright, 1 whole picture, 2 liquid
      p.i2 = along;
      p.i3 = across;
      p.f1 = static_cast<float>(t);
      p.f2 = static_cast<float>(along / (dir == 2 ? 480.0 : 270.0));
      p.f3 = static_cast<float>((0.05 + pB * 0.22) * 480.0 / across);
      p.f4 = static_cast<float>(pC * 6.0 * across / 480.0);
      p.f5 = static_cast<float>(1.0 - pD * 0.08);
      p.f6 = static_cast<float>(e.choiceB == 1 ? 0.35 : 0.5);
      p.f7 = static_cast<float>(0.37 * 480.0 / across);
      Pass step;
      step.entry = E_MELT_STEP;
      step.params = p;
      step.w = KW;
      step.h = KH;
      step.kept = 1;
      step.keptKey = static_cast<std::uint32_t>(dir) | (static_cast<std::uint32_t>(KW) << 2) |
                     (static_cast<std::uint32_t>(KH) << 17);
      plan.push_back(step);
      Params q = p;
      q.width = static_cast<std::uint32_t>(w);
      q.height = static_cast<std::uint32_t>(h);
      q.srcW = q.width;
      q.srcH = q.height;
      q.auxW = static_cast<std::uint32_t>(KW);
      q.auxH = static_cast<std::uint32_t>(KH);
      q.f0 = static_cast<float>(pE);
      // Liquid's surface: the lump radius (kept px) and the refraction.
      q.i2 = std::max(1, static_cast<int>(std::lround((0.008 + pB * 0.04) * KW)));
      q.f4 = static_cast<float>(pC * KW * 0.012);
      Pass show;
      show.entry = E_MELT_SHOW;
      show.params = q;
      show.w = w;
      show.h = h;
      show.kept = 2;
      plan.push_back(show);
      return true;
    }
    case CueEffectKind::FlowMosh: {
      if (!state || !gMoshGpuOk.load()) return false;
      // A small stable owner token in the existing per-effect state slot.
      // resetDeckFeedback clears this slot at a take/seek; each GPU output
      // independently notices a new token. No pixel allocations/readbacks.
      static std::atomic<std::uint64_t> nextOwner{1};
      constexpr std::uint64_t magic = 0x464c4f574d4f5348ull;
      std::uint64_t tag=0, owner=0;
      if (state->size() == 16) {
        std::memcpy(&tag,state->data(),8);
        std::memcpy(&owner,state->data()+8,8);
      }
      if (tag != magic || owner == 0) {
        owner=nextOwner.fetch_add(1,std::memory_order_relaxed);
        state->resize(16);
        std::memcpy(state->data(),&magic,8);
        std::memcpy(state->data()+8,&owner,8);
      }
      const int KW=std::max(1,(w+1)/2), KH=std::max(1,(h+1)/2);
      p.width=KW; p.height=KH; p.srcW=w; p.srcH=h; p.auxW=KW; p.auxH=KH;
      p.i0=8*(1+static_cast<int>(std::lround(pB*3.0)));
      p.i1=4+static_cast<int>(std::lround(pB*4.0));
      p.f0=std::clamp(e.paramE,0.0f,1.0f);
      p.f1=std::clamp(e.paramF,0.0f,1.0f);
      Pass step;
      const auto experiment=fx::selectFlowMoshOperator(e.flowMoshOperator, experimentAvailable, static_cast<float>(amt));
      if (e.flowMoshOperator.mode == fx::FlowMoshOperatorMode::Rack && experiment.unsupported) return false;
      // The original kernel receives identical constants and entry when off.
      step.entry=experiment.mode ? E_MOSH_EXPERIMENT : E_MOSH_STEP;
      if (experiment.mode) {
        p.i2=experiment.mode; p.f2=experiment.strength; p.f3=experiment.shape;
        if(experiment.mode==3) {
          const auto& rack=e.flowMoshOperator.rack;
          p.i3=std::clamp(rack.refresh,0,4);
          for(int j=0;j<3;++j){p.tab[j]=float(deckboy::moshrack::opIndex(rack.op[j]));
            p.tab[j+3]=std::clamp(rack.weight[j],0.0f,1.0f);}
          p.tab[6]=std::clamp(rack.threshold,0.0f,1.0f);
          p.tab[7]=float(std::clamp(rack.cut,0,2));
        }
      }
      step.init=E_MOSH_INIT; step.stepAfterInit=false;
      step.params=p; step.w=KW; step.h=KH; step.kept=1;
      step.keptKey=0x40000000u; step.moshOwner=owner; step.moshReset=pC>=0.999f;
      plan.push_back(step);
      Params q=p; q.i2=0; q.f2=0; q.f3=0; q.width=w; q.height=h;
      Pass show;
      show.entry=E_MOSH_SHOW; show.params=q; show.w=w; show.h=h;
      show.kept=2; show.moshOwner=owner;
      plan.push_back(show);
      return true;
    }
    case CueEffectKind::Mirror:
      p.kind = K_MIRROR;
      p.i0 = std::min(7, static_cast<int>(pA * 8));
      p.f0 = static_cast<float>(0.5 + pB * 0.45);
      plan.push_back(point(p, w, h));
      return true;
    case CueEffectKind::LumaKey:
      p.kind = K_LUMA_KEY;
      rampLut(e, ctx, p.lut, true);
      plan.push_back(point(p, w, h));
      return true;
    case CueEffectKind::Edges:
      p.kind = K_EDGES;
      p.f0 = static_cast<float>((0.5 + pA * 3.0) / 4.0);
      p.f1 = static_cast<float>((e.colour >> 16) & 0xFF);
      p.f2 = static_cast<float>((e.colour >> 8) & 0xFF);
      p.f3 = static_cast<float>(e.colour & 0xFF);
      plan.push_back(point(p, w, h));
      return true;
    case CueEffectKind::PolarWarp:
    case CueEffectKind::LumaDisplace:
    case CueEffectKind::Relativistic:
    case CueEffectKind::Ripple:
    case CueEffectKind::Kaleidoscope: {
      p.kind = K_WARP;
      p.i0 = e.kind == CueEffectKind::PolarWarp ? 0 : e.kind == CueEffectKind::LumaDisplace ? 1
           : e.kind == CueEffectKind::Relativistic ? 2 : e.kind == CueEffectKind::Ripple ? 3 : 4;
      const double cx = w * 0.5, cy = h * 0.5;
      const double maxR = std::sqrt(cx * cx + cy * cy);
      p.f0 = static_cast<float>(cx);
      p.f1 = static_cast<float>(cy);
      p.f2 = static_cast<float>(maxR);
      p.f3 = static_cast<float>(static_cast<double>(ctx.frameIndex) * 0.08);
      p.f4 = static_cast<float>(ctx.pixelScale > 0.0 ? ctx.pixelScale : 1.0);
      p.i1 = 2 + static_cast<int>(pA * 10.0);
      if (e.kind == CueEffectKind::Relativistic) {
        // The CPU effect's own radial tables, built the same way.
        const double beta = amt * 0.995;
        const double gamma = 1.0 / std::sqrt(std::max(1e-6, 1.0 - beta * beta));
        const double halfFov = (12.0 + pA * 68.0) * 0.017453292519943295;
        // The shader works out the two table entries it needs (boostRadius,
        // boostGain) from these, the CPU effect's own constants.
        p.f5 = static_cast<float>(pC * cx * 0.8);
        p.f6 = static_cast<float>(beta);
        p.f7 = static_cast<float>(gamma);
        p.f8 = static_cast<float>(halfFov);
      }
      plan.push_back(point(p, w, h));
      return true;
    }
    case CueEffectKind::Breath: {
      // BREATH (cue_effects.hpp): the frame's numbers worked out here exactly
      // as the CPU effect works them out, the per-pixel warp and its bilinear
      // read in the shader. The two phases are taken modulo a turn so a float
      // keeps them precise however long the show has run.
      const double t = ctx.seconds >= 0.0 ? ctx.seconds : static_cast<double>(ctx.frameIndex) / 30.0;
      const double kTau = 6.283185307179586;
      const double period = 12.0 * std::pow(2.5 / 12.0, pA);
      const double a = kTau * t / period;
      double breath = 0.5 - 0.5 * std::cos(a) + 0.12 * std::sin(2.0 * a);
      breath *= 0.85 + 0.15 * std::sin(t * 0.21 + 1.3);
      const double shortSide = static_cast<double>(std::min(w, h));
      p.kind = K_BREATH;
      p.f0 = static_cast<float>((w - 1) * 0.5 + 0.08 * w * std::sin(t * 0.05));   // the swell's centre
      p.f1 = static_cast<float>((h - 1) * 0.5 + 0.06 * h * std::cos(t * 0.043));
      p.f2 = static_cast<float>(amt * 0.006 * breath);                            // swell
      p.f3 = static_cast<float>(amt * pB * 0.0035 * shortSide);                   // flow, pixels
      p.f5 = static_cast<float>(kTau * 1.3 / w);                                  // kx
      p.f6 = static_cast<float>(kTau * 1.1 / h);                                  // ky
      p.f7 = static_cast<float>(std::fmod(t * 0.23, kTau));                       // d1
      p.f8 = static_cast<float>(std::fmod(t * 0.17 + 2.0, kTau));                 // d2
      plan.push_back(point(p, w, h));
      return true;
    }
    case CueEffectKind::MegaRipple: {
      // MEGA RIPPLE (cue_effects.hpp). The water -- the wave equation, the
      // rain, RIPPLE DROP, the slope and light per grid cell -- is the CPU
      // effect's own code (megaRippleWater), run here on the same state, and
      // handed to the card as a float table. The card does the per-pixel bend,
      // the light, the colour and the kept FLOW/MELT pool.
      if (!state || !gMripGpuOk.load()) return false;
      const double pE = std::clamp(static_cast<double>(e.paramE), 0.0, 1.0);
      const double pF = std::clamp(static_cast<double>(e.paramF), 0.0, 1.0);
      fx::CueEffectContext c = ctx;
      c.width = w;
      c.height = h;
      fx::MegaRippleWater water;
      if (!fx::megaRippleWater(state, c, amt, pA, pB, pC, pF, water)) return false;
      const int RW = water.RW, RH = water.RH, PW = water.PW, PH = water.PH;
      auto table = std::make_shared<std::vector<float>>(static_cast<std::size_t>(RW) * RH * 4);
      for (std::size_t k = 0; k < static_cast<std::size_t>(RW) * RH; ++k) {
        (*table)[k * 4 + 0] = water.gx[k];
        (*table)[k * 4 + 1] = water.gy[k];
        (*table)[k * 4 + 2] = water.lit[k];
        (*table)[k * 4 + 3] = water.glow[k];
      }
      const bool pooled = pD > 0.001 || pE > 0.001;
      const double t = ctx.seconds >= 0.0 ? ctx.seconds : static_cast<double>(ctx.frameIndex) / 30.0;
      const double kTau = 6.283185307179586;
      if (pooled) {
        Params s = p;
        s.width = static_cast<std::uint32_t>(PW);
        s.height = static_cast<std::uint32_t>(PH);
        s.srcW = static_cast<std::uint32_t>(w);
        s.srcH = static_cast<std::uint32_t>(h);
        s.auxW = static_cast<std::uint32_t>(PW);
        s.auxH = static_cast<std::uint32_t>(PH);
        s.i2 = RW;
        s.i3 = RH;
        s.f0 = static_cast<float>(pD * 0.012 * PW);   // push
        s.f1 = static_cast<float>(pE * 0.965);        // keep
        s.f2 = static_cast<float>(pD);
        s.f5 = static_cast<float>(std::fmod(t * 0.7, kTau));   // the current's phases, kept small for a float
        s.f6 = static_cast<float>(std::fmod(t * 0.9, kTau));
        s.f7 = static_cast<float>(std::fmod(t * 0.6, kTau));
        s.f8 = static_cast<float>(std::fmod(t * 0.8, kTau));
        Pass step;
        step.entry = E_MRIP_STEP;
        step.init = E_MRIP_INIT;
        step.stepAfterInit = false;   // the CPU's first pooled frame: the pool IS the picture
        step.params = s;
        step.w = PW;
        step.h = PH;
        step.kept = 1;
        step.keptKey = 0x80000000u | static_cast<std::uint32_t>(PW) | (static_cast<std::uint32_t>(PH) << 15);
        step.table = table;
        step.tableW = RW;
        step.tableH = RH;
        plan.push_back(step);
      }
      Params q = p;
      q.auxW = static_cast<std::uint32_t>(PW);
      q.auxH = static_cast<std::uint32_t>(PH);
      q.i0 = std::clamp(e.choiceA, 0, 2);   // 0 the picture's own, 1 chrome, 2 gold
      q.i1 = pooled ? 1 : 0;
      q.i2 = RW;
      q.i3 = RH;
      q.f0 = static_cast<float>(amt * 0.05 * std::min(w, h));   // bend
      q.f1 = static_cast<float>(std::min(1.0, pD * 0.6 + pE));   // the pool's share
      Pass show = point(q, w, h);
      show.entry = E_MRIP_SHOW;
      show.kept = pooled ? 2 : 0;
      show.table = table;
      show.tableW = RW;
      show.tableH = RH;
      plan.push_back(show);
      return true;
    }
    case CueEffectKind::SuperRipple: {
      // SUPER RIPPLE (cue_effects.hpp): the flow, its light and its shine are
      // the CPU effect's own grid (superRippleField), handed to the card as
      // Mega Ripple's water is, and drawn by the same show kernel: the bend,
      // the colour mode, the light. No pool. Stateless, so nothing is kept.
      if (!gMripGpuOk.load()) return false;
      const double pE = std::clamp(static_cast<double>(e.paramE), 0.0, 1.0);
      fx::CueEffectContext c = ctx;
      c.width = w;
      c.height = h;
      fx::MegaRippleWater field;
      if (!fx::superRippleField(c, pA, pB, pC, pD, pE, field)) return false;
      const int RW = field.RW, RH = field.RH;
      auto table = std::make_shared<std::vector<float>>(static_cast<std::size_t>(RW) * RH * 4);
      for (std::size_t k = 0; k < static_cast<std::size_t>(RW) * RH; ++k) {
        (*table)[k * 4 + 0] = field.gx[k];
        (*table)[k * 4 + 1] = field.gy[k];
        (*table)[k * 4 + 2] = field.lit[k];
        (*table)[k * 4 + 3] = field.glow[k];
      }
      Params q = p;
      q.auxW = 1;
      q.auxH = 1;
      q.i0 = std::clamp(e.choiceA, 0, 2);   // 0 the picture's own, 1 chrome, 2 gold
      q.i1 = 0;                             // no pool
      q.i2 = RW;
      q.i3 = RH;
      q.f0 = static_cast<float>(amt * 0.3 * std::min(w, h));   // bend: MELT, a share of the short side
      q.f1 = 0.0f;
      Pass show = point(q, w, h);
      show.entry = E_MRIP_SHOW;
      show.kept = 0;
      show.table = table;
      show.tableW = RW;
      show.tableH = RH;
      plan.push_back(show);
      return true;
    }
    case CueEffectKind::Mosaic: {
      const double shortSide = std::min(w, h);
      const int tile = std::max(2, static_cast<int>(std::lround(shortSide * (0.004 + pA * pA * 0.08))));
      const int tilesX = (w + tile - 1) / tile, tilesY = (h + tile - 1) / tile;
      Pass t;
      t.entry = E_TILE;
      t.params.width = static_cast<std::uint32_t>(tilesX);
      t.params.height = static_cast<std::uint32_t>(tilesY);
      t.params.srcW = static_cast<std::uint32_t>(w);
      t.params.srcH = static_cast<std::uint32_t>(h);
      t.params.i0 = tile;
      t.src = CUR;
      t.aux = CUR;
      t.dst = S1;
      t.w = tilesX;
      t.h = tilesY;
      plan.push_back(t);
      p.kind = K_MOSAIC;
      p.i0 = tile;
      p.i1 = (pB > 0.0 || pC > 0.0) ? 1 : 0;
      const double inset = pB * 0.18 * tile;
      const double half = tile * 0.5 - inset;
      p.f0 = static_cast<float>(half);
      p.f1 = static_cast<float>(pC * half);
      p.auxW = static_cast<std::uint32_t>(tilesX);
      p.auxH = static_cast<std::uint32_t>(tilesY);
      plan.push_back(point(p, w, h, S1));
      return true;
    }
    case CueEffectKind::Blur: {
      const double shortSide = std::min(w, h);
      const double radius = std::max(0.6, pA * pA * 0.06 * shortSide);
      const int factor = std::clamp(static_cast<int>(radius / 3.0), 1, 16);
      if (factor == 1 && pB <= 0.0 && amt >= 0.9995) {
        if (radius >= 0.25) {
          const int box = std::max(1, static_cast<int>(std::lround(radius * 0.5)));
          const int at = boxPasses(plan, CUR, F1, F2, w, h, box, 3);
          plan.push_back(mix(0, at, w, h, w, h, 1.0));
        }
        return true;
      }
      int sw = w, sh = h;
      int reduced = CUR;
      if (factor > 1) {
        plan.push_back(down(CUR, S1, w, h, factor, sw, sh));
        reduced = S1;
      }
      const int bufA = factor > 1 ? S1 : F1;
      const int bufB = factor > 1 ? S2 : F2;
      const double r = radius / factor;
      const double even = r * (1.0 - pB);
      if (even >= 0.25) {
        const int box = std::max(1, static_cast<int>(std::lround(even * 0.5)));
        reduced = boxPasses(plan, reduced, reduced == bufA ? bufB : bufA, reduced == bufA ? bufA : bufB, sw, sh, box, 3);
      }
      if (pB > 0.0) {
        const double length = r * pB * 3.0;
        const double angle = pC * 3.14159265358979;
        Pass s;
        s.entry = E_STREAK;
        s.params.width = s.params.srcW = static_cast<std::uint32_t>(sw);
        s.params.height = s.params.srcH = static_cast<std::uint32_t>(sh);
        s.params.f0 = static_cast<float>(std::cos(angle) * length);
        s.params.f1 = static_cast<float>(-std::sin(angle) * length);
        s.params.i0 = std::clamp(static_cast<int>(std::ceil(length * 2.0)), 2, 64);
        s.src = reduced;
        s.aux = reduced;
        s.dst = reduced == bufA ? bufB : bufA;
        s.w = sw;
        s.h = sh;
        plan.push_back(s);
        reduced = s.dst;
      }
      plan.push_back(mix(0, reduced, sw, sh, w, h, amt));
      return true;
    }
    case CueEffectKind::Glow: {
      const double shortSide = std::min(w, h);
      const double radius = (0.012 + pB * 0.07) * shortSide;
      const int factor = std::clamp(static_cast<int>(radius / 3.0), 2, 16);
      int sw = 0, sh = 0;
      Pass d = down(CUR, S1, w, h, factor, sw, sh);
      d.params.i1 = 1;
      const double knee = 0.95 - pA * 0.7;
      for (int v = 0; v < 256; ++v) {
        d.params.tab[v] = static_cast<float>(fx::detail::smoothstep01(knee - 0.08, knee + 0.08, v / 255.0));
      }
      plan.push_back(d);
      const int box = std::max(1, static_cast<int>(std::lround(radius / factor * 0.5)));
      const int at = boxPasses(plan, S1, S2, S1, sw, sh, box, 3);
      Pass m = mix(1, at, sw, sh, w, h, amt);
      m.params.f0 = static_cast<float>(1.2 * amt);
      plan.push_back(m);
      return true;
    }
    case CueEffectKind::Sharpen: {
      const int radius = 1 + static_cast<int>(std::lround(pB * 5.0));
      const int at = boxPasses(plan, CUR, F1, F2, w, h, radius, 2);
      Pass m = mix(2, at, w, h, w, h, amt);
      m.params.f0 = static_cast<float>(pA * 2.0 * amt);
      m.params.f1 = static_cast<float>(pC * 40.0);
      plan.push_back(m);
      return true;
    }
    default:
      return false;
  }
}

bool supportedKind(CueEffectKind k) {
  if (isRampLutKind(k)) return true;
  switch (k) {
    case CueEffectKind::Scanlines: case CueEffectKind::Threshold: case CueEffectKind::Colour:
    case CueEffectKind::ColourReplace: case CueEffectKind::Vignette: case CueEffectKind::Grain:
    case CueEffectKind::ChannelOffset: case CueEffectKind::Mirror: case CueEffectKind::LumaKey:
    case CueEffectKind::Edges: case CueEffectKind::PolarWarp: case CueEffectKind::LumaDisplace:
    case CueEffectKind::Relativistic: case CueEffectKind::Ripple: case CueEffectKind::Kaleidoscope:
    case CueEffectKind::Mosaic: case CueEffectKind::Blur: case CueEffectKind::Glow:
    case CueEffectKind::Sharpen: case CueEffectKind::Stereogram: case CueEffectKind::Tape:
    case CueEffectKind::Melt: case CueEffectKind::CircuitBend: case CueEffectKind::Breath:
      return true;
    case CueEffectKind::MegaRipple:
    case CueEffectKind::SuperRipple:
      return gMripGpuOk.load();
    case CueEffectKind::FlowMosh:
      return gMoshGpuOk.load();
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
    case CueEffectKind::TapePhysical: return true; // device-specific admission below
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
    case CueEffectKind::PickupTube:return true;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
    case CueEffectKind::Kuwahara: case CueEffectKind::Droste:
      return true; // routing potential only; actual device admission below
#endif
    default:
      return false;
  }
}

bool cpuForced() {
  static const bool forced = [] {
    const char* e = std::getenv("DECKBOY_CPU_EFFECTS");
    return e && *e && *e != '0';
  }();
  return forced;
}

// Each backend runs a plan: upload the picture into CUR, run the passes
// (swapping CUR and ALT after every pass that writes ALT), copy the result
// to the slot's display texture.
}  // namespace

bool gpuEffectsSupportStack(const std::vector<fx::CueEffect>& stack) {
  if (cpuForced()) return false;
  bool any = false;
  int melts = 0, ripples = 0;
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  int tapePhysical=0;
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  int pickupCount=0;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  int kuwahara=0,droste=0;
#endif
  for (const auto& e : stack) {
    if (e.kind == CueEffectKind::None || e.bypassed || e.amount <= 0.0005f) continue;
    if (!supportedKind(e.kind)) return false;
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
    if(e.kind==CueEffectKind::TapePhysical&&++tapePhysical>1)return false;
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
    if(e.kind==CueEffectKind::PickupTube&&++pickupCount>1)return false;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
    if(e.kind==CueEffectKind::Kuwahara&&++kuwahara>1)return false;
    if(e.kind==CueEffectKind::Droste&&++droste>1)return false;
#endif
    // One kept picture per slot: a stack with two Melts, or a Melt and a
    // flowing or melting Mega Ripple, stays on the CPU.
    const bool keeps = e.kind == CueEffectKind::Melt || e.kind == CueEffectKind::FlowMosh ||
                       (e.kind == CueEffectKind::MegaRipple && (e.paramD > 0.001f || e.paramE > 0.001f));
    if (keeps && ++melts > 1) return false;
    // One water table per run (Pass::table, uploaded once): a second Mega
    // Ripple would have drawn with the first one's water. Two stay on the CPU.
    if (e.kind == CueEffectKind::MegaRipple && ++ripples > 1) return false;
    any = true;
  }
  return any;
}

// ---------------------------------------------------------------------------
// AN HDR PICTURE'S STACK IN PARTS (runGpuEffectsHdr). An effect only the
// processor draws, and a second one that keeps a picture, end a run on the
// card; the picture goes from part to part in half floats. Each part is the
// whole stack with the others' effects bypassed, so an effect keeps its place
// (and what it remembers) in it.
namespace {
struct HdrPart {
  bool card = false;
  std::vector<fx::CueEffect> stack;
};
[[maybe_unused]] bool hdrParts(const std::vector<fx::CueEffect>& stack, std::vector<HdrPart>& parts) {
  parts.clear();
  std::vector<fx::CueEffect> none = stack;
  for (auto& e : none) e.bypassed = true;
  for (std::size_t i = 0; i < stack.size(); ++i) {
    const fx::CueEffect& e = stack[i];
    if (e.kind == CueEffectKind::None || e.bypassed || e.amount <= 0.0005f) continue;
    const bool card = !deckboy::deepfx::draws(e.kind);
    if (!parts.empty() && parts.back().card == card) {
      parts.back().stack[i].bypassed = false;
      if (!card || gpuEffectsSupportStack(parts.back().stack)) continue;
      parts.back().stack[i].bypassed = true;
    }
    parts.push_back({card, none});
    parts.back().stack[i].bypassed = false;
    if (card && !gpuEffectsSupportStack(parts.back().stack)) return false;
  }
  return true;
}
// Where a part that is not the last works: a slot of its own beside the
// stack's (every slot the app names is far below the step).
[[maybe_unused]] constexpr int kPartStep = 1 << 25, kMostParts = 16;
[[maybe_unused]] int partSlot(int slot, std::size_t part) { return slot + kPartStep * (static_cast<int>(part) + 1); }
#ifdef _WIN32
void releaseHdrPartsFrom(GpuEffects* g, int slot, std::size_t from);
#endif
}  // namespace

// ---------------------------------------------------------------------------
// The backends share this: a slot's buffers and the display texture.
// A Sutekh Time Tunneller's place in its own buffers, kept per slot: which
// feedback picture the next frame reads, the frame store's next slot and how
// many it holds, and where the finished raster is (for a draw with no new
// moment: a second output, a pause).
struct SutekhRun {
  int read = 0;
  int head = 0, filled = 0;
  int finalBuf = 0, finalAt = 0;
};

struct SlotBase {
  int w = 0, h = 0;
  SDL_Texture* display = nullptr;
  // The kind of source the slot's buffers were last traced for: another
  // kind's leftovers are never read as this one's.
  int sourceKind = 0;
  SutekhRun sutekh;
  // Melt's kept picture: which of K0/K1 holds it, whether it holds anything,
  // what it was made for, and the frame it was last stepped on.
  int keptCur = K0;
  bool keptValid = false;
  std::uint32_t keptKey = 0;
  std::uint32_t keptFrame = 0;
  std::uint64_t moshOwner = 0;
  bool moshPrimed = false;
  bool displayHalf = false;   // display holds linear light in half floats, not RGBA8
};

#ifdef _WIN32
namespace {
using D3DCompileFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const void*, void*, LPCSTR, LPCSTR,
                                     UINT, UINT, ID3DBlob**, ID3DBlob**);
template <typename T> void releaseCom(T*& p) {
  if (p) {
    p->Release();
    p = nullptr;
  }
}
std::mutex gCodeLock;
// Empty = did not compile. Never destroyed: a detached compile may still be
// writing here when the app closes.
std::map<std::string, std::vector<char>>& gCode = *new std::map<std::string, std::vector<char>>();
std::atomic<bool> gCodeWarmComplete {false};

std::vector<char> d3d11CompileEntry(const char* entry);

const std::vector<char>& d3d11Bytecode(const char* entry) {
  {
    std::lock_guard<std::mutex> hold(gCodeLock);
    auto found = gCode.find(entry);
    if (found != gCode.end()) return found->second;
  }
  // Compiled with the lock let go, so a long compile in the background (the
  // Tunneller's) never holds up a lookup of one that is done. Two at once
  // keep the first; an entry is never removed, so the reference stays good.
  std::vector<char> made = d3d11CompileEntry(entry);
  std::lock_guard<std::mutex> hold(gCodeLock);
  return gCode.emplace(entry, std::move(made)).first->second;
}

// The live app's main thread, once nothing may be compiled there any more
// (setGpuShadersCompileInBackground).
std::atomic<DWORD> gNoCompileThread {0};
// Times one compile. On the main loop of a live show it is a picture standing
// still, so it is said whatever it took: no log of a show may hold that line
// (tools/check_output_opens_mid_clip.py looks for it).
std::atomic<int> gCompilesRunning {0};
struct CompileTimer {
  explicit CompileTimer(const char* n) : name(n), from(std::chrono::steady_clock::now()) { ++gCompilesRunning; }
  ~CompileTimer() {
    --gCompilesRunning;
    if (gNoCompileThread.load(std::memory_order_relaxed) != GetCurrentThreadId()) return;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
    std::fprintf(stderr, "stall: shader %s was compiled on the main loop, %.0f ms\n", name, ms);
  }
  const char* name;
  std::chrono::steady_clock::time_point from;
};

// COMPILED ONCE A COMPUTER, NOT ONCE A START. The compiler's answer is kept in a
// file named by everything it depends on: the text, the entry, the flags and
// the compiler itself. A start then reads them in a few ms, where the HDR
// effects alone took 20 s on a slow machine. A file that is not whole is
// compiled again.
//
// AND NOT EVEN ONCE: the code comes with Deckboy. Compiled for Direct3D 11 it is
// the same on every card, so the package has all of its own (makeGpuShaderCode,
// run by tools/package_windows.ps1) and a first start compiles nothing. Those
// files are named without the compiler, and a text that has changed since simply
// isn't found.
struct KeptCode {
  dbfs::path folder;   // empty: nothing is kept (a command line check)
  dbfs::path shipped;  // what came with Deckboy; empty: a build that wasn't packaged
  std::uint64_t compiler = 0;
};
constexpr std::uint64_t kAnyCompiler = 14695981039346656037ull;
std::atomic<bool> gNeverCompile {false};   // the package's own check: what isn't there is missing
KeptCode& gKept = *new KeptCode();
std::uint64_t mixed(std::uint64_t h, const void* data, std::size_t size) {
  const auto* p = static_cast<const unsigned char*>(data);
  for (std::size_t i = 0; i < size; ++i) h = (h ^ p[i]) * 1099511628211ull;
  return h;
}
struct KeptHead {
  char magic[8] = {'D', 'B', 'C', 'O', 'D', 'E', '0', '1'};
  std::uint64_t key = 0, sum = 0, size = 0;
};
struct KeptFile {
  KeptFile(const char* text, std::size_t size, const char* entry, UINT flags) {
    const auto named = [&](std::uint64_t compiler, const dbfs::path& folder, dbfs::path& file) {
      const std::uint64_t k = mixed(mixed(mixed(compiler, text, size), entry, std::strlen(entry) + 1), &flags, sizeof flags);
      char name[32];
      std::snprintf(name, sizeof name, "%016llx.cso", static_cast<unsigned long long>(k));
      file = folder / name;
      return k;
    };
    if (!gKept.shipped.empty()) shippedKey = named(kAnyCompiler, gKept.shipped, shippedPath);
    if (!gKept.folder.empty()) key = named(gKept.compiler, gKept.folder, path);
  }
  std::vector<char> read() const {
    std::vector<char> code = read(shippedPath, shippedKey);
    if (!code.empty()) return code;
    code = read(path, key);
    std::error_code ec;   // used: the sweep keeps it another while
    if (!code.empty()) dbfs::last_write_time(path, dbfs::file_time_type::clock::now(), ec);
    return code;
  }
  static std::vector<char> read(const dbfs::path& from, std::uint64_t want) {
    std::vector<char> code;
    if (from.empty()) return code;
    std::ifstream in(from, std::ios::binary);
    KeptHead head, blank;
    if (!in.read(reinterpret_cast<char*>(&head), sizeof head) || std::memcmp(head.magic, blank.magic, 8) != 0 ||
        head.key != want || head.size == 0 || head.size > (32u << 20)) return code;
    code.resize(static_cast<std::size_t>(head.size));
    if (!in.read(code.data(), static_cast<std::streamsize>(code.size())) ||
        mixed(want, code.data(), code.size()) != head.sum) code.clear();
    return code;
  }
  void write(const std::vector<char>& code) const {
    if (path.empty() || code.empty()) return;
    KeptHead head;
    head.key = key;
    head.size = code.size();
    head.sum = mixed(key, code.data(), code.size());
    dbfs::path making = path;
    making += "." + std::to_string(GetCurrentThreadId());
    std::error_code ec;
    {
      std::ofstream out(making, std::ios::binary | std::ios::trunc);
      out.write(reinterpret_cast<const char*>(&head), sizeof head);
      out.write(code.data(), static_cast<std::streamsize>(code.size()));
      if (!out.flush()) {
        out.close();
        dbfs::remove(making, ec);
        return;
      }
    }
    dbfs::rename(making, path, ec);
    if (ec) dbfs::remove(making, ec);
  }
  std::uint64_t key = 0, shippedKey = 0;
  dbfs::path path, shippedPath;
};

std::vector<char> d3d11CompileEntry(const char* entry) {
  const CompileTimer timer(entry);
  constexpr UINT kOptimise = 1u << 15;   // D3DCOMPILE_OPTIMIZATION_LEVEL3
  const KeptFile kept(kEffectsHlsl, sizeof(kEffectsHlsl) - 1, entry, kOptimise);
  std::vector<char> out = kept.read();
  if (!out.empty() || gNeverCompile.load()) return out;
  static HMODULE compiler = LoadLibraryW(L"d3dcompiler_47.dll");
  if (!compiler) return out;
  auto compile = reinterpret_cast<D3DCompileFn>(GetProcAddress(compiler, "D3DCompile"));
  if (!compile) return out;
  ID3DBlob* code = nullptr;
  ID3DBlob* errors = nullptr;
  // Every entry but the Tunneller's without the Tunneller's code (see the
  // note at DECKBOY_CORE_ONLY in gpu_effects.hlsl). D3D_SHADER_MACRO's layout.
  struct Macro { const char* name; const char* definition; };
  static const Macro kCoreOnly[] = {{"DECKBOY_CORE_ONLY", "1"}, {nullptr, nullptr}};
  const bool tunneller = std::strncmp(entry, "sutekh", 6) == 0 || std::strcmp(entry, "neonMain") == 0;
  const HRESULT hr = compile(kEffectsHlsl, sizeof(kEffectsHlsl) - 1, "gpu_effects", tunneller ? nullptr : kCoreOnly,
                             nullptr, entry, "cs_5_0", kOptimise, 0, &code, &errors);
  if (FAILED(hr) || !code) {
    if (errors) {
      std::cerr << "gpu-effects: shader " << entry << " did not compile: "
                << static_cast<const char*>(errors->GetBufferPointer()) << std::endl;
    }
    releaseCom(errors);
    releaseCom(code);
    return out;
  }
  releaseCom(errors);
  const char* bytes = static_cast<const char*>(code->GetBufferPointer());
  out.assign(bytes, bytes + code->GetBufferSize());
  code->Release();
  kept.write(out);
  return out;
}

// HLSL text (a shader cue's, from SPIRV-Cross) to cs_5_0 bytecode. Empty on
// failure, with the compiler's words in `error`.
std::vector<char> d3d11CompileText(const std::string& hlsl, const char* entry, std::string& error) {
  const CompileTimer timer(entry);
  constexpr UINT kOptimise = 1u << 15;   // D3DCOMPILE_OPTIMIZATION_LEVEL3
  const KeptFile kept(hlsl.data(), hlsl.size(), entry, kOptimise);
  std::vector<char> out = kept.read();
  if (!out.empty()) return out;
  if (gNeverCompile.load()) {
    error = "it did not come with this copy";
    return out;
  }
  static HMODULE compiler = LoadLibraryW(L"d3dcompiler_47.dll");
  if (!compiler) {
    error = "d3dcompiler_47.dll is missing";
    return out;
  }
  auto compile = reinterpret_cast<D3DCompileFn>(GetProcAddress(compiler, "D3DCompile"));
  if (!compile) return out;
  ID3DBlob* code = nullptr;
  ID3DBlob* errors = nullptr;
  const HRESULT hr = compile(hlsl.data(), hlsl.size(), "isf", nullptr, nullptr, entry, "cs_5_0", kOptimise, 0, &code,
                             &errors);
  if (FAILED(hr) || !code) {
    if (errors) error = static_cast<const char*>(errors->GetBufferPointer());
    releaseCom(errors);
    releaseCom(code);
    return out;
  }
  releaseCom(errors);
  out.assign(static_cast<const char*>(code->GetBufferPointer()),
             static_cast<const char*>(code->GetBufferPointer()) + code->GetBufferSize());
  code->Release();
  kept.write(out);
  return out;
}

// CODE THAT IS COMPILED ONLY FOR A SHOW THAT USES IT.
//
// D3DCompile at full optimisation takes from tens of milliseconds to seconds a
// kernel. The core effects are compiled at launch on a worker, and the outputs
// wait for those on their CPU path. The optional families below used to be
// compiled where the first output made its GPU effects -- on the main thread,
// in the middle of a frame. Lil-King-II stood still for 4.6 and 5.1 seconds
// there (2026-12-30): every output, the desk and the clock, in a show that
// used none of them. The clip's decoder then looked stalled and was stopped.
//
// Now each family is compiled by a thread of its own, at low priority, the
// first time a show holds something that needs it (prepareGpuEffectsCode, asked
// from the desk's tick as soon as the cue exists, long before its TAKE). Until
// it is done the family is unavailable on every device, exactly as on a card
// that cannot run it, and the live path goes on without waiting. The checks and
// the command line tools, which draw one picture and leave, wait for it.
std::atomic<bool> gCompileInBackground {false};

struct FamilyCode {
  using Build = void (*)(std::vector<std::vector<char>>&);
  FamilyCode(const char* n, Build b) : name(n), build(b) {}
  bool ready() {
    if (done.load(std::memory_order_acquire)) return true;
    if (!gCompileInBackground.load(std::memory_order_relaxed)) {
      compile();
      return true;
    }
    if (!started.exchange(true)) {
      std::thread([this] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        compile();
      }).detach();
    }
    return false;
  }
  void compile() {
    std::call_once(once, [this] {
      const auto from = std::chrono::steady_clock::now();
      build(code);
      done.store(true, std::memory_order_release);
      if (started.load(std::memory_order_relaxed)) {
        std::fprintf(stderr, "gpu-effects: %s ready, compiled in the background in %.0f ms\n", name,
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
      }
    });
  }
  const char* name;
  Build build;
  std::vector<std::vector<char>> code;   // one a kernel; empty = did not compile
  std::once_flag once;
  std::atomic<bool> started {false};
  std::atomic<bool> done {false};
};

// THE KERNELS FOR AN HDR PICTURE (gpu_effects_deep.hpp). The first is every
// effect's but the experiments'; it is compiled at launch, after the outputs'
// own (warmGpuEffectsShaders). An experiment's is compiled with its SDR one.
struct DeepEntry { int entry; const char* name; };
constexpr DeepEntry kDeepEntries[] = {
  {E_POINT, "pointMain"}, {E_DOWN, "downMain"}, {E_BOX, "boxMain"}, {E_STREAK, "streakMain"}, {E_TILE, "tileMain"},
  {E_STEREO, "stereoMain"}, {E_TAPE, "tapeMain"}, {E_BEND, "bendMain"},
  {E_TRANS, "transDeepMain"},
  {E_MELT_INIT, "meltInitMain"}, {E_MELT_STEP, "meltStepMain"}, {E_MELT_SHOW, "meltShowMain"},
  {E_MRIP_INIT, "mripInitMain"}, {E_MRIP_STEP, "mripStepMain"}, {E_MRIP_SHOW, "mripShowMain"},
  {E_MOSH_INIT, "flowMoshInitMain"}, {E_MOSH_STEP, "flowMoshStepMain"}, {E_MOSH_SHOW, "flowMoshShowMain"},
  {E_MOSH_EXPERIMENT, "flowMoshExperimentStepMain"}};
constexpr int kDeepEntryCount = static_cast<int>(sizeof(kDeepEntries) / sizeof(kDeepEntries[0]));
void compileDeep(std::vector<std::vector<char>>& code, const char* text, const char* entry) {
  std::string error;
  code.push_back(d3d11CompileText(text, entry, error));
  if (code.back().empty()) std::cerr << "gpu-effects: the HDR version of " << entry << " did not compile: " << error << std::endl;
}
// The same for many of one text, a few at a time: only a build that wasn't
// packaged gets here, and a clip may be playing.
void compileDeepAll(std::vector<std::vector<char>>& code, const char* text, const std::vector<const char*>& entries) {
  std::vector<std::vector<std::vector<char>>> made(entries.size());
  std::atomic<std::size_t> next {0};
  const auto work = [&] {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    for (std::size_t i; (i = next.fetch_add(1)) < entries.size();) compileDeep(made[i], text, entries[i]);
  };
  std::vector<std::thread> crew;
  const unsigned hands = std::clamp(std::thread::hardware_concurrency() / 4, 1u, 4u);
  for (unsigned i = 0; i < hands; ++i) crew.emplace_back(work);
  for (std::thread& t : crew) t.join();
  for (auto& one : made) code.push_back(std::move(one.front()));
}
FamilyCode& deepCode() {
  static FamilyCode& family = *new FamilyCode("effects for HDR", [](std::vector<std::vector<char>>& code) {
    std::vector<const char*> entries {"inMain", "outMain", "gradeMain"};
    for (const auto& e : kDeepEntries) entries.push_back(e.name);
    entries.push_back("matteDeepMain");   // last (attachD3dDeep)
    compileDeepAll(code, deep::kCoreHlsl, entries);
  });
  return family;
}
FamilyCode& deepRsmpsCode() {
  static FamilyCode& family = *new FamilyCode("kuwahara and droste for HDR", [](std::vector<std::vector<char>>& code) {
    for (const char* e : {"rsmpsKuwaharaMain", "rsmpsAlphaReduceMain", "rsmpsDrosteMain", "rsmpsDrosteMixMain"}) {
      compileDeep(code, deep::kRsmpsHlsl, e);
    }
  });
  return family;
}
FamilyCode& deepTapePhysicalCode() {
  static FamilyCode& family = *new FamilyCode("tape physical for HDR", [](std::vector<std::vector<char>>& code) {
    for (const char* e : {"tapePhysicalDownMain", "tapePhysicalModelMain", "tapePhysicalMixMain"}) {
      compileDeep(code, deep::kTapePhysicalHlsl, e);
    }
  });
  return family;
}
FamilyCode& deepPickupCode() {
  static FamilyCode& family = *new FamilyCode("pickup tube for HDR", [](std::vector<std::vector<char>>& code) {
    const std::string text = deep::kPickupHlsl;
    compileDeep(code, text.c_str(), "pickupUpdateMain");
    compileDeep(code, text.c_str(), "pickupCorrectionMain");
    compileDeep(code, ("#define PICKUP_COMPOSITE\n" + text).c_str(), "pickupCompositeMain");
  });
  return family;
}
// Flow Mosh's: in the shared source, so its bytecode is kept with the core's.
FamilyCode& moshCode() {
  static FamilyCode& family = *new FamilyCode("Flow Mosh", [](std::vector<std::vector<char>>&) {
    for (int e = kMoshFirst; e <= E_MOSH_EXPERIMENT; ++e) d3d11Bytecode(kEntryNames[e]);
  });
  return family;
}
// A shader cue's (ISF) bytecode, by the shader's id: compiled once a run, not
// once a device, and by a worker while the show is live. A shader anyone can
// write is the one compile nobody can bound: a ray marcher's loops take the
// Direct3D compiler seconds.
struct IsfCode {
  std::string hlsl, error;
  std::vector<char> code;
  std::once_flag once;
  std::atomic<bool> started {false};
  std::atomic<bool> done {false};
  std::uint64_t used = 0;
  void compile() {
    std::call_once(once, [this] {
      code = d3d11CompileText(hlsl, "main", error);
      std::string().swap(hlsl);
      done.store(true, std::memory_order_release);
    });
  }
};
// Null while it is still compiling (and the compile is then under way).
std::shared_ptr<IsfCode> isfBytecode(const isf::Shader& shader) {
  static std::mutex& lock = *new std::mutex();
  static auto& kept = *new std::map<std::uint64_t, std::shared_ptr<IsfCode>>();
  static std::uint64_t uses = 0;
  std::shared_ptr<IsfCode> entry;
  {
    std::lock_guard<std::mutex> hold(lock);
    auto& slot = kept[shader.id];
    if (!slot) {
      slot = std::make_shared<IsfCode>();
      slot->hlsl = shader.hlsl;
    }
    slot->used = ++uses;
    entry = slot;
    if (kept.size() > 64) {   // the shader cache's own size: edited versions go, oldest first
      auto oldest = kept.end();
      for (auto it = kept.begin(); it != kept.end(); ++it)
        if (it->first != shader.id && (oldest == kept.end() || it->second->used < oldest->second->used)) oldest = it;
      if (oldest != kept.end()) kept.erase(oldest);
    }
  }
  if (entry->done.load(std::memory_order_acquire)) return entry;
  if (!gCompileInBackground.load(std::memory_order_relaxed)) {
    entry->compile();
    return entry;
  }
  if (!entry->started.exchange(true)) {
    std::thread([entry] {
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
      entry->compile();
    }).detach();
  }
  return nullptr;
}
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
FamilyCode& tapePhysicalCode() {
  static FamilyCode& family = *new FamilyCode("tape physical", [](std::vector<std::vector<char>>& code) {
    for (const auto& blob : kTapePhysicalBlobs) {
      std::string error;
      code.push_back(d3d11CompileText(kTapePhysicalHlsl, blob.entry, error));
      if (code.back().empty()) std::cerr << "gpu-tape-physical: D3D11 compile failed " << error << '\n';
    }
  });
  return family;
}
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
FamilyCode& pickupCode() {
  static FamilyCode& family = *new FamilyCode("pickup tube", [](std::vector<std::vector<char>>& code) {
    for (int i = 0; i < kPickupEntries; ++i) {
      std::string error;
      const std::string text = i == 2 ? std::string("#define PICKUP_COMPOSITE\n") + kPickupHlsl : std::string(kPickupHlsl);
      code.push_back(d3d11CompileText(text, kPickupBlobs[i].entry, error));
      if (code.back().empty()) std::cerr << "gpu-pickup: D3D11 compile failed " << error << '\n';
    }
  });
  return family;
}
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
FamilyCode& rsmpsCode() {
  static FamilyCode& family = *new FamilyCode("kuwahara and droste", [](std::vector<std::vector<char>>& code) {
    for (int i = 0; i < kRsmpsEntries; ++i) {
      std::string error;
      code.push_back(d3d11CompileText(kRsmpsHlsl, kRsmpsBlobs[i].entry, error));
      if (code.back().empty()) std::cerr << "gpu-rsmps: D3D11 compile failed " << error << '\n';
    }
  });
  return family;
}
#endif
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
FamilyCode& liquidCode() {
  static FamilyCode& family = *new FamilyCode("the liquids", [](std::vector<std::vector<char>>& code) {
    std::string error;
    code.push_back(d3d11CompileText(kLiquidHlsl, "liquidSourcesMain", error));
    if (code.back().empty()) std::cerr << "gpu-liquid: D3D11 source unavailable " << error << '\n';
  });
  return family;
}
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
FamilyCode& filamentCode() {
  static FamilyCode& family = *new FamilyCode("filament trails", [](std::vector<std::vector<char>>& code) {
    std::string error;
    code.push_back(d3d11CompileText(kFilamentHlsl, "filamentMain", error));
    if (code.back().empty()) std::cerr << "gpu-filament: D3D11 source unavailable " << error << '\n';
  });
  return family;
}
#endif
#endif

// The optical source carries immutable SM5 text. Compile it once on the
// existing startup worker, not once per device/take or on the live thread.
std::once_flag opticalDx11CompileOnce;
std::atomic<bool> opticalDx11Ready {false};
std::vector<char> opticalDx11Code;
std::string opticalDx11Problem;
void warmOpticalDx11(const isf::Shader& shader) {
  std::call_once(opticalDx11CompileOnce, [&] {
    opticalDx11Code = d3d11CompileText(shader.hlsl, "main", opticalDx11Problem);
    if (opticalDx11Code.empty()) std::cerr << "gpu-optical: Direct3D 11 stays on CPU: " << opticalDx11Problem << '\n';
    opticalDx11Ready.store(true, std::memory_order_release);
  });
}
// One shader cue's program on this device.
struct IsfD3D {
  ID3D11ComputeShader* shader = nullptr;
  ID3D11Buffer* constants = nullptr;
  UINT bytes = 0;
  std::string problem;
  std::uint64_t used = 0;
};

struct D3DBuf {
  ID3D11Texture2D* tex = nullptr;
  ID3D11ShaderResourceView* srv = nullptr;
  ID3D11UnorderedAccessView* uav = nullptr;
  int w = 0, h = 0;
  DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
};

struct D3DSlot : SlotBase {
  D3DBuf buf[BUF_COUNT];
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  D3DBuf tapePhysicalScratch[2];
  std::size_t tapePhysicalReserved=0;
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  pg::Slot<D3DBuf*> pickupSlot;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  std::array<D3DBuf,rg::RuntimeMaxAge+1> rsmpsHistory{};
  rg::HistoryCursor rsmpsCursor{};
  std::size_t rsmpsReserved=0;
#endif
  std::vector<D3DBuf> isfImports;
  D3DBuf isfAudio;
  std::uint64_t isfAudioSerial = 0;
  bool isfAudioValid = false;
  std::uint64_t isfImportId = 0;
  std::size_t isfImportBytes = 0;
  ID3D11Texture2D* nv12 = nullptr;          // the input the two views below are of (borrowed)
  ID3D11Texture2D* decoded = nullptr;       // our copy of a decoder slice (owned; unused now)
  // The decoder's frame through Direct3D 11's VIDEO PROCESSOR (runGpuEffectsDecoded).
  ID3D11VideoProcessorEnumerator* vpEnum = nullptr;
  ID3D11VideoProcessor* vp = nullptr;
  ID3D11Texture2D* vpOut = nullptr;
  ID3D11VideoProcessorOutputView* vpOutView = nullptr;
  int vpInW = 0, vpInH = 0, vpOutW = 0, vpOutH = 0;
  DXGI_FORMAT vpInFormat = DXGI_FORMAT_UNKNOWN;
  unsigned vpColorspace = 0;
  int vpSuperRes = 0;                       // the card's own upscaler asked for on vp (LiveUpscaleEngine)
  // LIVE UPSCALE'S COST ON THE CARD: timestamp queries round each upscaled
  // frame, read a few frames later (never waited for), into upscaleGpuMs.
  struct GpuTimer {
    ID3D11Query* disjoint = nullptr;
    ID3D11Query* begin = nullptr;
    ID3D11Query* end = nullptr;
    bool pending = false;
  };
  GpuTimer upscaleTimers[4];
  int upscaleTimerNext = 0;
  double upscaleGpuMs = 0.0;                // smoothed; 0 = not measured yet
  int upscaleGpuSamples = 0;                // frames measured (the first ones carry the setup)
  ID3D11Texture2D* vpSource = nullptr;      // the decoder array the views below are of (borrowed)
  std::map<int, ID3D11VideoProcessorInputView*> vpInViews;   // by array slice
  ID3D11ShaderResourceView* nv12Luma = nullptr;
  ID3D11ShaderResourceView* nv12Chroma = nullptr;
  ID3D11Texture2D* displayTex = nullptr;   // SDL's, borrowed
  int result = CUR;                         // which buffer held the last result
  ID3D11Texture2D* staging = nullptr;
  // A transition's (runGpuTransition): its small inputs, and which picture
  // CUR holds.
  ID3D11Texture2D* auxTex = nullptr;
  ID3D11ShaderResourceView* auxSrv = nullptr;
  // Matte reads same-renderer RGBA targets directly; SRVs retain ownership
  // and are recreated only when the texture identity changes.
  D3DBuf matteStill;
  std::uint64_t matteStamp=0;
  ID3D11Texture2D* matteInputs[2] = {};
  ID3D11ShaderResourceView* matteViews[2] = {};
  std::uint64_t matteGeneration = 0;
  // A pass's float table (Pass::table), RGBA32F.
  ID3D11Texture2D* tableTex = nullptr;
  ID3D11ShaderResourceView* tableSrv = nullptr;
  int tableW = 0, tableH = 0;
  int auxW = 0, auxH = 0;
  std::vector<float> auxPad;
  std::uint64_t srcStamp = 0;
  // A generated source traced here (runGpuSource): its buffers, alive across
  // frames, and the moment they hold.
  ID3D11Buffer* lumiaBuf[5] = {};
  ID3D11UnorderedAccessView* lumiaUav[5] = {};
  int lumiaW = 0, lumiaH = 0;
  std::uint64_t lumiaMoment = 0;
  std::uint64_t neonWordsKey = 0, neonFloatsKey = 0;   // Neon Drift's own, as sent
  // Its desk copy: drawn small, read back through two staging textures in
  // turn so a read never waits on the frame being drawn.
  D3DBuf desk;
  ID3D11Texture2D* deskStaging[2] = {};
  std::uint64_t deskMoment[2] = {};
  bool deskBusy[2] = {};
  int deskNext = 0;
};

void releaseBuf(D3DBuf& b) {
  releaseCom(b.uav);
  releaseCom(b.srv);
  releaseCom(b.tex);
  b.w = b.h = 0;
}

bool makeBuf(ID3D11Device* device, D3DBuf& b, int w, int h, DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM) {
  if (b.tex && b.w == w && b.h == h && b.format == format) return true;
  releaseBuf(b);
  D3D11_TEXTURE2D_DESC desc {};
  desc.Width = static_cast<UINT>(w);
  desc.Height = static_cast<UINT>(h);
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = format;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
  if (FAILED(device->CreateTexture2D(&desc, nullptr, &b.tex))) return false;
  if (FAILED(device->CreateShaderResourceView(b.tex, nullptr, &b.srv)) ||
      FAILED(device->CreateUnorderedAccessView(b.tex, nullptr, &b.uav))) {
    releaseBuf(b);
    return false;
  }
  b.w = w;
  b.h = h;
  b.format = format;
  return true;
}
}  // namespace
#endif

struct GpuEffects {
  SDL_Renderer* renderer = nullptr;
  // Set while a worker builds this one (startGpuEffects): the output is going
  // away and the build should end after the pipeline in hand.
  const std::atomic<bool>* abandoned = nullptr;
  bool buildAbandoned() const { return abandoned && abandoned->load(std::memory_order_relaxed); }
  std::string backend;
  // An HDR picture while the processor has it (runGpuEffectsHdr), kept so that a
  // 4K one is not asked for afresh every frame.
  std::vector<float> deepPixels;
  std::vector<std::uint16_t> deepHalves;
  bool moshAvailable = false;            // Flow Mosh's kernels are on this device
  bool moshExperimentAvailable = false; // per renderer/device, never global
  // Direct3D 11: the optional families this device has been given, or refused.
  // Each is given once its code is compiled (attachD3dFamilies).
  bool moshTried = false, tapePhysicalTried = false, pickupTried = false, rsmpsTried = false;
  bool liquidTried = false, filamentTried = false;
  bool rsmpsAvailable=false; // actual complete optional family on this device
  bool tapePhysicalAvailable=false;
  bool pickupAvailable=false;
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  bool liquidAvailable=false;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  bool filamentAvailable=false;
#endif
  lg::Pool liquidPool;
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  pg::BudgetLedger pickupBudget;
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  std::size_t tapePhysicalBytes=0;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  std::size_t rsmpsHistoryBytes=0;
#endif
  // THE TRACKER'S SONG (drawTrackerOnCard): each slot's picture, and the clip
  // frames already on the card, by Picture and frame, least recently used
  // going first past a budget. A Picture that is gone takes its frames with it.
  std::map<int, SDL_Texture*> trackerTargets;
  struct TrackerFrame {
    std::weak_ptr<const deckboy::music::Picture> owner;
    SDL_Texture* texture = nullptr;
    std::uint64_t used = 0;
    std::size_t bytes = 0;
  };
  std::map<std::pair<const void*, int>, TrackerFrame> trackerFrames;
  std::size_t trackerBytes = 0;
  // A CHANNEL'S PICTURE EFFECTS: its tile once they have run, for the ones
  // this card has no version of (by slot and channel), and what those
  // remember from one picture to the next.
  std::map<int, SDL_Texture*> trackerTiles;
  std::map<int, deckboy::music::PictureMemory> trackerMemory;
  std::uint64_t trackerClock = 0;
  std::uint64_t isfProgramUse = 0;
#ifdef _WIN32
  ID3D11Device* device = nullptr;
  ID3D11DeviceContext* context = nullptr;
  ID3D11ComputeShader* shaders[E_COUNT] = {};
  // The same for an HDR picture (gpu_effects_deep.hpp), given to the device
  // when one first asks. `deepNow`: the run in hand is one.
  ID3D11ComputeShader* deepShaders[E_COUNT] = {};
  ID3D11ComputeShader* deepIn = nullptr;
  ID3D11ComputeShader* deepOut = nullptr;
  ID3D11ComputeShader* deepGrade = nullptr;
  ID3D11ComputeShader* deepMatte = nullptr;
  ID3D11ComputeShader* deepRsmps[4] = {};
  ID3D11ComputeShader* deepTapePhysical[3] = {};
  ID3D11ComputeShader* deepPickup[3] = {};
  bool deepTried = false, deepReady = false, deepRsmpsTried = false, deepRsmpsReady = false;
  bool deepTapeTried = false, deepTapeReady = false, deepPickupTried = false, deepPickupReady = false;
  bool deepNow = false;
  std::string deepTold;   // the last reason an HDR picture's effects ran in SDR
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  ID3D11ComputeShader* tapePhysicalShaders[kTapePhysicalEntries]={};
  ID3D11SamplerState* tapePhysicalSampler=nullptr;
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  ID3D11ComputeShader* pickupShaders[kPickupEntries]={};
  ID3D11SamplerState* pickupSampler=nullptr;
  struct PickupD3dRetired {D3DBuf* texture=nullptr;ID3D11Query* fence=nullptr;std::size_t bytes=0;};
  std::vector<PickupD3dRetired> pickupD3dRetired;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  ID3D11ComputeShader* rsmpsShaders[kRsmpsEntries]={};
  ID3D11SamplerState* rsmpsSampler=nullptr;
#endif
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  ID3D11ComputeShader* liquidShader=nullptr;
  struct LiquidD3dTarget : SlotBase {D3DBuf write;ID3D11Query* fence=nullptr;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
    ID3D11Buffer* accum=nullptr;ID3D11Buffer* segments=nullptr;
    ID3D11UnorderedAccessView* accumView=nullptr;ID3D11UnorderedAccessView* segmentView=nullptr;
    std::array<ID3D11Buffer*,3> uniforms{};
#endif
  };
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  ID3D11ComputeShader* filamentShader=nullptr;
#endif
  std::array<LiquidD3dTarget,lg::kSourceSlots> liquidD3dTargets{};
#endif
  ID3D11Buffer* constants = nullptr;
  std::map<int, D3DSlot> d3dSlots;
  timing::D3D11Ring passTiming;   // opt-in, partial GPU command spans, never waits
  std::map<std::uint64_t, IsfD3D> isfD3d;   // by shader id
  ID3D11SamplerState* d3dIsfSampler = nullptr;
  // LIVE UPSCALE: what liveUpscaleProbe found on this device (probed once,
  // and again when asked).
  bool upscaleProbed = false;
  LiveUpscaleReport upscale;
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  SDL_GPUDevice* gpu = nullptr;
  SDL_GPUComputePipeline* pipelines[E_COUNT] = {};
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  SDL_GPUComputePipeline* liquidPipeline=nullptr;
  struct LiquidSdlTarget : SlotBase {SDL_GPUTexture* write=nullptr;int ww=0,hh=0;SDL_GPUFence* fence=nullptr;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
    SDL_GPUBuffer* accum=nullptr;SDL_GPUBuffer* segments=nullptr;SDL_GPUTransferBuffer* segmentUpload=nullptr;
#endif
  };
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  SDL_GPUComputePipeline* filamentPipeline=nullptr;
#endif
  std::array<LiquidSdlTarget,lg::kSourceSlots> liquidSdlTargets{};
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  SDL_GPUComputePipeline* tapePhysicalPipelines[kTapePhysicalEntries]={};
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  SDL_GPUComputePipeline* pickupPipelines[kPickupEntries]={};
  SDL_GPUSampler* pickupSdlSampler=nullptr;
  struct PickupSdlRetired {SDL_GPUTexture* texture=nullptr;std::shared_ptr<SDL_GPUFence> fence;std::size_t bytes=0;};
  std::vector<PickupSdlRetired> pickupSdlRetired;
  // Fences nobody here needs any more. SDL hands a released fence straight to
  // its next submission, so one whose own command is still running must be kept
  // until SDL has taken that command back (reclaimSignaledGpuFence).
  std::vector<SDL_GPUFence*> pickupLooseFences;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  SDL_GPUComputePipeline* rsmpsPipelines[kRsmpsEntries]={};
#endif
  // Program and any failure diagnostic have the same cache lifetime.
  struct IsfSdlProgram {
    SDL_GPUComputePipeline* pipeline = nullptr;
    std::string problem;
    std::uint64_t used = 0;
  };
  std::map<std::uint64_t, IsfSdlProgram> isfPipes;
  SDL_GPUSampler* sampler = nullptr;
  SDL_GPUSampler* isfSampler = nullptr;
  // Active and retiring audio upload fences share one fixed device budget.
  // Retiring/reloading a source does not mint extra pending work indefinitely.
  static constexpr std::size_t kIsfAudioFenceCap = 16;
  std::array<SDL_GPUFence*, kIsfAudioFenceCap> retiredIsfAudioFences {};
  std::size_t isfAudioInFlight = 0, isfAudioPeakInFlight = 0;
  struct SdlSlot : SlotBase {
    std::vector<SDL_GPUTexture*> isfImports;
    SDL_GPUTexture* isfAudio = nullptr;
    SDL_GPUTransferBuffer* isfAudioUpload = nullptr;
    SDL_GPUFence* isfAudioFence = nullptr;
    std::uint64_t isfAudioSerial = 0, isfAudioDisplayGeneration = 0;
    bool isfAudioValid = false, isfAudioDisplayValid = false;
    std::uint64_t isfImportId = 0;
    std::size_t isfImportBytes = 0;
    SDL_GPUTexture* buf[BUF_COUNT] = {};
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
    SDL_GPUTexture* tapePhysicalScratch[2]={};
    std::size_t tapePhysicalReserved=0;
    int tapePhysicalW=0,tapePhysicalH=0;
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
    pg::Slot<SDL_GPUTexture*> pickupSlot;
    std::shared_ptr<SDL_GPUFence> pickupLastFence;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
    std::array<SDL_GPUTexture*,rg::RuntimeMaxAge+1> rsmpsHistory{};
    rg::HistoryCursor rsmpsCursor{};
    std::size_t rsmpsReserved=0;
    int rsmpsW=0,rsmpsH=0;
#endif
    int bw[BUF_COUNT] = {}, bh[BUF_COUNT] = {};
    SDL_GPUTransferBuffer* upload = nullptr;
    std::size_t uploadBytes = 0;
    // A transition's (runGpuTransition).
    SDL_GPUTexture* auxTex = nullptr;
    int auxW = 0, auxH = 0;
    SDL_GPUTransferBuffer* auxUpload = nullptr;
    std::size_t auxUploadBytes = 0;
    std::vector<float> auxPad;
    std::uint64_t srcStamp = 0, matteGeneration = 0, matteStamp = 0;
    SDL_GPUTexture* matteStill = nullptr;
    SDL_GPUTransferBuffer* matteUpload = nullptr;
    int matteW=0,matteH=0;
    std::size_t matteUploadBytes=0;
    // A pass's float table (Pass::table), and its upload buffer.
    SDL_GPUTexture* tableTex = nullptr;
    int tableW = 0, tableH = 0;
    SDL_GPUTransferBuffer* tableUpload = nullptr;
    std::size_t tableUploadBytes = 0;
    // A generated source traced here (runGpuSource).
    SDL_GPUBuffer* lumiaBuf[5] = {};
    int lumiaW = 0, lumiaH = 0;
    std::uint64_t lumiaMoment = 0;
    // A Tunneller's beam on its way up.
    SDL_GPUTransferBuffer* sutekhUp = nullptr;
    Uint32 sutekhUpBytes = 0;
    // Neon Drift's own on their way up, and the keys of what the buffers hold.
    SDL_GPUTransferBuffer* neonUp = nullptr;
    Uint32 neonUpBytes = 0;
    std::uint64_t neonWordsKey = 0, neonFloatsKey = 0;
    // Its desk copy (see the Direct3D 11 slot), read back behind fences.
    SDL_GPUTexture* deskTex = nullptr;
    int deskW = 0, deskH = 0;
    SDL_GPUTransferBuffer* deskDown[2] = {};
    SDL_GPUFence* deskFence[2] = {};
    // Optical submissions are tracked per output device, not a per-layer
    // unbounded queue. A desk copy and queue may share the same fence.
    std::shared_ptr<SDL_GPUFence> opticalDeskFence[2];
    std::uint64_t opticalGeneration = 0, opticalMoment = 0;
    std::uint64_t opticalRetryGeneration = 0, opticalRetryMoment = 0;
    std::uint64_t deskMoment[2] = {};
    int deskNext = 0;
    std::uint64_t lightStamp = 0;   // the picture putGpuLight left here
  };
  std::map<int, SdlSlot> sdlSlots;
  // The kernels for an HDR picture (gpu_effects_deep_sdl.ipp), made with the
  // rest when the renderer is a linear one. `sdlDeep`: the run in hand is one.
  SDL_GPUComputePipeline* deepPipes[E_COUNT] = {};
  SDL_GPUComputePipeline* deepInPipe = nullptr;
  SDL_GPUComputePipeline* deepOutPipe = nullptr;
  SDL_GPUComputePipeline* deepGradePipe = nullptr;
  SDL_GPUComputePipeline* deepMattePipe = nullptr;
  SDL_GPUComputePipeline* deepRsmpsPipes[4] = {};
  SDL_GPUComputePipeline* deepTapePipes[3] = {};
  SDL_GPUComputePipeline* deepPickupPipes[3] = {};
  bool deepPipesReady = false, sdlDeep = false;
  std::string deepPipesProblem;
  std::deque<std::shared_ptr<SDL_GPUFence>> opticalInFlight;
  std::deque<SDL_GPUFence*> matteInFlight;   // one fence covers the field + matte commands
  bool matteQueueFailed = false;
  std::vector<SDL_GPUFence*> retiredDeskFences;
  OpticalGpuStats opticalStats;
  bool opticalBacklogged = false;
  std::chrono::steady_clock::time_point opticalLastLog {};
#endif
};

#ifdef _WIN32
namespace { void attachD3dFamilies(GpuEffects* g, unsigned wanted); }
#endif
namespace {
// The optional families a stack needs. `live` leaves out what draws nothing now.
unsigned familiesFor(const std::vector<fx::CueEffect>& stack, bool live) {
  unsigned wanted = 0;
  for (const auto& e : stack) {
    if (live && (e.bypassed || e.amount <= 0.0005f)) continue;
    switch (e.kind) {
      case CueEffectKind::FlowMosh: wanted |= kFamilyMosh; break;
      case CueEffectKind::TapePhysical: wanted |= kFamilyTapePhysical; break;
      case CueEffectKind::PickupTube: wanted |= kFamilyPickup; break;
      case CueEffectKind::Kuwahara: case CueEffectKind::Droste: wanted |= kFamilyRsmps; break;
      default: break;
    }
  }
  return wanted;
}
}  // namespace

bool gpuEffectsSupportStackFor(GpuEffects* g,const std::vector<fx::CueEffect>& stack){
  if(!g||!gpuEffectsSupportStack(stack))return false;
#ifdef _WIN32
  attachD3dFamilies(g, familiesFor(stack, true));
#endif
  for(const auto& e:stack) if(!e.bypassed&&e.amount>0.0005f&&e.kind==CueEffectKind::FlowMosh) {
    if(!g->moshAvailable || (e.flowMoshOperator.mode==fx::FlowMoshOperatorMode::Rack && !g->moshExperimentAvailable))return false;
  }
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  for(const auto& e:stack)if(!e.bypassed&&e.amount>0.0005f&&e.kind==CueEffectKind::TapePhysical&&!g->tapePhysicalAvailable)return false;
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  for(const auto& e:stack)if(!e.bypassed&&e.amount>0.0005f&&e.kind==CueEffectKind::PickupTube&&!g->pickupAvailable)return false;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  for(const auto& e:stack)if(!e.bypassed&&e.amount>0.0005f&&(e.kind==CueEffectKind::Kuwahara||e.kind==CueEffectKind::Droste)&&!g->rsmpsAvailable)return false;
#endif
  return true;
}

namespace {
// Whether every optional family this stack draws with is on this device
// (Direct3D 11: attached now if its code is ready).
bool familiesOnDevice(GpuEffects* g, const std::vector<fx::CueEffect>& stack) {
  const unsigned wanted = familiesFor(stack, true);
  if (!wanted) return true;
#ifdef _WIN32
  attachD3dFamilies(g, wanted);
#endif
  return !(wanted & kFamilyMosh) || g->moshAvailable;   // the others are admitted in makePlan
}
}  // namespace

// Immutable imported textures are uploaded once per shader revision and slot,
// and released when the slot changes source or is removed. Do not retain a
// copy for every edited shader id for the lifetime of the graphics device.
#ifdef _WIN32
static void dropD3dIsfImports(D3DSlot& slot) {
  for (auto& image : slot.isfImports) releaseBuf(image);
  releaseBuf(slot.isfAudio);
  slot.isfAudioValid = false;
  slot.isfAudioSerial = 0;
  slot.isfImports.clear();
  slot.isfImportId = 0;
  slot.isfImportBytes = 0;
}
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
// Query alone does not recycle completed command buffers on SDL Vulkan with
// no swapchain present. Reclaim ONLY an already-signaled fence; no GPU work
// can be waited on after that query. Same mechanism as the optical lane.
static bool reclaimIsfAudioFence(GpuEffects* g, SDL_GPUFence*& fence) {
  if (!fence || !SDL_QueryGPUFence(g->gpu, fence) ||
      !SDL_WaitForGPUFences(g->gpu, true, &fence, 1)) return false;
  SDL_ReleaseGPUFence(g->gpu, fence);
  fence = nullptr;
  --g->isfAudioInFlight;
  return true;
}
static void reapRetiredIsfAudio(GpuEffects* g) {
  for (auto*& fence : g->retiredIsfAudioFences) {
    if (fence) reclaimIsfAudioFence(g, fence);
  }
}
static void retireIsfAudioFence(GpuEffects* g, SDL_GPUFence*& fence) {
  if (!fence || reclaimIsfAudioFence(g, fence)) return;
  reapRetiredIsfAudio(g);
  for (auto*& retired : g->retiredIsfAudioFences) {
    if (!retired) {
      retired = fence;
      fence = nullptr;
      return;
    }
  }
  // Defensive only: submission cap ensures that an active fence implies
  // at least one free retired slot. SDL still defers its resource lifetime.
  SDL_ReleaseGPUFence(g->gpu, fence);
  fence = nullptr;
  --g->isfAudioInFlight;
}
static void dropSdlIsfImports(GpuEffects* g, GpuEffects::SdlSlot& slot) {
  for (auto* image : slot.isfImports) {
    if (image) SDL_ReleaseGPUTexture(g->gpu, image);
  }
  retireIsfAudioFence(g, slot.isfAudioFence);
  if (slot.isfAudioUpload) SDL_ReleaseGPUTransferBuffer(g->gpu, slot.isfAudioUpload);
  if (slot.isfAudio) SDL_ReleaseGPUTexture(g->gpu, slot.isfAudio);
  slot.isfAudioFence = nullptr;
  slot.isfAudioUpload = nullptr;
  slot.isfAudio = nullptr;
  slot.isfAudioValid = slot.isfAudioDisplayValid = false;
  slot.isfAudioSerial = slot.isfAudioDisplayGeneration = 0;
  slot.isfImports.clear();
  slot.isfImportId = 0;
  slot.isfImportBytes = 0;
}
#endif
#if defined(_WIN32) || SDL_VERSION_ATLEAST(3, 4, 0)
constexpr std::size_t kIsfGpuImportBudget = 256 * 1024 * 1024;
static std::size_t isfImageBytes(const isf::Shader& sh) {
  std::size_t total = 0;
  for (const auto& image : sh.imported) total += image.rgba.size();
  total += static_cast<std::size_t>(sh.audioFftWidth) * 2 * 4;
  return total;
}
#endif
#ifdef _WIN32
static void trimD3dIsfPrograms(GpuEffects* g, std::uint64_t keep = 0) {
  isf::detail::trimInactivePrograms(g->isfD3d, keep, [&](std::uint64_t id) {
    return id == deckboy::optical::gpuShaderId || std::any_of(g->d3dSlots.begin(), g->d3dSlots.end(), [&](const auto& s) { return s.second.isfImportId == id; });
  }, [](IsfD3D& program) {
    releaseCom(program.shader);
    releaseCom(program.constants);
  });
}
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
static void trimSdlIsfPrograms(GpuEffects* g, std::uint64_t keep = 0) {
  isf::detail::trimInactivePrograms(g->isfPipes, keep, [&](std::uint64_t id) {
    return id == deckboy::optical::gpuShaderId || std::any_of(g->sdlSlots.begin(), g->sdlSlots.end(), [&](const auto& s) { return s.second.isfImportId == id; });
  }, [&](GpuEffects::IsfSdlProgram& program) {
    if (program.pipeline) SDL_ReleaseGPUComputePipeline(g->gpu, program.pipeline);
  });
}
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
namespace { void forgetOpticalResult(GpuEffects::SdlSlot& slot); }
#endif
static void dropIsfSlot(GpuEffects* g, int slot) {
  if (!g) return;
  (void)slot;
#ifdef _WIN32
  if (auto it = g->d3dSlots.find(slot); it != g->d3dSlots.end() && it->second.isfImportId) {
    dropD3dIsfImports(it->second);
    trimD3dIsfPrograms(g);
  }
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (auto it = g->sdlSlots.find(slot); it != g->sdlSlots.end()) {
    forgetOpticalResult(it->second);
    if (it->second.isfImportId) {
      dropSdlIsfImports(g, it->second);
      trimSdlIsfPrograms(g);
    }
  }
#endif
}

void releaseGpuSourceImports(GpuEffects* g, int slot) { dropIsfSlot(g, slot); }

// A slot whose picture now comes from elsewhere lets go of the tracker's, so
// a copy or a read of the slot (copyGpuEffectsResult) takes the right one.
static void dropTrackerSlot(GpuEffects* g, int slot) {
  if (!g) return;
  if (auto it = g->trackerTargets.find(slot); it != g->trackerTargets.end()) {
    if (it->second) SDL_DestroyTexture(it->second);
    g->trackerTargets.erase(it);
  }
  if (slot >= kPartStep) return;   // a part of an HDR stack: never the tracker's
  // Tiles/memory may exist even when a target allocation failed.
  auto tile = g->trackerTiles.lower_bound(slot * 16);
  while (tile != g->trackerTiles.end() && tile->first < slot * 16 + deckboy::music::kMaxChannels) {
    if (tile->second) SDL_DestroyTexture(tile->second);
    tile = g->trackerTiles.erase(tile);
  }
  g->trackerMemory.erase(slot);
}

namespace {
// The display texture SDL owns and draws: made by SDL, so its state is SDL's.
// `half`: in linear light and half floats, 1.0 = SDR white, never tone mapped
// by SDL (headroom 1): what an HDR output's compositor is made of.
SDL_Texture* halfFloatTexture(SDL_Renderer* renderer, int w, int h) {
  const SDL_PropertiesID props = SDL_CreateProperties();
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA64_FLOAT);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB_LINEAR);
  SDL_SetFloatProperty(props, SDL_PROP_TEXTURE_CREATE_SDR_WHITE_POINT_FLOAT, 1.0f);
  SDL_SetFloatProperty(props, SDL_PROP_TEXTURE_CREATE_HDR_HEADROOM_FLOAT, 1.0f);
  SDL_Texture* made = SDL_CreateTextureWithProperties(renderer, props);
  SDL_DestroyProperties(props);
  if (made) {
    SDL_SetTextureBlendMode(made, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(made, SDL_SCALEMODE_LINEAR);
  }
  return made;
}
SDL_Texture* ensureDisplay(GpuEffects* g, SlotBase& slot, int w, int h, bool half = false) {
  if (slot.display && slot.w == w && slot.h == h && slot.displayHalf == half) return slot.display;
  if (slot.display) SDL_DestroyTexture(slot.display);
  slot.display = half ? halfFloatTexture(g->renderer, w, h)
                      : deckboyCreateTexture(g->renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
  slot.displayHalf = half;
  slot.w = slot.display ? w : 0;
  slot.h = slot.display ? h : 0;
  return slot.display;
}

// Sizes: full size for CUR/ALT/F1/F2, half (rounded up) for S1/S2 -- every
// reduced copy is at least 2x smaller, and a pass uses only its own corner.
void bufSize(int buf, int w, int h, int& bw, int& bh) {
  if (buf == S1 || buf == S2 || buf == K0 || buf == K1) {
    bw = std::max(1, (w + 1) / 2);
    bh = std::max(1, (h + 1) / 2);
  } else {
    bw = w;
    bh = h;
  }
}

std::vector<Pass> makePlan(const std::vector<fx::CueEffect>& stack, int w, int h, const fx::CueEffectContext& ctx,
                           bool& ok, bool experimentAvailable = false, bool rsmpsAvailable = false, bool tapePhysicalAvailable = false, bool pickupAvailable=false,
                           bool deep = false) {
  std::vector<Pass> plan;
  ok = true;
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  int tapePhysical=0;
  for(const auto& e:stack)if(!e.bypassed&&e.amount>0.0005f&&e.kind==CueEffectKind::TapePhysical&&++tapePhysical>1){ok=false;return plan;}
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  int pickups=0;for(const auto& e:stack)if(!e.bypassed&&e.amount>0.0005f&&e.kind==CueEffectKind::PickupTube&&++pickups>1){ok=false;return plan;}
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  int kuwahara=0,droste=0;
  for(const auto& e:stack)if(!e.bypassed&&e.amount>0.0005f){
    if((e.kind==CueEffectKind::Kuwahara&&++kuwahara>1)||(e.kind==CueEffectKind::Droste&&++droste>1)){ok=false;return plan;}
  }
#endif
  for (std::size_t i = 0; i < stack.size(); ++i) {
    // the slot this effect remembers in, by its place in the stack (as the CPU's)
    std::vector<std::uint8_t>* state =
      ctx.effectState && i < ctx.effectState->size() ? &(*ctx.effectState)[i] : nullptr;
    [[maybe_unused]] const auto before=plan.size();
    if (!planEffect(plan, stack[i], w, h, ctx, state, experimentAvailable, rsmpsAvailable, tapePhysicalAvailable,pickupAvailable)) {
      ok = false;
      break;
    }
    if (deep) {
      for (std::size_t k = before; k < plan.size(); ++k) {
        if (plan[k].entry == E_POINT && (plan[k].params.kind == K_LUT || plan[k].params.kind == K_LUMA_KEY)) {
          deepRamp(plan[k].params, stack[i], ctx);
        }
      }
    }
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
    if(plan.size()>before&&plan.back().pickup.owner){plan.back().pickup.owner^=0x9e3779b97f4a7c15ull*static_cast<std::uint64_t>(i+1);if(!plan.back().pickup.owner)plan.back().pickup.owner=1;}
#endif
  }
  return plan;
}

// A cue's own colour controls and key, as gradeMain (gpu_effects_deep.hpp) reads them.
[[maybe_unused]] void gradeParams(const HdrLook& look, Params& params) {
  const float turn = std::clamp(look.hueShift, -180.0f, 180.0f) * 0.017453292519943295f;
  params.i0 = std::fabs(look.hueShift) > 0.001f ? 1 : 0;
  params.f0 = std::clamp(look.brightness, 0.0f, 2.0f);
  params.f1 = std::clamp(look.contrast, 0.0f, 2.0f);
  params.f2 = std::clamp(look.saturation, 0.0f, 2.0f);
  params.f3 = std::cos(turn);
  params.f4 = std::sin(turn);
  const float tolerance = std::clamp(look.keyTolerance, 0.0f, 441.0f);
  const float softness = std::clamp(look.keySoftness, 0.0f, 200.0f);
  params.i1 = look.key ? 1 : 0;
  params.f5 = look.keyColour[0];
  params.f6 = look.keyColour[1];
  params.f7 = look.keyColour[2];
  params.f8 = std::max(0.0f, tolerance - softness);
  params.f9 = std::max(0.0001f, tolerance + softness - params.f8);
}

// The picture moves from CUR to ALT with every pass that writes ALT; the
// backends swap the two buffers' roles after one. This maps a plan's Buf to
// the physical buffer given which is current.
int physical(int buf, bool swapped) {
  if (buf == CUR) return swapped ? ALT : CUR;
  if (buf == ALT) return swapped ? CUR : ALT;
  return buf;
}
}  // namespace

// ---------------------------------------------------------------------------
#ifdef _WIN32
namespace {
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
void releaseD3dRsmpsHistory(GpuEffects* g,D3DSlot& slot){
  for(auto& b:slot.rsmpsHistory)releaseBuf(b);
  g->rsmpsHistoryBytes-=std::min(g->rsmpsHistoryBytes,slot.rsmpsReserved);
  slot.rsmpsReserved=0;slot.rsmpsCursor={};
}
void createD3dRsmps(GpuEffects* g){
  const auto& code=rsmpsCode().code;
  bool ok=true;
  for(int i=0;i<kRsmpsEntries;++i){
    if(code[i].empty()||FAILED(g->device->CreateComputeShader(code[i].data(),code[i].size(),nullptr,&g->rsmpsShaders[i]))){ok=false;break;}
  }
  if(ok){
    D3D11_SAMPLER_DESC d{};d.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    d.AddressU=d.AddressV=d.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;d.ComparisonFunc=D3D11_COMPARISON_NEVER;d.MaxAnisotropy=1;d.MaxLOD=D3D11_FLOAT32_MAX;
    ok=SUCCEEDED(g->device->CreateSamplerState(&d,&g->rsmpsSampler));
  }
  if(!ok){for(auto*& sh:g->rsmpsShaders)releaseCom(sh);releaseCom(g->rsmpsSampler);}
  g->rsmpsAvailable=ok;
  std::cerr<<"gpu-rsmps: D3D11 "<<(ok?"ready":"unavailable; effects stay dry")<<'\n';
}
bool executeD3dRsmps(GpuEffects* g,D3DSlot& slot,int w,int h,int cur,int alt,const rg::RuntimeRequest& r){
  if(!g->rsmpsAvailable||(g->deepNow&&!g->deepRsmpsReady))return false;
  ID3D11ComputeShader* const* shaders=g->deepNow?g->deepRsmps:g->rsmpsShaders;
  const DXGI_FORMAT format=g->deepNow?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
  if(r.mode==rg::RuntimeRequest::Mode::Droste){
    const auto other=g->rsmpsHistoryBytes-std::min(g->rsmpsHistoryBytes,slot.rsmpsReserved);
    const auto want=rg::reservation(w,h,rg::RuntimeHistoryBudget-std::min(other,rg::RuntimeHistoryBudget),r.droste.delay);
    const std::size_t bytes=static_cast<std::size_t>(w)*h*4;
    if(want!=slot.rsmpsReserved||(want&&(slot.rsmpsHistory[0].w!=w||slot.rsmpsHistory[0].h!=h||slot.rsmpsHistory[0].format!=format))){
      releaseD3dRsmpsHistory(g,slot);
      if(want){
        const int cap=static_cast<int>(want/bytes);
        bool ok=true;for(int i=0;i<cap;++i)if(!makeBuf(g->device,slot.rsmpsHistory[i],w,h,format)){ok=false;break;}
        if(ok){slot.rsmpsReserved=want;g->rsmpsHistoryBytes+=want;}
        else releaseD3dRsmpsHistory(g,slot);
      }
    }
    auto step=rg::stepHistory(slot.rsmpsCursor,r.owner,w,h,r.frame,false,r.droste.delay,slot.rsmpsReserved);
    if(step.write){
      if(step.slot<0||step.slot>rg::RuntimeMaxAge||!slot.rsmpsHistory[step.slot].tex){slot.rsmpsCursor={};return false;}
      g->context->CopyResource(slot.rsmpsHistory[step.slot].tex,slot.buf[cur].tex);
    }
  }
  const auto plan=rg::livePlan(w,h,r,&slot.rsmpsCursor,g->rsmpsAvailable);
  if(!plan.admitted||plan.passes.empty())return false;
  auto resource=[&](rg::Ref ref)->D3DBuf*{
    auto b=rg::bind(ref);
    switch(b.resource){
      case rg::Physical::Current:return &slot.buf[cur];case rg::Physical::Alternate:return &slot.buf[alt];
      case rg::Physical::Full1:return &slot.buf[F1];case rg::Physical::Full2:return &slot.buf[F2];
      case rg::Physical::Small1:return &slot.buf[S1];case rg::Physical::Small2:return &slot.buf[S2];
      case rg::Physical::OwnedHistory:return b.slot>=0&&b.slot<=rg::RuntimeMaxAge?&slot.rsmpsHistory[b.slot]:nullptr;
      default:return nullptr;
    }
  };
  static_assert(sizeof(rg::Params)==sizeof(Params));
  for(const auto& pass:plan.passes){
    const int index=static_cast<int>(pass.stage),count=rg::samplerCount(pass.stage);
    auto* src=resource(pass.source);auto* aux=resource(pass.aux);auto* dst=resource(pass.destination);
    if(index<0||index>=kRsmpsEntries||!shaders[index]||!src||!src->srv||!dst||!dst->uav||src==dst||(count==2&&(!aux||!aux->srv||aux==dst))){slot.rsmpsCursor={};return false;}
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(g->context->Map(g->constants,0,D3D11_MAP_WRITE_DISCARD,0,&mapped))){slot.rsmpsCursor={};return false;}
    std::memcpy(mapped.pData,&pass.params,sizeof(Params));g->context->Unmap(g->constants,0);
    ID3D11ShaderResourceView* views[2]={src->srv,aux?aux->srv:nullptr};
    ID3D11SamplerState* samplers[2]={g->rsmpsSampler,g->rsmpsSampler};
    ID3D11UnorderedAccessView* target=dst->uav;
    g->context->CSSetShader(shaders[index],nullptr,0);
    g->context->CSSetShaderResources(0,static_cast<UINT>(count),views);
    g->context->CSSetSamplers(0,static_cast<UINT>(count),samplers);
    g->context->CSSetUnorderedAccessViews(0,1,&target,nullptr);
    g->context->Dispatch(static_cast<UINT>(pass.groupsX),static_cast<UINT>(pass.groupsY),1);
    ID3D11ShaderResourceView* noViews[2]={};ID3D11SamplerState* noSamplers[2]={};ID3D11UnorderedAccessView* noTarget=nullptr;
    g->context->CSSetUnorderedAccessViews(0,1,&noTarget,nullptr);
    g->context->CSSetShaderResources(0,static_cast<UINT>(count),noViews);
    g->context->CSSetSamplers(0,static_cast<UINT>(count),noSamplers);
  }
  return true;
}
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
void releaseD3dTapePhysical(GpuEffects* g,D3DSlot& slot){
  for(auto& b:slot.tapePhysicalScratch)releaseBuf(b);
  g->tapePhysicalBytes-=std::min(g->tapePhysicalBytes,slot.tapePhysicalReserved);
  slot.tapePhysicalReserved=0;
}
void createD3dTapePhysical(GpuEffects* g){
  const auto& code=tapePhysicalCode().code;
  bool ok=true;
  for(int i=0;i<kTapePhysicalEntries;++i)
    if(code[i].empty()||FAILED(g->device->CreateComputeShader(code[i].data(),code[i].size(),nullptr,&g->tapePhysicalShaders[i]))){ok=false;break;}
  if(ok){
    D3D11_SAMPLER_DESC d{};d.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    d.AddressU=d.AddressV=d.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;d.ComparisonFunc=D3D11_COMPARISON_NEVER;d.MaxLOD=D3D11_FLOAT32_MAX;
    ok=SUCCEEDED(g->device->CreateSamplerState(&d,&g->tapePhysicalSampler));
  }
  if(!ok){for(auto*& sh:g->tapePhysicalShaders)releaseCom(sh);releaseCom(g->tapePhysicalSampler);}
  g->tapePhysicalAvailable=ok;
}
bool executeD3dTapePhysical(GpuEffects* g,D3DSlot& slot,int w,int h,int cur,int alt,const tg::Request& r){
  if(g->deepNow&&!g->deepTapeReady)return false;
  ID3D11ComputeShader* const* shaders=g->deepNow?g->deepTapePhysical:g->tapePhysicalShaders;
  const DXGI_FORMAT format=g->deepNow?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
  const auto plan=tg::makePlan(w,h,r,g->tapePhysicalAvailable);if(!plan.admitted)return false;
  if(!slot.tapePhysicalReserved||slot.tapePhysicalScratch[0].w!=plan.work.w||slot.tapePhysicalScratch[0].h!=plan.work.h||slot.tapePhysicalScratch[0].format!=format){
    if(!tg::canReserve(g->tapePhysicalBytes,slot.tapePhysicalReserved,plan.bytes))return false;
    releaseD3dTapePhysical(g,slot);
    if(!makeBuf(g->device,slot.tapePhysicalScratch[0],plan.work.w,plan.work.h,format)||
       !makeBuf(g->device,slot.tapePhysicalScratch[1],plan.work.w,plan.work.h,format)){
      releaseD3dTapePhysical(g,slot);return false;
    }
    slot.tapePhysicalReserved=plan.bytes;g->tapePhysicalBytes+=plan.bytes;
  }
  auto resource=[&](tg::Resource x)->D3DBuf*{
    switch(x){case tg::Resource::Current:return &slot.buf[cur];case tg::Resource::Alternate:return &slot.buf[alt];
      case tg::Resource::Small1:return &slot.tapePhysicalScratch[0];case tg::Resource::Small2:return &slot.tapePhysicalScratch[1];}
    return nullptr;
  };
  static_assert(sizeof(tg::Params)==sizeof(Params));
  for(unsigned i=0;i<plan.count;++i){
    const auto& pass=plan.passes[i];const int index=static_cast<int>(pass.stage),count=tg::samplerCount(pass.stage);
    auto* src=resource(pass.source);auto* aux=resource(pass.aux);auto* dst=resource(pass.destination);
    if(index<0||index>=kTapePhysicalEntries||!shaders[index]||!src||!src->srv||
       !dst||!dst->uav||src==dst||(count==2&&(!aux||!aux->srv||aux==dst)))return false;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(g->context->Map(g->constants,0,D3D11_MAP_WRITE_DISCARD,0,&mapped)))return false;
    std::memcpy(mapped.pData,&pass.params,sizeof(Params));g->context->Unmap(g->constants,0);
    ID3D11ShaderResourceView* views[2]={src->srv,aux?aux->srv:nullptr};
    ID3D11SamplerState* samplers[2]={g->tapePhysicalSampler,g->tapePhysicalSampler};ID3D11UnorderedAccessView* target=dst->uav;
    g->context->CSSetShader(shaders[index],nullptr,0);
    g->context->CSSetShaderResources(0,static_cast<UINT>(count),views);
    g->context->CSSetSamplers(0,static_cast<UINT>(count),samplers);
    g->context->CSSetUnorderedAccessViews(0,1,&target,nullptr);
    g->context->Dispatch(static_cast<UINT>(pass.gx),static_cast<UINT>(pass.gy),1);
    ID3D11ShaderResourceView* noViews[2]={};ID3D11SamplerState* noSamplers[2]={};ID3D11UnorderedAccessView* noTarget=nullptr;
    g->context->CSSetUnorderedAccessViews(0,1,&noTarget,nullptr);
    g->context->CSSetShaderResources(0,static_cast<UINT>(count),noViews);
    g->context->CSSetSamplers(0,static_cast<UINT>(count),noSamplers);
  }
  return true;
}
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
void collectD3dPickup(GpuEffects* g,bool destroying=false){for(auto it=g->pickupD3dRetired.begin();it!=g->pickupD3dRetired.end();){if(!destroying&&(!it->fence||g->context->GetData(it->fence,nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK)){++it;continue;}if(it->texture){releaseBuf(*it->texture);delete it->texture;}releaseCom(it->fence);(void)g->pickupBudget.collect(it->bytes);it=g->pickupD3dRetired.erase(it);}}
struct D3dPickupBackend {
 GpuEffects* g;
 D3DBuf* allocate(pg::Extent e,pg::TextureFormat format){if(format!=pg::TextureFormat::Rgba16Float)return nullptr;auto* b=new(std::nothrow) D3DBuf{};if(!b)return nullptr;D3D11_TEXTURE2D_DESC d{};d.Width=e.w;d.Height=e.h;d.MipLevels=1;d.ArraySize=1;d.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;d.SampleDesc.Count=1;d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;if(FAILED(g->device->CreateTexture2D(&d,nullptr,&b->tex))||FAILED(g->device->CreateShaderResourceView(b->tex,nullptr,&b->srv))||FAILED(g->device->CreateUnorderedAccessView(b->tex,nullptr,&b->uav))){releaseBuf(*b);delete b;return nullptr;}b->w=static_cast<int>(e.w);b->h=static_cast<int>(e.h);return b;}
 bool retire(D3DBuf* b,std::size_t bytes){ID3D11Query* query=nullptr;D3D11_QUERY_DESC d{D3D11_QUERY_EVENT,0};if(g->device&&g->context&&SUCCEEDED(g->device->CreateQuery(&d,&query)))g->context->End(query);g->pickupD3dRetired.push_back({b,query,bytes});return false;}
 bool encode(pg::Stage stage,D3DBuf* src,D3DBuf* aux,D3DBuf* dst,pg::Extent extent,const pg::Uniforms& u){const int i=static_cast<int>(stage);if(i<0||i>=kPickupEntries||(g->deepNow&&!g->deepPickupReady))return false;ID3D11ComputeShader* const shader=g->deepNow?g->deepPickup[i]:g->pickupShaders[i];if(!shader||!src->srv||!aux->srv||!dst->uav)return false;D3D11_MAPPED_SUBRESOURCE mapped{};if(FAILED(g->context->Map(g->constants,0,D3D11_MAP_WRITE_DISCARD,0,&mapped)))return false;std::memcpy(mapped.pData,&u,sizeof u);g->context->Unmap(g->constants,0);ID3D11ShaderResourceView* views[2]={src->srv,aux->srv};ID3D11SamplerState* samplers[2]={g->pickupSampler,g->pickupSampler};ID3D11UnorderedAccessView* target=dst->uav;g->context->CSSetShader(shader,nullptr,0);g->context->CSSetConstantBuffers(0,1,&g->constants);g->context->CSSetShaderResources(0,2,views);g->context->CSSetSamplers(0,2,samplers);g->context->CSSetUnorderedAccessViews(0,1,&target,nullptr);g->context->Dispatch((extent.w+7)/8,(extent.h+7)/8,1);ID3D11ShaderResourceView* none[2]={};ID3D11SamplerState* noSampler[2]={};ID3D11UnorderedAccessView* noTarget=nullptr;g->context->CSSetUnorderedAccessViews(0,1,&noTarget,nullptr);g->context->CSSetShaderResources(0,2,none);g->context->CSSetSamplers(0,2,noSampler);return true;}
};
void createD3dPickup(GpuEffects* g){UINT support=0;constexpr UINT required=D3D11_FORMAT_SUPPORT_SHADER_SAMPLE|D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW;if(FAILED(g->device->CheckFormatSupport(DXGI_FORMAT_R16G16B16A16_FLOAT,&support))||(support&required)!=required)return;const auto& code=pickupCode().code;bool ok=true;for(int i=0;i<kPickupEntries;++i)if(code[i].empty()||FAILED(g->device->CreateComputeShader(code[i].data(),code[i].size(),nullptr,&g->pickupShaders[i]))){ok=false;break;}if(ok){D3D11_SAMPLER_DESC d{};d.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;d.AddressU=d.AddressV=d.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;d.ComparisonFunc=D3D11_COMPARISON_NEVER;d.MaxLOD=D3D11_FLOAT32_MAX;ok=SUCCEEDED(g->device->CreateSamplerState(&d,&g->pickupSampler));}if(!ok){for(auto*& sh:g->pickupShaders)releaseCom(sh);releaseCom(g->pickupSampler);}g->pickupAvailable=ok;}
void releaseD3dPickup(GpuEffects* g,D3DSlot& slot){D3dPickupBackend b{g};pg::retire(slot.pickupSlot,g->pickupBudget,b);}
struct D3dPickupTxn {GpuEffects* g;D3DSlot& slot;D3dPickupBackend backend{g};~D3dPickupTxn(){if(slot.pickupSlot.pending)(void)pg::finish(slot.pickupSlot,g->pickupBudget,backend,false);}bool encode(int cur,int alt,pg::Request r){r.generation=reinterpret_cast<std::uintptr_t>(g->device);return pg::encode(slot.pickupSlot,g->pickupBudget,backend,r,{g->pickupAvailable,g->pickupAvailable,g->pickupAvailable},&slot.buf[cur],&slot.buf[alt]);}bool finish(){return !slot.pickupSlot.pending||pg::finish(slot.pickupSlot,g->pickupBudget,backend,true);}};
#endif
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
bool liquidStorageOn(GpuEffects* g) {
  UINT support=0;constexpr UINT required=D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW;
  return SUCCEEDED(g->device->CheckFormatSupport(DXGI_FORMAT_R8G8B8A8_UNORM,&support))&&(support&required);
}
void createD3dLiquid(GpuEffects* g) {
  static_assert(sizeof(Params)>=sizeof(lg::Params));
  if(!liquidStorageOn(g))return;
  const auto& code=liquidCode().code.front();
  g->liquidAvailable=!code.empty()&&SUCCEEDED(g->device->CreateComputeShader(code.data(),code.size(),nullptr,&g->liquidShader));
  if(!g->liquidAvailable)releaseCom(g->liquidShader);
}
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
void createD3dFilament(GpuEffects* g) {
  if(!liquidStorageOn(g))return;
  const auto& code=filamentCode().code.front();
  g->filamentAvailable=!code.empty()&&SUCCEEDED(g->device->CreateComputeShader(code.data(),code.size(),nullptr,&g->filamentShader));
  if(!g->filamentAvailable)releaseCom(g->filamentShader);
}
#endif
#endif
void createD3dMosh(GpuEffects* g) {
  if (!gMoshGpuOk.load()) return;
  for (int e = kMoshFirst; e < E_MOSH_EXPERIMENT; ++e) {
    const auto& code = d3d11Bytecode(kEntryNames[e]);
    if (code.empty() || FAILED(g->device->CreateComputeShader(code.data(), code.size(), nullptr, &g->shaders[e]))) {
      std::cerr << "gpu-effects: Flow Mosh unavailable on this device" << std::endl;
      gMoshGpuOk = false;
      for (int k = kMoshFirst; k < E_MOSH_EXPERIMENT; ++k) releaseCom(g->shaders[k]);
      return;
    }
  }
  g->moshAvailable = true;
  const auto& code = d3d11Bytecode(kEntryNames[E_MOSH_EXPERIMENT]);
  g->moshExperimentAvailable = !code.empty() &&
    SUCCEEDED(g->device->CreateComputeShader(code.data(), code.size(), nullptr, &g->shaders[E_MOSH_EXPERIMENT]));
  if (!g->moshExperimentAvailable)
    std::cerr << "gpu-effects: experimental Flow Mosh unavailable; original kernel retained" << std::endl;
}

// Gives this device the optional families `wanted` names (kFamily*), those
// whose code is compiled; the rest start compiling and are asked for again.
void attachD3dFamilies(GpuEffects* g, unsigned wanted) {
  if (!g || !g->device) return;
  if ((wanted & kFamilyMosh) && !g->moshTried && moshCode().ready()) {
    g->moshTried = true;
    createD3dMosh(g);
  }
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  if ((wanted & kFamilyTapePhysical) && !g->tapePhysicalTried && tapePhysicalCode().ready()) {
    g->tapePhysicalTried = true;
    createD3dTapePhysical(g);
  }
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  if ((wanted & kFamilyPickup) && !g->pickupTried && pickupCode().ready()) {
    g->pickupTried = true;
    createD3dPickup(g);
  }
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  if ((wanted & kFamilyRsmps) && !g->rsmpsTried && rsmpsCode().ready()) {
    g->rsmpsTried = true;
    createD3dRsmps(g);
  }
#endif
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  if ((wanted & kFamilyLiquid) && !g->liquidTried && liquidCode().ready()) {
    g->liquidTried = true;
    createD3dLiquid(g);
  }
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  if ((wanted & kFamilyFilament) && !g->filamentTried && filamentCode().ready()) {
    g->filamentTried = true;
    createD3dFilament(g);
  }
#endif
#endif
}
// Gives this device the kernels an HDR picture's stack needs, once they are
// compiled. False with the reason: the caller then says so and runs them in SDR.
bool attachD3dDeep(GpuEffects* g, const std::vector<fx::CueEffect>& stack, std::string& why) {
  if (!g || !g->device) return false;
  const auto make = [&](const std::vector<char>& code, ID3D11ComputeShader*& into) {
    return !code.empty() && SUCCEEDED(g->device->CreateComputeShader(code.data(), code.size(), nullptr, &into));
  };
  if (!g->deepTried) {
    if (!deepCode().ready()) {
      why = "their high-precision shaders are still being made";
      return false;
    }
    g->deepTried = true;
    UINT support = 0;
    constexpr UINT required = D3D11_FORMAT_SUPPORT_SHADER_LOAD | D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW;
    const auto& code = deepCode().code;
    const HRESULT formatHr = g->device->CheckFormatSupport(DXGI_FORMAT_R16G16B16A16_FLOAT, &support);
    bool ok = SUCCEEDED(formatHr) && (support & required) == required &&
              static_cast<int>(code.size()) == kDeepEntryCount + 4;
    if (!ok) {
      std::fprintf(stderr, "gpu-effects: HDR format/entry check failed: hr=%08lX support=%08X required=%08X entries=%zu\n",
                   static_cast<unsigned long>(formatHr), support, required, code.size());
    }
    const auto makeNamed = [&](std::size_t index, const char* name, ID3D11ComputeShader*& into) {
      if (code[index].empty()) {
        std::fprintf(stderr, "gpu-effects: HDR %s has no bytecode\n", name);
        return false;
      }
      const HRESULT hr = g->device->CreateComputeShader(code[index].data(), code[index].size(), nullptr, &into);
      if (FAILED(hr)) {
        std::fprintf(stderr, "gpu-effects: HDR %s CreateComputeShader failed: hr=%08lX\n",
                     name, static_cast<unsigned long>(hr));
      }
      return SUCCEEDED(hr);
    };
    if (ok) ok = makeNamed(0, "inMain", g->deepIn) && makeNamed(1, "outMain", g->deepOut) &&
                 makeNamed(2, "gradeMain", g->deepGrade);
    for (int i = 0; ok && i < kDeepEntryCount; ++i) {
      ok = makeNamed(static_cast<std::size_t>(i) + 3, kDeepEntries[i].name, g->deepShaders[kDeepEntries[i].entry]);
    }
    if (ok) ok = makeNamed(code.size() - 1, "matteDeepMain", g->deepMatte);
    g->deepReady = ok;
  }
  if (!g->deepReady) {
    why = "this card can't build their high-precision shaders";
    return false;
  }
  const unsigned wanted = familiesFor(stack, true);
  const auto family = [&](FamilyCode& code, ID3D11ComputeShader** into, int count, bool& tried, bool& ready) {
    if (!tried) {
      if (!code.ready()) {
        why = "an experiment's high-precision shaders are still being made";
        return false;
      }
      tried = true;
      ready = static_cast<int>(code.code.size()) == count;
      for (int i = 0; ready && i < count; ++i) ready = make(code.code[static_cast<std::size_t>(i)], into[i]);
    }
    if (!ready) why = "this card can't build an experiment's high-precision shaders";
    return ready;
  };
  return !((wanted & kFamilyRsmps) && !family(deepRsmpsCode(), g->deepRsmps, 4, g->deepRsmpsTried, g->deepRsmpsReady)) &&
         !((wanted & kFamilyTapePhysical) &&
           !family(deepTapePhysicalCode(), g->deepTapePhysical, 3, g->deepTapeTried, g->deepTapeReady)) &&
         !((wanted & kFamilyPickup) &&
           !family(deepPickupCode(), g->deepPickup, 3, g->deepPickupTried, g->deepPickupReady));
}

bool d3d11Create(GpuEffects* g) {
  g->device = static_cast<ID3D11Device*>(
    SDL_GetPointerProperty(SDL_GetRendererProperties(g->renderer), SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, nullptr));
  if (!g->device) return false;
  g->device->GetImmediateContext(&g->context);
  for (int e = 0; e < kCoreEntries; ++e) {
    const auto& code = d3d11Bytecode(kEntryNames[e]);
    if (code.empty() || FAILED(g->device->CreateComputeShader(code.data(), code.size(), nullptr, &g->shaders[e]))) {
      return false;
    }
  }
  for (int e = kCoreEntries; e < kSutekhFirst; ++e) {
    const auto& code = d3d11Bytecode(kEntryNames[e]);
    if (code.empty() || FAILED(g->device->CreateComputeShader(code.data(), code.size(), nullptr, &g->shaders[e]))) {
      std::cerr << "gpu-effects: " << kEntryNames[e] << " did not build -- Mega Ripple stays on the CPU" << std::endl;
      gMripGpuOk = false;
      break;
    }
  }
  // Flow Mosh and the experiments are given to the device when a show asks for
  // them and their code is compiled (attachD3dFamilies), never here: this runs
  // on the main thread, in the frame an output first draws an effect.
  // The Tunneller's are built when one first runs (d3d11SutekhBuilt).
  D3D11_BUFFER_DESC cb {};
  cb.ByteWidth = sizeof(Params);
  cb.Usage = D3D11_USAGE_DYNAMIC;
  cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
  cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  if (FAILED(g->device->CreateBuffer(&cb, nullptr, &g->constants))) return false;
  g->backend = "direct3d11";
  g->passTiming.backend().attach(g->device, g->context);
  g->passTiming.setEnabled(deckboy::budget::telemetryEnabled());
  return true;
}

void releaseUpscaleTimers(D3DSlot& s) {
  for (auto& t : s.upscaleTimers) {
    releaseCom(t.disjoint);
    releaseCom(t.begin);
    releaseCom(t.end);
    t.pending = false;
  }
  s.upscaleGpuMs = 0.0;
  s.upscaleGpuSamples = 0;
}

void releaseVp(D3DSlot& s) {
  for (auto& [slice, view] : s.vpInViews) {
    (void) slice;
    releaseCom(view);
  }
  s.vpInViews.clear();
  s.vpSource = nullptr;
  releaseCom(s.vpOutView);
  releaseCom(s.vpOut);
  releaseCom(s.vp);
  releaseCom(s.vpEnum);
  s.vpInW = s.vpInH = s.vpOutW = s.vpOutH = 0;
  s.vpInFormat = DXGI_FORMAT_UNKNOWN;
  s.vpColorspace = 0;
  s.vpSuperRes = 0;
}

void releaseNv12Views(D3DSlot& s) {
  releaseCom(s.nv12Luma);
  releaseCom(s.nv12Chroma);
  s.nv12 = nullptr;
  releaseCom(s.decoded);
}

void d3d11Destroy(GpuEffects* g) {
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  for(auto& t:g->liquidD3dTargets){releaseCom(t.fence);releaseBuf(t.write);if(t.display)SDL_DestroyTexture(t.display);t.display=nullptr;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
    releaseCom(t.accumView);releaseCom(t.segmentView);releaseCom(t.accum);releaseCom(t.segments);
    for(auto*& b:t.uniforms)releaseCom(b);
#endif
  }
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  releaseCom(g->filamentShader);g->filamentAvailable=false;
#endif
  releaseCom(g->liquidShader);g->liquidAvailable=false;g->liquidPool={};
#endif
  g->passTiming.reset();
  for (auto& [slot, s] : g->d3dSlots) {
    dropD3dIsfImports(s);
    releaseVp(s);
    releaseUpscaleTimers(s);
    releaseNv12Views(s);
    for (auto& b : s.buf) releaseBuf(b);
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
    releaseD3dTapePhysical(g,s);
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
    releaseD3dPickup(g,s);
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
    releaseD3dRsmpsHistory(g,s);
#endif
    releaseCom(s.staging);
    releaseCom(s.auxSrv);
    releaseCom(s.auxTex);
    for (auto*& v : s.matteViews) releaseCom(v);
    releaseBuf(s.matteStill);
    releaseCom(s.tableSrv);
    releaseCom(s.tableTex);
    for (int b = 0; b < 5; ++b) {
      releaseCom(s.lumiaUav[b]);
      releaseCom(s.lumiaBuf[b]);
    }
    releaseBuf(s.desk);
    for (auto*& t : s.deskStaging) releaseCom(t);
    if (s.display) SDL_DestroyTexture(s.display);
  }
  g->d3dSlots.clear();
  for (auto& [id, p] : g->isfD3d) {
    (void) id;
    releaseCom(p.shader);
    releaseCom(p.constants);
  }
  g->isfD3d.clear();
  releaseCom(g->d3dIsfSampler);
  releaseCom(g->constants);
  for (auto*& s : g->shaders) releaseCom(s);
  for (auto*& s : g->deepShaders) releaseCom(s);
  for (auto*& s : g->deepRsmps) releaseCom(s);
  for (auto*& s : g->deepTapePhysical) releaseCom(s);
  for (auto*& s : g->deepPickup) releaseCom(s);
  releaseCom(g->deepIn);
  releaseCom(g->deepOut);
  releaseCom(g->deepGrade);
  releaseCom(g->deepMatte);
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  for(auto*& sh:g->tapePhysicalShaders)releaseCom(sh);
  releaseCom(g->tapePhysicalSampler);g->tapePhysicalAvailable=false;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  for(auto*& sh:g->rsmpsShaders)releaseCom(sh);
  releaseCom(g->rsmpsSampler);g->rsmpsAvailable=false;
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  collectD3dPickup(g,true);for(auto*& sh:g->pickupShaders)releaseCom(sh);releaseCom(g->pickupSampler);g->pickupAvailable=false;
#endif
  releaseCom(g->context);
}

// The picture comes in as RGBA bytes, or (nv12 non-null) as the decoder's
// NV12 texture, converted and reduced into CUR by the first pass.
SDL_Texture* d3d11Run(GpuEffects* g, int slotIndex, const std::uint8_t* rgba, int w, int h,
                      const std::vector<Pass>& plan, ID3D11Texture2D* nv12 = nullptr,
                      const Params* nv12Params = nullptr, ID3D11Texture2D* rgbaOnCard = nullptr,
                      bool measurePass = true, ID3D11Texture2D* hdrOnCard = nullptr, bool toSdr = false,
                      const HdrLook* look = nullptr) {
  D3DSlot& slot = g->d3dSlots[slotIndex];
  // An HDR picture (linear light in half floats): the same plan, with the
  // kernels and the buffers that keep it.
  const bool deep = hdrOnCard != nullptr;
  if (!deep) releaseHdrPartsFrom(g, slotIndex, 0);
  const DXGI_FORMAT format = deep ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
  g->deepNow = deep;
  struct Over { GpuEffects* g; ~Over() { g->deepNow = false; } } over {g};
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  collectD3dPickup(g);D3dPickupTxn pickupTxn{g,slot};if(slot.pickupSlot.reserved&&!std::any_of(plan.begin(),plan.end(),[](const Pass& p){return p.pickup.owner!=0;}))releaseD3dPickup(g,slot);
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  if(slot.tapePhysicalReserved&&!std::any_of(plan.begin(),plan.end(),[](const Pass& p){return p.tapePhysical.active;}))releaseD3dTapePhysical(g,slot);
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  if(slot.rsmpsReserved&&!std::any_of(plan.begin(),plan.end(),[](const Pass& p){return p.rsmps.mode==rg::RuntimeRequest::Mode::Droste&&p.rsmps.droste.delay>0;}))releaseD3dRsmpsHistory(g,slot);
#endif
  const bool wantKept = std::any_of(plan.begin(), plan.end(), [](const Pass& p) { return p.kept != 0; });
  const bool hasMosh=std::any_of(plan.begin(),plan.end(),[](const Pass& p){return p.moshOwner!=0;});
  if (!hasMosh && wantKept && slot.moshOwner) { slot.keptValid=false; slot.moshOwner=0; slot.moshPrimed=false; }
  for (int b = 0; b < BUF_COUNT; ++b) {
    if ((b == K0 || b == K1) && !wantKept) continue;
    int bw = 0, bh = 0;
    bufSize(b, w, h, bw, bh);
    const bool remade = !slot.buf[b].tex || slot.buf[b].w != bw || slot.buf[b].h != bh || slot.buf[b].format != format;
    if (!makeBuf(g->device, slot.buf[b], bw, bh, format)) return nullptr;
    if (remade && (b == K0 || b == K1)) slot.keptValid = false;
  }
  SDL_Texture* display = ensureDisplay(g, slot, w, h, deep);
  if (!display) return nullptr;
  slot.displayTex = static_cast<ID3D11Texture2D*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
  if (!slot.displayTex) return nullptr;
  // SDL batches its draws: anything it has queued runs before this, in order.
  SDL_FlushRenderer(g->renderer);
  timing::D3D11Ring::Scope timingScope(g->passTiming,
    {timing::PassKind::Effects, slotIndex, w, h}, measurePass);
  // A neutral HDR pass is an identity, not an encode/decode operation.
  // Preserve the source's exact half-float bits, including near-black
  // subnormals which compute shaders may flush. Never bypass a tone map,
  // active grade, or effect. Copy into the owned display texture so callers
  // retain the usual slot lifetime rather than borrowing the input.
  if (deep && hdrOnCard && !toSdr && plan.empty() && (!look || !look->active())) {
    if (hdrOnCard != slot.displayTex) g->context->CopyResource(slot.displayTex, hdrOnCard);
    timingScope.complete();
    return display;
  }
  g->context->CSSetConstantBuffers(0, 1, &g->constants);
  if (nv12 && nv12Params) {
    if (slot.nv12 != nv12) {
      releaseNv12Views(slot);
      // Keep our own decoded copy alive across the view rebuild.
      ID3D11Texture2D* keep = slot.decoded;
      if (keep) keep->AddRef();
      releaseNv12Views(slot);
      slot.decoded = keep;
      D3D11_TEXTURE2D_DESC desc {};
      nv12->GetDesc(&desc);
      // NV12 planes read as R8 / R8G8; 10-bit P010's as R16 / R16G16, whose
      // normalised values are on the same 0-1 scale, so one kernel takes both.
      const bool tenBit = desc.Format == DXGI_FORMAT_P010;
      if (desc.Format != DXGI_FORMAT_NV12 && !tenBit) return nullptr;
      // One view per PLANE, named by its slice (Direct3D 11.3): the format
      // alone picks the plane on NV12, but creating a P010 view that way
      // crashed inside the NVIDIA driver (2026-11-12).
      ID3D11Device3* device3 = nullptr;
      if (SUCCEEDED(g->device->QueryInterface(__uuidof(ID3D11Device3), reinterpret_cast<void**>(&device3)))) {
        D3D11_SHADER_RESOURCE_VIEW_DESC1 view {};
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels = 1;
        view.Format = tenBit ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;     // the luma plane
        view.Texture2D.PlaneSlice = 0;
        ID3D11ShaderResourceView1* luma = nullptr;
        ID3D11ShaderResourceView1* chroma = nullptr;
        const bool made = SUCCEEDED(device3->CreateShaderResourceView1(nv12, &view, &luma)) &&
                          (view.Format = tenBit ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM,
                           view.Texture2D.PlaneSlice = 1,
                           SUCCEEDED(device3->CreateShaderResourceView1(nv12, &view, &chroma)));
        device3->Release();
        slot.nv12Luma = luma;
        slot.nv12Chroma = chroma;
        if (!made) {
          releaseNv12Views(slot);
          return nullptr;
        }
      } else if (tenBit) {
        return nullptr;   // no 11.3: P010 stays on the CPU path
      } else {
        D3D11_SHADER_RESOURCE_VIEW_DESC view {};
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels = 1;
        view.Format = DXGI_FORMAT_R8_UNORM;     // the luma plane
        if (FAILED(g->device->CreateShaderResourceView(nv12, &view, &slot.nv12Luma))) return nullptr;
        view.Format = DXGI_FORMAT_R8G8_UNORM;   // the chroma plane
        if (FAILED(g->device->CreateShaderResourceView(nv12, &view, &slot.nv12Chroma))) {
          releaseNv12Views(slot);
          return nullptr;
        }
      }
      slot.nv12 = nv12;
    }
    D3D11_MAPPED_SUBRESOURCE mapped {};
    if (FAILED(g->context->Map(g->constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return nullptr;
    std::memcpy(mapped.pData, nv12Params, sizeof(Params));
    g->context->Unmap(g->constants, 0);
    ID3D11ShaderResourceView* views[2] = {slot.nv12Luma, slot.nv12Chroma};
    ID3D11UnorderedAccessView* out = slot.buf[CUR].uav;
    g->context->CSSetShader(g->shaders[E_NV12], nullptr, 0);
    g->context->CSSetShaderResources(0, 2, views);
    g->context->CSSetUnorderedAccessViews(0, 1, &out, nullptr);
    g->context->Dispatch(static_cast<UINT>((w + 7) / 8), static_cast<UINT>((h + 7) / 8), 1);
    ID3D11ShaderResourceView* noViews[2] = {nullptr, nullptr};
    ID3D11UnorderedAccessView* noOut = nullptr;
    g->context->CSSetUnorderedAccessViews(0, 1, &noOut, nullptr);
    g->context->CSSetShaderResources(0, 2, noViews);
  } else if (hdrOnCard) {
    // Copied, not read where it is: SDL may still have it bound as the target
    // it drew to, and Direct3D then hands a shader nothing in its place.
    g->context->CopyResource(slot.buf[ALT].tex, hdrOnCard);
  } else if (rgbaOnCard) {
    g->context->CopyResource(slot.buf[CUR].tex, rgbaOnCard);   // same size, same format
  } else {
    g->context->UpdateSubresource(slot.buf[CUR].tex, 0, nullptr, rgba, static_cast<UINT>(w * 4), 0);
  }
  bool swapped = false;
  // A plan's float table (Mega Ripple's water), uploaded once for its passes.
  for (const Pass& pass : plan) {
    if (!pass.table) continue;
    if (!slot.tableTex || slot.tableW != pass.tableW || slot.tableH != pass.tableH) {
      releaseCom(slot.tableSrv);
      releaseCom(slot.tableTex);
      slot.tableW = slot.tableH = 0;
      D3D11_TEXTURE2D_DESC desc {};
      desc.Width = static_cast<UINT>(pass.tableW);
      desc.Height = static_cast<UINT>(pass.tableH);
      desc.MipLevels = 1;
      desc.ArraySize = 1;
      desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
      desc.SampleDesc.Count = 1;
      desc.Usage = D3D11_USAGE_DEFAULT;
      desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      if (FAILED(g->device->CreateTexture2D(&desc, nullptr, &slot.tableTex)) ||
          FAILED(g->device->CreateShaderResourceView(slot.tableTex, nullptr, &slot.tableSrv))) {
        releaseCom(slot.tableSrv);
        releaseCom(slot.tableTex);
        return nullptr;
      }
      slot.tableW = pass.tableW;
      slot.tableH = pass.tableH;
    }
    g->context->UpdateSubresource(slot.tableTex, 0, nullptr, pass.table->data(), static_cast<UINT>(pass.tableW * 16), 0);
    break;
  }
  ID3D11ComputeShader* const* shaders = deep ? g->deepShaders : g->shaders;
  auto dispatch = [&](Entry entry, const Params& params, int src, int aux, int dst, int gx, int gy,
                      bool withTable = false) -> bool {
    if (!shaders[entry]) return false;
    D3D11_MAPPED_SUBRESOURCE mapped {};
    if (FAILED(g->context->Map(g->constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &params, sizeof(Params));
    g->context->Unmap(g->constants, 0);
    // Two views, exactly as before, unless the pass reads a table as well.
    ID3D11ShaderResourceView* views[3] = {slot.buf[src].srv, slot.buf[aux].srv, withTable ? slot.tableSrv : nullptr};
    const UINT viewCount = withTable ? 3 : 2;
    ID3D11UnorderedAccessView* out = slot.buf[dst].uav;
    g->context->CSSetShader(shaders[entry], nullptr, 0);
    g->context->CSSetShaderResources(0, viewCount, views);
    g->context->CSSetUnorderedAccessViews(0, 1, &out, nullptr);
    g->context->Dispatch(static_cast<UINT>(gx), static_cast<UINT>(gy), 1);
    ID3D11ShaderResourceView* noViews[3] = {nullptr, nullptr, nullptr};
    ID3D11UnorderedAccessView* noOut = nullptr;
    g->context->CSSetUnorderedAccessViews(0, 1, &noOut, nullptr);
    g->context->CSSetShaderResources(0, viewCount, noViews);
    return true;
  };
  // An HDR picture in and out: linear light to the effects' scale, and back.
  auto carry = [&](ID3D11ComputeShader* shader, ID3D11ShaderResourceView* from, int into, int mode,
                   const HdrLook* graded = nullptr) -> bool {
    Params params;
    params.width = params.srcW = static_cast<std::uint32_t>(w);
    params.height = params.srcH = static_cast<std::uint32_t>(h);
    params.i0 = mode;
    if (graded) {
      gradeParams(*graded, params);
    }
    D3D11_MAPPED_SUBRESOURCE mapped {};
    if (!shader || FAILED(g->context->Map(g->constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &params, sizeof(Params));
    g->context->Unmap(g->constants, 0);
    ID3D11UnorderedAccessView* out = slot.buf[into].uav;
    g->context->CSSetShader(shader, nullptr, 0);
    g->context->CSSetShaderResources(0, 1, &from);
    g->context->CSSetUnorderedAccessViews(0, 1, &out, nullptr);
    g->context->Dispatch(static_cast<UINT>((w + 7) / 8), static_cast<UINT>((h + 7) / 8), 1);
    ID3D11ShaderResourceView* noView = nullptr;
    ID3D11UnorderedAccessView* noOut = nullptr;
    g->context->CSSetUnorderedAccessViews(0, 1, &noOut, nullptr);
    g->context->CSSetShaderResources(0, 1, &noView);
    return true;
  };
  if (deep && !carry(g->deepIn, slot.buf[ALT].srv, CUR, toSdr ? 1 : 0)) return nullptr;
  if (deep && look && look->active()) {
    if (!carry(g->deepGrade, slot.buf[physical(CUR, swapped)].srv, physical(ALT, swapped), 0, look)) return nullptr;
    swapped = !swapped;
  }
  for (const Pass& pass : plan) {
    const int gx = pass.groupsX > 0 ? pass.groupsX : (pass.w + 7) / 8;
    const int gy = pass.groupsY > 0 ? pass.groupsY : (pass.h + 7) / 8;
    const int cur = physical(CUR, swapped);
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
    if(pass.pickup.owner){if(!pickupTxn.encode(cur,physical(ALT,swapped),pass.pickup))return nullptr;swapped=!swapped;continue;}
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
    if(pass.tapePhysical.active){
      if(!executeD3dTapePhysical(g,slot,w,h,cur,physical(ALT,swapped),pass.tapePhysical))return nullptr;
      swapped=!swapped;continue;
    }
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
    if(pass.rsmps.mode!=rg::RuntimeRequest::Mode::None){
      if(!executeD3dRsmps(g,slot,w,h,cur,physical(ALT,swapped),pass.rsmps))return nullptr;
      swapped=!swapped;continue;
    }
#endif
    // MELT'S KEPT PICTURE (Pass::kept). Seeded when it is new, or the cue
    // changed (the frame went back, or jumped), or its size or direction did;
    // held on the same frame (a paused cue, a second output); otherwise one
    // step from one kept buffer into the other, which then becomes current.
    if (pass.kept == 1) {
      const std::uint32_t frame = pass.params.frame;
      const bool mosh=pass.moshOwner!=0;
      const bool fresh = !slot.keptValid || slot.keptKey != pass.keptKey || frame < slot.keptFrame ||
                         frame > slot.keptFrame + 120 || (mosh && (slot.moshOwner!=pass.moshOwner || pass.moshReset));
      if (fresh) {
        if (!dispatch(pass.init, pass.params, cur, cur, slot.keptCur, gx, gy, pass.table != nullptr)) {
          if(mosh) { slot.keptValid=false; slot.moshPrimed=false; slot.moshOwner=0; }
          return nullptr;
        }
        slot.keptValid = true;
        slot.keptKey = pass.keptKey;
        if(mosh) { slot.moshOwner=pass.moshOwner; slot.moshPrimed=false; }
        if (!pass.stepAfterInit) {
          slot.keptFrame = frame;
          continue;
        }
      } else if (frame == slot.keptFrame) {
        continue;
      }
      const int next = slot.keptCur == K0 ? K1 : K0;
      if (!dispatch(pass.entry, pass.params, cur, slot.keptCur, next, gx, gy, pass.table != nullptr)) {
        if(mosh) { slot.keptValid=false; slot.moshPrimed=false; slot.moshOwner=0; }
        return nullptr;
      }
      slot.keptCur = next;
      slot.keptFrame = frame;
      if(mosh) slot.moshPrimed=true;
      continue;
    }
    const int aux = pass.kept == 2 ? slot.keptCur : physical(pass.aux, swapped);
    if (pass.entry==E_MOSH_SHOW) {
      Params showParams=pass.params;
      showParams.f14=slot.moshPrimed ? 1.0f : 0.0f;
      if (!dispatch(pass.entry,showParams,physical(pass.src,swapped),aux,physical(pass.dst,swapped),gx,gy,false)) {
        slot.keptValid=false; slot.moshPrimed=false; slot.moshOwner=0;
        return nullptr;
      }
    } else if (!dispatch(pass.entry, pass.params, physical(pass.src, swapped), aux, physical(pass.dst, swapped), gx, gy,
                         pass.table != nullptr)) return nullptr;
    if (pass.dst == ALT) swapped = !swapped;
  }
  if (deep) {
    if (!carry(g->deepOut, slot.buf[physical(CUR, swapped)].srv, physical(ALT, swapped), 0)) return nullptr;
    swapped = !swapped;
  }
  g->context->CSSetShader(nullptr, nullptr, 0);
  slot.result = physical(CUR, swapped);
  g->context->CopyResource(slot.displayTex, slot.buf[slot.result].tex);
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  if(!pickupTxn.finish())return nullptr;
#endif
  timingScope.complete();
  return display;
}

// Linear light in half floats, as an SDR picture's bytes: for what only takes
// those (a transition's pixels). Past SDR white is white.
std::uint8_t halfToSdrByte(std::uint16_t half, bool alpha) {
  static const std::vector<std::uint8_t> tables = [] {
    std::vector<std::uint8_t> made(2 * 65536);
    for (int i = 0; i < 65536; ++i) {
      const int e = (i >> 10) & 31, m = i & 1023;
      double v = e == 0 ? std::ldexp(m, -24) : e == 31 ? 65504.0 : std::ldexp(1024 + m, e - 25);
      if (i & 0x8000) v = 0.0;
      v = std::min(v, 1.0);
      made[static_cast<std::size_t>(i)] =
        static_cast<std::uint8_t>(std::lround((v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055) * 255.0));
      made[static_cast<std::size_t>(i) + 65536] = static_cast<std::uint8_t>(std::lround(v * 255.0));
    }
    return made;
  }();
  return tables[half + (alpha ? 65536u : 0u)];
}
// A mapped picture's rows into tight RGBA bytes.
void rowsToRgba(const D3D11_MAPPED_SUBRESOURCE& mapped, DXGI_FORMAT format, int w, int h, std::vector<std::uint8_t>& rgba) {
  rgba.resize(static_cast<std::size_t>(w) * h * 4);
  for (int y = 0; y < h; ++y) {
    const std::uint8_t* from = static_cast<const std::uint8_t*>(mapped.pData) + static_cast<std::size_t>(y) * mapped.RowPitch;
    std::uint8_t* to = rgba.data() + static_cast<std::size_t>(y) * w * 4;
    if (format == DXGI_FORMAT_R16G16B16A16_FLOAT || format == DXGI_FORMAT_R16G16B16A16_TYPELESS) {
      const auto* halves = reinterpret_cast<const std::uint16_t*>(from);
      for (int i = 0; i < w * 4; ++i) to[i] = halfToSdrByte(halves[i], (i & 3) == 3);
    } else {
      std::memcpy(to, from, static_cast<std::size_t>(w) * 4);
    }
  }
}

bool d3d11Read(GpuEffects* g, int slotIndex, std::vector<std::uint8_t>& rgba, int& w, int& h) {
  auto it = g->d3dSlots.find(slotIndex);
  if (it == g->d3dSlots.end() || !it->second.buf[it->second.result].tex) return false;
  D3DSlot& slot = it->second;
  w = slot.w;
  h = slot.h;
  // Shaped like the buffer it reads (a generated source has no CUR), and made
  // again when that changes size -- a staging texture kept from an earlier
  // size made the copy below fail silently.
  D3D11_TEXTURE2D_DESC desc {};
  slot.buf[slot.result].tex->GetDesc(&desc);
  if (slot.staging) {
    D3D11_TEXTURE2D_DESC have {};
    slot.staging->GetDesc(&have);
    if (have.Width != desc.Width || have.Height != desc.Height || have.Format != desc.Format) releaseCom(slot.staging);
  }
  if (!slot.staging) {
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(g->device->CreateTexture2D(&desc, nullptr, &slot.staging))) return false;
  }
  g->context->CopyResource(slot.staging, slot.buf[slot.result].tex);
  D3D11_MAPPED_SUBRESOURCE mapped {};
  if (FAILED(g->context->Map(slot.staging, 0, D3D11_MAP_READ, 0, &mapped))) return false;
  rowsToRgba(mapped, desc.Format, w, h, rgba);
  g->context->Unmap(slot.staging, 0);
  return true;
}
}  // namespace
#endif

// ---------------------------------------------------------------------------
// SDL_GPU: Metal and Direct3D 12 (and Vulkan with SPIR-V). The work goes in
// its own command buffer, submitted at once: SDL's renderer submits its own
// at present, after it, on the same device, so the draws see the result.
#if SDL_VERSION_ATLEAST(3, 4, 0)
namespace {
// An HDR picture's run reads its textures as storage ones (its kernels are made
// from the Direct3D text, which has no sampler of its own) and keeps half floats.
SDL_GPUTextureFormat runFormat(const GpuEffects* g) {
  return g->sdlDeep ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
}
SDL_GPUTextureUsageFlags readUsage(const GpuEffects* g) {
  return SDL_GPU_TEXTUREUSAGE_SAMPLER | (g->sdlDeep ? SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ : 0u);
}
void bindRead(const GpuEffects* g, SDL_GPUComputePass* cp, const SDL_GPUTextureSamplerBinding* views, Uint32 count) {
  if (!g->sdlDeep) {
    SDL_BindGPUComputeSamplers(cp, 0, views, count);
    return;
  }
  SDL_GPUTexture* textures[3] = {};
  for (Uint32 i = 0; i < count && i < 3; ++i) textures[i] = views[i].texture;
  SDL_BindGPUComputeStorageTextures(cp, 0, textures, count);
}
// Where an HDR picture's buffers are: a slot of their own beside the slot's.
constexpr int kDeepStep = 1 << 30;
int deepSlot(int slot) { return slot + kDeepStep; }
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
void releaseSdlRsmpsHistory(GpuEffects* g,GpuEffects::SdlSlot& slot){
  for(auto*& t:slot.rsmpsHistory){if(t)SDL_ReleaseGPUTexture(g->gpu,t);t=nullptr;}
  g->rsmpsHistoryBytes-=std::min(g->rsmpsHistoryBytes,slot.rsmpsReserved);
  slot.rsmpsReserved=0;slot.rsmpsCursor={};slot.rsmpsW=slot.rsmpsH=0;
}
void createSdlRsmps(GpuEffects* g,SDL_GPUShaderFormat formats){
  bool ok=true;
  for(int i=0;i<kRsmpsEntries;++i){
    const auto& blob=kRsmpsBlobs[i];SDL_GPUComputePipelineCreateInfo info{};
    info.entrypoint=blob.entry;
    if((formats&SDL_GPU_SHADERFORMAT_MSL)!=0){info.format=SDL_GPU_SHADERFORMAT_MSL;info.code=reinterpret_cast<const Uint8*>(kRsmpsMsl);info.code_size=sizeof(kRsmpsMsl)-1;}
    else if((formats&SDL_GPU_SHADERFORMAT_SPIRV)!=0){info.format=SDL_GPU_SHADERFORMAT_SPIRV;info.code=blob.spirv;info.code_size=blob.spirvSize;}
    else if((formats&SDL_GPU_SHADERFORMAT_DXIL)!=0){info.format=SDL_GPU_SHADERFORMAT_DXIL;info.code=blob.dxil;info.code_size=blob.dxilSize;}
    else {ok=false;break;}
    info.num_samplers=static_cast<Uint32>(rg::samplerCount(static_cast<rg::Stage>(i)));info.num_readwrite_storage_textures=1;
    info.num_uniform_buffers=1;info.threadcount_x=info.threadcount_y=8;info.threadcount_z=1;
    g->rsmpsPipelines[i]=SDL_CreateGPUComputePipeline(g->gpu,&info);
    if(!g->rsmpsPipelines[i]){ok=false;break;}
  }
  if(!ok){for(auto*& pipe:g->rsmpsPipelines){if(pipe)SDL_ReleaseGPUComputePipeline(g->gpu,pipe);pipe=nullptr;}}
  g->rsmpsAvailable=ok;
  std::cerr<<"gpu-rsmps: SDL_GPU "<<(ok?"ready":"unavailable; effects stay dry")<<'\n';
}
bool executeSdlRsmps(GpuEffects* g,GpuEffects::SdlSlot& slot,SDL_GPUCommandBuffer* cmd,int w,int h,int cur,int alt,const rg::RuntimeRequest& r){
  if(!g->rsmpsAvailable||(g->sdlDeep&&!g->deepPipesReady))return false;
  SDL_GPUComputePipeline* const* pipes=g->sdlDeep?g->deepRsmpsPipes:g->rsmpsPipelines;
  if(r.mode==rg::RuntimeRequest::Mode::Droste){
    const auto other=g->rsmpsHistoryBytes-std::min(g->rsmpsHistoryBytes,slot.rsmpsReserved);
    const auto want=rg::reservation(w,h,rg::RuntimeHistoryBudget-std::min(other,rg::RuntimeHistoryBudget),r.droste.delay);
    const std::size_t bytes=static_cast<std::size_t>(w)*h*4;
    if(want!=slot.rsmpsReserved||(want&&(slot.rsmpsW!=w||slot.rsmpsH!=h))){
      releaseSdlRsmpsHistory(g,slot);
      if(want){
        const int cap=static_cast<int>(want/bytes);bool ok=true;
        SDL_GPUTextureCreateInfo info{};info.type=SDL_GPU_TEXTURETYPE_2D;info.format=runFormat(g);
        info.usage=readUsage(g);info.width=static_cast<Uint32>(w);info.height=static_cast<Uint32>(h);
        info.layer_count_or_depth=1;info.num_levels=1;
        for(int i=0;i<cap;++i){slot.rsmpsHistory[i]=SDL_CreateGPUTexture(g->gpu,&info);if(!slot.rsmpsHistory[i]){ok=false;break;}}
        if(ok){slot.rsmpsReserved=want;slot.rsmpsW=w;slot.rsmpsH=h;g->rsmpsHistoryBytes+=want;}
        else releaseSdlRsmpsHistory(g,slot);
      }
    }
    auto step=rg::stepHistory(slot.rsmpsCursor,r.owner,w,h,r.frame,false,r.droste.delay,slot.rsmpsReserved);
    if(step.write){
      if(step.slot<0||step.slot>rg::RuntimeMaxAge||!slot.rsmpsHistory[step.slot]){slot.rsmpsCursor={};return false;}
      auto* copy=SDL_BeginGPUCopyPass(cmd);if(!copy){slot.rsmpsCursor={};return false;}
      SDL_GPUTextureLocation src{};src.texture=slot.buf[cur];SDL_GPUTextureLocation dst{};dst.texture=slot.rsmpsHistory[step.slot];
      SDL_CopyGPUTextureToTexture(copy,&src,&dst,static_cast<Uint32>(w),static_cast<Uint32>(h),1,false);
      SDL_EndGPUCopyPass(copy);
    }
  }
  const auto plan=rg::livePlan(w,h,r,&slot.rsmpsCursor,g->rsmpsAvailable);
  if(!plan.admitted||plan.passes.empty())return false;
  auto resource=[&](rg::Ref ref)->SDL_GPUTexture*{
    auto b=rg::bind(ref);
    switch(b.resource){
      case rg::Physical::Current:return slot.buf[cur];case rg::Physical::Alternate:return slot.buf[alt];
      case rg::Physical::Full1:return slot.buf[F1];case rg::Physical::Full2:return slot.buf[F2];
      case rg::Physical::Small1:return slot.buf[S1];case rg::Physical::Small2:return slot.buf[S2];
      case rg::Physical::OwnedHistory:return b.slot>=0&&b.slot<=rg::RuntimeMaxAge?slot.rsmpsHistory[b.slot]:nullptr;
      default:return nullptr;
    }
  };
  static_assert(sizeof(rg::Params)==sizeof(Params));
  for(const auto& pass:plan.passes){
    const int index=static_cast<int>(pass.stage),count=rg::samplerCount(pass.stage);
    auto* src=resource(pass.source);auto* aux=resource(pass.aux);auto* dst=resource(pass.destination);
    if(index<0||index>=kRsmpsEntries||!pipes[index]||!src||!dst||src==dst||(count==2&&(!aux||aux==dst))){slot.rsmpsCursor={};return false;}
    SDL_GPUStorageTextureReadWriteBinding out{};out.texture=dst;out.cycle=false;
    auto* cp=SDL_BeginGPUComputePass(cmd,&out,1,nullptr,0);if(!cp){slot.rsmpsCursor={};return false;}
    SDL_BindGPUComputePipeline(cp,pipes[index]);
    const SDL_GPUTextureSamplerBinding views[2]={{src,g->sampler},{aux,g->sampler}};
    bindRead(g,cp,views,static_cast<Uint32>(count));
    SDL_PushGPUComputeUniformData(cmd,0,&pass.params,sizeof(rg::Params));
    SDL_DispatchGPUCompute(cp,static_cast<Uint32>(pass.groupsX),static_cast<Uint32>(pass.groupsY),1);
    SDL_EndGPUComputePass(cp);
  }
  return true;
}
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
void releaseSdlTapePhysical(GpuEffects* g,GpuEffects::SdlSlot& slot){
  for(auto*& t:slot.tapePhysicalScratch){if(t)SDL_ReleaseGPUTexture(g->gpu,t);t=nullptr;}
  g->tapePhysicalBytes-=std::min(g->tapePhysicalBytes,slot.tapePhysicalReserved);
  slot.tapePhysicalReserved=0;slot.tapePhysicalW=slot.tapePhysicalH=0;
}
void createSdlTapePhysical(GpuEffects* g,SDL_GPUShaderFormat formats){
  bool ok=true;
  for(int i=0;i<kTapePhysicalEntries;++i){
    const auto& blob=kTapePhysicalBlobs[i];SDL_GPUComputePipelineCreateInfo info{};info.entrypoint=blob.entry;
    if((formats&SDL_GPU_SHADERFORMAT_MSL)!=0){info.format=SDL_GPU_SHADERFORMAT_MSL;info.code=reinterpret_cast<const Uint8*>(kTapePhysicalMsl);info.code_size=sizeof(kTapePhysicalMsl)-1;}
    else if((formats&SDL_GPU_SHADERFORMAT_SPIRV)!=0){info.format=SDL_GPU_SHADERFORMAT_SPIRV;info.code=blob.spirv;info.code_size=blob.spirvSize;}
    else if((formats&SDL_GPU_SHADERFORMAT_DXIL)!=0){info.format=SDL_GPU_SHADERFORMAT_DXIL;info.code=blob.dxil;info.code_size=blob.dxilSize;}
    else {ok=false;break;}
    info.num_samplers=static_cast<Uint32>(tg::samplerCount(static_cast<tg::Stage>(i)));
    info.num_readwrite_storage_textures=1;info.num_uniform_buffers=1;info.threadcount_x=info.threadcount_y=8;info.threadcount_z=1;
    g->tapePhysicalPipelines[i]=SDL_CreateGPUComputePipeline(g->gpu,&info);
    if(!g->tapePhysicalPipelines[i]){ok=false;break;}
  }
  if(!ok)for(auto*& pipe:g->tapePhysicalPipelines){if(pipe)SDL_ReleaseGPUComputePipeline(g->gpu,pipe);pipe=nullptr;}
  g->tapePhysicalAvailable=ok;
}
bool executeSdlTapePhysical(GpuEffects* g,GpuEffects::SdlSlot& slot,SDL_GPUCommandBuffer* cmd,int w,int h,int cur,int alt,const tg::Request& r){
  SDL_GPUComputePipeline* const* pipes=g->sdlDeep?g->deepTapePipes:g->tapePhysicalPipelines;
  const auto plan=tg::makePlan(w,h,r,g->tapePhysicalAvailable);if(!plan.admitted)return false;
  if(!slot.tapePhysicalReserved||slot.tapePhysicalW!=plan.work.w||slot.tapePhysicalH!=plan.work.h){
    if(!tg::canReserve(g->tapePhysicalBytes,slot.tapePhysicalReserved,plan.bytes))return false;
    releaseSdlTapePhysical(g,slot);
    SDL_GPUTextureCreateInfo info{};info.type=SDL_GPU_TEXTURETYPE_2D;
    info.format=runFormat(g);info.usage=readUsage(g)|SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    info.width=static_cast<Uint32>(plan.work.w);info.height=static_cast<Uint32>(plan.work.h);info.layer_count_or_depth=1;info.num_levels=1;
    for(auto*& t:slot.tapePhysicalScratch){t=SDL_CreateGPUTexture(g->gpu,&info);if(!t){releaseSdlTapePhysical(g,slot);return false;}}
    slot.tapePhysicalReserved=plan.bytes;slot.tapePhysicalW=plan.work.w;slot.tapePhysicalH=plan.work.h;g->tapePhysicalBytes+=plan.bytes;
  }
  auto resource=[&](tg::Resource x)->SDL_GPUTexture*{
    switch(x){case tg::Resource::Current:return slot.buf[cur];case tg::Resource::Alternate:return slot.buf[alt];
      case tg::Resource::Small1:return slot.tapePhysicalScratch[0];case tg::Resource::Small2:return slot.tapePhysicalScratch[1];}
    return nullptr;
  };
  static_assert(sizeof(tg::Params)==sizeof(Params));
  for(unsigned i=0;i<plan.count;++i){
    const auto& pass=plan.passes[i];const int index=static_cast<int>(pass.stage),count=tg::samplerCount(pass.stage);
    auto* src=resource(pass.source);auto* aux=resource(pass.aux);auto* dst=resource(pass.destination);
    if(index<0||index>=kTapePhysicalEntries||!pipes[index]||!src||!dst||src==dst||(count==2&&(!aux||aux==dst)))return false;
    SDL_GPUStorageTextureReadWriteBinding out{};out.texture=dst;out.cycle=false;
    auto* cp=SDL_BeginGPUComputePass(cmd,&out,1,nullptr,0);if(!cp)return false;
    SDL_BindGPUComputePipeline(cp,pipes[index]);
    const SDL_GPUTextureSamplerBinding views[2]={{src,g->sampler},{aux,g->sampler}};
    bindRead(g,cp,views,static_cast<Uint32>(count));
    SDL_PushGPUComputeUniformData(cmd,0,&pass.params,sizeof(tg::Params));
    SDL_DispatchGPUCompute(cp,static_cast<Uint32>(pass.gx),static_cast<Uint32>(pass.gy),1);
    SDL_EndGPUComputePass(cp);
  }
  return true;
}
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
bool reclaimSignaledGpuFence(GpuEffects* g, SDL_GPUFence* fence);
void collectSdlPickupFences(GpuEffects* g,bool destroying){
  auto& loose=g->pickupLooseFences;
  for(auto it=loose.begin();it!=loose.end();){
    if(!destroying&&!reclaimSignaledGpuFence(g,*it)){++it;continue;}
    SDL_ReleaseGPUFence(g->gpu,*it);it=loose.erase(it);
  }
}
void collectSdlPickup(GpuEffects* g,bool destroying=false){for(auto it=g->pickupSdlRetired.begin();it!=g->pickupSdlRetired.end();){if(!destroying&&(!it->fence||!SDL_QueryGPUFence(g->gpu,it->fence.get()))){++it;continue;}if(it->texture)SDL_ReleaseGPUTexture(g->gpu,it->texture);(void)g->pickupBudget.collect(it->bytes);it=g->pickupSdlRetired.erase(it);}collectSdlPickupFences(g,destroying);}
struct SdlPickupBackend {GpuEffects* g;GpuEffects::SdlSlot& slot;SDL_GPUCommandBuffer* cmd;
 SDL_GPUTexture* allocate(pg::Extent e,pg::TextureFormat f){if(f!=pg::TextureFormat::Rgba16Float)return nullptr;SDL_GPUTextureCreateInfo it{};it.type=SDL_GPU_TEXTURETYPE_2D;it.format=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;it.usage=readUsage(g)|SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;it.width=e.w;it.height=e.h;it.layer_count_or_depth=1;it.num_levels=1;return SDL_CreateGPUTexture(g->gpu,&it);}
 bool retire(SDL_GPUTexture* t,std::size_t bytes){g->pickupSdlRetired.push_back({t,slot.pickupLastFence,bytes});return false;}
 bool encode(pg::Stage stage,SDL_GPUTexture* a,SDL_GPUTexture* b,SDL_GPUTexture* d,pg::Extent e,const pg::Uniforms& u){const int i=static_cast<int>(stage);if(!cmd||i<0||i>=kPickupEntries||!(g->sdlDeep?g->deepPickupPipes:g->pickupPipelines)[i])return false;SDL_GPUStorageTextureReadWriteBinding out{};out.texture=d;out.cycle=false;auto* cp=SDL_BeginGPUComputePass(cmd,&out,1,nullptr,0);if(!cp)return false;SDL_BindGPUComputePipeline(cp,(g->sdlDeep?g->deepPickupPipes:g->pickupPipelines)[i]);const SDL_GPUTextureSamplerBinding views[2]={{a,g->pickupSdlSampler},{b,g->pickupSdlSampler}};bindRead(g,cp,views,2);SDL_PushGPUComputeUniformData(cmd,0,&u,sizeof u);SDL_DispatchGPUCompute(cp,(e.w+7)/8,(e.h+7)/8,1);SDL_EndGPUComputePass(cp);return true;}
};
void createSdlPickup(GpuEffects* g,SDL_GPUShaderFormat formats){const auto usage=SDL_GPU_TEXTUREUSAGE_SAMPLER|SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;if(!SDL_GPUTextureSupportsFormat(g->gpu,SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,SDL_GPU_TEXTURETYPE_2D,usage)||!SDL_GPUTextureSupportsFormat(g->gpu,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,SDL_GPU_TEXTURETYPE_2D,usage))return;bool ok=true;for(int i=0;i<kPickupEntries;++i){const auto& blob=kPickupBlobs[i];SDL_GPUComputePipelineCreateInfo info{};info.entrypoint=blob.entry;if(formats&SDL_GPU_SHADERFORMAT_MSL){info.format=SDL_GPU_SHADERFORMAT_MSL;info.code=reinterpret_cast<const Uint8*>(kPickupMsl);info.code_size=sizeof(kPickupMsl)-1;}else if(formats&SDL_GPU_SHADERFORMAT_SPIRV){info.format=SDL_GPU_SHADERFORMAT_SPIRV;info.code=blob.spirv;info.code_size=blob.spirvSize;}else if(formats&SDL_GPU_SHADERFORMAT_DXIL){info.format=SDL_GPU_SHADERFORMAT_DXIL;info.code=blob.dxil;info.code_size=blob.dxilSize;}else{ok=false;break;}info.num_samplers=2;info.num_readwrite_storage_textures=1;info.num_uniform_buffers=1;info.threadcount_x=info.threadcount_y=8;info.threadcount_z=1;g->pickupPipelines[i]=SDL_CreateGPUComputePipeline(g->gpu,&info);if(!g->pickupPipelines[i]){ok=false;break;}}if(ok){SDL_GPUSamplerCreateInfo info{};info.min_filter=info.mag_filter=SDL_GPU_FILTER_LINEAR;info.mipmap_mode=SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;info.address_mode_u=info.address_mode_v=info.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;g->pickupSdlSampler=SDL_CreateGPUSampler(g->gpu,&info);ok=g->pickupSdlSampler!=nullptr;}if(!ok){for(auto*& q:g->pickupPipelines){if(q)SDL_ReleaseGPUComputePipeline(g->gpu,q);q=nullptr;}if(g->pickupSdlSampler)SDL_ReleaseGPUSampler(g->gpu,g->pickupSdlSampler);g->pickupSdlSampler=nullptr;}g->pickupAvailable=ok;}
void releaseSdlPickup(GpuEffects* g,GpuEffects::SdlSlot& slot){SdlPickupBackend b{g,slot,nullptr};pg::retire(slot.pickupSlot,g->pickupBudget,b);slot.pickupLastFence.reset();}
struct SdlPickupTxn {GpuEffects* g;GpuEffects::SdlSlot& slot;SdlPickupBackend backend{g,slot,nullptr};~SdlPickupTxn(){if(slot.pickupSlot.pending)(void)pg::finish(slot.pickupSlot,g->pickupBudget,backend,false);}bool encode(SDL_GPUCommandBuffer* cmd,int cur,int alt,pg::Request r){backend.cmd=cmd;r.generation=reinterpret_cast<std::uintptr_t>(g->gpu);return pg::encode(slot.pickupSlot,g->pickupBudget,backend,r,{g->pickupAvailable,g->pickupAvailable,g->pickupAvailable},slot.buf[cur],slot.buf[alt]);}bool submit(SDL_GPUCommandBuffer* cmd){if(!slot.pickupSlot.pending)return SDL_SubmitGPUCommandBuffer(cmd);SDL_GPUFence* fence=SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);if(!fence){slot.pickupLastFence.reset();return pg::finish(slot.pickupSlot,g->pickupBudget,backend,false);}slot.pickupLastFence=std::shared_ptr<SDL_GPUFence>(fence,[owner=g](SDL_GPUFence* p){owner->pickupLooseFences.push_back(p);});return pg::finish(slot.pickupSlot,g->pickupBudget,backend,true);}};
#endif
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
void createSdlLiquid(GpuEffects* g,SDL_GPUShaderFormat formats){
  const auto usage=SDL_GPU_TEXTUREUSAGE_SAMPLER|SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
  if(!SDL_GPUTextureSupportsFormat(g->gpu,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,SDL_GPU_TEXTURETYPE_2D,usage))return;
  SDL_GPUComputePipelineCreateInfo info{};info.entrypoint="liquidSourcesMain";
  if((formats&SDL_GPU_SHADERFORMAT_MSL)!=0){info.format=SDL_GPU_SHADERFORMAT_MSL;info.code=reinterpret_cast<const Uint8*>(kLiquidMsl);info.code_size=sizeof(kLiquidMsl)-1;}
  else if((formats&SDL_GPU_SHADERFORMAT_SPIRV)!=0){info.format=SDL_GPU_SHADERFORMAT_SPIRV;info.code=kLiquidSpirv;info.code_size=sizeof(kLiquidSpirv);}
  else if((formats&SDL_GPU_SHADERFORMAT_DXIL)!=0){info.format=SDL_GPU_SHADERFORMAT_DXIL;info.code=kLiquidDxil;info.code_size=sizeof(kLiquidDxil);}
  else return;
  info.num_readwrite_storage_textures=1;info.num_uniform_buffers=1;info.threadcount_x=info.threadcount_y=8;info.threadcount_z=1;
  // No sampled textures or storage buffers: do not bind null descriptors.
  g->liquidPipeline=SDL_CreateGPUComputePipeline(g->gpu,&info);g->liquidAvailable=g->liquidPipeline!=nullptr;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  info.entrypoint="filamentMain";info.num_readwrite_storage_buffers=2;
  if(info.format==SDL_GPU_SHADERFORMAT_MSL){info.code=reinterpret_cast<const Uint8*>(kFilamentMsl);info.code_size=sizeof(kFilamentMsl)-1;}
  else if(info.format==SDL_GPU_SHADERFORMAT_SPIRV){info.code=kFilamentSpirv;info.code_size=sizeof(kFilamentSpirv);}
  else {info.code=kFilamentDxil;info.code_size=sizeof(kFilamentDxil);}
  g->filamentPipeline=SDL_CreateGPUComputePipeline(g->gpu,&info);g->filamentAvailable=g->filamentPipeline!=nullptr;
#endif
}
#endif
void createSdlDeep(GpuEffects* g, SDL_GPUShaderFormat formats);
void releaseSdlDeep(GpuEffects* g);
bool sdlCreate(GpuEffects* g) {
  g->gpu = static_cast<SDL_GPUDevice*>(
    SDL_GetPointerProperty(SDL_GetRendererProperties(g->renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, nullptr));
  if (!g->gpu) {
    const char* name = SDL_GetRendererName(g->renderer);
    std::cerr << "gpu-effects: renderer " << (name ? name : "?") << " has neither Direct3D 11 nor SDL_GPU -- CPU effects"
              << std::endl;
    return false;
  }
  const SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(g->gpu);
  for (int e = 0; e < E_COUNT; ++e) {
    // Built here too, but a failure only parks Mega Ripple, or the Tunneller.
    const bool mrip = e >= kCoreEntries && e < kSutekhFirst;
    const bool sutekh = e >= kSutekhFirst && e < kNeonFirst;
    const bool neon = e >= kNeonFirst && e < kMoshFirst;
    const bool mosh = e >= kMoshFirst && e < E_MOSH_EXPERIMENT;
    const bool experimental = e == E_MOSH_EXPERIMENT;
    if ((mrip && !gMripGpuOk.load()) || (sutekh && !gSutekhGpuOk.load()) ||
        (neon && !gNeonGpuOk.load()) || ((mosh || experimental) && !gMoshGpuOk.load())) continue;
    SDL_GPUComputePipelineCreateInfo info {};
    info.entrypoint = kEntryNames[e];
    // Each kernel's code by name (tools/build_effects_shaders.py). One the
    // engine names and the embed lacks used to compile to a null here, and its
    // failed pipeline took every GPU effect down with it.
    const EffectsBlob* blob = nullptr;
    for (const EffectsBlob& b : kEffectsBlobs) {
      if (std::strcmp(b.entry, kEntryNames[e]) == 0) blob = &b;
    }
    if ((formats & SDL_GPU_SHADERFORMAT_MSL) != 0) {
      info.format = SDL_GPU_SHADERFORMAT_MSL;
      info.code = reinterpret_cast<const Uint8*>(kEffectsMsl);
      info.code_size = sizeof(kEffectsMsl) - 1;
    } else if (!blob) {
      std::cerr << "gpu-effects: no embedded code for " << kEntryNames[e]
                << " (run tools/build_effects_shaders.py) -- CPU effects" << std::endl;
      if (mrip) {
        gMripGpuOk = false;
        continue;
      }
      if (sutekh) {
        gSutekhGpuOk = false;
        continue;
      }
      if (neon) {
        gNeonGpuOk = false;
        continue;
      }
      if (experimental) { std::cerr << "gpu-effects: experimental Flow Mosh unavailable; original kernel retained" << std::endl; continue; }
      if (mosh) { gMoshGpuOk=false; continue; }
      return false;
    } else if ((formats & SDL_GPU_SHADERFORMAT_SPIRV) != 0 && !kEffectsPointSpirvMissing) {
      info.format = SDL_GPU_SHADERFORMAT_SPIRV;
      info.code = blob->spirv;
      info.code_size = blob->spirvSize;
    } else if ((formats & SDL_GPU_SHADERFORMAT_DXIL) != 0) {
      info.format = SDL_GPU_SHADERFORMAT_DXIL;
      info.code = blob->dxil;
      info.code_size = blob->dxilSize;
    } else {
      std::cerr << "gpu-effects: no shader this GPU device takes (formats " << formats << ") -- CPU effects" << std::endl;
      return false;
    }
    info.num_samplers = mrip ? 3 : 2;   // Mega Ripple's water grid is a third texture
    info.num_readwrite_storage_textures = 1;
    // The generated sources' kernels also take Lumia's five buffers.
    // ONLY the kernels the source path runs (it binds the five buffers when it
    // begins a pass). Bend and Mega Ripple are numbered after E_SOURCE but are
    // effects: their passes begin with no buffers, and a pipeline declaring
    // five made SDL's Vulkan backend write five null buffer descriptors --
    // Samsung's driver read through one and crashed Pocket (2026-11-27, Mega
    // Ripple as a fresh process's first effect; a reused command buffer held
    // a Lumia source's old handles otherwise). Direct3D 12 tolerated it.
    const bool sourceKernel = (e >= E_SOURCE && e <= E_LUMIA_TRAIL) || e == E_ILLUSION || e == E_SWIRL_ECHO ||
                              e == E_SWIRL_STRATA || e == E_SWIRL_PAINT ||
                              (e >= E_SUTEKH_CLEAR && e <= E_SUTEKH_DRAW) || e == E_NEON;
    info.num_readwrite_storage_buffers = sourceKernel ? 5 : 0;
    info.num_uniform_buffers = 1;
    info.threadcount_x = e == E_STEREO ? kStereoThreads : 8;
    info.threadcount_y = e == E_STEREO ? 1 : 8;
    info.threadcount_z = 1;
    if (g->buildAbandoned()) return false;
    g->pipelines[e] = SDL_CreateGPUComputePipeline(g->gpu, &info);
    if (!g->pipelines[e]) {
      std::cerr << "gpu-effects: the " << info.entrypoint << " pipeline did not build: " << SDL_GetError() << std::endl;
      if (mrip) {
        std::cerr << "gpu-effects: Mega Ripple stays on the CPU" << std::endl;
        gMripGpuOk = false;
        continue;
      }
      if (sutekh) {
        std::cerr << "gpu-effects: the Time Tunneller stays on the CPU" << std::endl;
        gSutekhGpuOk = false;
        continue;
      }
      if (neon) {
        std::cerr << "gpu-effects: Neon Drift stays on the CPU" << std::endl;
        gNeonGpuOk = false;
        continue;
      }
      if (experimental) { std::cerr << "gpu-effects: experimental Flow Mosh unavailable; original kernel retained" << std::endl; continue; }
      if (mosh) {
        std::cerr << "gpu-effects: Flow Mosh unavailable on this device" << std::endl;
        gMoshGpuOk=false;
        continue;
      }
      return false;
    }
  }
  g->moshAvailable = g->pipelines[E_MOSH_INIT] && g->pipelines[E_MOSH_STEP] && g->pipelines[E_MOSH_SHOW];
  g->moshExperimentAvailable = g->pipelines[E_MOSH_EXPERIMENT] != nullptr;
  SDL_GPUSamplerCreateInfo sampler {};
  sampler.min_filter = SDL_GPU_FILTER_NEAREST;
  sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
  sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  sampler.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  sampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  g->sampler = SDL_CreateGPUSampler(g->gpu, &sampler);
  if (!g->sampler) return false;
  const char* driver = SDL_GetGPUDeviceDriver(g->gpu);
  g->backend = std::string("sdl-gpu/") + (driver ? driver : "?");
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  if(!g->buildAbandoned())createSdlTapePhysical(g,formats);
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  if(!g->buildAbandoned())createSdlPickup(g,formats);
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  if(!g->buildAbandoned())createSdlRsmps(g,formats);
#endif
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  if(!g->buildAbandoned())createSdlLiquid(g,formats);
#endif
  if (!g->buildAbandoned() &&
      SDL_GetNumberProperty(SDL_GetRendererProperties(g->renderer), SDL_PROP_RENDERER_OUTPUT_COLORSPACE_NUMBER,
                            SDL_COLORSPACE_SRGB) == SDL_COLORSPACE_SRGB_LINEAR) {
    createSdlDeep(g, formats);
  }
  return !g->buildAbandoned();
}

constexpr unsigned kOpticalMaxInFlight = 8;
constexpr std::size_t kMaxRetiredDeskFences = 16;
// Query alone does not reclaim completed command buffers on SDL Vulkan
// when a renderer has claimed a window but no swapchain present happens.
// Wait ONLY on a fence already proven signaled and still owned by us:
// no GPU work can be waited on now, but SDL can recycle its descriptors
// and command buffers before the fence itself is released/reused.
bool reclaimSignaledGpuFence(GpuEffects* g, SDL_GPUFence* fence) {
  return fence && SDL_QueryGPUFence(g->gpu, fence) &&
      SDL_WaitForGPUFences(g->gpu, true, &fence, 1);
}
void reapRetiredDeskFences(GpuEffects* g) {
  for (auto it = g->retiredDeskFences.begin(); it != g->retiredDeskFences.end();) {
    if (!reclaimSignaledGpuFence(g, *it)) { ++it; continue; }
    SDL_ReleaseGPUFence(g->gpu, *it);
    it = g->retiredDeskFences.erase(it);
  }
}
void reapOpticalFences(GpuEffects* g) {
  while (!g->opticalInFlight.empty() && reclaimSignaledGpuFence(g, g->opticalInFlight.front().get()))
    g->opticalInFlight.pop_front();
  reapRetiredDeskFences(g);
  if (g->opticalBacklogged && g->opticalInFlight.size() < kOpticalMaxInFlight) {
    g->opticalBacklogged = false;
    const auto now = std::chrono::steady_clock::now();
    if (now - g->opticalLastLog >= std::chrono::seconds(1)) {
      g->opticalLastLog = now;
      std::cerr << "gpu-optical: queue recovered; submitted=" << g->opticalStats.submitted
                << " dropped=" << g->opticalStats.dropped << '\n';
    }
  }
}
void forgetOpticalResult(GpuEffects::SdlSlot& slot) {
  slot.opticalGeneration = slot.opticalMoment = 0;
  slot.opticalRetryGeneration = slot.opticalRetryMoment = 0;
}
void releaseSdlDeskFence(GpuEffects* g, GpuEffects::SdlSlot& slot, int k) {
  if (slot.opticalDeskFence[k]) slot.opticalDeskFence[k].reset();
  else if (slot.deskFence[k]) {
    if (reclaimSignaledGpuFence(g, slot.deskFence[k])) SDL_ReleaseGPUFence(g->gpu, slot.deskFence[k]);
    else g->retiredDeskFences.push_back(slot.deskFence[k]); // retain ownership until its command is reclaimed
  }
  slot.deskFence[k] = nullptr;
}
// A preview resize invalidates every submitted readback of the old raster.
// SDL defers GPU-side resource destruction until safe; release our fence
// references before transfer-buffer references. No wait on the program path.
void sdlReleaseDesk(GpuEffects* g, GpuEffects::SdlSlot& s) {
  for (int k = 0; k < 2; ++k) {
    releaseSdlDeskFence(g, s, k);
    if (s.deskDown[k]) SDL_ReleaseGPUTransferBuffer(g->gpu, s.deskDown[k]);
    s.deskDown[k] = nullptr;
    s.deskMoment[k] = 0;
  }
  if (s.deskTex) SDL_ReleaseGPUTexture(g->gpu, s.deskTex);
  s.deskTex = nullptr;
  s.deskW = s.deskH = 0;
  s.deskNext = 0;
}

void sdlReleaseSlot(GpuEffects* g, GpuEffects::SdlSlot& s) {
  dropSdlIsfImports(g, s);
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  releaseSdlTapePhysical(g,s);
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  releaseSdlPickup(g,s);
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  releaseSdlRsmpsHistory(g,s);
#endif
  for (auto*& t : s.buf) {
    if (t) SDL_ReleaseGPUTexture(g->gpu, t);
    t = nullptr;
  }
  if (s.upload) SDL_ReleaseGPUTransferBuffer(g->gpu, s.upload);
  s.upload = nullptr;
  s.uploadBytes = 0;
  if (s.auxTex) SDL_ReleaseGPUTexture(g->gpu, s.auxTex);
  s.auxTex = nullptr;
  s.auxW = s.auxH = 0;
  if (s.auxUpload) SDL_ReleaseGPUTransferBuffer(g->gpu, s.auxUpload);
  s.auxUpload = nullptr;
  s.auxUploadBytes = 0;
  if (s.tableTex) SDL_ReleaseGPUTexture(g->gpu, s.tableTex);
  s.tableTex = nullptr;
  s.tableW = s.tableH = 0;
  if (s.tableUpload) SDL_ReleaseGPUTransferBuffer(g->gpu, s.tableUpload);
  s.tableUpload = nullptr;
  s.tableUploadBytes = 0;
  s.srcStamp = 0;
  for (auto*& b : s.lumiaBuf) {
    if (b) SDL_ReleaseGPUBuffer(g->gpu, b);
    b = nullptr;
  }
  s.lumiaW = s.lumiaH = 0;
  s.lumiaMoment = 0;
  s.sourceKind = 0;
  s.sutekh = SutekhRun {};
  if (s.sutekhUp) SDL_ReleaseGPUTransferBuffer(g->gpu, s.sutekhUp);
  s.sutekhUp = nullptr;
  if (s.neonUp) SDL_ReleaseGPUTransferBuffer(g->gpu, s.neonUp);
  s.neonUp = nullptr;
  s.neonUpBytes = 0;
  s.neonWordsKey = s.neonFloatsKey = 0;
  s.sutekhUpBytes = 0;
  sdlReleaseDesk(g, s);
  if(s.matteStill) SDL_ReleaseGPUTexture(g->gpu,s.matteStill);
  if(s.matteUpload) SDL_ReleaseGPUTransferBuffer(g->gpu,s.matteUpload);
  s.matteStill=nullptr;s.matteUpload=nullptr;s.matteStamp=0;s.matteGeneration=0;
  s.matteW=s.matteH=0;s.matteUploadBytes=0;
  if (s.display) SDL_DestroyTexture(s.display);
  s.display = nullptr;
}

void sdlDestroy(GpuEffects* g) {
  if (!g->gpu) return;
  SDL_WaitForGPUIdle(g->gpu);
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  for(auto& t:g->liquidSdlTargets){
    if(t.fence)SDL_ReleaseGPUFence(g->gpu,t.fence);
    if(t.write)SDL_ReleaseGPUTexture(g->gpu,t.write);
    if(t.display)SDL_DestroyTexture(t.display);
    t.fence=nullptr;t.write=nullptr;t.display=nullptr;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
    if(t.accum)SDL_ReleaseGPUBuffer(g->gpu,t.accum);
    if(t.segments)SDL_ReleaseGPUBuffer(g->gpu,t.segments);
    if(t.segmentUpload)SDL_ReleaseGPUTransferBuffer(g->gpu,t.segmentUpload);
    t.accum=nullptr;t.segments=nullptr;t.segmentUpload=nullptr;
#endif
  }
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  if(g->filamentPipeline)SDL_ReleaseGPUComputePipeline(g->gpu,g->filamentPipeline);
  g->filamentPipeline=nullptr;g->filamentAvailable=false;
#endif
  if(g->liquidPipeline)SDL_ReleaseGPUComputePipeline(g->gpu,g->liquidPipeline);
  g->liquidPipeline=nullptr;g->liquidAvailable=false;g->liquidPool={};
#endif
  for (auto& [slot, s] : g->sdlSlots) sdlReleaseSlot(g, s);
  g->sdlSlots.clear();
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  collectSdlPickup(g,true);for(auto*& q:g->pickupPipelines){if(q)SDL_ReleaseGPUComputePipeline(g->gpu,q);q=nullptr;}if(g->pickupSdlSampler)SDL_ReleaseGPUSampler(g->gpu,g->pickupSdlSampler);g->pickupSdlSampler=nullptr;g->pickupAvailable=false;
#endif
  g->opticalInFlight.clear();  // device is idle and all desk references are gone
  for (auto* fence : g->matteInFlight) SDL_ReleaseGPUFence(g->gpu, fence);
  g->matteInFlight.clear();
  reapRetiredDeskFences(g);
  for (auto* retired : g->retiredDeskFences) SDL_ReleaseGPUFence(g->gpu, retired);
  g->retiredDeskFences.clear();
  for (auto*& fence : g->retiredIsfAudioFences) {
    if (fence) SDL_ReleaseGPUFence(g->gpu, fence);
    fence = nullptr;
  }
  g->isfAudioInFlight = 0;
  for (auto& [id, p] : g->isfPipes) {
    (void) id;
    if (p.pipeline) SDL_ReleaseGPUComputePipeline(g->gpu, p.pipeline);
  }
  g->isfPipes.clear();
  for (auto*& p : g->pipelines) {
    if (p) SDL_ReleaseGPUComputePipeline(g->gpu, p);
    p = nullptr;
  }
  releaseSdlDeep(g);
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  for(auto*& pipe:g->rsmpsPipelines){if(pipe)SDL_ReleaseGPUComputePipeline(g->gpu,pipe);pipe=nullptr;}
  g->rsmpsAvailable=false;
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  for(auto*& pipe:g->tapePhysicalPipelines){if(pipe)SDL_ReleaseGPUComputePipeline(g->gpu,pipe);pipe=nullptr;}
  g->tapePhysicalAvailable=false;
#endif
  if (g->sampler) SDL_ReleaseGPUSampler(g->gpu, g->sampler);
  g->sampler = nullptr;
  if (g->isfSampler) SDL_ReleaseGPUSampler(g->gpu, g->isfSampler);
  g->isfSampler = nullptr;
}

void releaseDeepSlots(GpuEffects* g, int slot);
SDL_Texture* sdlRun(GpuEffects* g, int slotIndex, const std::uint8_t* rgba, int w, int h,
                    const std::vector<Pass>& plan, const std::uint16_t* light = nullptr, SDL_GPUTexture* lightOnCard = nullptr,
                    const HdrLook* look = nullptr, bool toSdr = false) {
  // An HDR picture (linear light in half floats, in memory or on the card): the
  // same plan, with the kernels and the buffers that keep it.
  const bool deep = light || lightOnCard;
  if (!deep) releaseDeepSlots(g, slotIndex);
  GpuEffects::SdlSlot& slot = g->sdlSlots[deep ? deepSlot(slotIndex) : slotIndex];
  g->sdlDeep = deep;
  struct Over { GpuEffects* g; ~Over() { g->sdlDeep = false; } } over {g};
  SDL_GPUComputePipeline* const* pipes = deep ? g->deepPipes : g->pipelines;
  forgetOpticalResult(slot);
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  collectSdlPickup(g);SdlPickupTxn pickupTxn{g,slot};if(slot.pickupSlot.reserved&&!std::any_of(plan.begin(),plan.end(),[](const Pass& p){return p.pickup.owner!=0;}))releaseSdlPickup(g,slot);
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  if(slot.tapePhysicalReserved&&!std::any_of(plan.begin(),plan.end(),[](const Pass& p){return p.tapePhysical.active;}))releaseSdlTapePhysical(g,slot);
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  if(slot.rsmpsReserved&&!std::any_of(plan.begin(),plan.end(),[](const Pass& p){return p.rsmps.mode==rg::RuntimeRequest::Mode::Droste&&p.rsmps.droste.delay>0;}))releaseSdlRsmpsHistory(g,slot);
#endif
  const bool wantKept = std::any_of(plan.begin(), plan.end(), [](const Pass& p) { return p.kept != 0; });
  const bool hasMosh=std::any_of(plan.begin(),plan.end(),[](const Pass& p){return p.moshOwner!=0;});
  if (!hasMosh && wantKept && slot.moshOwner) { slot.keptValid=false; slot.moshOwner=0; slot.moshPrimed=false; }
  for (int b = 0; b < BUF_COUNT; ++b) {
    if ((b == K0 || b == K1) && !wantKept) continue;
    int bw = 0, bh = 0;
    bufSize(b, w, h, bw, bh);
    if (slot.buf[b] && slot.bw[b] == bw && slot.bh[b] == bh) continue;
    if (b == K0 || b == K1) slot.keptValid = false;
    if (slot.buf[b]) SDL_ReleaseGPUTexture(g->gpu, slot.buf[b]);
    SDL_GPUTextureCreateInfo info {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = runFormat(g);
    info.usage = readUsage(g) | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    info.width = static_cast<Uint32>(bw);
    info.height = static_cast<Uint32>(bh);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    slot.buf[b] = SDL_CreateGPUTexture(g->gpu, &info);
    if (!slot.buf[b]) return nullptr;
    slot.bw[b] = bw;
    slot.bh[b] = bh;
  }
  SDL_Texture* display = ensureDisplay(g, slot, w, h, deep);
  if (!display) return nullptr;
  auto* displayTex = static_cast<SDL_GPUTexture*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
  if (!displayTex) return nullptr;
  const std::size_t bytes = static_cast<std::size_t>(w) * h * (deep ? 8 : 4);
  if (!lightOnCard && (!slot.upload || slot.uploadBytes != bytes)) {
    if (slot.upload) SDL_ReleaseGPUTransferBuffer(g->gpu, slot.upload);
    SDL_GPUTransferBufferCreateInfo info {};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    info.size = static_cast<Uint32>(bytes);
    slot.upload = SDL_CreateGPUTransferBuffer(g->gpu, &info);
    slot.uploadBytes = slot.upload ? bytes : 0;
    if (!slot.upload) return nullptr;
  }
  if (!lightOnCard) {
    void* mapped = SDL_MapGPUTransferBuffer(g->gpu, slot.upload, true);   // cycle: the last one may be in flight
    if (!mapped) return nullptr;
    std::memcpy(mapped, deep ? static_cast<const void*>(light) : rgba, bytes);
    SDL_UnmapGPUTransferBuffer(g->gpu, slot.upload);
  }
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu);
  if (!cmd) return nullptr;
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTextureTransferInfo from {slot.upload, 0, static_cast<Uint32>(w), static_cast<Uint32>(h)};
  SDL_GPUTextureRegion to {};
  to.texture = slot.buf[deep ? ALT : CUR];
  to.w = static_cast<Uint32>(w);
  to.h = static_cast<Uint32>(h);
  to.d = 1;
  if (lightOnCard) {
    SDL_GPUTextureLocation there {}, here {};
    there.texture = lightOnCard;
    here.texture = slot.buf[ALT];
    SDL_CopyGPUTextureToTexture(copy, &there, &here, to.w, to.h, 1, false);
  } else {
    SDL_UploadToGPUTexture(copy, &from, &to, false);
  }
  // A plan's float table (Mega Ripple's water), in the same copy pass.
  bool tableReady = false;
  for (const Pass& pass : plan) {
    if (!pass.table) continue;
    if (!slot.tableTex || slot.tableW != pass.tableW || slot.tableH != pass.tableH) {
      if (slot.tableTex) SDL_ReleaseGPUTexture(g->gpu, slot.tableTex);
      SDL_GPUTextureCreateInfo info {};
      info.type = SDL_GPU_TEXTURETYPE_2D;
      info.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
      info.usage = readUsage(g);
      info.width = static_cast<Uint32>(pass.tableW);
      info.height = static_cast<Uint32>(pass.tableH);
      info.layer_count_or_depth = 1;
      info.num_levels = 1;
      slot.tableTex = SDL_CreateGPUTexture(g->gpu, &info);
      slot.tableW = slot.tableTex ? pass.tableW : 0;
      slot.tableH = slot.tableTex ? pass.tableH : 0;
      if (!slot.tableTex) break;
    }
    const std::size_t tableBytes = static_cast<std::size_t>(pass.tableW) * pass.tableH * 16;
    if (!slot.tableUpload || slot.tableUploadBytes != tableBytes) {
      if (slot.tableUpload) SDL_ReleaseGPUTransferBuffer(g->gpu, slot.tableUpload);
      SDL_GPUTransferBufferCreateInfo info {};
      info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
      info.size = static_cast<Uint32>(tableBytes);
      slot.tableUpload = SDL_CreateGPUTransferBuffer(g->gpu, &info);
      slot.tableUploadBytes = slot.tableUpload ? tableBytes : 0;
      if (!slot.tableUpload) break;
    }
    void* into = SDL_MapGPUTransferBuffer(g->gpu, slot.tableUpload, true);
    if (!into) break;
    std::memcpy(into, pass.table->data(), tableBytes);
    SDL_UnmapGPUTransferBuffer(g->gpu, slot.tableUpload);
    SDL_GPUTextureTransferInfo tfrom {slot.tableUpload, 0, static_cast<Uint32>(pass.tableW), static_cast<Uint32>(pass.tableH)};
    SDL_GPUTextureRegion tto {};
    tto.texture = slot.tableTex;
    tto.w = static_cast<Uint32>(pass.tableW);
    tto.h = static_cast<Uint32>(pass.tableH);
    tto.d = 1;
    SDL_UploadToGPUTexture(copy, &tfrom, &tto, false);
    tableReady = true;
    break;
  }
  SDL_EndGPUCopyPass(copy);
  for (const Pass& pass : plan) {
    if ((pass.table && (!tableReady || !pipes[pass.entry] || (pass.kept == 1 && !pipes[pass.init]))) ||
        (pass.moshOwner && (!pipes[pass.entry] || (pass.kept==1 && !pipes[pass.init])))) {
      SDL_CancelGPUCommandBuffer(cmd);   // nothing drawn: the caller takes the CPU path
      return nullptr;
    }
  }
  bool swapped = false;
  auto dispatch = [&](Entry entry, const Params& params, int src, int aux, int dst, int gx, int gy,
                      bool withTable = false) {
    SDL_GPUStorageTextureReadWriteBinding out {};
    out.texture = slot.buf[dst];
    out.cycle = false;
    SDL_GPUComputePass* cp = SDL_BeginGPUComputePass(cmd, &out, 1, nullptr, 0);
    SDL_BindGPUComputePipeline(cp, pipes[entry]);
    // Two samplers, exactly as before, unless the pass reads a table as well.
    const SDL_GPUTextureSamplerBinding views[3] = {{slot.buf[src], g->sampler}, {slot.buf[aux], g->sampler},
                                                   {slot.tableTex, g->sampler}};
    bindRead(g, cp, views, withTable ? 3 : 2);
    SDL_PushGPUComputeUniformData(cmd, 0, &params, sizeof(Params));
    SDL_DispatchGPUCompute(cp, static_cast<Uint32>(gx), static_cast<Uint32>(gy), 1);
    SDL_EndGPUComputePass(cp);
  };
  // An HDR picture in and out: linear light to the effects' scale, and back.
  const auto carry = [&](SDL_GPUComputePipeline* pipe, int from1, int into, const HdrLook* graded, int rolled = 0) {
    Params params;
    params.width = params.srcW = static_cast<std::uint32_t>(w);
    params.height = params.srcH = static_cast<std::uint32_t>(h);
    params.i0 = rolled;
    if (graded) gradeParams(*graded, params);
    SDL_GPUStorageTextureReadWriteBinding out {};
    out.texture = slot.buf[into];
    SDL_GPUComputePass* cp = SDL_BeginGPUComputePass(cmd, &out, 1, nullptr, 0);
    SDL_BindGPUComputePipeline(cp, pipe);
    const SDL_GPUTextureSamplerBinding views[2] = {{slot.buf[from1], g->sampler}, {slot.buf[from1], g->sampler}};
    bindRead(g, cp, views, 2);
    SDL_PushGPUComputeUniformData(cmd, 0, &params, sizeof(Params));
    SDL_DispatchGPUCompute(cp, static_cast<Uint32>((w + 7) / 8), static_cast<Uint32>((h + 7) / 8), 1);
    SDL_EndGPUComputePass(cp);
  };
  // Nothing to do to it: its own bits (Diver, as the Direct3D run).
  const bool asItIs = deep && !toSdr && plan.empty() && (!look || !look->active());
  if (asItIs) swapped = true;
  if (deep && !asItIs) {
    carry(g->deepInPipe, ALT, CUR, nullptr, toSdr ? 1 : 0);
    if (look && look->active()) {
      carry(g->deepGradePipe, CUR, ALT, look);
      swapped = true;
    }
  }
  for (const Pass& pass : plan) {
    const int gx = pass.groupsX > 0 ? pass.groupsX : (pass.w + 7) / 8;
    const int gy = pass.groupsY > 0 ? pass.groupsY : (pass.h + 7) / 8;
    const int cur = physical(CUR, swapped);
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
    if(pass.pickup.owner){if(!pickupTxn.encode(cmd,cur,physical(ALT,swapped),pass.pickup)){SDL_CancelGPUCommandBuffer(cmd);return nullptr;}swapped=!swapped;continue;}
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
    if(pass.tapePhysical.active){
      if(!executeSdlTapePhysical(g,slot,cmd,w,h,cur,physical(ALT,swapped),pass.tapePhysical)){SDL_CancelGPUCommandBuffer(cmd);return nullptr;}
      swapped=!swapped;continue;
    }
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
    if(pass.rsmps.mode!=rg::RuntimeRequest::Mode::None){
      if(!executeSdlRsmps(g,slot,cmd,w,h,cur,physical(ALT,swapped),pass.rsmps)){
        slot.rsmpsCursor={};SDL_CancelGPUCommandBuffer(cmd);return nullptr;
      }
      swapped=!swapped;continue;
    }
#endif
    // MELT'S KEPT PICTURE (Pass::kept). Seeded when it is new, or the cue
    // changed (the frame went back, or jumped), or its size or direction did;
    // held on the same frame (a paused cue, a second output); otherwise one
    // step from one kept buffer into the other, which then becomes current.
    if (pass.kept == 1) {
      const std::uint32_t frame = pass.params.frame;
      const bool mosh=pass.moshOwner!=0;
      const bool fresh = !slot.keptValid || slot.keptKey != pass.keptKey || frame < slot.keptFrame ||
                         frame > slot.keptFrame + 120 || (mosh && (slot.moshOwner!=pass.moshOwner || pass.moshReset));
      if (fresh) {
        dispatch(pass.init, pass.params, cur, cur, slot.keptCur, gx, gy, pass.table != nullptr);
        slot.keptValid = true;
        slot.keptKey = pass.keptKey;
        if(mosh) { slot.moshOwner=pass.moshOwner; slot.moshPrimed=false; }
        if (!pass.stepAfterInit) {
          slot.keptFrame = frame;
          continue;
        }
      } else if (frame == slot.keptFrame) {
        continue;
      }
      const int next = slot.keptCur == K0 ? K1 : K0;
      dispatch(pass.entry, pass.params, cur, slot.keptCur, next, gx, gy, pass.table != nullptr);
      slot.keptCur = next;
      slot.keptFrame = frame;
      if(mosh) slot.moshPrimed=true;
      continue;
    }
    const int aux = pass.kept == 2 ? slot.keptCur : physical(pass.aux, swapped);
    if (pass.entry==E_MOSH_SHOW) {
      Params showParams=pass.params;
      showParams.f14=slot.moshPrimed ? 1.0f : 0.0f;
      dispatch(pass.entry,showParams,physical(pass.src,swapped),aux,physical(pass.dst,swapped),gx,gy,false);
    } else dispatch(pass.entry,pass.params,physical(pass.src,swapped),aux,physical(pass.dst,swapped),gx,gy,
                    pass.table != nullptr);
    if (pass.dst == ALT) swapped = !swapped;
  }
  if (deep && !asItIs) {
    carry(g->deepOutPipe, physical(CUR, swapped), physical(ALT, swapped), nullptr);
    swapped = !swapped;
  }
  copy = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTextureLocation src {};
  src.texture = slot.buf[physical(CUR, swapped)];
  SDL_GPUTextureLocation dst {};
  dst.texture = displayTex;
  SDL_CopyGPUTextureToTexture(copy, &src, &dst, static_cast<Uint32>(w), static_cast<Uint32>(h), 1, false);
  SDL_EndGPUCopyPass(copy);
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  if(!pickupTxn.submit(cmd)) {
#else
  if (!SDL_SubmitGPUCommandBuffer(cmd)) {
#endif
    if (hasMosh) { slot.keptValid=false; slot.moshPrimed=false; slot.moshOwner=0; }
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
    slot.rsmpsCursor={}; // queued history copy never committed
#endif
    return nullptr;
  }
  return display;
}

bool sdlRead(GpuEffects* g, int slotIndex, std::vector<std::uint8_t>& rgba, int& w, int& h) {
  auto it = g->sdlSlots.find(slotIndex);
  if (it == g->sdlSlots.end() || !it->second.display) return false;
  auto& slot = it->second;
  w = slot.w;
  h = slot.h;
  auto* displayTex = static_cast<SDL_GPUTexture*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(slot.display), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
  if (!displayTex) return false;
  const Uint32 bytes = static_cast<Uint32>(w * h * 4);
  SDL_GPUTransferBufferCreateInfo info {};
  info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  info.size = bytes;
  SDL_GPUTransferBuffer* down = SDL_CreateGPUTransferBuffer(g->gpu, &info);
  if (!down) return false;
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu);
  bool ok = cmd != nullptr;
  if (ok) {
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion region {};
    region.texture = displayTex;
    region.w = static_cast<Uint32>(w);
    region.h = static_cast<Uint32>(h);
    region.d = 1;
    SDL_GPUTextureTransferInfo to {down, 0, static_cast<Uint32>(w), static_cast<Uint32>(h)};
    SDL_DownloadFromGPUTexture(copy, &region, &to);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    ok = fence != nullptr;
    if (ok) {
      SDL_WaitForGPUFences(g->gpu, true, &fence, 1);
      SDL_ReleaseGPUFence(g->gpu, fence);
      if (void* mapped = SDL_MapGPUTransferBuffer(g->gpu, down, false)) {
        rgba.assign(static_cast<const std::uint8_t*>(mapped), static_cast<const std::uint8_t*>(mapped) + bytes);
        SDL_UnmapGPUTransferBuffer(g->gpu, down);
      } else {
        ok = false;
      }
    }
  }
  SDL_ReleaseGPUTransferBuffer(g->gpu, down);
  return ok;
}
}  // namespace
#endif

// ---------------------------------------------------------------------------
#if SDL_VERSION_ATLEAST(3, 4, 0)
namespace {
GpuEffects::IsfSdlProgram& sdlIsfPipeline(GpuEffects* g, const isf::Shader& sh);
}
#endif
static GpuEffects* buildGpuEffects(SDL_Renderer* renderer, const std::atomic<bool>* abandoned) {
  if (!renderer || cpuForced()) return nullptr;
  const auto from = std::chrono::steady_clock::now();
  auto* g = new GpuEffects();
  g->renderer = renderer;
  g->abandoned = abandoned;
  bool ok = false;
#ifdef _WIN32
  ok = d3d11Create(g);
  if (!ok) d3d11Destroy(g);
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (!ok) {
    ok = sdlCreate(g);
    if (!ok) sdlDestroy(g);
  }
#endif
  if (!ok) {
    delete g;
    return nullptr;
  }
#if SDL_VERSION_ATLEAST(3, 4, 0)
  // An immutable generator's pipeline belongs with device initialization,
  // rather than the first TAKE. Failure parks only Optical Laboratory.
  if (g->gpu) {
    deckboy::optical::warmGpuShader();
    if (const auto optical = deckboy::optical::readyGpuShader()) sdlIsfPipeline(g, *optical);
  }
#endif
  g->abandoned = nullptr;
  std::cerr << "gpu-effects: on " << g->backend << ", made in "
            << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - from).count()
            << " ms" << (abandoned ? " in the background" : "") << std::endl;
  return g;
}

GpuEffects* createGpuEffects(SDL_Renderer* renderer) { return buildGpuEffects(renderer, nullptr); }

// SDL_GPU (Metal, Vulkan, Direct3D 12) builds some seventy compute pipelines
// for a device, and Metal compiles its kernels from source to do it. That was
// one frame of the main loop, as Direct3D 11's experiments were. SDL_GPU makes
// pipelines on any thread, so a live output's are made on a worker and the
// output draws on the processor until they are there.
struct GpuEffectsBuild {
  std::thread worker;
  std::atomic<bool> abandoned {false};
  std::atomic<bool> done {false};
  GpuEffects* made = nullptr;
};

GpuEffectsBuild* startGpuEffects(SDL_Renderer* renderer) {
  if (!renderer || cpuForced() || !gBuildInBackground.load(std::memory_order_relaxed)) return nullptr;
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (!SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, nullptr)) {
    return nullptr;   // Direct3D 11: only its compiles are slow, and those have a worker of their own
  }
  auto* build = new GpuEffectsBuild();
  try {
    build->worker = std::thread([build, renderer] {
      deckboyReleaseSdlStateAtThreadExit();
      SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);   // the show's own frames come first
      build->made = buildGpuEffects(renderer, &build->abandoned);
      build->done.store(true, std::memory_order_release);
    });
  } catch (const std::system_error&) {
    delete build;
    return nullptr;   // no thread to be had: made in place, as before
  }
  return build;
#else
  return nullptr;
#endif
}

bool finishGpuEffects(GpuEffectsBuild*& build, GpuEffects*& made) {
  if (!build || !build->done.load(std::memory_order_acquire)) return false;
  build->worker.join();
  made = build->made;
  delete build;
  build = nullptr;
  return true;
}

void abandonGpuEffects(GpuEffectsBuild*& build) {
  if (!build) return;
  build->abandoned.store(true, std::memory_order_relaxed);
  build->worker.join();   // the pipeline in hand, at most: its device is about to go
  destroyGpuEffects(build->made);
  delete build;
  build = nullptr;
}

void destroyGpuEffects(GpuEffects* g) {
  if (!g) return;
  for (auto& [slot, t] : g->trackerTargets) {
    if (t) SDL_DestroyTexture(t);
  }
  g->trackerTargets.clear();
  for (auto& [slot, t] : g->trackerTiles) {
    if (t) SDL_DestroyTexture(t);
  }
  g->trackerTiles.clear();
  for (auto& [key, f] : g->trackerFrames) {
    if (f.texture) SDL_DestroyTexture(f.texture);
  }
  g->trackerFrames.clear();
#ifdef _WIN32
  d3d11Destroy(g);
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  sdlDestroy(g);
#endif
  delete g;
}

std::string gpuEffectsBackend(const GpuEffects* g) { return g ? g->backend : std::string(); }

// Read-only cached snapshot from the render thread; no D3D11 calls on STATUS.
// Samples are mixed pass spans (not an entire output or a GPU occupancy
// percentage), so expose coverage and counts explicitly.
std::string gpuEffectsPassTimingStatus(const GpuEffects* g) {
  if (!deckboy::budget::telemetryEnabled()) return {};
  if (!g) return " gpu_pass_timing=unavailable";
#ifdef _WIN32
  if (g->backend == "direct3d11" && g->device && g->context) {
    const auto snapshot = g->passTiming.cachedSnapshot();
    std::string text = " gpu_pass_timing=partial gpu_pass_samples=" + std::to_string(snapshot.accepted) +
      " gpu_pass_dropped=" + std::to_string(snapshot.dropped) +
      " gpu_pass_invalid=" + std::to_string(snapshot.invalid);
    const char* names[] = {"effects", "source", "transition"};
    for (std::size_t i = 0; i < snapshot.passes.size(); ++i) {
      const auto& p = snapshot.passes[i];
      const std::string key = std::string(" gpu_") + names[i];
      text += key + "_span_samples=" + std::to_string(p.ms.samples);
      if (p.ms.samples != 0) {
        text += key + "_span_p95_ms=" + std::to_string(p.ms.p95Ms) +
                key + "_span_p99_ms=" + std::to_string(p.ms.p99Ms);
      }
    }
    return text;
  }
#endif
  return " gpu_pass_timing=unsupported";
}

SDL_Texture* runGpuEffects(GpuEffects* g, int slot, const std::uint8_t* rgba, int w, int h,
                           const std::vector<fx::CueEffect>& stack, const fx::CueEffectContext& ctx) {
  if (!g || !rgba || w < 2 || h < 2) return nullptr;
  releaseGpuLiquidSource(g,slot);
  dropTrackerSlot(g, slot);   // this slot's picture is no longer the tracker's
  dropIsfSlot(g, slot);
  // A SEE-THROUGH PICTURE'S BLUR OR GLOW runs on the CPU (applyCueEffectStack
  // carries its alpha; the card's kernels work on the colour alone), so every
  // card and every system draws it the same. An opaque one stays here.
  for (const fx::CueEffect& e : stack) {
    if ((e.kind == fx::CueEffectKind::Blur || e.kind == fx::CueEffectKind::Glow) && !e.bypassed && e.amount > 0.0005f) {
      if (fx::detail::hasSeeThrough(rgba, static_cast<std::size_t>(w) * static_cast<std::size_t>(h))) return nullptr;
      break;
    }
  }
  bool ok = false;
  if (!familiesOnDevice(g, stack)) return nullptr;
  const std::vector<Pass> plan = makePlan(stack, w, h, ctx, ok, g->moshExperimentAvailable, g->rsmpsAvailable, g->tapePhysicalAvailable,g->pickupAvailable);
  if (!ok) return nullptr;
#ifdef _WIN32
  if (g->device) return d3d11Run(g, slot, rgba, w, h, plan);
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g->gpu) return sdlRun(g, slot, rgba, w, h, plan);
#endif
  return nullptr;
}

bool gpuEffectsTakeNv12(const GpuEffects* g) {
#ifdef _WIN32
  return g && g->device != nullptr;
#else
  (void) g;
  return false;
#endif
}

SDL_Texture* runGpuEffectsNv12(GpuEffects* g, int slot, SDL_Texture* nv12, int srcW, int srcH, int shrink,
                               unsigned colorspace, const std::vector<fx::CueEffect>& stack,
                               const fx::CueEffectContext& ctx) {
  if (!gpuEffectsTakeNv12(g) || !nv12 || srcW < 4 || srcH < 4) return nullptr;
  releaseGpuLiquidSource(g,slot);
  dropTrackerSlot(g, slot);   // this slot's picture is no longer the tracker's
  dropIsfSlot(g, slot);
#ifdef _WIN32
  shrink = std::clamp(shrink, 1, 8);
  const int w = std::max(2, srcW / shrink);
  const int h = std::max(2, srcH / shrink);
  auto* texture = static_cast<ID3D11Texture2D*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(nv12), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
  if (!texture) return nullptr;
  bool ok = false;
  fx::CueEffectContext sized = ctx;
  sized.width = w;
  sized.height = h;
  if (!familiesOnDevice(g, stack)) return nullptr;
  const std::vector<Pass> plan = makePlan(stack, w, h, sized, ok, g->moshExperimentAvailable, g->rsmpsAvailable, g->tapePhysicalAvailable,g->pickupAvailable);
  if (!ok) return nullptr;
  Params in;
  in.width = static_cast<std::uint32_t>(w);
  in.height = static_cast<std::uint32_t>(h);
  in.srcW = static_cast<std::uint32_t>(srcW);
  in.srcH = static_cast<std::uint32_t>(srcH);
  in.i0 = shrink;
  nv12Constants(colorspace, srcW, in);
  return d3d11Run(g, slot, nullptr, w, h, plan, texture, &in);
#else
  (void) slot; (void) shrink; (void) colorspace; (void) stack; (void) ctx;
  return nullptr;
#endif
}

SDL_Texture* runGpuEffectsDrawn(GpuEffects* g, int slot, SDL_Texture* picture, int w, int h,
                                const std::vector<fx::CueEffect>& stack, const fx::CueEffectContext& ctx) {
  if (!gpuEffectsTakeNv12(g) || !picture || w < 2 || h < 2) return nullptr;
  releaseGpuLiquidSource(g,slot);
  dropTrackerSlot(g, slot);
  dropIsfSlot(g, slot);
#ifdef _WIN32
  auto* texture = static_cast<ID3D11Texture2D*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(picture), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
  if (!texture) return nullptr;
  D3D11_TEXTURE2D_DESC desc {};
  texture->GetDesc(&desc);
  // CopyResource takes it only at this size and in this family of formats.
  if (desc.Width != static_cast<UINT>(w) || desc.Height != static_cast<UINT>(h) ||
      (desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM && desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)) return nullptr;
  bool ok = false;
  fx::CueEffectContext sized = ctx;
  sized.width = w;
  sized.height = h;
  if (!familiesOnDevice(g, stack)) return nullptr;
  const std::vector<Pass> plan = makePlan(stack, w, h, sized, ok, g->moshExperimentAvailable, g->rsmpsAvailable, g->tapePhysicalAvailable,g->pickupAvailable);
  if (!ok) return nullptr;
  return d3d11Run(g, slot, nullptr, w, h, plan, nullptr, nullptr, texture);
#else
  (void) slot; (void) stack; (void) ctx;
  return nullptr;
#endif
}

bool gpuEffectsHdrSupportStackFor(GpuEffects* g, const std::vector<fx::CueEffect>& stack) {
#ifdef _WIN32
  std::vector<HdrPart> parts;
  if (!g || !g->device || !hdrParts(stack, parts)) return false;
  return std::all_of(parts.begin(), parts.end(), [&](const HdrPart& part) {
    return !part.card || gpuEffectsSupportStackFor(g, part.stack);
  });
#else
  std::vector<HdrPart> parts;
  if (!gpuEffectsTakeLight(g) || !hdrParts(stack, parts)) return false;
  return std::all_of(parts.begin(), parts.end(), [&](const HdrPart& part) {
    return !part.card || gpuEffectsSupportStackFor(g, part.stack);
  });
#endif
}
bool gpuEffectsTakeLight([[maybe_unused]] const GpuEffects* g) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
  return g && g->gpu && g->deepPipesReady;
#else
  return false;
#endif
}
const char* gpuEffectsNoLight([[maybe_unused]] const GpuEffects* g) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g && g->gpu && !g->deepPipesProblem.empty()) return g->deepPipesProblem.c_str();
#endif
  return "";
}
bool gpuEffectsHdrBeginOnProcessor(const std::vector<fx::CueEffect>& stack, const HdrLook& look) {
  const auto first = std::find_if(stack.begin(), stack.end(), [](const fx::CueEffect& e) {
    return e.kind != CueEffectKind::None && !e.bypassed && e.amount > 0.0005f;
  });
  return !look.active() && first != stack.end() && deckboy::deepfx::draws(first->kind);
}
bool gpuEffectsHdrOnProcessor(const std::vector<fx::CueEffect>& stack) {
  return std::any_of(stack.begin(), stack.end(), [](const fx::CueEffect& e) {
    return !e.bypassed && e.amount > 0.0005f && deckboy::deepfx::draws(e.kind);
  });
}

#ifdef _WIN32
namespace {
ID3D11Texture2D* d3dTextureOf(SDL_Texture* t) {
  return t ? static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(SDL_GetTextureProperties(t),
                                                                  SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr))
           : nullptr;
}
// A half-float picture on the card into deep bytes. Waits for the card.
bool d3d11ReadDeep(GpuEffects* g, int slotIndex, ID3D11Texture2D* from, int w, int h, std::vector<float>& deep) {
  if (!from) return false;
  D3DSlot& slot = g->d3dSlots[slotIndex];
  D3D11_TEXTURE2D_DESC desc {};
  from->GetDesc(&desc);
  if (slot.staging) {
    D3D11_TEXTURE2D_DESC have {};
    slot.staging->GetDesc(&have);
    if (have.Width != desc.Width || have.Height != desc.Height || have.Format != desc.Format) releaseCom(slot.staging);
  }
  if (!slot.staging) {
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    if (FAILED(g->device->CreateTexture2D(&desc, nullptr, &slot.staging))) return false;
  }
  SDL_FlushRenderer(g->renderer);
  g->context->CopyResource(slot.staging, from);
  D3D11_MAPPED_SUBRESOURCE mapped {};
  if (FAILED(g->context->Map(slot.staging, 0, D3D11_MAP_READ, 0, &mapped))) return false;
  deckboy::deepfx::fromLight(static_cast<const std::uint16_t*>(mapped.pData), w, h, mapped.RowPitch / 2, deep);
  g->context->Unmap(slot.staging, 0);
  return true;
}
// Deep bytes onto the card, as `slot`'s picture and its last result.
SDL_Texture* d3d11PutDeep(GpuEffects* g, int slotIndex, int w, int h, const std::vector<float>& deep) {
  D3DSlot& slot = g->d3dSlots[slotIndex];
  if (!makeBuf(g->device, slot.buf[CUR], w, h, DXGI_FORMAT_R16G16B16A16_FLOAT)) return nullptr;
  SDL_Texture* const display = ensureDisplay(g, slot, w, h, true);
  slot.displayTex = d3dTextureOf(display);
  if (!slot.displayTex) return nullptr;
  deckboy::deepfx::toLight(deep, g->deepHalves);
  SDL_FlushRenderer(g->renderer);
  g->context->UpdateSubresource(slot.buf[CUR].tex, 0, nullptr, g->deepHalves.data(), static_cast<UINT>(w * 8), 0);
  g->context->CopyResource(slot.displayTex, slot.buf[CUR].tex);
  slot.result = CUR;
  return display;
}
void releaseHdrPartsFrom(GpuEffects* g, int slot, std::size_t from) {
  if (slot >= kPartStep) return;
  for (std::size_t i = from; i < static_cast<std::size_t>(kMostParts); ++i) {
    if (g->d3dSlots.count(partSlot(slot, i))) releaseGpuEffectsSlot(g, partSlot(slot, i));
  }
}
}  // namespace
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
#include "engine/gpu_effects_deep_sdl.ipp"
#else
SDL_Texture* putGpuLight(GpuEffects*, int, const std::uint16_t*, int, int, std::uint64_t) { return nullptr; }
SDL_Texture* putGpuLightOfBytes(GpuEffects*, int, SDL_Texture*, const std::uint8_t*, int, int, std::uint64_t) { return nullptr; }
#endif

SDL_Texture* runGpuEffectsHdr(GpuEffects* g, int slot, SDL_Texture* picture, int w, int h, bool toSdr,
                              const std::vector<fx::CueEffect>& stack, const fx::CueEffectContext& ctx,
                              const HdrLook& look, std::string* whyNot, const std::uint16_t* inMemory) {
  std::string why;
  SDL_Texture* made = nullptr;
#ifdef _WIN32
  ID3D11Texture2D* const texture = gpuEffectsTakeNv12(g) ? d3dTextureOf(picture) : nullptr;
  D3D11_TEXTURE2D_DESC desc {};
  if (texture) texture->GetDesc(&desc);
  const bool onCard = texture && desc.Width == static_cast<UINT>(w) && desc.Height == static_cast<UINT>(h) &&
                      desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT;
  std::vector<HdrPart> parts;
  const bool possible = hdrParts(stack, parts);
  // The tone map, the grade and the key are the card's, and come first.
  if (toSdr || look.active() || parts.empty()) {
    if (parts.empty() || !parts.front().card) {
      HdrPart first {true, stack};
      for (auto& e : first.stack) e.bypassed = true;
      parts.insert(parts.begin(), std::move(first));
    }
  }
  const bool anyCard = std::any_of(parts.begin(), parts.end(), [](const HdrPart& p) { return p.card; });
  if (w < 2 || h < 2 || !gpuEffectsTakeNv12(g) || (!onCard && !(inMemory && !parts.front().card))) {
    why = "there is no high-precision picture to work on";
  } else if (!possible || parts.size() > static_cast<std::size_t>(kMostParts)) {
    why = "this card can't take one of them";
  } else if (!familiesOnDevice(g, stack)) {
    why = "Flow Mosh is still being made ready";
  } else if (!anyCard || attachD3dDeep(g, stack, why)) {
    releaseGpuLiquidSource(g, slot);
    dropTrackerSlot(g, slot);
    dropIsfSlot(g, slot);
    fx::CueEffectContext sized = ctx;
    sized.width = w;
    sized.height = h;
    releaseHdrPartsFrom(g, slot, parts.size() - 1);   // what a longer stack used
    SDL_Texture* at = picture;       // the picture so far: on the card, or
    bool here = false;               // in g->deepPixels
    for (std::size_t i = 0; i < parts.size() && why.empty(); ++i) {
      const HdrPart& part = parts[i];
      const int into = i + 1 == parts.size() ? slot : partSlot(slot, i);
      if (part.card) {
        if (here) at = d3d11PutDeep(g, into, w, h, g->deepPixels);
        here = false;
        bool ok = false;
        const std::vector<Pass> plan = makePlan(part.stack, w, h, sized, ok, g->moshExperimentAvailable, g->rsmpsAvailable,
                                                g->tapePhysicalAvailable, g->pickupAvailable, true);
        const HdrLook plain;
        if (ok && at) at = d3d11Run(g, into, nullptr, w, h, plan, nullptr, nullptr, nullptr, true, d3dTextureOf(at),
                                    i == 0 && toSdr, i == 0 ? &look : &plain);
        if (!ok || !at) why = ok ? "a pass of theirs would not run on this card" : "the card can't take these effects together";
        continue;
      }
      if (!here) {
        if (i == 0 && inMemory) {
          deckboy::deepfx::fromLight(inMemory, w, h, static_cast<std::size_t>(w) * 4, g->deepPixels);
        } else if (!d3d11ReadDeep(g, into, d3dTextureOf(at), w, h, g->deepPixels)) {
          why = "the picture would not come back from the card";
          break;
        }
        here = true;
      }
      for (std::size_t k = 0; k < part.stack.size(); ++k) {
        if (part.stack[k].bypassed) continue;
        deckboy::deepfx::apply(g->deepPixels, part.stack[k], sized,
                               ctx.effectState && k < ctx.effectState->size() ? &(*ctx.effectState)[k] : nullptr);
      }
    }
    if (why.empty()) made = here ? d3d11PutDeep(g, slot, w, h, g->deepPixels) : at;
    if (!made && why.empty()) why = "this card won't take the picture back";
  }
#elif SDL_VERSION_ATLEAST(3, 4, 0)
  made = sdlEffectsHdr(g, slot, picture, w, h, toSdr, stack, ctx, look, inMemory, why);
#else
  (void) g; (void) slot; (void) picture; (void) w; (void) h; (void) toSdr; (void) stack; (void) ctx; (void) look; (void) inMemory;
  why = "this build has no high-precision shaders";
#endif
  if (whyNot) *whyNot = why;
  return made;
}

// The decoder's frame (NV12 or 10-bit P010) through the VIDEO PROCESSOR: the
// fixed-function block players use to show it, which reads the decode surface
// in place -- an input view on the array slice, no copy -- and converts it to
// RGB with the frame's own matrix and range, scaled to the size the effects
// run at. (A shader view on a P010 texture crashed inside the NVIDIA driver,
// 2026-11-12; this is the path the driver is built for.)
#ifdef _WIN32
namespace {
DXGI_COLOR_SPACE_TYPE vpInputColorSpace(unsigned colorspace, int width) {
  const SDL_Colorspace cs = static_cast<SDL_Colorspace>(colorspace);
  const bool full = SDL_COLORSPACERANGE(cs) == SDL_COLOR_RANGE_FULL;
  switch (SDL_COLORSPACEMATRIX(cs)) {
    case SDL_MATRIX_COEFFICIENTS_BT601:
    case SDL_MATRIX_COEFFICIENTS_BT470BG:
      return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601;
    case SDL_MATRIX_COEFFICIENTS_BT2020_NCL:
      return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P2020;
    case SDL_MATRIX_COEFFICIENTS_BT709:
      return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
    default:
      if (width < 1280) {
        return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601;
      }
      return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
  }
}

// ---------------------------------------------------------------------------
// LIVE UPSCALE: the graphics card's own video super resolution, asked for on a
// Direct3D 11 video processor through each maker's published extension (the
// ones web browsers use). NVIDIA: RTX Video Super Resolution (RTX 20 series
// and later; the NVIDIA app's System > Video > Video Super Resolution must be
// on). Intel: its video super resolution (Xe graphics and later). A driver can
// accept the request and still do nothing, so liveUpscaleProbe scales a test
// picture with it off and on and says whether the picture changed.
const GUID kNvidiaPpeGuid = {0xd43ce1b3, 0x1f4b, 0x48ac, {0xba, 0xee, 0xc3, 0xc2, 0x53, 0x75, 0xe6, 0xf7}};
const GUID kIntelVpeGuid = {0xedd1d4b9, 0x8659, 0x4cbc, {0xa4, 0xd6, 0x98, 0x31, 0xa2, 0x16, 0x3a, 0xc3}};

int superResEngineFor(ID3D11Device* device, std::string* adapterName = nullptr) {
  IDXGIDevice* dxgi = nullptr;
  IDXGIAdapter* adapter = nullptr;
  DXGI_ADAPTER_DESC desc {};
  int engine = static_cast<int>(LiveUpscaleEngine::None);
  if (device && SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi))) &&
      SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&desc))) {
    if (desc.VendorId == 0x10de) engine = static_cast<int>(LiveUpscaleEngine::Nvidia);
    if (desc.VendorId == 0x8086) engine = static_cast<int>(LiveUpscaleEngine::Intel);
    if (adapterName) {
      char name[256] = {};
      WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name) - 1, nullptr, nullptr);
      *adapterName = name;
    }
  }
  releaseCom(adapter);
  releaseCom(dxgi);
  return engine;
}

bool askSuperResolution(ID3D11VideoContext* videoContext, ID3D11VideoProcessor* vp, int engine) {
  if (engine == static_cast<int>(LiveUpscaleEngine::Nvidia)) {
    struct {
      UINT version;   // 1
      UINT method;    // 2: super resolution
      UINT enable;
    } ext {1, 2, 1};
    return SUCCEEDED(videoContext->VideoProcessorSetStreamExtension(vp, 0, &kNvidiaPpeGuid, sizeof(ext), &ext));
  }
  if (engine == static_cast<int>(LiveUpscaleEngine::Intel)) {
    struct {
      UINT function;
      void* param;
    } ext {};
    UINT version = 3;           // the interface version
    UINT mode = 1;              // pre-processing
    UINT scaling = 2;           // super resolution
    ext = {0x01, &version};
    if (FAILED(videoContext->VideoProcessorSetOutputExtension(vp, &kIntelVpeGuid, sizeof(ext), &ext))) return false;
    ext = {0x20, &mode};
    if (FAILED(videoContext->VideoProcessorSetOutputExtension(vp, &kIntelVpeGuid, sizeof(ext), &ext))) return false;
    ext = {0x37, &scaling};
    return SUCCEEDED(videoContext->VideoProcessorSetStreamExtension(vp, 0, &kIntelVpeGuid, sizeof(ext), &ext));
  }
  return false;
}

// Converts slice `subresource` of `source` into slot.vpOut (w x h, RGBA8).
bool videoProcessOn(ID3D11Device* device, ID3D11DeviceContext* context, D3DSlot& slot, ID3D11Texture2D* source, int subresource, DXGI_FORMAT format,
                  int cw, int ch, int w, int h, unsigned colorspace, int superRes = 0) {
  ID3D11VideoDevice* videoDevice = nullptr;
  ID3D11VideoContext* videoContext = nullptr;
  if (FAILED(device->QueryInterface(__uuidof(ID3D11VideoDevice), reinterpret_cast<void**>(&videoDevice))) ||
      FAILED(context->QueryInterface(__uuidof(ID3D11VideoContext), reinterpret_cast<void**>(&videoContext)))) {
    releaseCom(videoDevice);
    return false;
  }
  bool ok = true;
  if (!slot.vp || slot.vpInW != cw || slot.vpInH != ch || slot.vpOutW != w || slot.vpOutH != h ||
      slot.vpInFormat != format || slot.vpSuperRes != superRes) {
    releaseVp(slot);
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC content {};
    content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    content.InputFrameRate = {30, 1};
    content.InputWidth = static_cast<UINT>(cw);
    content.InputHeight = static_cast<UINT>(ch);
    content.OutputFrameRate = {30, 1};
    content.OutputWidth = static_cast<UINT>(w);
    content.OutputHeight = static_cast<UINT>(h);
    content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
    UINT inSupport = 0, outSupport = 0;
    ok = SUCCEEDED(videoDevice->CreateVideoProcessorEnumerator(&content, &slot.vpEnum)) &&
         SUCCEEDED(slot.vpEnum->CheckVideoProcessorFormat(format, &inSupport)) &&
         (inSupport & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT) &&
         SUCCEEDED(slot.vpEnum->CheckVideoProcessorFormat(DXGI_FORMAT_R8G8B8A8_UNORM, &outSupport)) &&
         (outSupport & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT) &&
         SUCCEEDED(videoDevice->CreateVideoProcessor(slot.vpEnum, 0, &slot.vp));
    if (ok) {
      D3D11_TEXTURE2D_DESC out {};
      out.Width = static_cast<UINT>(w);
      out.Height = static_cast<UINT>(h);
      out.MipLevels = 1;
      out.ArraySize = 1;
      out.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      out.SampleDesc.Count = 1;
      out.Usage = D3D11_USAGE_DEFAULT;
      out.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
      D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC outView {};
      outView.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
      ok = SUCCEEDED(device->CreateTexture2D(&out, nullptr, &slot.vpOut)) &&
           SUCCEEDED(videoDevice->CreateVideoProcessorOutputView(slot.vpOut, slot.vpEnum, &outView, &slot.vpOutView));
    }
    if (ok) {
      slot.vpInW = cw;
      slot.vpInH = ch;
      slot.vpOutW = w;
      slot.vpOutH = h;
      slot.vpInFormat = format;
      const RECT sourceRect {0, 0, cw, ch};   // the decode surface is padded (2176 rows for 2160)
      const RECT destRect {0, 0, w, h};
      videoContext->VideoProcessorSetStreamFrameFormat(slot.vp, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
      videoContext->VideoProcessorSetStreamAutoProcessingMode(slot.vp, 0, FALSE);
      videoContext->VideoProcessorSetStreamSourceRect(slot.vp, 0, TRUE, &sourceRect);
      videoContext->VideoProcessorSetStreamDestRect(slot.vp, 0, TRUE, &destRect);
      videoContext->VideoProcessorSetOutputTargetRect(slot.vp, TRUE, &destRect);
      // The card's own upscaler: asked for once, on a processor of its own.
      if (superRes != 0 && !askSuperResolution(videoContext, slot.vp, superRes)) ok = false;
      slot.vpSuperRes = superRes;
    }
    if (!ok) releaseVp(slot);
  }
  if (ok && slot.vpColorspace != colorspace) {
    ID3D11VideoContext1* videoContext1 = nullptr;
    if (SUCCEEDED(videoContext->QueryInterface(__uuidof(ID3D11VideoContext1), reinterpret_cast<void**>(&videoContext1)))) {
      videoContext1->VideoProcessorSetStreamColorSpace1(slot.vp, 0, vpInputColorSpace(colorspace, cw));
      videoContext1->VideoProcessorSetOutputColorSpace1(slot.vp, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
      videoContext1->Release();
    } else {
      const SDL_Colorspace cs = static_cast<SDL_Colorspace>(colorspace);
      D3D11_VIDEO_PROCESSOR_COLOR_SPACE in {};
      in.YCbCr_Matrix = SDL_COLORSPACEMATRIX(cs) == SDL_MATRIX_COEFFICIENTS_BT601 ? 0 : 1;
      in.Nominal_Range = SDL_COLORSPACERANGE(cs) == SDL_COLOR_RANGE_FULL ? D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255
                                                                         : D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
      videoContext->VideoProcessorSetStreamColorSpace(slot.vp, 0, &in);
      D3D11_VIDEO_PROCESSOR_COLOR_SPACE out {};
      out.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
      videoContext->VideoProcessorSetOutputColorSpace(slot.vp, &out);
    }
    slot.vpColorspace = colorspace;
  }
  ID3D11VideoProcessorInputView* inView = nullptr;
  if (ok) {
    if (slot.vpSource != source || slot.vpInViews.size() > 128) {
      for (auto& [slice, view] : slot.vpInViews) {
        (void) slice;
        releaseCom(view);
      }
      slot.vpInViews.clear();
      slot.vpSource = source;
    }
    auto found = slot.vpInViews.find(subresource);
    if (found != slot.vpInViews.end()) {
      inView = found->second;
    } else {
      D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC inDesc {};
      inDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
      inDesc.Texture2D.ArraySlice = static_cast<UINT>(subresource);
      if (SUCCEEDED(videoDevice->CreateVideoProcessorInputView(source, slot.vpEnum, &inDesc, &inView))) {
        slot.vpInViews[subresource] = inView;
      } else {
        ok = false;
      }
    }
  }
  if (ok) {
    D3D11_VIDEO_PROCESSOR_STREAM stream {};
    stream.Enable = TRUE;
    stream.pInputSurface = inView;
    ok = SUCCEEDED(videoContext->VideoProcessorBlt(slot.vp, slot.vpOutView, 0, 1, &stream));
  }
  releaseCom(videoContext);
  releaseCom(videoDevice);
  return ok;
}

bool videoProcess(GpuEffects* g, D3DSlot& slot, ID3D11Texture2D* source, int subresource, DXGI_FORMAT format,
                  int cw, int ch, int w, int h, unsigned colorspace, int superRes = 0) {
  const SharedPictureRead key(source);   // the decoder's picture, when it is shared with its device
  return key && videoProcessOn(g->device, g->context, slot, source, subresource, format, cw, ch, w, h, colorspace, superRes);
}
}  // namespace
#endif

SDL_Texture* runGpuEffectsDecoded(GpuEffects* g, int slot, void* texture2D, int subresource, int srcW, int srcH,
                                  int shrink, unsigned colorspace, const std::vector<fx::CueEffect>& stack,
                                  const fx::CueEffectContext& ctx) {
  if (!gpuEffectsTakeNv12(g) || !texture2D || srcW < 4 || srcH < 4) return nullptr;
  releaseGpuLiquidSource(g,slot);
  dropTrackerSlot(g, slot);   // this slot's picture is no longer the tracker's
  dropIsfSlot(g, slot);
#ifdef _WIN32
  auto* source = static_cast<ID3D11Texture2D*>(texture2D);
  ID3D11Device* sourceDevice = nullptr;
  source->GetDevice(&sourceDevice);
  const bool sameDevice = sourceDevice == g->device;
  releaseCom(sourceDevice);
  if (!sameDevice) return nullptr;
  D3D11_TEXTURE2D_DESC desc {};
  source->GetDesc(&desc);
  if (desc.Format != DXGI_FORMAT_NV12 && desc.Format != DXGI_FORMAT_P010) return nullptr;
  const int cw = srcW & ~1;
  const int ch = srcH & ~1;
  shrink = std::clamp(shrink, 1, 8);
  const int w = std::max(2, cw / shrink);
  const int h = std::max(2, ch / shrink);
  bool ok = false;
  fx::CueEffectContext sized = ctx;
  sized.width = w;
  sized.height = h;
  if (!familiesOnDevice(g, stack)) return nullptr;
  const std::vector<Pass> plan = makePlan(stack, w, h, sized, ok, g->moshExperimentAvailable, g->rsmpsAvailable, g->tapePhysicalAvailable,g->pickupAvailable);
  if (!ok) return nullptr;
  D3DSlot& s = g->d3dSlots[slot];
  if (!videoProcess(g, s, source, subresource, desc.Format, cw, ch, w, h, colorspace)) return nullptr;
  return d3d11Run(g, slot, nullptr, w, h, plan, nullptr, nullptr, s.vpOut);
#else
  (void) slot; (void) subresource; (void) shrink; (void) colorspace; (void) stack; (void) ctx;
  return nullptr;
#endif
}

// ---------------------------------------------------------------------------
// LIVE UPSCALE (see the header).
const char* liveUpscaleEngineName(LiveUpscaleEngine engine) {
  switch (engine) {
    case LiveUpscaleEngine::Nvidia: return "RTX Video Super Resolution";
    case LiveUpscaleEngine::Intel: return "Intel video super resolution";
    default: return "";
  }
}

#ifdef _WIN32
namespace {
constexpr int kProbeW = 640, kProbeH = 360, kProbeOutW = 1920, kProbeOutH = 1080;

// A soft, video-like test picture: a gradient, discs, fine stripes and rows
// of small blocks (like text), blurred a little, with a colour patch. Edges an
// upscaler sharpens and a plain scale does not.
std::vector<std::uint8_t> probePicture(int w, int h) {
  std::vector<float> y(static_cast<std::size_t>(w) * h);
  for (int j = 0; j < h; ++j) {
    for (int i = 0; i < w; ++i) {
      float v = 50.0f + 110.0f * static_cast<float>(i) / static_cast<float>(w);
      const float discs[3][3] = {{0.22f, 0.35f, 0.12f}, {0.55f, 0.62f, 0.18f}, {0.82f, 0.30f, 0.08f}};
      for (const auto& d : discs) {
        const float dx = static_cast<float>(i) - d[0] * w, dy = static_cast<float>(j) - d[1] * h;
        const float edge = d[2] * h - std::sqrt(dx * dx + dy * dy);
        v += 90.0f * std::clamp(edge * 0.6f + 0.5f, 0.0f, 1.0f) * (v > 140.0f ? -1.0f : 1.0f);
      }
      if (i > w * 0.05f && i < w * 0.4f && j > h * 0.7f && j < h * 0.95f) {
        v = 128.0f + 70.0f * std::sin(static_cast<float>(i + j) * 0.55f);
      }
      if (i > w * 0.5f && i < w * 0.95f && j > h * 0.78f && j < h * 0.93f && (i / 4) % 3 != 0 && (j / 5) % 2 == 0) {
        v = 230.0f;
      }
      y[static_cast<std::size_t>(j) * w + i] = v;
    }
  }
  std::vector<std::uint8_t> nv12(static_cast<std::size_t>(w) * h * 3 / 2, 128);
  for (int j = 0; j < h; ++j) {
    for (int i = 0; i < w; ++i) {
      float sum = 0.0f;
      int n = 0;
      for (int b = -1; b <= 1; ++b) {
        for (int a = -1; a <= 1; ++a) {
          const int x = std::clamp(i + a, 0, w - 1), z = std::clamp(j + b, 0, h - 1);
          sum += y[static_cast<std::size_t>(z) * w + x];
          ++n;
        }
      }
      nv12[static_cast<std::size_t>(j) * w + i] = static_cast<std::uint8_t>(std::clamp(sum / n, 16.0f, 235.0f));
    }
  }
  std::uint8_t* uv = nv12.data() + static_cast<std::size_t>(w) * h;
  for (int j = 0; j < h / 2; ++j) {
    for (int i = 0; i < w / 2; ++i) {
      if (i > w / 8 && i < w / 4 && j > h / 16 && j < h / 6) {
        uv[static_cast<std::size_t>(j) * w + i * 2] = 90;
        uv[static_cast<std::size_t>(j) * w + i * 2 + 1] = 190;
      }
    }
  }
  return nv12;
}

// Scales `nv12` (iw x ih) to kProbeOutW x kProbeOutH on `device` with the
// card's upscaler off and on, and fills in the report. The two pictures go to
// offOut / onOut (RGBA) when asked for.
void probeOnDevice(ID3D11Device* device, ID3D11DeviceContext* context, LiveUpscaleReport& r,
                   const std::vector<std::uint8_t>& nv12, int iw, int ih, std::vector<std::uint8_t>* offOut,
                   std::vector<std::uint8_t>* onOut) {
  r = {};
  const int engine = superResEngineFor(device, &r.adapter);
  r.engine = static_cast<LiveUpscaleEngine>(engine);
  if (engine == static_cast<int>(LiveUpscaleEngine::None)) {
    r.problem = "this graphics card offers no upscaler Deckboy can ask for (it asks NVIDIA and Intel cards)";
    return;
  }
  ID3D11VideoDevice* videoDevice = nullptr;
  if (FAILED(device->QueryInterface(__uuidof(ID3D11VideoDevice), reinterpret_cast<void**>(&videoDevice)))) {
    r.problem = "this graphics card's driver has no Direct3D 11 video processor";
    return;
  }
  releaseCom(videoDevice);
  D3D11_TEXTURE2D_DESC td {};
  td.Width = static_cast<UINT>(iw);
  td.Height = static_cast<UINT>(ih);
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_NV12;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_DECODER | D3D11_BIND_SHADER_RESOURCE;
  D3D11_SUBRESOURCE_DATA init {nv12.data(), static_cast<UINT>(iw), 0};
  ID3D11Texture2D* input = nullptr;
  if (FAILED(device->CreateTexture2D(&td, &init, &input))) {
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device->CreateTexture2D(&td, &init, &input))) {
      r.problem = "the test picture could not be made on this graphics card";
      return;
    }
  }
  D3D11_TEXTURE2D_DESC sd {};
  sd.Width = kProbeOutW;
  sd.Height = kProbeOutH;
  sd.MipLevels = 1;
  sd.ArraySize = 1;
  sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.SampleDesc.Count = 1;
  sd.Usage = D3D11_USAGE_STAGING;
  sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  ID3D11Texture2D* staging = nullptr;
  if (FAILED(device->CreateTexture2D(&sd, nullptr, &staging))) {
    releaseCom(input);
    r.problem = "the test picture could not be read back";
    return;
  }
  std::vector<std::uint8_t> pictures[2];
  bool ran[2] = {false, false};
  for (int pass = 0; pass < 2; ++pass) {
    D3DSlot slot;
    const int superRes = pass == 0 ? 0 : engine;
    bool ok = true;
    double best = 1e9;
    // A few times: a driver may set its upscaler up on the first frame.
    for (int k = 0; k < 4 && ok; ++k) {
      const auto t0 = std::chrono::steady_clock::now();
      ok = videoProcessOn(device, context, slot, input, 0, DXGI_FORMAT_NV12, iw, ih, kProbeOutW, kProbeOutH,
                          static_cast<unsigned>(SDL_COLORSPACE_BT709_LIMITED), superRes);
      if (!ok) break;
      context->CopyResource(staging, slot.vpOut);
      D3D11_MAPPED_SUBRESOURCE mapped {};
      if (FAILED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
        ok = false;
        break;
      }
      if (k == 3) {
        pictures[pass].resize(static_cast<std::size_t>(kProbeOutW) * kProbeOutH * 4);
        for (int row = 0; row < kProbeOutH; ++row) {
          std::memcpy(pictures[pass].data() + static_cast<std::size_t>(row) * kProbeOutW * 4,
                      static_cast<const std::uint8_t*>(mapped.pData) + static_cast<std::size_t>(row) * mapped.RowPitch,
                      static_cast<std::size_t>(kProbeOutW) * 4);
        }
      }
      context->Unmap(staging, 0);
      best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    releaseVp(slot);
    ran[pass] = ok;
    (pass == 0 ? r.offMs : r.onMs) = ok ? best : 0.0;
  }
  releaseCom(staging);
  releaseCom(input);
  if (!ran[0]) {
    r.problem = "this graphics card's video processor would not scale the test picture";
    return;
  }
  r.accepted = ran[1];
  if (!r.accepted) {
    r.problem = std::string("the driver refused ") + liveUpscaleEngineName(r.engine);
    return;
  }
  double sum = 0.0;
  const std::size_t n = pictures[0].size();
  for (std::size_t i = 0; i < n; i += 4) {
    for (int c = 0; c < 3; ++c) sum += std::abs(int(pictures[0][i + c]) - int(pictures[1][i + c]));
  }
  r.difference = n ? sum / (static_cast<double>(n) / 4.0 * 3.0) : 0.0;
  r.works = r.difference > 0.05;
  if (!r.works) {
    r.problem = r.engine == LiveUpscaleEngine::Nvidia
                  ? "the driver took the request but the picture did not change: turn on Video Super Resolution "
                    "in the NVIDIA app (System > Video). It needs an RTX graphics card"
                  : "the driver took the request but the picture did not change: Intel's upscaler needs Xe "
                    "graphics or later";
  }
  if (offOut) *offOut = std::move(pictures[0]);
  if (onOut) *onOut = std::move(pictures[1]);
}

bool writeProbePpm(const std::string& path, const std::vector<std::uint8_t>& rgba) {
  if (rgba.size() != static_cast<std::size_t>(kProbeOutW) * kProbeOutH * 4) return false;
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  std::fprintf(f, "P6\n%d %d\n255\n", kProbeOutW, kProbeOutH);
  std::vector<std::uint8_t> row(static_cast<std::size_t>(kProbeOutW) * 3);
  for (int y = 0; y < kProbeOutH; ++y) {
    for (int x = 0; x < kProbeOutW; ++x) {
      for (int c = 0; c < 3; ++c) row[x * 3 + c] = rgba[(static_cast<std::size_t>(y) * kProbeOutW + x) * 4 + c];
    }
    std::fwrite(row.data(), 1, row.size(), f);
  }
  return std::fclose(f) == 0;
}
}  // namespace
#endif

LiveUpscaleReport liveUpscaleProbe(GpuEffects* g, bool again) {
  LiveUpscaleReport none;
#ifdef _WIN32
  if (!g || !g->device || !g->context) {
    none.problem = "needs the Direct3D 11 renderer";
    return none;
  }
  if (!g->upscaleProbed || again) {
    if (g->renderer) SDL_FlushRenderer(g->renderer);
    probeOnDevice(g->device, g->context, g->upscale, probePicture(kProbeW, kProbeH), kProbeW, kProbeH, nullptr,
                  nullptr);
    g->upscaleProbed = true;
    // FOR A TEST ON A MACHINE WHOSE DESK CARD DOES NOT UPSCALE:
    // DECKBOY_LIVE_UPSCALE_ASSUME=1 counts a card that took the request as
    // working, so the draw path runs (with the processor's own scaling). It
    // proves the plumbing, not the upscaler; tools/check_live_upscale.py says so.
    const char* assume = std::getenv("DECKBOY_LIVE_UPSCALE_ASSUME");
    if (assume && *assume == '1' && g->upscale.accepted && !g->upscale.works) {
      g->upscale.works = true;
      g->upscale.problem.clear();
    }
    std::cerr << "[live-upscale] " << g->upscale.adapter << ": "
              << (g->upscale.works ? std::string(liveUpscaleEngineName(g->upscale.engine)) + " works"
                                   : g->upscale.problem)
              << " (difference " << g->upscale.difference << ")\n";
  }
  return g->upscale;
#else
  (void) g;
  (void) again;
  none.problem = "not offered on this computer: Deckboy asks NVIDIA and Intel graphics cards on Windows";
  return none;
#endif
}

SDL_Texture* runGpuUpscaleDecoded(GpuEffects* g, int slot, void* texture2D, int subresource, int srcW, int srcH,
                                  int w, int h, unsigned colorspace) {
#ifdef _WIN32
  if (!g || !g->device || !texture2D || srcW < 16 || srcH < 16) return nullptr;
  const LiveUpscaleReport report = liveUpscaleProbe(g);
  if (!report.works) return nullptr;
  auto* source = static_cast<ID3D11Texture2D*>(texture2D);
  ID3D11Device* sourceDevice = nullptr;
  source->GetDevice(&sourceDevice);
  const bool sameDevice = sourceDevice == g->device;
  releaseCom(sourceDevice);
  if (!sameDevice) return nullptr;
  D3D11_TEXTURE2D_DESC desc {};
  source->GetDesc(&desc);
  if (desc.Format != DXGI_FORMAT_NV12) return nullptr;
  const int cw = srcW & ~1;
  const int ch = srcH & ~1;
  w = std::clamp(w & ~1, cw, 3840);
  h = std::clamp(h & ~1, ch, 2160);
  releaseGpuLiquidSource(g,slot);
  dropTrackerSlot(g, slot);   // this slot's picture is no longer the tracker's
  dropIsfSlot(g, slot);
  bool ok = true;
  fx::CueEffectContext ctx;
  ctx.width = w;
  ctx.height = h;
  const std::vector<Pass> plan = makePlan({}, w, h, ctx, ok);
  if (!ok) return nullptr;
  D3DSlot& s = g->d3dSlots[slot];
  // The frames timed before, now done on the card: into the smoothed cost.
  for (auto& t : s.upscaleTimers) {
    if (!t.pending) continue;
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj {};
    UINT64 t0 = 0, t1 = 0;
    if (g->context->GetData(t.disjoint, &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
        g->context->GetData(t.begin, &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
        g->context->GetData(t.end, &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) {
      continue;
    }
    t.pending = false;
    if (dj.Disjoint || dj.Frequency == 0 || t1 < t0) continue;
    const double ms = static_cast<double>(t1 - t0) * 1000.0 / static_cast<double>(dj.Frequency);
    // The first frames carry the processor's setup: start from the fourth.
    if (++s.upscaleGpuSamples <= 3) continue;
    s.upscaleGpuMs = s.upscaleGpuMs > 0.0 ? s.upscaleGpuMs * 0.8 + ms * 0.2 : ms;
  }
  // This frame's, when a timer is free (one in flight per frame, four deep).
  D3DSlot::GpuTimer* timer = &s.upscaleTimers[s.upscaleTimerNext];
  if (timer->pending) {
    timer = nullptr;
  } else {
    if (!timer->disjoint) {
      D3D11_QUERY_DESC qd {D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
      D3D11_QUERY_DESC qt {D3D11_QUERY_TIMESTAMP, 0};
      if (FAILED(g->device->CreateQuery(&qd, &timer->disjoint)) ||
          FAILED(g->device->CreateQuery(&qt, &timer->begin)) || FAILED(g->device->CreateQuery(&qt, &timer->end))) {
        releaseCom(timer->disjoint);
        releaseCom(timer->begin);
        releaseCom(timer->end);
        timer = nullptr;
      }
    }
    if (timer) {
      g->context->Begin(timer->disjoint);
      g->context->End(timer->begin);
    }
  }
  if (!videoProcess(g, s, source, subresource, desc.Format, cw, ch, w, h, colorspace,
                    static_cast<int>(report.engine))) {
    if (timer) {
      g->context->End(timer->end);
      g->context->End(timer->disjoint);
    }
    return nullptr;
  }
  SDL_Texture* done = d3d11Run(g, slot, nullptr, w, h, plan, nullptr, nullptr, s.vpOut, false);
  if (timer) {
    g->context->End(timer->end);
    g->context->End(timer->disjoint);
    timer->pending = true;
    s.upscaleTimerNext = (s.upscaleTimerNext + 1) % 4;
  }
  return done;
#else
  (void) g; (void) slot; (void) texture2D; (void) subresource; (void) srcW; (void) srcH; (void) w; (void) h;
  (void) colorspace;
  return nullptr;
#endif
}

double liveUpscaleGpuMs(GpuEffects* g, int slot) {
#ifdef _WIN32
  if (!g) return 0.0;
  auto it = g->d3dSlots.find(slot);
  // Judged from the eighth frame measured: five after the setup's three.
  if (it == g->d3dSlots.end() || it->second.upscaleGpuSamples < 8) return 0.0;
  // For a test on a fast card: DECKBOY_LIVE_UPSCALE_SLOW=1 reports a cost no
  // output can afford (tools/check_live_upscale.py).
  static const char* const slow = std::getenv("DECKBOY_LIVE_UPSCALE_SLOW");
  return slow && *slow == '1' ? 1000.0 : it->second.upscaleGpuMs;
#else
  (void) g;
  (void) slot;
  return 0.0;
#endif
}

void resetLiveUpscaleGpuTime(GpuEffects* g, int slot) {
#ifdef _WIN32
  if (!g) return;
  if (auto it = g->d3dSlots.find(slot); it != g->d3dSlots.end()) {
    it->second.upscaleGpuMs = 0.0;
    it->second.upscaleGpuSamples = 0;
  }
#else
  (void) g;
  (void) slot;
#endif
}

std::vector<LiveUpscaleReport> liveUpscaleProbeEveryAdapter(const std::string& outDir,
                                                            const std::vector<std::uint8_t>& nv12In, int w, int h) {
  std::vector<LiveUpscaleReport> reports;
#ifdef _WIN32
  std::vector<std::uint8_t> nv12 = nv12In;
  if (nv12.empty() || w < 16 || h < 16 || nv12.size() < static_cast<std::size_t>(w) * h * 3 / 2) {
    w = kProbeW;
    h = kProbeH;
    nv12 = probePicture(w, h);
  }
  using CreateFactory = HRESULT(WINAPI*)(REFIID, void**);
  HMODULE dxgiLib = LoadLibraryW(L"dxgi.dll");
  HMODULE d3dLib = LoadLibraryW(L"d3d11.dll");
  auto createFactory = dxgiLib ? reinterpret_cast<CreateFactory>(GetProcAddress(dxgiLib, "CreateDXGIFactory1")) : nullptr;
  auto createDevice = d3dLib ? reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(d3dLib, "D3D11CreateDevice"))
                             : nullptr;
  IDXGIFactory1* factory = nullptr;
  if (!createFactory || !createDevice ||
      FAILED(createFactory(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) {
    LiveUpscaleReport r;
    r.problem = "Direct3D 11 is not available";
    reports.push_back(r);
    return reports;
  }
  for (UINT i = 0;; ++i) {
    IDXGIAdapter1* adapter = nullptr;
    if (factory->EnumAdapters1(i, &adapter) != S_OK) break;
    DXGI_ADAPTER_DESC1 desc {};
    adapter->GetDesc1(&desc);
    if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
      releaseCom(adapter);
      continue;
    }
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    LiveUpscaleReport r;
    if (SUCCEEDED(createDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                               D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                               D3D11_SDK_VERSION, &device, nullptr, &context))) {
      std::vector<std::uint8_t> off, on;
      probeOnDevice(device, context, r, nv12, w, h, outDir.empty() ? nullptr : &off,
                    outDir.empty() ? nullptr : &on);
      if (!outDir.empty()) {
        const std::string base = outDir + "/adapter" + std::to_string(i);
        writeProbePpm(base + "-off.ppm", off);
        writeProbePpm(base + "-on.ppm", on);
      }
    } else {
      char name[256] = {};
      WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name) - 1, nullptr, nullptr);
      r.adapter = name;
      r.problem = "no Direct3D 11 video device on this card";
    }
    releaseCom(context);
    releaseCom(device);
    releaseCom(adapter);
    reports.push_back(r);
  }
  releaseCom(factory);
#else
  (void) outDir; (void) nv12In; (void) w; (void) h;
  reports.push_back(liveUpscaleProbe(nullptr));
#endif
  return reports;
}

// ---------------------------------------------------------------------------
// TRANSITIONS (runGpuTransition): the outgoing picture into CUR -- only when
// it changed -- the frame's small inputs into the aux texture, one transMain
// pass into ALT, and ALT into the display texture.
namespace {
Params transitionParams(const TransitionPlan& plan, int auxW) {
  Params p;
  p.kind = static_cast<std::uint32_t>(plan.style);
  p.width = static_cast<std::uint32_t>(plan.width);
  p.height = static_cast<std::uint32_t>(plan.height);
  p.srcW = p.width;
  p.srcH = p.height;
  p.auxW = static_cast<std::uint32_t>(auxW);
  if (plan.style == TransitionPlan::Matte) {
    p.auxW = static_cast<std::uint32_t>(plan.matteWidth);
    p.auxH = static_cast<std::uint32_t>(plan.matteHeight);
    p.frame = plan.matteTick;
    p.srcW=static_cast<std::uint32_t>(plan.matteSourceWidth);
    p.srcH=static_cast<std::uint32_t>(plan.matteSourceHeight);
  }
  p.i0 = plan.i[0];
  p.i1 = plan.i[1];
  p.i2 = plan.i[2];
  p.i3 = plan.i[3];
  p.f0 = plan.f[0];
  p.f1 = plan.f[1];
  p.f2 = plan.f[2];
  p.f3 = plan.f[3];
  p.f4 = plan.f[4];
  p.f5 = plan.f[5];
  p.f6 = plan.f[6];
  p.f7 = plan.f[7];
  if(plan.style==TransitionPlan::Matte) {
    p.f0=plan.matteGeometry[0];p.f1=plan.matteGeometry[1];p.f2=plan.matteGeometry[2];p.f3=plan.matteGeometry[3];
    p.f4=plan.matteGeometry[4];p.f5=plan.matteGeometry[5];p.f6=plan.matteGeometry[6];p.f7=plan.matteGeometry[7];
    p.f8=plan.matteGeometry[8];p.f9=plan.matteGeometry[9];
  }
  return p;
}

// A matte uses the already composed outgoing screen-space texture and a
// device-local matte image. It never downloads pixels or uploads an aux table.
bool matteTextureFits(GpuEffects* g, SDL_Texture* tex, int w, int h) {
  float tw=0,th=0;
  return tex && SDL_GetRendererFromTexture(tex)==g->renderer &&
      SDL_GetTextureSize(tex,&tw,&th) && int(tw)==w && int(th)==h &&
      SDL_GetNumberProperty(SDL_GetTextureProperties(tex),SDL_PROP_TEXTURE_FORMAT_NUMBER,0)==SDL_PIXELFORMAT_RGBA32;
}

#ifdef _WIN32
SDL_Texture* d3d11MatteTransition(GpuEffects* g,int slotIndex,const TransitionSource& source,const TransitionPlan& plan) {
  if(!g->shaders[E_TRANS]) return nullptr;
  const bool builtin=(plan.i[3]&8)!=0;
  const int sw=plan.matteSourceWidth,sh=plan.matteSourceHeight;
  D3DSlot& slot=g->d3dSlots[slotIndex];slot.matteGeneration=0;
  ID3D11Texture2D* textures[2]={};
  auto textureFor=[&](SDL_Texture* t,int w,int h)->ID3D11Texture2D* {
    if(!matteTextureFits(g,t,w,h))return nullptr;
    auto* tex=static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(SDL_GetTextureProperties(t),SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER,nullptr));
    if(!tex)return nullptr;
    ID3D11Device* device=nullptr;tex->GetDevice(&device);
    const bool same=device==g->device;releaseCom(device);
    return same?tex:nullptr;
  };
  if(source.texture) textures[0]=textureFor(source.texture,sw,sh);
  else if(source.rgba||source.decoderTexture2D) {
    if(slot.buf[CUR].w!=sw||slot.buf[CUR].h!=sh)slot.srcStamp=0;
    if(!makeBuf(g->device,slot.buf[CUR],sw,sh))return nullptr;
    if(!source.stamp||source.stamp!=slot.srcStamp) {
      slot.srcStamp=0;
      if(source.decoderTexture2D) {
        auto* tex=static_cast<ID3D11Texture2D*>(source.decoderTexture2D);
        ID3D11Device* device=nullptr;tex->GetDevice(&device);bool same=device==g->device;releaseCom(device);
        D3D11_TEXTURE2D_DESC desc{};tex->GetDesc(&desc);
        if(!same || (desc.Format!=DXGI_FORMAT_NV12 && desc.Format!=DXGI_FORMAT_P010) ||
            !videoProcess(g,slot,tex,source.decoderSubresource,desc.Format,sw,sh,sw,sh,source.colorspace))return nullptr;
        g->context->CopyResource(slot.buf[CUR].tex,slot.vpOut);
      } else g->context->UpdateSubresource(slot.buf[CUR].tex,0,nullptr,source.rgba,UINT(sw*4),0);
      slot.srcStamp=source.stamp;
    }
    textures[0]=slot.buf[CUR].tex;
  }
  if(!textures[0])return nullptr;
  if(builtin)textures[1]=textures[0];
  else if(source.matteTexture)textures[1]=textureFor(source.matteTexture,plan.matteWidth,plan.matteHeight);
  else if(source.matteRgba) {
    if(slot.matteStill.w!=plan.matteWidth||slot.matteStill.h!=plan.matteHeight)slot.matteStamp=0;
    if(!makeBuf(g->device,slot.matteStill,plan.matteWidth,plan.matteHeight))return nullptr;
    if(!source.matteStamp||source.matteStamp!=slot.matteStamp) {
      g->context->UpdateSubresource(slot.matteStill.tex,0,nullptr,source.matteRgba,UINT(plan.matteWidth*4),0);
      slot.matteStamp=source.matteStamp;
    }
    textures[1]=slot.matteStill.tex;
  }
  if(!textures[1])return nullptr;
  for(int i=0;i<2;++i) {
    auto* tex=textures[i];
    if(tex!=slot.matteInputs[i]||!slot.matteViews[i]) {
      releaseCom(slot.matteViews[i]);slot.matteInputs[i]=nullptr;
      if(FAILED(g->device->CreateShaderResourceView(tex,nullptr,&slot.matteViews[i])))return nullptr;
      slot.matteInputs[i]=tex;
    }
  }
  const int w=plan.width,h=plan.height;
  if(!makeBuf(g->device,slot.buf[ALT],w,h)) return nullptr;
  if(slot.matteInputs[0]==slot.buf[ALT].tex || slot.matteInputs[1]==slot.buf[ALT].tex) return nullptr;
  SDL_Texture* display=ensureDisplay(g,slot,w,h);
  if(!display) return nullptr;
  slot.displayTex=static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(SDL_GetTextureProperties(display),SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER,nullptr));
  if(!slot.displayTex || !SDL_FlushRenderer(g->renderer)) return nullptr;
  timing::D3D11Ring::Scope timingScope(g->passTiming,{timing::PassKind::Transition,slotIndex,w,h});
  const Params params=transitionParams(plan,0);
  D3D11_MAPPED_SUBRESOURCE map{};
  if(FAILED(g->context->Map(g->constants,0,D3D11_MAP_WRITE_DISCARD,0,&map))) return nullptr;
  std::memcpy(map.pData,&params,sizeof(params)); g->context->Unmap(g->constants,0);
  g->context->CSSetConstantBuffers(0,1,&g->constants);
  ID3D11UnorderedAccessView* out=slot.buf[ALT].uav;
  g->context->CSSetShader(g->shaders[E_TRANS],nullptr,0);
  g->context->CSSetShaderResources(0,2,slot.matteViews);
  g->context->CSSetUnorderedAccessViews(0,1,&out,nullptr);
  g->context->Dispatch(static_cast<UINT>((w+7)/8),static_cast<UINT>((h+7)/8),1);
  ID3D11ShaderResourceView* noViews[2]={}; ID3D11UnorderedAccessView* noOut=nullptr;
  g->context->CSSetShaderResources(0,2,noViews);
  g->context->CSSetUnorderedAccessViews(0,1,&noOut,nullptr);
  g->context->CSSetShader(nullptr,nullptr,0);
  slot.result=ALT; g->context->CopyResource(slot.displayTex,slot.buf[ALT].tex);
  slot.matteGeneration=source.matteGeneration; timingScope.complete();
  return display;
}

SDL_Texture* d3d11MatteTransitionHdr(GpuEffects* g,int slotIndex,const TransitionSource& source,const TransitionPlan& plan,std::string& why) {
  if(!g || !g->device || !source.texture || !attachD3dDeep(g,{},why) || !g->deepMatte) return nullptr;
  const bool builtin=(plan.i[3]&8)!=0;
  const int sw=plan.matteSourceWidth,sh=plan.matteSourceHeight;
  D3DSlot& slot=g->d3dSlots[slotIndex];slot.matteGeneration=0;
  ID3D11Texture2D* textures[2]={};
  auto textureFor=[&](SDL_Texture* t,int w,int h)->ID3D11Texture2D* {
    if(!matteTextureFits(g,t,w,h))return nullptr;
    auto* tex=static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(SDL_GetTextureProperties(t),SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER,nullptr));
    if(!tex)return nullptr;
    ID3D11Device* device=nullptr;tex->GetDevice(&device);
    const bool same=device==g->device;releaseCom(device);
    return same?tex:nullptr;
  };
  // The source is already a linear half-float picture on this device.
  if(SDL_GetRendererFromTexture(source.texture)!=g->renderer)return nullptr;
  auto* linear=static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(
    SDL_GetTextureProperties(source.texture),SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER,nullptr));
  if(!linear)return nullptr;
  D3D11_TEXTURE2D_DESC ld{};linear->GetDesc(&ld);
  ID3D11Device* dev=nullptr;linear->GetDevice(&dev);
  const bool same=dev==g->device;releaseCom(dev);
  if(!same || ld.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT || ld.ArraySize!=1 ||
     ld.SampleDesc.Count!=1 || ld.Width!=UINT(sw) || ld.Height!=UINT(sh))return nullptr;
  // Copied, not read where it is, for the reason in d3d11TransitionHdr.
  slot.srcStamp=0;
  if(!makeBuf(g->device,slot.buf[CUR],sw,sh,DXGI_FORMAT_R16G16B16A16_FLOAT) || !SDL_FlushRenderer(g->renderer))return nullptr;
  g->context->CopyResource(slot.buf[CUR].tex,linear);
  textures[0]=slot.buf[CUR].tex;
  if(builtin)textures[1]=textures[0];
  else if(source.matteTexture)textures[1]=textureFor(source.matteTexture,plan.matteWidth,plan.matteHeight);
  else if(source.matteRgba) {
    if(slot.matteStill.w!=plan.matteWidth||slot.matteStill.h!=plan.matteHeight)slot.matteStamp=0;
    if(!makeBuf(g->device,slot.matteStill,plan.matteWidth,plan.matteHeight))return nullptr;
    if(!source.matteStamp||source.matteStamp!=slot.matteStamp) {
      g->context->UpdateSubresource(slot.matteStill.tex,0,nullptr,source.matteRgba,UINT(plan.matteWidth*4),0);
      slot.matteStamp=source.matteStamp;
    }
    textures[1]=slot.matteStill.tex;
  }
  if(!textures[1])return nullptr;
  for(int i=0;i<2;++i) {
    auto* tex=textures[i];
    if(tex!=slot.matteInputs[i]||!slot.matteViews[i]) {
      releaseCom(slot.matteViews[i]);slot.matteInputs[i]=nullptr;
      if(FAILED(g->device->CreateShaderResourceView(tex,nullptr,&slot.matteViews[i])))return nullptr;
      slot.matteInputs[i]=tex;
    }
  }
  const int w=plan.width,h=plan.height;
  if(!makeBuf(g->device,slot.buf[ALT],w,h,DXGI_FORMAT_R16G16B16A16_FLOAT)) return nullptr;
  if(slot.matteInputs[0]==slot.buf[ALT].tex || slot.matteInputs[1]==slot.buf[ALT].tex) return nullptr;
  SDL_Texture* display=ensureDisplay(g,slot,w,h,true);
  if(!display) return nullptr;
  slot.displayTex=static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(SDL_GetTextureProperties(display),SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER,nullptr));
  if(!slot.displayTex || !SDL_FlushRenderer(g->renderer)) return nullptr;
  timing::D3D11Ring::Scope timingScope(g->passTiming,{timing::PassKind::Transition,slotIndex,w,h});
  const Params params=transitionParams(plan,0);
  D3D11_MAPPED_SUBRESOURCE map{};
  if(FAILED(g->context->Map(g->constants,0,D3D11_MAP_WRITE_DISCARD,0,&map))) return nullptr;
  std::memcpy(map.pData,&params,sizeof(params)); g->context->Unmap(g->constants,0);
  g->context->CSSetConstantBuffers(0,1,&g->constants);
  ID3D11UnorderedAccessView* out=slot.buf[ALT].uav;
  g->context->CSSetShader(g->deepMatte,nullptr,0);
  g->context->CSSetShaderResources(0,2,slot.matteViews);
  g->context->CSSetUnorderedAccessViews(0,1,&out,nullptr);
  g->context->Dispatch(static_cast<UINT>((w+7)/8),static_cast<UINT>((h+7)/8),1);
  ID3D11ShaderResourceView* noViews[2]={}; ID3D11UnorderedAccessView* noOut=nullptr;
  g->context->CSSetShaderResources(0,2,noViews);
  g->context->CSSetUnorderedAccessViews(0,1,&noOut,nullptr);
  g->context->CSSetShader(nullptr,nullptr,0);
  slot.result=ALT; g->context->CopyResource(slot.displayTex,slot.buf[ALT].tex);
  slot.matteGeneration=source.matteGeneration; why.clear(); timingScope.complete();
  return display;
}

SDL_Texture* d3d11Transition(GpuEffects* g, int slotIndex, const TransitionSource& source, const TransitionPlan& plan) {
  const int w = plan.width;
  const int h = plan.height;
  D3DSlot& slot = g->d3dSlots[slotIndex];
  slot.matteGeneration=0;
  if (slot.buf[CUR].w != w || slot.buf[CUR].h != h) slot.srcStamp = 0;
  if (!makeBuf(g->device, slot.buf[CUR], w, h) || !makeBuf(g->device, slot.buf[ALT], w, h)) return nullptr;
  SDL_Texture* display = ensureDisplay(g, slot, w, h);
  if (!display) return nullptr;
  slot.displayTex = static_cast<ID3D11Texture2D*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
  if (!slot.displayTex) return nullptr;
  SDL_FlushRenderer(g->renderer);   // SDL's queued draws first, in order
  timing::D3D11Ring::Scope timingScope(g->passTiming,
    {timing::PassKind::Transition, slotIndex, w, h});

  if (source.stamp == 0 || source.stamp != slot.srcStamp) {
    slot.srcStamp = 0;
    if (source.decoderTexture2D) {
      auto* tex = static_cast<ID3D11Texture2D*>(source.decoderTexture2D);
      ID3D11Device* device = nullptr;
      tex->GetDevice(&device);
      const bool same = device == g->device;
      releaseCom(device);
      D3D11_TEXTURE2D_DESC desc {};
      tex->GetDesc(&desc);
      if (!same || (desc.Format != DXGI_FORMAT_NV12 && desc.Format != DXGI_FORMAT_P010)) return nullptr;
      if (!videoProcess(g, slot, tex, source.decoderSubresource, desc.Format, w, h, w, h, source.colorspace)) {
        return nullptr;
      }
      g->context->CopyResource(slot.buf[CUR].tex, slot.vpOut);
    } else if (source.texture) {
      auto* tex = static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(
        SDL_GetTextureProperties(source.texture), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
      if (!tex) return nullptr;
      D3D11_TEXTURE2D_DESC desc {};
      tex->GetDesc(&desc);
      if (static_cast<int>(desc.Width) != w || static_cast<int>(desc.Height) != h) return nullptr;
      g->context->CopyResource(slot.buf[CUR].tex, tex);
    } else if (source.rgba) {
      g->context->UpdateSubresource(slot.buf[CUR].tex, 0, nullptr, source.rgba, static_cast<UINT>(w * 4), 0);
    } else {
      return nullptr;
    }
    slot.srcStamp = source.stamp;
  }

  int tw = 0, th = 0;
  auxShape(plan.aux.size(), tw, th);
  if (!slot.auxTex || slot.auxW != tw || slot.auxH != th) {
    releaseCom(slot.auxSrv);
    releaseCom(slot.auxTex);
    slot.auxW = slot.auxH = 0;
    D3D11_TEXTURE2D_DESC desc {};
    desc.Width = static_cast<UINT>(tw);
    desc.Height = static_cast<UINT>(th);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(g->device->CreateTexture2D(&desc, nullptr, &slot.auxTex)) ||
        FAILED(g->device->CreateShaderResourceView(slot.auxTex, nullptr, &slot.auxSrv))) {
      releaseCom(slot.auxSrv);
      releaseCom(slot.auxTex);
      return nullptr;
    }
    slot.auxW = tw;
    slot.auxH = th;
  }
  const float* auxData = auxPadded(plan.aux, tw, th, slot.auxPad);
  g->context->UpdateSubresource(slot.auxTex, 0, nullptr, auxData, static_cast<UINT>(tw * 16), 0);

  const Params params = transitionParams(plan, tw);
  D3D11_MAPPED_SUBRESOURCE mapped {};
  if (FAILED(g->context->Map(g->constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return nullptr;
  std::memcpy(mapped.pData, &params, sizeof(Params));
  g->context->Unmap(g->constants, 0);
  g->context->CSSetConstantBuffers(0, 1, &g->constants);
  ID3D11ShaderResourceView* views[2] = {slot.buf[CUR].srv, slot.auxSrv};
  ID3D11UnorderedAccessView* out = slot.buf[ALT].uav;
  g->context->CSSetShader(g->shaders[E_TRANS], nullptr, 0);
  g->context->CSSetShaderResources(0, 2, views);
  g->context->CSSetUnorderedAccessViews(0, 1, &out, nullptr);
  g->context->Dispatch(static_cast<UINT>((w + 7) / 8), static_cast<UINT>((h + 7) / 8), 1);
  ID3D11ShaderResourceView* noViews[2] = {nullptr, nullptr};
  ID3D11UnorderedAccessView* noOut = nullptr;
  g->context->CSSetUnorderedAccessViews(0, 1, &noOut, nullptr);
  g->context->CSSetShaderResources(0, 2, noViews);
  g->context->CSSetShader(nullptr, nullptr, 0);
  slot.result = ALT;
  g->context->CopyResource(slot.displayTex, slot.buf[ALT].tex);
  timingScope.complete();
  return display;
}
// High-precision outgoing layer. Input MUST already be linear RGBA16F on this
// renderer's D3D11 device; never download or coerce it to an SDR texture.
// This is intentionally separate from the SDR and matte paths.
SDL_Texture* d3d11TransitionHdr(GpuEffects* g, int slotIndex, SDL_Texture* picture,
                                const TransitionPlan& plan, std::string& why) {
  auto fail = [&](const char* reason) -> SDL_Texture* { why = reason; return nullptr; };
  if (!g || !g->device || !g->context || !picture ||
      SDL_GetRendererFromTexture(picture) != g->renderer)
    return fail("HDR transition requires a picture on this renderer");
  const int w = plan.width, h = plan.height;
  if (plan.style < TransitionPlan::Portal || plan.style > TransitionPlan::Ghastly ||
      w < 2 || h < 2 || w > 16384 || h > 16384 || plan.aux.empty())
    return fail("HDR transition style or dimensions unsupported");
  auto* input = static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(
    SDL_GetTextureProperties(picture), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
  if (!input) return fail("HDR picture has no D3D11 texture");
  D3D11_TEXTURE2D_DESC desc{}; input->GetDesc(&desc);
  ID3D11Device* device = nullptr; input->GetDevice(&device);
  const bool sameDevice = device == g->device; releaseCom(device);
  if (!sameDevice || desc.Width != static_cast<UINT>(w) || desc.Height != static_cast<UINT>(h) ||
      desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || desc.ArraySize != 1 || desc.SampleDesc.Count != 1)
    return fail("HDR picture has incompatible device, size or format");
  if (!attachD3dDeep(g, {}, why) || !g->deepIn || !g->deepOut || !g->deepShaders[E_TRANS])
    return fail("HDR transition shaders are not ready");
  D3DSlot& slot = g->d3dSlots[slotIndex];
  slot.matteGeneration = 0; slot.srcStamp = 0;
  constexpr DXGI_FORMAT fmt = DXGI_FORMAT_R16G16B16A16_FLOAT;
  if (!makeBuf(g->device, slot.buf[CUR], w, h, fmt) ||
      !makeBuf(g->device, slot.buf[ALT], w, h, fmt) ||
      !makeBuf(g->device, slot.buf[F1], w, h, fmt))
    return fail("HDR transition buffers unavailable");
  SDL_Texture* display = ensureDisplay(g, slot, w, h, true);
  if (!display) return fail("HDR transition display unavailable");
  auto* displayTex = static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(
    SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
  if (!displayTex || !SDL_FlushRenderer(g->renderer)) return fail("HDR display or renderer unavailable");
  int tw = 0, th = 0; auxShape(plan.aux.size(), tw, th);
  if (tw < 1 || th < 1 || th > 16384) return fail("HDR transition auxiliary table too large");
  if (!slot.auxTex || slot.auxW != tw || slot.auxH != th) {
    releaseCom(slot.auxSrv); releaseCom(slot.auxTex); slot.auxW = slot.auxH = 0;
    D3D11_TEXTURE2D_DESC a{};
    a.Width = static_cast<UINT>(tw); a.Height = static_cast<UINT>(th);
    a.MipLevels = a.ArraySize = a.SampleDesc.Count = 1;
    a.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    a.Usage = D3D11_USAGE_DEFAULT; a.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(g->device->CreateTexture2D(&a, nullptr, &slot.auxTex)) ||
        FAILED(g->device->CreateShaderResourceView(slot.auxTex, nullptr, &slot.auxSrv))) {
      releaseCom(slot.auxSrv); releaseCom(slot.auxTex);
      return fail("HDR transition auxiliary texture unavailable");
    }
    slot.auxW = tw; slot.auxH = th;
  }
  const float* data = auxPadded(plan.aux, tw, th, slot.auxPad);
  g->context->UpdateSubresource(slot.auxTex, 0, nullptr, data, static_cast<UINT>(tw * 16), 0);
  // Copied, not read where it is: SDL may still have it bound as the target it
  // drew to, and Direct3D then hands a shader nothing in its place. (Until
  // 2027-01-01 a clip without a look left as black, as in d3d11Run above.)
  g->context->CopyResource(slot.buf[F1].tex, input);
  // Every dispatch unbinds both SRVs and UAV before a subsequent write.
  auto dispatch = [&](ID3D11ComputeShader* shader, const Params& p,
                      ID3D11ShaderResourceView* from, ID3D11ShaderResourceView* aux,
                      ID3D11UnorderedAccessView* to) {
    D3D11_MAPPED_SUBRESOURCE map{};
    if (!shader || !from || !to ||
        FAILED(g->context->Map(g->constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return false;
    std::memcpy(map.pData, &p, sizeof(p)); g->context->Unmap(g->constants, 0);
    ID3D11ShaderResourceView* views[2] = {from, aux};
    g->context->CSSetShader(shader, nullptr, 0);
    g->context->CSSetConstantBuffers(0, 1, &g->constants);
    g->context->CSSetShaderResources(0, 2, views);
    g->context->CSSetUnorderedAccessViews(0, 1, &to, nullptr);
    g->context->Dispatch(static_cast<UINT>((w+7)/8), static_cast<UINT>((h+7)/8), 1);
    ID3D11ShaderResourceView* noViews[2] = {};
    ID3D11UnorderedAccessView* noOut = nullptr;
    g->context->CSSetUnorderedAccessViews(0, 1, &noOut, nullptr);
    g->context->CSSetShaderResources(0, 2, noViews);
    g->context->CSSetShader(nullptr, nullptr, 0);
    return true;
  };
  Params convert;
  convert.width = convert.srcW = static_cast<std::uint32_t>(w);
  convert.height = convert.srcH = static_cast<std::uint32_t>(h);
  // i0=0: do not tone-map the input. The transition's own i0 is separate.
  const Params transition = transitionParams(plan, tw);
  const bool ok = dispatch(g->deepIn, convert, slot.buf[F1].srv, nullptr, slot.buf[CUR].uav) &&
    dispatch(g->deepShaders[E_TRANS], transition, slot.buf[CUR].srv, slot.auxSrv, slot.buf[ALT].uav) &&
    dispatch(g->deepOut, convert, slot.buf[ALT].srv, nullptr, slot.buf[F1].uav);
  if (!ok) return fail("HDR transition dispatch failed");
  g->context->CopyResource(displayTex, slot.buf[F1].tex);
  slot.result = F1; why.clear();
  return display;
}

#endif

#if SDL_VERSION_ATLEAST(3, 4, 0)
constexpr std::size_t kMatteFenceCap=8;
bool sdlMatteCanSubmit(GpuEffects* g) {
  while(!g->matteInFlight.empty() && reclaimSignaledGpuFence(g,g->matteInFlight.front())) {
    SDL_ReleaseGPUFence(g->gpu,g->matteInFlight.front());
    g->matteInFlight.pop_front();
  }
  return !g->matteQueueFailed && g->pipelines[E_TRANS] && g->matteInFlight.size()<kMatteFenceCap;
}
SDL_Texture* sdlMatteTransition(GpuEffects* g,int slotIndex,const TransitionSource& source,const TransitionPlan& plan) {
  if(!sdlMatteCanSubmit(g)||source.decoderTexture2D) return nullptr;
  const bool builtin=(plan.i[3]&8)!=0;
  const int sw=plan.matteSourceWidth,sh=plan.matteSourceHeight,w=plan.width,h=plan.height;
  auto& slot=g->sdlSlots[slotIndex];slot.matteGeneration=0;
  auto ensureTexture=[&](SDL_GPUTexture*& tex,int& tw,int& th,int iw,int ih,bool output) {
    if(tex&&tw==iw&&th==ih)return true;
    if(tex)SDL_ReleaseGPUTexture(g->gpu,tex);
    SDL_GPUTextureCreateInfo info{};info.type=SDL_GPU_TEXTURETYPE_2D;
    info.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER|(output?SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE:0);
    info.width=Uint32(iw);info.height=Uint32(ih);info.layer_count_or_depth=1;info.num_levels=1;
    tex=SDL_CreateGPUTexture(g->gpu,&info);tw=tex?iw:0;th=tex?ih:0;return tex!=nullptr;
  };
  auto textureFor=[&](SDL_Texture* tex,int tw,int th)->SDL_GPUTexture* {
    return matteTextureFits(g,tex,tw,th)?static_cast<SDL_GPUTexture*>(SDL_GetPointerProperty(SDL_GetTextureProperties(tex),SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER,nullptr)):nullptr;
  };
  auto prepareUpload=[&](SDL_GPUTransferBuffer*& buffer,std::size_t& capacity,const std::uint8_t* rgba,int iw,int ih) {
    const std::size_t bytes=std::size_t(iw)*ih*4;
    if(!buffer||capacity!=bytes) {
      if(buffer)SDL_ReleaseGPUTransferBuffer(g->gpu,buffer);
      SDL_GPUTransferBufferCreateInfo info{};info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;info.size=Uint32(bytes);
      buffer=SDL_CreateGPUTransferBuffer(g->gpu,&info);capacity=buffer?bytes:0;
    }
    if(!buffer)return false;
    void* mapped=SDL_MapGPUTransferBuffer(g->gpu,buffer,true);
    if(!mapped)return false;
    std::memcpy(mapped,rgba,bytes);SDL_UnmapGPUTransferBuffer(g->gpu,buffer);return true;
  };
  SDL_GPUTexture* picture=nullptr;SDL_GPUTexture* matte=nullptr;bool uploadPicture=false,uploadMatte=false;
  if(source.texture) picture=textureFor(source.texture,sw,sh);
  else if(source.rgba) {
    if(slot.bw[CUR]!=sw||slot.bh[CUR]!=sh)slot.srcStamp=0;
    if(!ensureTexture(slot.buf[CUR],slot.bw[CUR],slot.bh[CUR],sw,sh,false))return nullptr;
    picture=slot.buf[CUR];uploadPicture=!source.stamp||source.stamp!=slot.srcStamp;
    if(uploadPicture&&!prepareUpload(slot.upload,slot.uploadBytes,source.rgba,sw,sh))return nullptr;
  }
  if(!picture)return nullptr;
  if(builtin)matte=picture;
  else if(source.matteTexture)matte=textureFor(source.matteTexture,plan.matteWidth,plan.matteHeight);
  else if(source.matteRgba) {
    if(slot.matteW!=plan.matteWidth||slot.matteH!=plan.matteHeight)slot.matteStamp=0;
    if(!ensureTexture(slot.matteStill,slot.matteW,slot.matteH,plan.matteWidth,plan.matteHeight,false))return nullptr;
    matte=slot.matteStill;uploadMatte=!source.matteStamp||source.matteStamp!=slot.matteStamp;
    if(uploadMatte&&!prepareUpload(slot.matteUpload,slot.matteUploadBytes,source.matteRgba,plan.matteWidth,plan.matteHeight))return nullptr;
  }
  if(!matte||!ensureTexture(slot.buf[ALT],slot.bw[ALT],slot.bh[ALT],w,h,true))return nullptr;
  if(picture==slot.buf[ALT]||matte==slot.buf[ALT])return nullptr;
  SDL_Texture* display=ensureDisplay(g,slot,w,h);if(!display)return nullptr;
  auto* displayTex=static_cast<SDL_GPUTexture*>(SDL_GetPointerProperty(SDL_GetTextureProperties(display),SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER,nullptr));
  if(!displayTex||picture==displayTex||matte==displayTex)return nullptr;
  SDL_GPUCommandBuffer* cmd=SDL_AcquireGPUCommandBuffer(g->gpu);if(!cmd)return nullptr;
  if(uploadPicture||uploadMatte) {
    SDL_GPUCopyPass* copy=SDL_BeginGPUCopyPass(cmd);if(!copy){SDL_CancelGPUCommandBuffer(cmd);return nullptr;}
    auto upload=[&](SDL_GPUTransferBuffer* buffer,SDL_GPUTexture* tex,int iw,int ih) {
      SDL_GPUTextureTransferInfo from{buffer,0,Uint32(iw),Uint32(ih)};
      SDL_GPUTextureRegion to{};to.texture=tex;to.w=Uint32(iw);to.h=Uint32(ih);to.d=1;
      SDL_UploadToGPUTexture(copy,&from,&to,false);
    };
    if(uploadPicture)upload(slot.upload,picture,sw,sh);
    if(uploadMatte)upload(slot.matteUpload,matte,plan.matteWidth,plan.matteHeight);
    SDL_EndGPUCopyPass(copy);
  }
  SDL_GPUStorageTextureReadWriteBinding out{};out.texture=slot.buf[ALT];
  SDL_GPUComputePass* cp=SDL_BeginGPUComputePass(cmd,&out,1,nullptr,0);if(!cp){SDL_CancelGPUCommandBuffer(cmd);return nullptr;}
  SDL_BindGPUComputePipeline(cp,g->pipelines[E_TRANS]);
  const SDL_GPUTextureSamplerBinding views[2]={{picture,g->sampler},{matte,g->sampler}};
  SDL_BindGPUComputeSamplers(cp,0,views,2);
  const Params params=transitionParams(plan,0);SDL_PushGPUComputeUniformData(cmd,0,&params,sizeof(params));
  SDL_DispatchGPUCompute(cp,Uint32((w+7)/8),Uint32((h+7)/8),1);SDL_EndGPUComputePass(cp);
  SDL_GPUCopyPass* copy=SDL_BeginGPUCopyPass(cmd);if(!copy){SDL_CancelGPUCommandBuffer(cmd);return nullptr;}
  SDL_GPUTextureLocation from{};from.texture=slot.buf[ALT];
  SDL_GPUTextureLocation to{};to.texture=displayTex;
  SDL_CopyGPUTextureToTexture(copy,&from,&to,Uint32(w),Uint32(h),1,false);SDL_EndGPUCopyPass(copy);
  SDL_GPUFence* fence=SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
  if(!fence){g->matteQueueFailed=true;slot.srcStamp=slot.matteStamp=0;return nullptr;}
  g->matteInFlight.push_back(fence);slot.matteGeneration=source.matteGeneration;
  if(uploadPicture)slot.srcStamp=source.stamp;
  if(uploadMatte)slot.matteStamp=source.matteStamp;
  return display;
}

SDL_Texture* sdlTransition(GpuEffects* g, int slotIndex, const TransitionSource& source, const TransitionPlan& plan) {
  if (source.decoderTexture2D && !source.texture && !source.rgba) return nullptr;   // Direct3D 11's alone
  const int w = plan.width;
  const int h = plan.height;
  GpuEffects::SdlSlot& slot = g->sdlSlots[slotIndex];
  slot.matteGeneration=0;
  forgetOpticalResult(slot);
  for (int b : {static_cast<int>(CUR), static_cast<int>(ALT)}) {
    if (slot.buf[b] && slot.bw[b] == w && slot.bh[b] == h) continue;
    if (slot.buf[b]) SDL_ReleaseGPUTexture(g->gpu, slot.buf[b]);
    SDL_GPUTextureCreateInfo info {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    info.width = static_cast<Uint32>(w);
    info.height = static_cast<Uint32>(h);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    slot.buf[b] = SDL_CreateGPUTexture(g->gpu, &info);
    slot.srcStamp = 0;
    if (!slot.buf[b]) return nullptr;
    slot.bw[b] = w;
    slot.bh[b] = h;
  }
  SDL_Texture* display = ensureDisplay(g, slot, w, h);
  if (!display) return nullptr;
  auto* displayTex = static_cast<SDL_GPUTexture*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
  if (!displayTex) return nullptr;

  int tw = 0, th = 0;
  auxShape(plan.aux.size(), tw, th);
  if (!slot.auxTex || slot.auxW != tw || slot.auxH != th) {
    if (slot.auxTex) SDL_ReleaseGPUTexture(g->gpu, slot.auxTex);
    SDL_GPUTextureCreateInfo info {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = static_cast<Uint32>(tw);
    info.height = static_cast<Uint32>(th);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    slot.auxTex = SDL_CreateGPUTexture(g->gpu, &info);
    slot.auxW = slot.auxTex ? tw : 0;
    slot.auxH = slot.auxTex ? th : 0;
    if (!slot.auxTex) return nullptr;
  }
  const std::size_t auxBytes = static_cast<std::size_t>(tw) * th * 16;
  if (!slot.auxUpload || slot.auxUploadBytes != auxBytes) {
    if (slot.auxUpload) SDL_ReleaseGPUTransferBuffer(g->gpu, slot.auxUpload);
    SDL_GPUTransferBufferCreateInfo info {};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    info.size = static_cast<Uint32>(auxBytes);
    slot.auxUpload = SDL_CreateGPUTransferBuffer(g->gpu, &info);
    slot.auxUploadBytes = slot.auxUpload ? auxBytes : 0;
    if (!slot.auxUpload) return nullptr;
  }
  void* auxMapped = SDL_MapGPUTransferBuffer(g->gpu, slot.auxUpload, true);
  if (!auxMapped) return nullptr;
  std::memcpy(auxMapped, auxPadded(plan.aux, tw, th, slot.auxPad), auxBytes);
  SDL_UnmapGPUTransferBuffer(g->gpu, slot.auxUpload);

  const bool fresh = source.stamp == 0 || source.stamp != slot.srcStamp;
  SDL_GPUTexture* fromTexture = nullptr;
  const std::size_t bytes = static_cast<std::size_t>(w) * h * 4;
  if (fresh && source.texture) {
    fromTexture = static_cast<SDL_GPUTexture*>(SDL_GetPointerProperty(
      SDL_GetTextureProperties(source.texture), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
    float sw = 0.0f, sh = 0.0f;
    SDL_GetTextureSize(source.texture, &sw, &sh);
    if (!fromTexture || static_cast<int>(sw) != w || static_cast<int>(sh) != h) return nullptr;
  } else if (fresh && source.rgba) {
    if (!slot.upload || slot.uploadBytes != bytes) {
      if (slot.upload) SDL_ReleaseGPUTransferBuffer(g->gpu, slot.upload);
      SDL_GPUTransferBufferCreateInfo info {};
      info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
      info.size = static_cast<Uint32>(bytes);
      slot.upload = SDL_CreateGPUTransferBuffer(g->gpu, &info);
      slot.uploadBytes = slot.upload ? bytes : 0;
      if (!slot.upload) return nullptr;
    }
    void* mapped = SDL_MapGPUTransferBuffer(g->gpu, slot.upload, true);
    if (!mapped) return nullptr;
    std::memcpy(mapped, source.rgba, bytes);
    SDL_UnmapGPUTransferBuffer(g->gpu, slot.upload);
  } else if (fresh) {
    return nullptr;
  }

  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu);
  if (!cmd) return nullptr;
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  if (fresh && fromTexture) {
    SDL_GPUTextureLocation from {};
    from.texture = fromTexture;
    SDL_GPUTextureLocation to {};
    to.texture = slot.buf[CUR];
    SDL_CopyGPUTextureToTexture(copy, &from, &to, static_cast<Uint32>(w), static_cast<Uint32>(h), 1, false);
  } else if (fresh) {
    SDL_GPUTextureTransferInfo from {slot.upload, 0, static_cast<Uint32>(w), static_cast<Uint32>(h)};
    SDL_GPUTextureRegion to {};
    to.texture = slot.buf[CUR];
    to.w = static_cast<Uint32>(w);
    to.h = static_cast<Uint32>(h);
    to.d = 1;
    SDL_UploadToGPUTexture(copy, &from, &to, false);
  }
  {
    SDL_GPUTextureTransferInfo from {slot.auxUpload, 0, static_cast<Uint32>(tw), static_cast<Uint32>(th)};
    SDL_GPUTextureRegion to {};
    to.texture = slot.auxTex;
    to.w = static_cast<Uint32>(tw);
    to.h = static_cast<Uint32>(th);
    to.d = 1;
    SDL_UploadToGPUTexture(copy, &from, &to, false);
  }
  SDL_EndGPUCopyPass(copy);
  SDL_GPUStorageTextureReadWriteBinding out {};
  out.texture = slot.buf[ALT];
  out.cycle = false;
  SDL_GPUComputePass* cp = SDL_BeginGPUComputePass(cmd, &out, 1, nullptr, 0);
  SDL_BindGPUComputePipeline(cp, g->pipelines[E_TRANS]);
  const SDL_GPUTextureSamplerBinding views[2] = {{slot.buf[CUR], g->sampler}, {slot.auxTex, g->sampler}};
  SDL_BindGPUComputeSamplers(cp, 0, views, 2);
  const Params params = transitionParams(plan, tw);
  SDL_PushGPUComputeUniformData(cmd, 0, &params, sizeof(Params));
  SDL_DispatchGPUCompute(cp, static_cast<Uint32>((w + 7) / 8), static_cast<Uint32>((h + 7) / 8), 1);
  SDL_EndGPUComputePass(cp);
  copy = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTextureLocation from {};
  from.texture = slot.buf[ALT];
  SDL_GPUTextureLocation to {};
  to.texture = displayTex;
  SDL_CopyGPUTextureToTexture(copy, &from, &to, static_cast<Uint32>(w), static_cast<Uint32>(h), 1, false);
  SDL_EndGPUCopyPass(copy);
  if (!SDL_SubmitGPUCommandBuffer(cmd)) {
    slot.srcStamp = 0;
    return nullptr;
  }
  if (fresh) slot.srcStamp = source.stamp;
  return display;
}
#endif
}  // namespace

// ---------------------------------------------------------------------------
// GENERATED SOURCES (runGpuSource). Lumia is traced here as well as drawn:
// a new moment runs the trace -- the rays piled up, the threshold, three box
// blurs across and three down, the trail -- into the slot's buffers, which
// live across frames (the trail is the light kept from before); then
// sourceMain draws the full size from the trail into ALT, and ALT goes to the
// display texture. The same moment drawn again (paused, a second draw) only
// draws.
namespace {
enum LumiaBuf { LB_ACCUM = 0, LB_A, LB_B, LB_CORE, LB_SHOWN, LB_COUNT };

Params lumiaBase(const SourcePlan& plan) {
  Params p;
  p.kind = static_cast<std::uint32_t>(plan.kind);
  p.width = static_cast<std::uint32_t>(plan.width);
  p.height = static_cast<std::uint32_t>(plan.height);
  p.srcW = static_cast<std::uint32_t>(plan.srcW);
  p.srcH = static_cast<std::uint32_t>(plan.srcH);
  return p;
}

// Neon desk resize samples the finished program texture, not the source
// asset-buffer dimensions (plan.srcW/srcH). Use the existing box filter
// for exact bounded integer shrink; zero is the new arbitrary-ratio bilinear mode.
Params neonDeskResizeParams(const SourcePlan& plan) {
  Params p;
  p.width = static_cast<std::uint32_t>(plan.deskW);
  p.height = static_cast<std::uint32_t>(plan.deskH);
  p.srcW = static_cast<std::uint32_t>(plan.width);
  p.srcH = static_cast<std::uint32_t>(plan.height);
  p.i0 = 0;
  if (plan.deskW > 0 && plan.deskH > 0 &&
      plan.width % plan.deskW == 0 && plan.height % plan.deskH == 0) {
    const int factor = plan.width / plan.deskW;
    if (factor >= 2 && factor <= 16 && factor == plan.height / plan.deskH) p.i0 = factor;
  }
  return p;
}

// One dispatch of the trace or the draw: its kernel, its numbers, its groups.
struct LumiaPass {
  Entry entry;
  Params params;
  int groupsX, groupsY;
};

// The passes for one plan. trace: a new moment; clear: the buffers are new.
std::vector<LumiaPass> lumiaPasses(const SourcePlan& plan, bool trace, bool clear) {
  std::vector<LumiaPass> out;
  // NEON DRIFT is one pass too: every pixel a ray, the frame's numbers in
  // tab (neondrift::packForCard), the cue's dice in frame.
  if (plan.kind == SourcePlan::NeonDrift) {
    Params draw = lumiaBase(plan);
    draw.frame = plan.seed;
    std::copy(std::begin(plan.tab), std::end(plan.tab), std::begin(draw.tab));
    out.push_back({E_NEON, draw, (plan.width + 7) / 8, (plan.height + 7) / 8});
    return out;
  }
  // AN ILLUSION, or a SWIRL (Echo, Strata, Paint), is the draw alone: nothing to
  // trace, nothing kept (Strata's layers are uploaded with the moment).
  if (plan.kind == SourcePlan::Illusion || plan.kind == SourcePlan::SwirlEcho ||
      plan.kind == SourcePlan::SwirlStrata || plan.kind == SourcePlan::SwirlPaint) {
    Params draw = lumiaBase(plan);
    draw.i0 = plan.i[0];
    draw.i1 = plan.i[1];
    draw.i2 = plan.i[2];
    draw.i3 = plan.i[3];
    std::copy(std::begin(plan.tab), std::end(plan.tab), std::begin(draw.tab));
    const Entry entry = plan.kind == SourcePlan::Illusion    ? E_ILLUSION
                        : plan.kind == SourcePlan::SwirlEcho   ? E_SWIRL_ECHO
                        : plan.kind == SourcePlan::SwirlStrata ? E_SWIRL_STRATA
                                                               : E_SWIRL_PAINT;
    out.push_back({entry, draw, (plan.width + 7) / 8, (plan.height + 7) / 8});
    return out;
  }
  const int gx = (plan.srcW + 7) / 8, gy = (plan.srcH + 7) / 8;
  if (clear) out.push_back({E_LUMIA_CLEAR, lumiaBase(plan), gx, gy});
  if (trace) {
    Params water = lumiaBase(plan);
    water.i0 = plan.ti[0];
    water.i1 = plan.ti[1];
    water.f0 = plan.tf[0];
    water.f1 = plan.tf[1];
    water.f2 = plan.tf[2];
    water.f3 = plan.tf[3];
    water.f4 = plan.tf[4];
    water.f5 = plan.tf[5];
    water.f6 = plan.tf[6];
    out.push_back({E_LUMIA_WATER, water, (plan.ti[0] + 7) / 8, (plan.ti[1] + 7) / 8});
    Params prism = lumiaBase(plan);
    prism.i0 = plan.ti[2];
    prism.i1 = plan.ti[3];
    prism.i2 = plan.ti[4];
    prism.f0 = plan.tf[7];
    std::copy(std::begin(plan.beams), std::end(plan.beams), std::begin(prism.tab));
    out.push_back({E_LUMIA_PRISM, prism, (plan.ti[2] + 7) / 8, (plan.ti[3] * plan.ti[4] + 7) / 8});
    Params resolve = lumiaBase(plan);
    resolve.f0 = plan.tf[8];
    resolve.f1 = plan.tf[9];
    resolve.f2 = plan.tf[10];
    resolve.f3 = plan.tf[11];
    out.push_back({E_LUMIA_RESOLVE, resolve, gx, gy});
    // Three across, three down, ping-ponging A and B: the result ends in A.
    const int order[6][2] = {{0, 0}, {0, 1}, {0, 0}, {1, 1}, {1, 0}, {1, 1}};
    for (const auto& step : order) {
      Params blur = lumiaBase(plan);
      blur.i0 = plan.ti[5];
      blur.i1 = plan.ti[6];
      blur.i2 = step[0];
      blur.i3 = step[1];
      out.push_back({E_LUMIA_BLUR, blur, gx, gy});
    }
    Params trail = lumiaBase(plan);
    trail.f0 = plan.tf[12];
    trail.f1 = plan.tf[13];
    trail.f2 = plan.tf[14];
    trail.i0 = plan.reset || clear ? 1 : 0;
    out.push_back({E_LUMIA_TRAIL, trail, gx, gy});
  }
  Params draw = lumiaBase(plan);
  draw.i0 = plan.i[0];
  draw.i1 = plan.i[1];
  draw.i2 = plan.i[2];
  draw.i3 = plan.i[3];
  draw.f0 = plan.f[0];
  draw.f1 = plan.f[1];
  draw.f2 = plan.f[2];
  draw.f3 = plan.f[3];
  draw.f4 = plan.f[4];
  draw.f5 = plan.f[5];
  draw.f6 = plan.f[6];
  draw.f7 = plan.f[7];
  std::copy(std::begin(plan.tab), std::end(plan.tab), std::begin(draw.tab));
  out.push_back({E_SOURCE, draw, (plan.width + 7) / 8, (plan.height + 7) / 8});
  return out;
}

// THE SUTEKH TIME TUNNELLER's passes (gpu_effects.hlsl sutekh*Main): a new
// moment runs the frame (scan lines, the main pass, glow, composite) into the
// slot's buffers and moves the slot's frame store and feedback on; every call
// ends with the draw at the output's size. The layout of the buffers is in
// gpu_effects.hlsl. clear: the buffers are new, or the picture starts afresh.
Params sutekhBase(const SourcePlan& plan) {
  Params p;
  p.kind = static_cast<std::uint32_t>(plan.kind);
  p.width = static_cast<std::uint32_t>(plan.width);
  p.height = static_cast<std::uint32_t>(plan.height);
  p.srcW = static_cast<std::uint32_t>(plan.srcW);
  p.srcH = static_cast<std::uint32_t>(plan.srcH / 4);
  p.frame = plan.seed;
  std::copy(std::begin(plan.tab), std::end(plan.tab), std::begin(p.tab));
  return p;
}

std::vector<LumiaPass> sutekhPasses(SutekhRun& run, const SourcePlan& plan, bool trace, bool clear) {
  std::vector<LumiaPass> out;
  const int IW = plan.srcW, IH = plan.srcH / 4, n = IW * IH;
  const int gx = (IW + 7) / 8, gy = (IH + 7) / 8;
  auto pass = [&](Entry entry, int a, int b, int c, int d) {
    Params p = sutekhBase(plan);
    p.i0 = a;
    p.i1 = b;
    p.i2 = c;
    p.i3 = d;
    // The runner's own numbers (sutekh::kCardRunner): which frames the
    // echoes read, the store's slot written, the raster, the beam.
    // Each echo between the two stored frames either side of its delay, the
    // unrounded gap packed at sutekh::kCardGap (144) -- sutekh::echoSlots, the
    // CPU's, step for step.
    const float gapF = std::clamp(plan.tab[144] > 0.0f ? plan.tab[144] : static_cast<float>(std::max(1, plan.i[1])),
                                  1.0f, 5.0f);
    for (int k = 0; k < 3; ++k) {
      const float delay = gapF * static_cast<float>(k + 1);
      const int back = static_cast<int>(std::floor(delay));
      if (back > run.filled || back >= 16) {
        p.tab[183 + k] = p.tab[190 + k] = -1.0f;
        p.tab[193 + k] = 0.0f;
        continue;
      }
      const int next = std::min({back + 1, run.filled, 15});
      p.tab[183 + k] = static_cast<float>(((run.head - back) % 16 + 16) % 16);
      p.tab[190 + k] = static_cast<float>(((run.head - next) % 16 + 16) % 16);
      p.tab[193 + k] = next > back ? delay - static_cast<float>(back) : 0.0f;
    }
    p.tab[186] = static_cast<float>(run.head);
    p.tab[187] = static_cast<float>(IW);
    p.tab[188] = static_cast<float>(IH);
    p.tab[189] = plan.beam.empty() ? 0.0f : 1.0f;
    out.push_back({entry, p, gx, gy});
  };
  if (trace) {
    if (clear || plan.reset) {
      pass(E_SUTEKH_CLEAR, 0, 0, 0, 0);
      run.filled = 0;
    }
    if ((plan.i[0] & 1) != 0) {
      // Four signals an element, 512 threads across.
      const int elems = (plan.i[2] * IW + 3) / 4;
      pass(E_SUTEKH_LINES, 512, 0, 0, 0);
      out.back().groupsX = 64;
      out.back().groupsY = std::max(1, (elems + 511) / 512 / 8 + 1);
    }
    const int readAt = run.read * n, writeAt = (1 - run.read) * n;
    pass(E_SUTEKH_MAIN, readAt, writeAt, run.head, 0);
    run.finalBuf = 0;
    run.finalAt = writeAt;
    if ((plan.i[0] & 2) != 0) {
      const int rad = std::max(1, plan.i[3]);
      pass(E_SUTEKH_BRIGHT, writeAt, 0, 0, 0);
      pass(E_SUTEKH_BLUR, 0, rad, 0, n);
      pass(E_SUTEKH_BLUR, 1, rad, n, 0);
      pass(E_SUTEKH_BLUR, 0, rad * 2, 0, n);
      pass(E_SUTEKH_BLUR, 1, rad * 2, n, 0);
      pass(E_SUTEKH_GLOW, writeAt, 0, 0, 0);
      run.finalBuf = 1;
      run.finalAt = 2 * n;
    }
    if ((plan.i[0] & 4) != 0) {
      pass(E_SUTEKH_COMPOSITE, run.finalBuf, run.finalAt, 0, 0);
      run.finalBuf = 1;
      run.finalAt = 3 * n;
    }
    run.read = 1 - run.read;
    run.head = (run.head + 1) % 16;
    run.filled = std::min(15, run.filled + 1);
  }
  pass(E_SUTEKH_DRAW, run.finalBuf, run.finalAt, 0, 0);
  out.back().groupsX = (plan.width + 7) / 8;
  out.back().groupsY = (plan.height + 7) / 8;
  return out;
}

// Whichever source's passes this plan takes.
std::vector<LumiaPass> sourcePasses(SlotBase& slot, const SourcePlan& plan, bool trace, bool clear) {
  if (plan.kind == SourcePlan::Sutekh) return sutekhPasses(slot.sutekh, plan, trace, clear);
  return lumiaPasses(plan, trace, clear);
}

#ifdef _WIN32
void releaseLumia(D3DSlot& slot) {
  for (int b = 0; b < LB_COUNT; ++b) {
    releaseCom(slot.lumiaUav[b]);
    releaseCom(slot.lumiaBuf[b]);
  }
  slot.lumiaW = slot.lumiaH = 0;
  slot.lumiaMoment = 0;
  slot.neonWordsKey = slot.neonFloatsKey = 0;
}

bool makeLumia(ID3D11Device* device, D3DSlot& slot, int w, int h) {
  releaseLumia(slot);
  const UINT n = static_cast<UINT>(w) * static_cast<UINT>(h);
  for (int b = 0; b < LB_COUNT; ++b) {
    const UINT stride = b == LB_ACCUM ? 4 : 16;
    const UINT count = b == LB_ACCUM ? n * 4 : n;
    D3D11_BUFFER_DESC desc {};
    desc.ByteWidth = stride * count;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    desc.StructureByteStride = stride;
    D3D11_UNORDERED_ACCESS_VIEW_DESC view {};
    view.Format = DXGI_FORMAT_UNKNOWN;
    view.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    view.Buffer.NumElements = count;
    if (FAILED(device->CreateBuffer(&desc, nullptr, &slot.lumiaBuf[b])) ||
        FAILED(device->CreateUnorderedAccessView(slot.lumiaBuf[b], &view, &slot.lumiaUav[b]))) {
      releaseLumia(slot);
      return false;
    }
  }
  slot.lumiaW = w;
  slot.lumiaH = h;
  return true;
}

// The Tunneller's eight, built the first time one runs on this device (the
// background compile has them by then on the live path; a dump compiles here).
bool d3d11SutekhBuilt(GpuEffects* g) {
  if (g->shaders[kNeonFirst - 1]) return true;
  if (!gSutekhGpuOk.load()) return false;
  for (int e = kSutekhFirst; e < kNeonFirst; ++e) {
    const auto& code = d3d11Bytecode(kEntryNames[e]);
    if (code.empty() || FAILED(g->device->CreateComputeShader(code.data(), code.size(), nullptr, &g->shaders[e]))) {
      std::cerr << "gpu-effects: " << kEntryNames[e] << " did not build -- the Time Tunneller stays on the CPU"
                << std::endl;
      gSutekhGpuOk = false;
      for (int k = kSutekhFirst; k < kNeonFirst; ++k) releaseCom(g->shaders[k]);
      return false;
    }
  }
  return true;
}

// Neon Drift's march, built the first time one runs on this device.
bool d3d11NeonBuilt(GpuEffects* g) {
  if (g->shaders[E_NEON]) return true;
  if (!gNeonGpuOk.load()) return false;
  const auto& code = d3d11Bytecode(kEntryNames[E_NEON]);
  if (code.empty() || FAILED(g->device->CreateComputeShader(code.data(), code.size(), nullptr, &g->shaders[E_NEON]))) {
    std::cerr << "gpu-effects: neonMain did not build -- Neon Drift stays on the CPU" << std::endl;
    gNeonGpuOk = false;
    releaseCom(g->shaders[E_NEON]);
    return false;
  }
  return true;
}

SDL_Texture* d3d11Source(GpuEffects* g, int slotIndex, const SourcePlan& plan) {
  const int w = plan.width;
  const int h = plan.height;
  D3DSlot& slot = g->d3dSlots[slotIndex];
  if (!makeBuf(g->device, slot.buf[ALT], w, h)) return nullptr;
  SDL_Texture* display = ensureDisplay(g, slot, w, h);
  if (!display) return nullptr;
  slot.displayTex = static_cast<ID3D11Texture2D*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
  if (!slot.displayTex) return nullptr;
  const bool fresh = slot.lumiaW != plan.srcW || slot.lumiaH != plan.srcH || slot.sourceKind != plan.kind;
  if (plan.kind == SourcePlan::Sutekh && !d3d11SutekhBuilt(g)) return nullptr;
  if (plan.kind == SourcePlan::NeonDrift && !d3d11NeonBuilt(g)) return nullptr;
  if (fresh && !makeLumia(g->device, slot, plan.srcW, plan.srcH)) return nullptr;
  slot.sourceKind = plan.kind;
  const bool trace = fresh || plan.moment != slot.lumiaMoment;
  SDL_FlushRenderer(g->renderer);   // SDL's queued draws first, in order
  timing::D3D11Ring::Scope timingScope(g->passTiming,
    {timing::PassKind::Source, slotIndex, w, h});
  // A Tunneller's beam, drawn on the CPU: into lumiaA after the two feedback
  // pictures, four floats an element (gpu_effects.hlsl).
  if (trace && plan.kind == SourcePlan::Sutekh && !plan.beam.empty()) {
    const UINT n = static_cast<UINT>(plan.srcW) * static_cast<UINT>(plan.srcH / 4);
    D3D11_BOX box {};
    box.left = 2u * n * 16u;
    box.right = box.left + static_cast<UINT>((plan.beam.size() + 3) / 4 * 16);
    box.bottom = 1;
    box.back = 1;
    std::vector<float> padded((plan.beam.size() + 3) / 4 * 4, 0.0f);
    std::copy(plan.beam.begin(), plan.beam.end(), padded.begin());
    g->context->UpdateSubresource(slot.lumiaBuf[LB_A], 0, &box, padded.data(), 0, 0);
  }
  // Neon Drift's own: the words and the floats, each when it has changed.
  if (plan.kind == SourcePlan::NeonDrift) {
    const UINT room = static_cast<UINT>(plan.srcW) * static_cast<UINT>(plan.srcH) * 16u;
    if (plan.neonWords && !plan.neonWords->empty() && plan.neonWordsKey != slot.neonWordsKey &&
        plan.neonWords->size() * 4u <= room) {
      D3D11_BOX box {};
      box.right = static_cast<UINT>(plan.neonWords->size() * 4u);
      box.bottom = 1;
      box.back = 1;
      g->context->UpdateSubresource(slot.lumiaBuf[LB_ACCUM], 0, &box, plan.neonWords->data(), 0, 0);
      slot.neonWordsKey = plan.neonWordsKey;
    }
    if (plan.neonFloats && !plan.neonFloats->empty() && plan.neonFloatsKey != slot.neonFloatsKey) {
      std::vector<float> padded((plan.neonFloats->size() + 3) / 4 * 4, 0.0f);
      std::copy(plan.neonFloats->begin(), plan.neonFloats->end(), padded.begin());
      if (padded.size() * 4u <= room) {
        D3D11_BOX box {};
        box.right = static_cast<UINT>(padded.size() * 4u);
        box.bottom = 1;
        box.back = 1;
        g->context->UpdateSubresource(slot.lumiaBuf[LB_A], 0, &box, padded.data(), 0, 0);
        slot.neonFloatsKey = plan.neonFloatsKey;
      }
    }
  }
  // Another source writes these buffers too (Lumia's trace, Strata's layers),
  // so Neon Drift's are sent again when it comes back to this slot.
  if (plan.kind != SourcePlan::NeonDrift) slot.neonWordsKey = slot.neonFloatsKey = 0;
  // Swirl's Strata: its layers, into lumiaA from the start.
  if (trace && plan.kind == SourcePlan::SwirlStrata && !plan.data.empty()) {
    D3D11_BOX box {};
    box.left = 0;
    box.right = static_cast<UINT>((plan.data.size() + 3) / 4 * 16);
    box.bottom = 1;
    box.back = 1;
    std::vector<float> padded((plan.data.size() + 3) / 4 * 4, 0.0f);
    std::copy(plan.data.begin(), plan.data.end(), padded.begin());
    g->context->UpdateSubresource(slot.lumiaBuf[LB_A], 0, &box, padded.data(), 0, 0);
  }

  ID3D11UnorderedAccessView* uavs[1 + LB_COUNT] = {slot.buf[ALT].uav};
  for (int b = 0; b < LB_COUNT; ++b) uavs[1 + b] = slot.lumiaUav[b];
  g->context->CSSetUnorderedAccessViews(0, 1 + LB_COUNT, uavs, nullptr);
  g->context->CSSetConstantBuffers(0, 1, &g->constants);
  std::vector<LumiaPass> passes = sourcePasses(slot, plan, trace, fresh);
  // Neon already traced this moment's program: sample it instead of
  // marching again. Other sources keep their existing desk draw.
  bool desk = plan.deskW >= 2 && plan.deskH >= 2 && makeBuf(g->device, slot.desk, plan.deskW, plan.deskH);
  const bool neonDesk = desk && plan.kind == SourcePlan::NeonDrift;
  if (desk && !neonDesk) {
    LumiaPass deskPass = passes.back();
    deskPass.params.width = static_cast<std::uint32_t>(plan.deskW);
    deskPass.params.height = static_cast<std::uint32_t>(plan.deskH);
    deskPass.groupsX = (plan.deskW + 7) / 8;
    deskPass.groupsY = (plan.deskH + 7) / 8;
    passes.push_back(deskPass);
  }
  for (std::size_t k = 0; k < passes.size(); ++k) {
    const LumiaPass& pass = passes[k];
    if (desk && !neonDesk && k + 1 == passes.size()) g->context->CSSetUnorderedAccessViews(0, 1, &slot.desk.uav, nullptr);
    D3D11_MAPPED_SUBRESOURCE mapped {};
    if (FAILED(g->context->Map(g->constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return nullptr;
    std::memcpy(mapped.pData, &pass.params, sizeof(Params));
    g->context->Unmap(g->constants, 0);
    g->context->CSSetShader(g->shaders[pass.entry], nullptr, 0);
    g->context->Dispatch(static_cast<UINT>(pass.groupsX), static_cast<UINT>(pass.groupsY), 1);
  }
  if (neonDesk) {
    // ALT is now a read-only source. Unbind ALL program UAVs before binding
    // its SRV; the resize writes a distinct desk texture with no Lumia buffers.
    ID3D11UnorderedAccessView* noWrites[1 + LB_COUNT] = {};
    g->context->CSSetUnorderedAccessViews(0, 1 + LB_COUNT, noWrites, nullptr);
    if (w == plan.deskW && h == plan.deskH) {
      g->context->CopyResource(slot.desk.tex, slot.buf[ALT].tex);
    } else if (!g->shaders[E_DOWN]) {
      desk = false; // a failed preview must not invalidate the program
    } else {
      const Params params = neonDeskResizeParams(plan);
      D3D11_MAPPED_SUBRESOURCE mapped {};
      if (FAILED(g->context->Map(g->constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        desk = false;
      } else {
        std::memcpy(mapped.pData, &params, sizeof(Params));
        g->context->Unmap(g->constants, 0);
        ID3D11ShaderResourceView* reads[2] = {slot.buf[ALT].srv, slot.buf[ALT].srv};
        g->context->CSSetShaderResources(0, 2, reads);
        g->context->CSSetUnorderedAccessViews(0, 1, &slot.desk.uav, nullptr);
        g->context->CSSetShader(g->shaders[E_DOWN], nullptr, 0);
        g->context->Dispatch(static_cast<UINT>((plan.deskW + 7) / 8),
                             static_cast<UINT>((plan.deskH + 7) / 8), 1);
        ID3D11ShaderResourceView* noReads[2] = {};
        g->context->CSSetShaderResources(0, 2, noReads);
        g->context->CSSetUnorderedAccessViews(0, 1, noWrites, nullptr);
      }
    }
  }
  if (desk) {
    ID3D11Texture2D*& staging = slot.deskStaging[slot.deskNext];
    if (staging) {
      D3D11_TEXTURE2D_DESC have {};
      staging->GetDesc(&have);
      if (static_cast<int>(have.Width) != plan.deskW || static_cast<int>(have.Height) != plan.deskH) {
        releaseCom(staging);
      }
    }
    if (!staging) {
      D3D11_TEXTURE2D_DESC sd {};
      slot.desk.tex->GetDesc(&sd);
      sd.Usage = D3D11_USAGE_STAGING;
      sd.BindFlags = 0;
      sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      g->device->CreateTexture2D(&sd, nullptr, &staging);
    }
    if (staging) {
      g->context->CopyResource(staging, slot.desk.tex);
      slot.deskMoment[slot.deskNext] = plan.moment;
      slot.deskBusy[slot.deskNext] = true;
      slot.deskNext ^= 1;
    }
  }
  ID3D11UnorderedAccessView* none[1 + LB_COUNT] = {};
  g->context->CSSetUnorderedAccessViews(0, 1 + LB_COUNT, none, nullptr);
  g->context->CSSetShader(nullptr, nullptr, 0);
  if (trace) slot.lumiaMoment = plan.moment;
  slot.result = ALT;
  g->context->CopyResource(slot.displayTex, slot.buf[ALT].tex);
  timingScope.complete();
  return display;
}
#endif

#ifdef _WIN32
// A shader cue (ISF): its compute shader, from the HLSL SPIRV-Cross wrote,
// built once per device and kept by the shader's id.
// Null while its code is still being compiled: nothing to draw yet, and no fault.
IsfD3D* d3d11IsfProgram(GpuEffects* g, const isf::Shader& sh) {
  const bool optical = sh.id == deckboy::optical::gpuShaderId;
  std::shared_ptr<IsfCode> compiled;
  // Its launch worker finishes after the core's (warmGpuEffectsShaders), so an
  // output may ask first: it draws on the CPU until then, and never waits here.
  if (optical && gCompileInBackground.load(std::memory_order_relaxed) &&
      !opticalDx11Ready.load(std::memory_order_acquire)) return nullptr;
  if (!optical && !g->isfD3d.count(sh.id)) {
    compiled = isfBytecode(sh);
    if (!compiled) return nullptr;
  }
  const auto [it, inserted] = g->isfD3d.try_emplace(sh.id);
  IsfD3D& p = it->second;
  p.used = ++g->isfProgramUse;
  if (!inserted) return &p;
  trimD3dIsfPrograms(g, sh.id);
  std::string error;
  if (optical) {
    warmOpticalDx11(sh);   // already finished in the live path; direct CLI dumps may prepare here
    error = opticalDx11Problem;
  } else {
    error = compiled->error;
  }
  const auto& code = optical ? opticalDx11Code : compiled->code;
  if (code.empty()) {
    p.problem = "Direct3D 11 would not build it: " + error;
    std::cerr << "gpu-isf: " << sh.path << ": " << p.problem << std::endl;
    return &p;
  }
  if (FAILED(g->device->CreateComputeShader(code.data(), code.size(), nullptr, &p.shader))) {
    p.problem = "Direct3D 11 refused the compiled shader";
    return &p;
  }
  p.bytes = static_cast<UINT>((std::max(sh.uniformBytes, 48) + 15) / 16 * 16);
  D3D11_BUFFER_DESC cb {};
  cb.ByteWidth = p.bytes;
  cb.Usage = D3D11_USAGE_DYNAMIC;
  cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
  cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  if (FAILED(g->device->CreateBuffer(&cb, nullptr, &p.constants))) {
    releaseCom(p.shader);
    p.problem = "no constant buffer";
  }
  return &p;
}

bool d3d11IsfImages(GpuEffects* g, D3DSlot& slot, const isf::Shader& sh) {
  if (slot.isfImportId == sh.id && slot.isfImports.size() == sh.imported.size()) return true;
  dropD3dIsfImports(slot);
  const std::size_t bytes = isfImageBytes(sh);
  std::size_t used = 0;
  for (const auto& entry : g->d3dSlots) used += entry.second.isfImportBytes;
  if (bytes > kIsfGpuImportBudget || used > kIsfGpuImportBudget - bytes) return false;
  if (sh.samplerCount() && !g->d3dIsfSampler) {
    D3D11_SAMPLER_DESC info {};
    info.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    info.AddressU = info.AddressV = info.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    info.MaxAnisotropy = 1;
    info.ComparisonFunc = D3D11_COMPARISON_NEVER;
    info.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(g->device->CreateSamplerState(&info, &g->d3dIsfSampler))) return false;
  }
  for (const auto& image : sh.imported) {
    slot.isfImports.emplace_back();
    auto& b = slot.isfImports.back();
    D3D11_TEXTURE2D_DESC desc {};
    desc.Width = static_cast<UINT>(image.width);
    desc.Height = static_cast<UINT>(image.height);
    desc.MipLevels = desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data {};
    data.pSysMem = image.rgba.data();
    data.SysMemPitch = static_cast<UINT>(image.width * 4);
    if (FAILED(g->device->CreateTexture2D(&desc, &data, &b.tex)) ||
        FAILED(g->device->CreateShaderResourceView(b.tex, nullptr, &b.srv))) {
      dropD3dIsfImports(slot);
      return false;
    }
    b.w = image.width;
    b.h = image.height;
  }
  if (sh.audioFftWidth) {
    D3D11_TEXTURE2D_DESC desc {};
    desc.Width = sh.audioFftWidth;
    desc.Height = 2;
    desc.MipLevels = desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    auto& audio = slot.isfAudio;
    if (FAILED(g->device->CreateTexture2D(&desc, nullptr, &audio.tex)) ||
        FAILED(g->device->CreateShaderResourceView(audio.tex, nullptr, &audio.srv))) {
      dropD3dIsfImports(slot);
      return false;
    }
    audio.w = static_cast<int>(sh.audioFftWidth);
    audio.h = 2;
  }
  slot.isfImportId = sh.id;
  slot.isfImportBytes = bytes;
  return true;
}

static void d3d11IsfAudio(GpuEffects* g, D3DSlot& slot, const SourcePlan& plan) {
  const unsigned width = plan.shader->audioFftWidth;
  if (!width) return;
  const auto serial = plan.isfSpectrum ? plan.isfSpectrum->serial : 0;
  if (slot.isfAudioValid && slot.isfAudioSerial == serial) return;
  std::array<std::uint8_t, isf::kSpectrumTextureBytes> pixels;
  isf::spectrumTexture(plan.isfSpectrum.get(), width, pixels);
  g->context->UpdateSubresource(slot.isfAudio.tex, 0, nullptr, pixels.data(), width * 4, 0);
  slot.isfAudioSerial = serial;
  slot.isfAudioValid = true;
}

SDL_Texture* d3d11Isf(GpuEffects* g, int slotIndex, const SourcePlan& plan) {
  if (!plan.shader || !plan.shader->ok()) return nullptr;
  IsfD3D* const program = d3d11IsfProgram(g, *plan.shader);
  if (!program || !program->shader || !program->constants) return nullptr;
  IsfD3D& prog = *program;
  const int w = plan.width;
  const int h = plan.height;
  std::vector<std::uint8_t> fullBytes, deskBytes;
  isf::packUniforms(*plan.shader, plan.isfValues, plan.isfTime, plan.isfDelta, plan.isfFrame, w, h, plan.isfDate, fullBytes);
  if (plan.deskW >= 2 && plan.deskH >= 2) {
    isf::packUniforms(*plan.shader, plan.isfValues, plan.isfTime, plan.isfDelta, plan.isfFrame, plan.deskW,
                      plan.deskH, plan.isfDate, deskBytes);
  }
  D3DSlot& slot = g->d3dSlots[slotIndex];
  const bool switching = slot.isfImportId != plan.shader->id;
  if (!d3d11IsfImages(g, slot, *plan.shader)) {
    if (switching) trimD3dIsfPrograms(g, plan.shader->id);
    prog.problem = "Direct3D 11 could not upload an imported image (device or 256 MiB texture budget)";
    return nullptr;
  }
  if (switching) trimD3dIsfPrograms(g, plan.shader->id);
  prog.problem.clear();
  std::array<ID3D11ShaderResourceView*, isf::kMaxSamplers> images {};
  std::array<ID3D11SamplerState*, isf::kMaxSamplers> samplers {};
  for (std::size_t i = 0; i < slot.isfImports.size(); ++i) {
    images[i] = slot.isfImports[i].srv;
    samplers[i] = g->d3dIsfSampler;
  }
  // A texture updated before either dispatch; both copies see the same spectrum.
  if (plan.shader->audioFftWidth) {
    d3d11IsfAudio(g, slot, plan);
    images[slot.isfImports.size()] = slot.isfAudio.srv;
    samplers[slot.isfImports.size()] = g->d3dIsfSampler;
  }
  const UINT imageCount = static_cast<UINT>(plan.shader->samplerCount());
  if (!makeBuf(g->device, slot.buf[ALT], w, h)) return nullptr;
  SDL_Texture* display = ensureDisplay(g, slot, w, h);
  if (!display) return nullptr;
  slot.displayTex = static_cast<ID3D11Texture2D*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
  if (!slot.displayTex) return nullptr;
  SDL_FlushRenderer(g->renderer);
  timing::D3D11Ring::Scope timingScope(g->passTiming,
    {timing::PassKind::Source, slotIndex, w, h});
  const auto dispatch = [&](ID3D11UnorderedAccessView* uav, int dw, int dh, const std::vector<std::uint8_t>& bytes) {
    D3D11_MAPPED_SUBRESOURCE mapped {};
    if (FAILED(g->context->Map(prog.constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memset(mapped.pData, 0, prog.bytes);
    std::memcpy(mapped.pData, bytes.data(), std::min<std::size_t>(bytes.size(), prog.bytes));
    g->context->Unmap(prog.constants, 0);
    g->context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
    g->context->CSSetConstantBuffers(0, 1, &prog.constants);
    if (imageCount) {
      g->context->CSSetShaderResources(0, imageCount, images.data());
      g->context->CSSetSamplers(0, imageCount, samplers.data());
    }
    g->context->CSSetShader(prog.shader, nullptr, 0);
    g->context->Dispatch(static_cast<UINT>((dw + 7) / 8), static_cast<UINT>((dh + 7) / 8), 1);
    return true;
  };
  if (!dispatch(slot.buf[ALT].uav, w, h, fullBytes)) return nullptr;
  const bool desk = plan.deskW >= 2 && plan.deskH >= 2 && !deskBytes.empty() &&
                    makeBuf(g->device, slot.desk, plan.deskW, plan.deskH) &&
                    dispatch(slot.desk.uav, plan.deskW, plan.deskH, deskBytes);
  if (desk) {
    ID3D11Texture2D*& staging = slot.deskStaging[slot.deskNext];
    if (staging) {
      D3D11_TEXTURE2D_DESC have {};
      staging->GetDesc(&have);
      if (static_cast<int>(have.Width) != plan.deskW || static_cast<int>(have.Height) != plan.deskH) releaseCom(staging);
    }
    if (!staging) {
      D3D11_TEXTURE2D_DESC sd {};
      slot.desk.tex->GetDesc(&sd);
      sd.Usage = D3D11_USAGE_STAGING;
      sd.BindFlags = 0;
      sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      g->device->CreateTexture2D(&sd, nullptr, &staging);
    }
    if (staging) {
      g->context->CopyResource(staging, slot.desk.tex);
      slot.deskMoment[slot.deskNext] = plan.moment;
      slot.deskBusy[slot.deskNext] = true;
      slot.deskNext ^= 1;
    }
  }
  if (imageCount) {
    images.fill(nullptr);
    samplers.fill(nullptr);
    g->context->CSSetShaderResources(0, imageCount, images.data());
    g->context->CSSetSamplers(0, imageCount, samplers.data());
  }
  ID3D11UnorderedAccessView* none[1] = {};
  g->context->CSSetUnorderedAccessViews(0, 1, none, nullptr);
  g->context->CSSetShader(nullptr, nullptr, 0);
  slot.result = ALT;
  g->context->CopyResource(slot.displayTex, slot.buf[ALT].tex);
  timingScope.complete();
  return display;
}
#endif

#if SDL_VERSION_ATLEAST(3, 4, 0)
void releaseSdlLumia(GpuEffects* g, GpuEffects::SdlSlot& slot) {
  for (auto*& b : slot.lumiaBuf) {
    if (b) SDL_ReleaseGPUBuffer(g->gpu, b);
    b = nullptr;
  }
  slot.lumiaW = slot.lumiaH = 0;
  slot.lumiaMoment = 0;
  slot.neonWordsKey = slot.neonFloatsKey = 0;
}

SDL_Texture* sdlSource(GpuEffects* g, int slotIndex, const SourcePlan& plan) {
  const int w = plan.width;
  const int h = plan.height;
  if (plan.kind == SourcePlan::NeonDrift && !g->pipelines[E_NEON]) return nullptr;   // its march did not build
  GpuEffects::SdlSlot& slot = g->sdlSlots[slotIndex];
  forgetOpticalResult(slot);
  if (!slot.buf[ALT] || slot.bw[ALT] != w || slot.bh[ALT] != h) {
    if (slot.buf[ALT]) SDL_ReleaseGPUTexture(g->gpu, slot.buf[ALT]);
    SDL_GPUTextureCreateInfo info {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    info.width = static_cast<Uint32>(w);
    info.height = static_cast<Uint32>(h);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    slot.buf[ALT] = SDL_CreateGPUTexture(g->gpu, &info);
    if (!slot.buf[ALT]) return nullptr;
    slot.bw[ALT] = w;
    slot.bh[ALT] = h;
  }
  SDL_Texture* display = ensureDisplay(g, slot, w, h);
  if (!display) return nullptr;
  auto* displayTex = static_cast<SDL_GPUTexture*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
  if (!displayTex) return nullptr;
  // The kernels declare the two sampled textures every kernel here does;
  // these passes read none, so a small texture of the slot's own fills them.
  if (!slot.auxTex) {
    SDL_GPUTextureCreateInfo info {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = 2;
    info.height = 2;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    slot.auxTex = SDL_CreateGPUTexture(g->gpu, &info);
    slot.auxW = slot.auxH = slot.auxTex ? 2 : 0;
    if (!slot.auxTex) return nullptr;
  }
  const bool fresh = slot.lumiaW != plan.srcW || slot.lumiaH != plan.srcH || slot.sourceKind != plan.kind;
  if (fresh) {
    releaseSdlLumia(g, slot);
    const Uint32 n = static_cast<Uint32>(plan.srcW) * static_cast<Uint32>(plan.srcH);
    for (int b = 0; b < LB_COUNT; ++b) {
      SDL_GPUBufferCreateInfo info {};
      info.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
      info.size = n * 16;   // four uints, or one float4, a pixel
      slot.lumiaBuf[b] = SDL_CreateGPUBuffer(g->gpu, &info);
      if (!slot.lumiaBuf[b]) {
        releaseSdlLumia(g, slot);
        return nullptr;
      }
    }
    slot.lumiaW = plan.srcW;
    slot.lumiaH = plan.srcH;
  }
  slot.sourceKind = plan.kind;
  const bool trace = fresh || plan.moment != slot.lumiaMoment;

  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu);
  if (!cmd) return nullptr;
  // A Tunneller's beam, drawn on the CPU: into lumiaA after the two feedback
  // pictures, four floats an element (gpu_effects.hlsl). Swirl's Strata's
  // layers: into lumiaA from its start.
  const bool upBeam = plan.kind == SourcePlan::Sutekh && !plan.beam.empty();
  const bool upLayers = plan.kind == SourcePlan::SwirlStrata && !plan.data.empty();
  if (trace && (upBeam || upLayers)) {
    const std::vector<float>& upload = upBeam ? plan.beam : plan.data;
    const Uint32 bytes = static_cast<Uint32>((upload.size() + 3) / 4 * 16);
    if (!slot.sutekhUp || slot.sutekhUpBytes < bytes) {
      if (slot.sutekhUp) SDL_ReleaseGPUTransferBuffer(g->gpu, slot.sutekhUp);
      SDL_GPUTransferBufferCreateInfo info {};
      info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
      info.size = bytes;
      slot.sutekhUp = SDL_CreateGPUTransferBuffer(g->gpu, &info);
      slot.sutekhUpBytes = slot.sutekhUp ? bytes : 0;
    }
    void* mapped = slot.sutekhUp ? SDL_MapGPUTransferBuffer(g->gpu, slot.sutekhUp, true) : nullptr;
    if (!mapped) {
      SDL_CancelGPUCommandBuffer(cmd);
      return nullptr;
    }
    std::memset(mapped, 0, bytes);
    std::memcpy(mapped, upload.data(), upload.size() * sizeof(float));
    SDL_UnmapGPUTransferBuffer(g->gpu, slot.sutekhUp);
    const Uint32 n = static_cast<Uint32>(plan.srcW) * static_cast<Uint32>(plan.srcH / 4);
    SDL_GPUCopyPass* up = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation from {};
    from.transfer_buffer = slot.sutekhUp;
    SDL_GPUBufferRegion to {};
    to.buffer = slot.lumiaBuf[LB_A];
    to.offset = upBeam ? 2u * n * 16u : 0u;
    to.size = bytes;
    SDL_UploadToGPUBuffer(up, &from, &to, false);
    SDL_EndGPUCopyPass(up);
  }
  // Another source writes these buffers too (Lumia's trace, Strata's layers),
  // so Neon Drift's are sent again when it comes back to this slot.
  if (plan.kind != SourcePlan::NeonDrift) slot.neonWordsKey = slot.neonFloatsKey = 0;
  // Neon Drift's own: the words and the floats, each when it has changed.
  if (plan.kind == SourcePlan::NeonDrift) {
    const Uint32 room = static_cast<Uint32>(plan.srcW) * static_cast<Uint32>(plan.srcH) * 16u;
    const bool words = plan.neonWords && !plan.neonWords->empty() && plan.neonWordsKey != slot.neonWordsKey &&
                       plan.neonWords->size() * 4u <= room;
    const Uint32 floatBytes = plan.neonFloats ? static_cast<Uint32>((plan.neonFloats->size() + 3) / 4 * 16) : 0u;
    const bool floats = plan.neonFloats && !plan.neonFloats->empty() && plan.neonFloatsKey != slot.neonFloatsKey &&
                        floatBytes <= room;
    const Uint32 wordBytes = words ? static_cast<Uint32>(plan.neonWords->size() * 4u) : 0u;
    const Uint32 bytes = wordBytes + (floats ? floatBytes : 0u);
    if (bytes > 0) {
      if (!slot.neonUp || slot.neonUpBytes < bytes) {
        if (slot.neonUp) SDL_ReleaseGPUTransferBuffer(g->gpu, slot.neonUp);
        SDL_GPUTransferBufferCreateInfo info {};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = bytes;
        slot.neonUp = SDL_CreateGPUTransferBuffer(g->gpu, &info);
        slot.neonUpBytes = slot.neonUp ? bytes : 0;
      }
      auto* mapped = slot.neonUp ? static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(g->gpu, slot.neonUp, true)) : nullptr;
      if (!mapped) {
        SDL_CancelGPUCommandBuffer(cmd);
        return nullptr;
      }
      if (words) std::memcpy(mapped, plan.neonWords->data(), wordBytes);
      if (floats) {
        std::memset(mapped + wordBytes, 0, floatBytes);
        std::memcpy(mapped + wordBytes, plan.neonFloats->data(), plan.neonFloats->size() * sizeof(float));
      }
      SDL_UnmapGPUTransferBuffer(g->gpu, slot.neonUp);
      SDL_GPUCopyPass* up = SDL_BeginGPUCopyPass(cmd);
      if (words) {
        SDL_GPUTransferBufferLocation from {};
        from.transfer_buffer = slot.neonUp;
        SDL_GPUBufferRegion to {};
        to.buffer = slot.lumiaBuf[LB_ACCUM];
        to.size = wordBytes;
        SDL_UploadToGPUBuffer(up, &from, &to, false);
        slot.neonWordsKey = plan.neonWordsKey;
      }
      if (floats) {
        SDL_GPUTransferBufferLocation from {};
        from.transfer_buffer = slot.neonUp;
        from.offset = wordBytes;
        SDL_GPUBufferRegion to {};
        to.buffer = slot.lumiaBuf[LB_A];
        to.size = floatBytes;
        SDL_UploadToGPUBuffer(up, &from, &to, false);
        slot.neonFloatsKey = plan.neonFloatsKey;
      }
      SDL_EndGPUCopyPass(up);
    }
  }
  SDL_GPUStorageTextureReadWriteBinding out {};
  out.texture = slot.buf[ALT];
  out.cycle = false;
  SDL_GPUStorageBufferReadWriteBinding bufs[LB_COUNT] = {};
  for (int b = 0; b < LB_COUNT; ++b) {
    bufs[b].buffer = slot.lumiaBuf[b];
    bufs[b].cycle = false;   // the trail is kept: never a fresh buffer
  }
  const SDL_GPUTextureSamplerBinding views[2] = {{slot.auxTex, g->sampler}, {slot.auxTex, g->sampler}};
  // A pass each: SDL orders what one compute pass writes before the next
  // reads it, not one dispatch before the next inside a pass.
  const std::vector<LumiaPass> passes = sourcePasses(slot, plan, trace, fresh);
  for (const LumiaPass& pass : passes) {
    SDL_GPUComputePass* cp = SDL_BeginGPUComputePass(cmd, &out, 1, bufs, LB_COUNT);
    SDL_BindGPUComputePipeline(cp, g->pipelines[pass.entry]);
    SDL_BindGPUComputeSamplers(cp, 0, views, 2);
    SDL_PushGPUComputeUniformData(cmd, 0, &pass.params, sizeof(Params));
    SDL_DispatchGPUCompute(cp, static_cast<Uint32>(pass.groupsX), static_cast<Uint32>(pass.groupsY), 1);
    SDL_EndGPUComputePass(cp);
  }
  // Neon desk samples the finished program. Other sources draw again.
  // The desk texture is still downloaded behind the existing fence.
  bool desk = plan.deskW >= 2 && plan.deskH >= 2;
  reapRetiredDeskFences(g);
  if (desk && (!slot.deskTex || slot.deskW != plan.deskW || slot.deskH != plan.deskH) &&
      g->retiredDeskFences.size() + 2 > kMaxRetiredDeskFences) {
    desk = false;  // never interrupt the program for a backed-up preview resize
  }
  if (desk && (!slot.deskTex || slot.deskW != plan.deskW || slot.deskH != plan.deskH)) {
    sdlReleaseDesk(g, slot);
    SDL_GPUTextureCreateInfo info {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    info.width = static_cast<Uint32>(plan.deskW);
    info.height = static_cast<Uint32>(plan.deskH);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    slot.deskTex = SDL_CreateGPUTexture(g->gpu, &info);
    slot.deskW = slot.deskTex ? plan.deskW : 0;
    slot.deskH = slot.deskTex ? plan.deskH : 0;
  }
  const int k = slot.deskNext;
  // A read-back still in flight in this buffer: skip the copy this frame.
  if (desk && slot.deskFence[k]) desk = false;
  if (desk && slot.deskTex && !slot.deskDown[k]) {
    SDL_GPUTransferBufferCreateInfo info {};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size = static_cast<Uint32>(plan.deskW) * static_cast<Uint32>(plan.deskH) * 4;
    slot.deskDown[k] = SDL_CreateGPUTransferBuffer(g->gpu, &info);
  }
  desk = desk && slot.deskTex && slot.deskDown[k];
  const bool neonDesk = desk && plan.kind == SourcePlan::NeonDrift;
  const bool exactDeskCopy = neonDesk && w == plan.deskW && h == plan.deskH;
  if (neonDesk && !exactDeskCopy) {
    if (!g->pipelines[E_DOWN]) {
      desk = false;
    } else {
      const Params params = neonDeskResizeParams(plan);
      SDL_GPUStorageTextureReadWriteBinding smallOut {};
      smallOut.texture = slot.deskTex;
      smallOut.cycle = false;
      // The source compute pass has ended. E_DOWN has two samplers, one
      // storage-write texture and ZERO storage buffers, not Lumia's five.
      const SDL_GPUTextureSamplerBinding programViews[2] =
          {{slot.buf[ALT], g->sampler}, {slot.buf[ALT], g->sampler}};
      SDL_GPUComputePass* cp = SDL_BeginGPUComputePass(cmd, &smallOut, 1, nullptr, 0);
      if (!cp) {
        desk = false;
      } else {
        SDL_BindGPUComputePipeline(cp, g->pipelines[E_DOWN]);
        SDL_BindGPUComputeSamplers(cp, 0, programViews, 2);
        SDL_PushGPUComputeUniformData(cmd, 0, &params, sizeof(Params));
        SDL_DispatchGPUCompute(cp, static_cast<Uint32>((plan.deskW + 7) / 8),
                              static_cast<Uint32>((plan.deskH + 7) / 8), 1);
        SDL_EndGPUComputePass(cp);
      }
    }
  } else if (desk && !neonDesk) {
    LumiaPass deskPass = passes.back();   // the draw
    deskPass.params.width = static_cast<std::uint32_t>(plan.deskW);
    deskPass.params.height = static_cast<std::uint32_t>(plan.deskH);
    SDL_GPUStorageTextureReadWriteBinding smallOut {};
    smallOut.texture = slot.deskTex;
    smallOut.cycle = false;
    SDL_GPUComputePass* cp = SDL_BeginGPUComputePass(cmd, &smallOut, 1, bufs, LB_COUNT);
    SDL_BindGPUComputePipeline(cp, g->pipelines[deskPass.entry]);
    SDL_BindGPUComputeSamplers(cp, 0, views, 2);
    SDL_PushGPUComputeUniformData(cmd, 0, &deskPass.params, sizeof(Params));
    SDL_DispatchGPUCompute(cp, static_cast<Uint32>((plan.deskW + 7) / 8), static_cast<Uint32>((plan.deskH + 7) / 8),
                           1);
    SDL_EndGPUComputePass(cp);
  }
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTextureLocation from {};
  from.texture = slot.buf[ALT];
  SDL_GPUTextureLocation to {};
  to.texture = displayTex;
  SDL_CopyGPUTextureToTexture(copy, &from, &to, static_cast<Uint32>(w), static_cast<Uint32>(h), 1, false);
  if (desk && exactDeskCopy) {
    SDL_GPUTextureLocation deskTo {};
    deskTo.texture = slot.deskTex;
    SDL_CopyGPUTextureToTexture(copy, &from, &deskTo, static_cast<Uint32>(w), static_cast<Uint32>(h), 1, false);
  }
  if (desk) {
    SDL_GPUTextureRegion region {};
    region.texture = slot.deskTex;
    region.w = static_cast<Uint32>(plan.deskW);
    region.h = static_cast<Uint32>(plan.deskH);
    region.d = 1;
    SDL_GPUTextureTransferInfo into {};
    into.transfer_buffer = slot.deskDown[k];
    SDL_DownloadFromGPUTexture(copy, &region, &into);
  }
  SDL_EndGPUCopyPass(copy);
  if (desk) {
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!fence) return nullptr;
    slot.deskFence[k] = fence;
    slot.deskMoment[k] = plan.moment;
    slot.deskNext ^= 1;
  } else if (!SDL_SubmitGPUCommandBuffer(cmd)) {
    return nullptr;
  }
  if (trace) slot.lumiaMoment = plan.moment;
  return display;
}
// MSL on Metal, SPIR-V on Vulkan, offline DXIL for the built-in Optical Lab.
// Editable ISF has no runtime DXIL compiler.
GpuEffects::IsfSdlProgram& sdlIsfPipeline(GpuEffects* g, const isf::Shader& sh) {
  const auto [it, inserted] = g->isfPipes.try_emplace(sh.id);
  auto& program = it->second;
  program.used = ++g->isfProgramUse;
  if (!inserted) return program;
  trimSdlIsfPrograms(g, sh.id);
  auto& slotPipe = program.pipeline;
  const SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(g->gpu);
  SDL_GPUComputePipelineCreateInfo info {};
  if ((formats & SDL_GPU_SHADERFORMAT_MSL) != 0) {
    info.format = SDL_GPU_SHADERFORMAT_MSL;
    info.code = reinterpret_cast<const Uint8*>(sh.msl.data());
    info.code_size = sh.msl.size();
    info.entrypoint = "main0";
  } else if ((formats & SDL_GPU_SHADERFORMAT_SPIRV) != 0) {
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.code = reinterpret_cast<const Uint8*>(sh.spirv.data());
    info.code_size = sh.spirv.size() * sizeof(std::uint32_t);
    info.entrypoint = "main";
  } else if ((formats & SDL_GPU_SHADERFORMAT_DXIL) != 0 && !sh.dxil.empty()) {
    info.format = SDL_GPU_SHADERFORMAT_DXIL;
    info.code = sh.dxil.data();
    info.code_size = sh.dxil.size();
    info.entrypoint = "main";
  } else {
    program.problem =
      "this graphics device (Direct3D 12) needs DXIL, which shaders do not make yet: use a Direct3D 11 output";
    return program;
  }
  info.num_samplers = static_cast<Uint32>(sh.samplerCount());
  info.num_readwrite_storage_textures = 1;
  info.num_uniform_buffers = 1;
  info.threadcount_x = 8;
  info.threadcount_y = 8;
  info.threadcount_z = 1;
  slotPipe = SDL_CreateGPUComputePipeline(g->gpu, &info);
  if (!slotPipe) {
    program.problem = std::string("the graphics device would not build it: ") + SDL_GetError();
    std::cerr << "gpu-isf: " << sh.path << ": " << program.problem << std::endl;
  }
  return program;
}

bool sdlIsfImages(GpuEffects* g, GpuEffects::SdlSlot& slot, const isf::Shader& sh) {
  if (slot.isfImportId == sh.id && slot.isfImports.size() == sh.imported.size()) return true;
  dropSdlIsfImports(g, slot);
  const std::size_t bytes = isfImageBytes(sh);
  std::size_t used = 0;
  for (const auto& entry : g->sdlSlots) used += entry.second.isfImportBytes;
  if (bytes > kIsfGpuImportBudget || used > kIsfGpuImportBudget - bytes) return false;
  if (!sh.samplerCount()) { slot.isfImportId = sh.id; return true; }
  if (!g->isfSampler) {
    SDL_GPUSamplerCreateInfo info {};
    info.min_filter = info.mag_filter = SDL_GPU_FILTER_LINEAR;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    info.address_mode_u = info.address_mode_v = info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    g->isfSampler = SDL_CreateGPUSampler(g->gpu, &info);
    if (!g->isfSampler) return false;
  }
  std::vector<SDL_GPUTransferBuffer*> uploads;
  const auto finish = [&](bool success) {
    for (auto* upload : uploads) {
      if (upload) SDL_ReleaseGPUTransferBuffer(g->gpu, upload);
    }
    if (success) {
      slot.isfImportId = sh.id;
      slot.isfImportBytes = bytes;
    } else {
      dropSdlIsfImports(g, slot);
    }
    return success;
  };
  if (sh.audioFftWidth) {
    SDL_GPUTextureCreateInfo texture {};
    texture.type = SDL_GPU_TEXTURETYPE_2D;
    texture.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    texture.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture.width = sh.audioFftWidth;
    texture.height = 2;
    texture.layer_count_or_depth = texture.num_levels = 1;
    slot.isfAudio = SDL_CreateGPUTexture(g->gpu, &texture);
    if (!slot.isfAudio) return finish(false);
    SDL_GPUTransferBufferCreateInfo upload {};
    upload.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    upload.size = sh.audioFftWidth * 2 * 4;
    slot.isfAudioUpload = SDL_CreateGPUTransferBuffer(g->gpu, &upload);
    if (!slot.isfAudioUpload) return finish(false);
  }
  for (const auto& image : sh.imported) {
    SDL_GPUTextureCreateInfo texture {};
    texture.type = SDL_GPU_TEXTURETYPE_2D;
    texture.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    texture.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture.width = static_cast<Uint32>(image.width);
    texture.height = static_cast<Uint32>(image.height);
    texture.layer_count_or_depth = texture.num_levels = 1;
    slot.isfImports.push_back(SDL_CreateGPUTexture(g->gpu, &texture));
    if (!slot.isfImports.back()) return finish(false);
    SDL_GPUTransferBufferCreateInfo info {};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    info.size = static_cast<Uint32>(image.rgba.size());
    uploads.push_back(SDL_CreateGPUTransferBuffer(g->gpu, &info));
    if (!uploads.back()) return finish(false);
    void* mapped = SDL_MapGPUTransferBuffer(g->gpu, uploads.back(), false);
    if (!mapped) return finish(false);
    std::memcpy(mapped, image.rgba.data(), image.rgba.size());
    SDL_UnmapGPUTransferBuffer(g->gpu, uploads.back());
  }
  if (sh.imported.empty()) return finish(true);
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu);
  if (!cmd) return finish(false);
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  if (!copy) { SDL_CancelGPUCommandBuffer(cmd); return finish(false); }
  for (std::size_t i = 0; i < sh.imported.size(); ++i) {
    const auto& image = sh.imported[i];
    SDL_GPUTextureTransferInfo from {uploads[i], 0, static_cast<Uint32>(image.width), static_cast<Uint32>(image.height)};
    SDL_GPUTextureRegion to {};
    to.texture = slot.isfImports[i];
    to.w = static_cast<Uint32>(image.width);
    to.h = static_cast<Uint32>(image.height);
    to.d = 1;
    SDL_UploadToGPUTexture(copy, &from, &to, false);
  }
  SDL_EndGPUCopyPass(copy);
  return finish(SDL_SubmitGPUCommandBuffer(cmd));
}

// The upload texture and transfer buffer are retained for this slot. Never
// cycle in a new backing allocation if the card falls behind. One pending
// upload fence per slot is the maximum; a busy upload keeps the preceding
// visual snapshot rather than blocking the render thread.
enum class IsfAudioUpload { Ready, Busy, Failed };
static IsfAudioUpload sdlIsfAudio(GpuEffects* g, GpuEffects::SdlSlot& slot, const SourcePlan& plan) {
  const unsigned width = plan.shader->audioFftWidth;
  if (!width) return IsfAudioUpload::Ready;
  const auto serial = plan.isfSpectrum ? plan.isfSpectrum->serial : 0;
  if (slot.isfAudioFence) reclaimIsfAudioFence(g, slot.isfAudioFence);
  if (slot.isfAudioValid && slot.isfAudioSerial == serial) return IsfAudioUpload::Ready;
  if (slot.isfAudioFence) {
    return IsfAudioUpload::Busy;  // no new dispatch with mismatched PCM; no wait or cycling
  }
  reapRetiredIsfAudio(g);
  if (g->isfAudioInFlight >= GpuEffects::kIsfAudioFenceCap) {
    for (auto& entry : g->sdlSlots) {
      if (entry.second.isfAudioFence) reclaimIsfAudioFence(g, entry.second.isfAudioFence);
    }
    if (g->isfAudioInFlight >= GpuEffects::kIsfAudioFenceCap) return IsfAudioUpload::Busy;
  }
  std::array<std::uint8_t, isf::kSpectrumTextureBytes> pixels;
  isf::spectrumTexture(plan.isfSpectrum.get(), width, pixels);
  void* mapped = SDL_MapGPUTransferBuffer(g->gpu, slot.isfAudioUpload, false);
  if (!mapped) return IsfAudioUpload::Failed;
  std::memcpy(mapped, pixels.data(), static_cast<std::size_t>(width) * 2 * 4);
  SDL_UnmapGPUTransferBuffer(g->gpu, slot.isfAudioUpload);
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu);
  if (!cmd) return IsfAudioUpload::Failed;
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  if (!copy) { SDL_CancelGPUCommandBuffer(cmd); return IsfAudioUpload::Failed; }
  SDL_GPUTextureTransferInfo from {slot.isfAudioUpload, 0, width, 2};
  SDL_GPUTextureRegion to {};
  to.texture = slot.isfAudio;
  to.w = width;
  to.h = 2;
  to.d = 1;
  SDL_UploadToGPUTexture(copy, &from, &to, false);
  SDL_EndGPUCopyPass(copy);
  slot.isfAudioFence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
  if (!slot.isfAudioFence) return IsfAudioUpload::Failed;
  ++g->isfAudioInFlight;
  g->isfAudioPeakInFlight = std::max(g->isfAudioPeakInFlight, g->isfAudioInFlight);
  slot.isfAudioSerial = serial;
  slot.isfAudioValid = true;
  return IsfAudioUpload::Ready;
}

SDL_Texture* sdlIsf(GpuEffects* g, int slotIndex, const SourcePlan& plan) {
  if (!plan.shader || !plan.shader->ok()) return nullptr;
  auto& prog = sdlIsfPipeline(g, *plan.shader);
  if (!prog.pipeline) return nullptr;
  const int w = plan.width;
  const int h = plan.height;
  std::vector<std::uint8_t> fullBytes, deskBytes;
  isf::packUniforms(*plan.shader, plan.isfValues, plan.isfTime, plan.isfDelta, plan.isfFrame, w, h, plan.isfDate, fullBytes);
  if (plan.deskW >= 2 && plan.deskH >= 2) {
    isf::packUniforms(*plan.shader, plan.isfValues, plan.isfTime, plan.isfDelta, plan.isfFrame, plan.deskW,
                      plan.deskH, plan.isfDate, deskBytes);
  }
  GpuEffects::SdlSlot& slot = g->sdlSlots[slotIndex];
  const bool optical = plan.shader->id == deckboy::optical::gpuShaderId;
  if (optical) {
    reapOpticalFences(g);
    if (g->opticalInFlight.size() >= kOpticalMaxInFlight) {
      ++g->opticalStats.dropped;
      if (!g->opticalBacklogged) {
        g->opticalBacklogged = true;
        const auto now = std::chrono::steady_clock::now();
        if (g->opticalStats.dropped == 1 || now - g->opticalLastLog >= std::chrono::seconds(1)) {
          g->opticalLastLog = now;
          std::cerr << "gpu-optical: bounded queue full; dropping a procedural moment (submitted="
                    << g->opticalStats.submitted << " dropped=" << g->opticalStats.dropped << ")\n";
        }
      }
      slot.opticalRetryGeneration = plan.opticalGeneration;
      slot.opticalRetryMoment = plan.moment;
      // Reuse only a valid image from the very same TAKE/seek generation and
      // raster. A new cue must fall back to its own CPU preview, not old pixels.
      if (plan.opticalGeneration != 0 && slot.opticalGeneration == plan.opticalGeneration &&
          slot.opticalMoment != 0 && slot.display && slot.w == w && slot.h == h) return slot.display;
      return nullptr;
    }
    slot.opticalRetryGeneration = slot.opticalRetryMoment = 0;
    if (slot.opticalGeneration != plan.opticalGeneration || slot.w != w || slot.h != h)
      forgetOpticalResult(slot);
  } else forgetOpticalResult(slot);
  const bool switching = slot.isfImportId != plan.shader->id;
  if (!sdlIsfImages(g, slot, *plan.shader)) {
    if (switching) trimSdlIsfPrograms(g, plan.shader->id);
    prog.problem = std::string("could not upload an imported image (device or 256 MiB texture budget): ") + SDL_GetError();
    return nullptr;
  }
  if (switching) trimSdlIsfPrograms(g, plan.shader->id);
  prog.problem.clear();
  std::array<SDL_GPUTextureSamplerBinding, isf::kMaxSamplers> images {};
  for (std::size_t i = 0; i < slot.isfImports.size(); ++i) images[i] = {slot.isfImports[i], g->isfSampler};
  if (plan.shader->audioFftWidth) {
    const auto uploaded = sdlIsfAudio(g, slot, plan);
    if (uploaded == IsfAudioUpload::Busy) {
      // Never flash the cue card simply because the tiny transfer has not
      // signalled. Only a completed same-shader/raster picture may be kept.
      return isf::retainBusySpectrumImage(slot.isfAudioDisplayValid && slot.display,
              slot.isfAudioDisplayGeneration, slot.w, slot.h, plan.isfGeneration, w, h)
        ? slot.display : nullptr;
    }
    if (uploaded == IsfAudioUpload::Failed) {
      prog.problem = std::string("could not upload audioFFT spectrum: ") + SDL_GetError();
      return nullptr;
    }
    images[slot.isfImports.size()] = {slot.isfAudio, g->isfSampler};
  }
  const Uint32 imageCount = static_cast<Uint32>(plan.shader->samplerCount());
  auto makeTex = [&](int tw, int th) {
    SDL_GPUTextureCreateInfo info {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    info.width = static_cast<Uint32>(tw);
    info.height = static_cast<Uint32>(th);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    return SDL_CreateGPUTexture(g->gpu, &info);
  };
  if (!slot.buf[ALT] || slot.bw[ALT] != w || slot.bh[ALT] != h) {
    if (slot.buf[ALT]) SDL_ReleaseGPUTexture(g->gpu, slot.buf[ALT]);
    slot.buf[ALT] = makeTex(w, h);
    if (!slot.buf[ALT]) return nullptr;
    slot.bw[ALT] = w;
    slot.bh[ALT] = h;
  }
  if (slot.w != w || slot.h != h) slot.isfAudioDisplayValid = false;
  SDL_Texture* display = ensureDisplay(g, slot, w, h);
  if (!display) return nullptr;
  auto* displayTex = static_cast<SDL_GPUTexture*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
  if (!displayTex) return nullptr;
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu);
  if (!cmd) return nullptr;
  const auto pass = [&](SDL_GPUTexture* target, int dw, int dh, const std::vector<std::uint8_t>& bytes) {
    SDL_GPUStorageTextureReadWriteBinding out {};
    out.texture = target;
    out.cycle = false;
    SDL_GPUComputePass* cp = SDL_BeginGPUComputePass(cmd, &out, 1, nullptr, 0);
    SDL_BindGPUComputePipeline(cp, prog.pipeline);
    if (imageCount) SDL_BindGPUComputeSamplers(cp, 0, images.data(), imageCount);
    SDL_PushGPUComputeUniformData(cmd, 0, bytes.data(), static_cast<Uint32>(bytes.size()));
    SDL_DispatchGPUCompute(cp, static_cast<Uint32>((dw + 7) / 8), static_cast<Uint32>((dh + 7) / 8), 1);
    SDL_EndGPUComputePass(cp);
  };
  pass(slot.buf[ALT], w, h, fullBytes);
  bool desk = plan.deskW >= 2 && plan.deskH >= 2 && !deskBytes.empty();
  reapRetiredDeskFences(g);
  if (desk && (!slot.deskTex || slot.deskW != plan.deskW || slot.deskH != plan.deskH) &&
      g->retiredDeskFences.size() + 2 > kMaxRetiredDeskFences) {
    desk = false;  // never interrupt the program for a backed-up preview resize
  }
  if (desk && (!slot.deskTex || slot.deskW != plan.deskW || slot.deskH != plan.deskH)) {
    sdlReleaseDesk(g, slot);
    slot.deskTex = makeTex(plan.deskW, plan.deskH);
    slot.deskW = slot.deskTex ? plan.deskW : 0;
    slot.deskH = slot.deskTex ? plan.deskH : 0;
  }
  const int k = slot.deskNext;
  if (desk && slot.deskFence[k]) desk = false;   // a read-back still in flight here
  if (desk && slot.deskTex && !slot.deskDown[k]) {
    SDL_GPUTransferBufferCreateInfo info {};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size = static_cast<Uint32>(plan.deskW) * static_cast<Uint32>(plan.deskH) * 4;
    slot.deskDown[k] = SDL_CreateGPUTransferBuffer(g->gpu, &info);
  }
  desk = desk && slot.deskTex && slot.deskDown[k];
  if (desk) pass(slot.deskTex, plan.deskW, plan.deskH, deskBytes);
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTextureLocation from {};
  from.texture = slot.buf[ALT];
  SDL_GPUTextureLocation to {};
  to.texture = displayTex;
  SDL_CopyGPUTextureToTexture(copy, &from, &to, static_cast<Uint32>(w), static_cast<Uint32>(h), 1, false);
  if (desk) {
    SDL_GPUTextureRegion region {};
    region.texture = slot.deskTex;
    region.w = static_cast<Uint32>(plan.deskW);
    region.h = static_cast<Uint32>(plan.deskH);
    region.d = 1;
    SDL_GPUTextureTransferInfo into {};
    into.transfer_buffer = slot.deskDown[k];
    SDL_DownloadFromGPUTexture(copy, &region, &into);
  }
  SDL_EndGPUCopyPass(copy);
  if (desk || optical) {
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!fence) return nullptr;
    if (optical) {
      auto owned = std::shared_ptr<SDL_GPUFence>(fence, [device=g->gpu](SDL_GPUFence* f) {
        SDL_ReleaseGPUFence(device, f);
      });
      g->opticalInFlight.push_back(owned);
      ++g->opticalStats.submitted;
      g->opticalStats.peakInFlight = std::max(g->opticalStats.peakInFlight,
          static_cast<unsigned>(g->opticalInFlight.size()));
      slot.opticalGeneration = plan.opticalGeneration;
      slot.opticalMoment = plan.moment;
      if (desk) slot.opticalDeskFence[k] = std::move(owned);
    }
    if (desk) {
      slot.deskFence[k] = fence;
      slot.deskMoment[k] = plan.moment;
      slot.deskNext ^= 1;
    }
  } else if (!SDL_SubmitGPUCommandBuffer(cmd)) {
    return nullptr;
  }
  if (plan.shader->audioFftWidth) {
    slot.isfAudioDisplayValid = true;
    slot.isfAudioDisplayGeneration = plan.isfGeneration;
  }
  return display;
}
#endif
}  // namespace

IsfAudioQueueStats gpuIsfAudioQueueStats(const GpuEffects* g) {
  IsfAudioQueueStats out {};
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g && g->gpu) {
    out.pending = g->isfAudioInFlight;
    out.peak = g->isfAudioPeakInFlight;
    out.retired = static_cast<std::size_t>(std::count_if(g->retiredIsfAudioFences.begin(),
        g->retiredIsfAudioFences.end(), [](const auto* p) { return p != nullptr; }));
    out.cap = GpuEffects::kIsfAudioFenceCap;
  }
#else
  (void)g;
#endif
  return out;
}

bool gpuEffectsRunIsf(const GpuEffects* g, std::string* why) {
  if (!g) return false;
#ifdef _WIN32
  if (g->device) return true;
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g->gpu) {
    const SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(g->gpu);
    if ((formats & (SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_SPIRV)) != 0) return true;
    if (why) *why = "this graphics device (Direct3D 12) needs DXIL, which shaders do not make yet: use a Direct3D 11 output";
    return false;
  }
#endif
  if (why) *why = "this output has no graphics-card path";
  return false;
}

bool gpuEffectsRunPrecompiledShader(const GpuEffects* g, const isf::Shader& sh, std::string* why) {
  if (!g || !sh.ok()) return false;
#ifdef _WIN32
  if (g->device && !sh.hlsl.empty()) {
    if (sh.id != deckboy::optical::gpuShaderId) return true;
    if (!opticalDx11Ready.load(std::memory_order_acquire)) {
      if (why) *why = "the optical Direct3D 11 bytecode is preparing";
      return false;
    }
    if (opticalDx11Code.empty()) {
      if (why) *why = opticalDx11Problem;
      return false;
    }
    return true;
  }
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g->gpu) {
    const auto formats = SDL_GetGPUShaderFormats(g->gpu);
    if (((formats & SDL_GPU_SHADERFORMAT_MSL) != 0 && !sh.msl.empty()) ||
        ((formats & SDL_GPU_SHADERFORMAT_SPIRV) != 0 && !sh.spirv.empty()) ||
        ((formats & SDL_GPU_SHADERFORMAT_DXIL) != 0 && !sh.dxil.empty())) return true;
  }
#endif
  if (why) *why = "this output has no supported precompiled shader format";
  return false;
}

std::string gpuIsfProblem(const GpuEffects* g, const isf::Shader& sh) {
  if (!g) return {};
#ifdef _WIN32
  if (g->device) {
    auto it = g->isfD3d.find(sh.id);
    return it == g->isfD3d.end() ? std::string() : it->second.problem;
  }
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g->gpu) {
    auto it = g->isfPipes.find(sh.id);
    return it == g->isfPipes.end() ? std::string() : it->second.problem;
  }
#endif
  return {};
}

bool readGpuSourceDesk(GpuEffects* g, int slotIndex, std::vector<std::uint8_t>& rgba, int& w, int& h,
                       std::uint64_t& moment) {
  if (!g) return false;
#ifdef _WIN32
  if (g->device) {
    auto it = g->d3dSlots.find(slotIndex);
    if (it == g->d3dSlots.end()) return false;
    D3DSlot& slot = it->second;
    // The newer copy first (the one written last), then the older.
    for (const int k : {slot.deskNext ^ 1, slot.deskNext}) {
      if (!slot.deskBusy[k] || !slot.deskStaging[k]) continue;
      D3D11_MAPPED_SUBRESOURCE mapped {};
      if (g->context->Map(slot.deskStaging[k], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped) != S_OK) {
        continue;   // still drawing: never wait for it
      }
      D3D11_TEXTURE2D_DESC desc {};
      slot.deskStaging[k]->GetDesc(&desc);
      w = static_cast<int>(desc.Width);
      h = static_cast<int>(desc.Height);
      rgba.resize(static_cast<std::size_t>(w) * h * 4);
      for (int y = 0; y < h; ++y) {
        std::memcpy(rgba.data() + static_cast<std::size_t>(y) * w * 4,
                    static_cast<const std::uint8_t*>(mapped.pData) + static_cast<std::size_t>(y) * mapped.RowPitch,
                    static_cast<std::size_t>(w) * 4);
      }
      g->context->Unmap(slot.deskStaging[k], 0);
      moment = slot.deskMoment[k];
      slot.deskBusy[k] = false;
      if (k == (slot.deskNext ^ 1)) slot.deskBusy[slot.deskNext] = false;
      // If the older copy completed first, keep the newer pending copy alive.
      return true;
    }
    return false;
  }
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g->gpu) {
    auto it = g->sdlSlots.find(slotIndex);
    if (it == g->sdlSlots.end()) return false;
    GpuEffects::SdlSlot& slot = it->second;
    bool got = false;
    for (const int k : {slot.deskNext, slot.deskNext ^ 1}) {   // oldest first; the newer wins
      if (!reclaimSignaledGpuFence(g, slot.deskFence[k])) continue;
      // The query+cleanup above completed this transfer. Retire ownership only
      // after SDL has reclaimed the command that refers to the fence.
      if (slot.opticalDeskFence[k]) slot.opticalDeskFence[k].reset();
      else SDL_ReleaseGPUFence(g->gpu, slot.deskFence[k]);
      slot.deskFence[k] = nullptr;
      // Defensive: a retired preview must never map a released transfer.
      if (!slot.deskDown[k] || slot.deskW <= 0 || slot.deskH <= 0) continue;
      const void* mapped = SDL_MapGPUTransferBuffer(g->gpu, slot.deskDown[k], false);
      if (!mapped) continue;
      w = slot.deskW;
      h = slot.deskH;
      rgba.resize(static_cast<std::size_t>(w) * h * 4);
      std::memcpy(rgba.data(), mapped, rgba.size());
      SDL_UnmapGPUTransferBuffer(g->gpu, slot.deskDown[k]);
      moment = slot.deskMoment[k];
      got = true;
    }
    return got;
  }
#endif
  return false;
}

// THE TRACKER'S SONG ON THE CARD. The engine describes the moment
// (music::Engine::drawList); this draws that list with the output's renderer
// into the slot's own target: each clip frame a texture (uploaded once, kept
// while used), its brightness a colour mod, the punch a bigger destination,
// the invert a blend of (1 - dst) * a + dst * (1 - a), the waveform of a
// sound bars of colour. music::rasterDrawList draws the same list on the CPU
// for the desk and the file render; keep the two in step.
namespace {
constexpr std::size_t kTrackerFrameBudget = 256u << 20;

void trackerForget(GpuEffects* g, std::map<std::pair<const void*, int>, GpuEffects::TrackerFrame>::iterator it) {
  if (it->second.texture) SDL_DestroyTexture(it->second.texture);
  g->trackerBytes -= std::min(g->trackerBytes, it->second.bytes);
  g->trackerFrames.erase(it);
}

SDL_Texture* trackerFrameTexture(GpuEffects* g, const std::shared_ptr<const deckboy::music::Picture>& picture, int index) {
  const auto key = std::make_pair(static_cast<const void*>(picture.get()), index);
  auto it = g->trackerFrames.find(key);
  if (it != g->trackerFrames.end() && it->second.owner.lock() != picture) {
    trackerForget(g, it);   // another Picture at the same address: not this frame
    it = g->trackerFrames.end();
  }
  if (it == g->trackerFrames.end()) {
    const auto& fr = picture->frames[static_cast<std::size_t>(index)];
    SDL_Texture* t = deckboyCreateTexture(g->renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, fr.w, fr.h);
    if (!t) return nullptr;
    SDL_UpdateTexture(t, nullptr, fr.rgba.data(), fr.w * 4);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    GpuEffects::TrackerFrame f;
    f.owner = picture;
    f.texture = t;
    f.bytes = static_cast<std::size_t>(fr.w) * static_cast<std::size_t>(fr.h) * 4u;
    g->trackerBytes += f.bytes;
    it = g->trackerFrames.emplace(key, std::move(f)).first;
  }
  it->second.used = ++g->trackerClock;
  return it->second.texture;
}

void trackerTrim(GpuEffects* g) {
  for (auto it = g->trackerFrames.begin(); it != g->trackerFrames.end();) {
    auto next = std::next(it);
    if (it->second.owner.expired()) trackerForget(g, it);
    it = next;
  }
  while (g->trackerBytes > kTrackerFrameBudget && !g->trackerFrames.empty()) {
    auto oldest = g->trackerFrames.begin();
    for (auto it = g->trackerFrames.begin(); it != g->trackerFrames.end(); ++it) {
      if (it->second.used < oldest->second.used) oldest = it;
    }
    trackerForget(g, oldest);
  }
}

// A tile the processor made, in a texture of its own.
SDL_Texture* trackerTileTexture(GpuEffects* g, int key, const std::vector<std::uint8_t>& done, int w, int h) {
  SDL_Texture*& t = g->trackerTiles[key];
  if (t) {
    float tw = 0, th = 0;
    SDL_GetTextureSize(t, &tw, &th);
    if (static_cast<int>(tw) != w || static_cast<int>(th) != h) {
      SDL_DestroyTexture(t);
      t = nullptr;
    }
  }
  if (!t) t = deckboyCreateTexture(g->renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, w, h);
  if (!t || !SDL_UpdateTexture(t, nullptr, done.data(), w * 4)) return nullptr;
  return t;
}

// A CHANNEL'S TILE THROUGH ITS PICTURE EFFECTS, as a texture to put in the
// frame: on the card when it has every effect in the chain, on the processor
// when it does not -- the same picture either way, as a cue's own chain has.
// The tile is drawn on the processor first, at its size on the output: the
// card's effects take pixels, and ten tiles are one frame's worth of them.
constexpr int kTrackerTileSlots = 1 << 16;   // the effect slots of tiles, clear of the decks' own
std::vector<SDL_Texture*> trackerTilesWithEffects(GpuEffects* g, int slot, const deckboy::music::DrawList& L) {
  namespace music = deckboy::music;
  std::vector<SDL_Texture*> out(L.tiles.size(), nullptr);
  music::PictureMemory& memory = g->trackerMemory[slot];
  std::vector<std::size_t> card, processor;
  for (std::size_t i = 0; i < L.tiles.size(); ++i) {
    const music::TileDraw& D = L.tiles[i];
    if (!D.effects || D.x1 - D.x0 < 2 || D.y1 - D.y0 < 2) continue;
    (gpuEffectsSupportStackFor(g,*D.effects) ? card : processor).push_back(i);
    (void) memory.channels[D.channel];
  }
  fx::detail::RowPool::instance().run(static_cast<int>(card.size()), [&](int k) {
    const music::TileDraw& D = L.tiles[card[static_cast<std::size_t>(k)]];
    music::rasterTileAlone(L, D, memory.channels.at(D.channel).pixels);
  });
  for (const std::size_t i : card) {
    const music::TileDraw& D = L.tiles[i];
    out[i] = runGpuEffects(g, kTrackerTileSlots + slot * 16 + D.channel, memory.channels[D.channel].pixels.data(),
                           D.x1 - D.x0, D.y1 - D.y0, *D.effects, music::tileEffectContext(L, D));
    if (!out[i]) processor.push_back(i);   // the card would not: the processor's is the same picture
  }
  music::runTilesEffects(L, processor, memory);
  for (const std::size_t i : processor) {
    out[i] = trackerTileTexture(g, slot * 16 + L.tiles[i].channel, memory.channels[L.tiles[i].channel].pixels,
                                L.tiles[i].x1 - L.tiles[i].x0, L.tiles[i].y1 - L.tiles[i].y0);
  }
  return out;
}

SDL_Texture* drawTrackerOnCard(GpuEffects* g, int slot, const SourcePlan& plan) {
  if (!g->renderer || !plan.tracker) return nullptr;
  const deckboy::music::DrawList& L = *plan.tracker;
  SDL_Renderer* r = g->renderer;
  SDL_Texture*& target = g->trackerTargets[slot];
  if (target) {
    float tw = 0, th = 0;
    SDL_GetTextureSize(target, &tw, &th);
    if (static_cast<int>(tw) != plan.width || static_cast<int>(th) != plan.height) {
      SDL_DestroyTexture(target);
      target = nullptr;
    }
  }
  if (!target) {
    target = deckboyCreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, plan.width, plan.height);
    if (!target) return nullptr;
  }
  // The tiles that have effects first, before the renderer is pointed here.
  const std::vector<SDL_Texture*> treated = trackerTilesWithEffects(g, slot, L);
  // The renderer's state is the output's: put back what this changes.
  SDL_Texture* previous = SDL_GetRenderTarget(r);
  Uint8 pr = 0, pg = 0, pb = 0, pa = 0;
  SDL_GetRenderDrawColor(r, &pr, &pg, &pb, &pa);
  SDL_BlendMode previousBlend = SDL_BLENDMODE_NONE;
  SDL_GetRenderDrawBlendMode(r, &previousBlend);
  if (!SDL_SetRenderTarget(r, target)) return nullptr;
  SDL_SetRenderClipRect(r, nullptr);
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
  SDL_RenderClear(r);
  const SDL_BlendMode invertBlend =
    SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE_MINUS_DST_COLOR, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                               SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
  const float ox = static_cast<float>(plan.trackerX), oy = static_cast<float>(plan.trackerY);
  const auto fill = [&](float x0, float y0, float x1, float y1, std::uint32_t rgb, double alpha) {
    if (x1 <= x0 || y1 <= y0 || alpha <= 0.0) return;
    SDL_SetRenderDrawBlendMode(r, alpha >= 1.0 ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, static_cast<Uint8>((rgb >> 16) & 255), static_cast<Uint8>((rgb >> 8) & 255),
                           static_cast<Uint8>(rgb & 255), static_cast<Uint8>(std::clamp(alpha, 0.0, 1.0) * 255.0));
    const SDL_FRect box {ox + x0, oy + y0, x1 - x0, y1 - y0};
    SDL_RenderFillRect(r, &box);
  };
  std::vector<SDL_FRect> bars;
  for (std::size_t tile = 0; tile < L.tiles.size(); ++tile) {
    const deckboy::music::TileDraw& D = L.tiles[tile];
    if (D.x1 <= D.x0 || D.y1 <= D.y0) continue;
    const SDL_Rect clip {plan.trackerX + D.x0, plan.trackerY + D.y0, D.x1 - D.x0, D.y1 - D.y0};
    SDL_SetRenderClipRect(r, &clip);
    fill(static_cast<float>(D.x0), static_cast<float>(D.y0), static_cast<float>(D.x1), static_cast<float>(D.y1), 0, 1.0);
    if (treated[tile]) {
      SDL_SetTextureColorMod(treated[tile], 255, 255, 255);
      SDL_SetTextureBlendMode(treated[tile], SDL_BLENDMODE_BLEND);   // over the black, where an effect cut it out
      const SDL_FRect dst {static_cast<float>(clip.x), static_cast<float>(clip.y), static_cast<float>(clip.w),
                           static_cast<float>(clip.h)};
      SDL_RenderTexture(r, treated[tile], nullptr, &dst);
    } else if (D.picture && D.frame >= 0 && static_cast<std::size_t>(D.frame) < D.picture->frames.size() &&
        D.dw > 0 && D.dh > 0) {
      if (SDL_Texture* t = trackerFrameTexture(g, D.picture, D.frame)) {
        const Uint8 b = static_cast<Uint8>(std::clamp(D.bright, 0.0, 1.0) * 255.0);
        SDL_SetTextureColorMod(t, b, b, b);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
        const SDL_FRect src {static_cast<float>(D.sx), static_cast<float>(D.sy), static_cast<float>(D.sw),
                             static_cast<float>(D.sh)};
        const SDL_FRect dst {ox + static_cast<float>(D.dx), oy + static_cast<float>(D.dy), static_cast<float>(D.dw),
                             static_cast<float>(D.dh)};
        SDL_RenderTexture(r, t, &src, &dst);
      }
    } else if (!D.bars.empty()) {
      fill(static_cast<float>(D.x0), static_cast<float>(D.y0), static_cast<float>(D.x1), static_cast<float>(D.y1),
           D.colour, D.wash);
      bars.clear();
      for (std::size_t i = 0; i + 2 < D.bars.size(); i += 3) {
        if (D.bars[i + 2] <= D.bars[i + 1]) continue;
        bars.push_back(SDL_FRect {ox + static_cast<float>(D.bars[i]), oy + static_cast<float>(D.bars[i + 1]),
                                  static_cast<float>(D.barW), static_cast<float>(D.bars[i + 2] - D.bars[i + 1])});
      }
      if (!bars.empty()) {
        SDL_SetRenderDrawBlendMode(r, D.barAlpha >= 1.0 ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r, static_cast<Uint8>((D.colour >> 16) & 255), static_cast<Uint8>((D.colour >> 8) & 255),
                               static_cast<Uint8>(D.colour & 255),
                               static_cast<Uint8>(std::clamp(D.barAlpha, 0.0, 1.0) * 255.0));
        SDL_RenderFillRects(r, bars.data(), static_cast<int>(bars.size()));
      }
    }
    if (D.invert > 0.0 && !treated[tile] && SDL_SetRenderDrawBlendMode(r, invertBlend)) {
      const Uint8 a = static_cast<Uint8>(std::clamp(D.invert, 0.0, 1.0) * 255.0);
      SDL_SetRenderDrawColor(r, a, a, a, a);
      const SDL_FRect box {static_cast<float>(clip.x), static_cast<float>(clip.y), static_cast<float>(clip.w),
                           static_cast<float>(clip.h)};
      SDL_RenderFillRect(r, &box);
    }
    if (D.dark > 0.0) {
      fill(static_cast<float>(D.x0), static_cast<float>(D.y0), static_cast<float>(D.x1), static_cast<float>(D.y1), 0,
           D.dark);
    }
    if (D.borderW > 0) {
      const float x0 = static_cast<float>(D.x0), y0 = static_cast<float>(D.y0);
      const float x1 = static_cast<float>(D.x1), y1 = static_cast<float>(D.y1), lw = static_cast<float>(D.borderW);
      fill(x0, y0, x1, y0 + lw, D.accent, D.borderAlpha);
      fill(x0, y1 - lw, x1, y1, D.accent, D.borderAlpha);
      fill(x0, y0 + lw, x0 + lw, y1 - lw, D.accent, D.borderAlpha);
      fill(x1 - lw, y0 + lw, x1, y1 - lw, D.accent, D.borderAlpha);
    }
  }
  SDL_SetRenderClipRect(r, nullptr);
  SDL_SetRenderTarget(r, previous);
  SDL_SetRenderDrawBlendMode(r, previousBlend);
  SDL_SetRenderDrawColor(r, pr, pg, pb, pa);
  trackerTrim(g);
  return target;
}
}  // namespace

bool gpuOpticalSourceCanRetry(GpuEffects* g, int slotIndex, const SourcePlan& plan) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g && g->gpu && plan.shader && plan.shader->id == deckboy::optical::gpuShaderId) {
    const auto it = g->sdlSlots.find(slotIndex);
    if (it == g->sdlSlots.end()) return false;
    const auto& slot = it->second;
    if (slot.opticalRetryMoment == 0 || slot.opticalRetryMoment != plan.moment || slot.opticalRetryGeneration != plan.opticalGeneration)
      return false;
    reapOpticalFences(g);
    return g->opticalInFlight.size() < kOpticalMaxInFlight;
  }
#else
  (void)g; (void)slotIndex; (void)plan;
#endif
  return false;
}
OpticalGpuStats gpuOpticalSourceStats(GpuEffects* g) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g && g->gpu) {
    reapOpticalFences(g);
    auto stats = g->opticalStats;
    stats.bounded = true;
    stats.inFlight = static_cast<unsigned>(g->opticalInFlight.size());
    return stats;
  }
#else
  (void)g;
#endif
  return {};
}

#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
#ifdef _WIN32
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
static bool d3d11FilamentEncode(GpuEffects* g,GpuEffects::LiquidD3dTarget& t,const fg::Plan& p){
  const auto make=[&](ID3D11Buffer*& b,ID3D11UnorderedAccessView*& v,UINT bytes,UINT stride){
    if(b&&v)return true;
    D3D11_BUFFER_DESC d{};d.ByteWidth=bytes;d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    d.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;d.StructureByteStride=stride;
    D3D11_UNORDERED_ACCESS_VIEW_DESC u{};u.Format=DXGI_FORMAT_UNKNOWN;u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;u.Buffer.NumElements=bytes/stride;
    return SUCCEEDED(g->device->CreateBuffer(&d,nullptr,&b))&&SUCCEEDED(g->device->CreateUnorderedAccessView(b,&u,&v));
  };
  if(!make(t.accum,t.accumView,static_cast<UINT>(fg::accumBytes),4)||
     !make(t.segments,t.segmentView,static_cast<UINT>(fg::segmentBytes),16))return false;
  for(auto*& b:t.uniforms)if(!b){
    D3D11_BUFFER_DESC d{};d.ByteWidth=sizeof(fg::Uniform);d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    if(FAILED(g->device->CreateBuffer(&d,nullptr,&b)))return false;
  }
  // Initialize/copy all fixed storage before dispatch, only after the lease's fence signalled.
  g->context->UpdateSubresource(t.segments,0,nullptr,p.geometry.segments.data(),0,0);
  for(UINT stage=0;stage<3;++stage){auto u=p.u;u.stage=stage;g->context->UpdateSubresource(t.uniforms[stage],0,nullptr,&u,0,0);}
  g->context->CSSetShader(g->filamentShader,nullptr,0);
  ID3D11UnorderedAccessView* views[3]={t.write.uav,t.accumView,t.segmentView};
  ID3D11UnorderedAccessView* none[3]={};
  for(UINT stage=0;stage<3;++stage){
    g->context->CSSetConstantBuffers(0,1,&t.uniforms[stage]);
    g->context->CSSetUnorderedAccessViews(0,3,views,nullptr);
    g->context->Dispatch(stage==1?1u:(p.u.width+7)/8,stage==1?(p.u.count+63)/64:(p.u.height+7)/8,1);
    g->context->CSSetUnorderedAccessViews(0,3,none,nullptr);
  }
  g->context->CSSetShader(nullptr,nullptr,0);
  return true;
}
#endif
static SDL_Texture* d3d11LiquidSource(GpuEffects* g,int owner,const SourcePlan& plan){
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  const bool filament=bool(plan.filament);
  if(filament ? !g->filamentShader : (!g->liquidShader||!g->constants))return nullptr;
#else
  if(!g->liquidShader||!g->constants)return nullptr;
#endif
  // At most two outstanding commands, never wait for a new source picture.
  for(std::size_t i=0;i<lg::kSourceSlots;++i){
    auto& lease=g->liquidPool.slots[i];auto& t=g->liquidD3dTargets[i];
    if(!lease.pending||lease.poisoned||!t.fence)continue;
    const HRESULT q=g->context->GetData(t.fence,nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if(q==S_OK)g->liquidPool.completed(i);
    else if(FAILED(q)){g->liquidPool.poison(i);g->liquidAvailable=false;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
      g->filamentAvailable=false;
#endif
      return nullptr;}
  }
  const auto c=g->liquidPool.claim(owner,plan.width,plan.height,plan.moment);
  if(c.decision==lg::Decision::Refuse)return nullptr;
  auto& t=g->liquidD3dTargets[c.index];
  if(c.decision==lg::Decision::Cached)return t.display;
  const auto abort=[&]()->SDL_Texture*{g->liquidPool.aborted(c.index);
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
    if(filament){g->filamentAvailable=false;}else
#endif
    {g->liquidAvailable=false;}
    return nullptr;};
  // Flush SDL draws before reusing/destroying a display texture.
  if(!SDL_FlushRenderer(g->renderer))return abort();
  if(!makeBuf(g->device,t.write,plan.width,plan.height))return abort();
  SDL_Texture* display=ensureDisplay(g,t,plan.width,plan.height);
  if(!display)return abort();
  auto* output=static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(SDL_GetTextureProperties(display),SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER,nullptr));
  if(!output)return abort();
  if(!t.fence){D3D11_QUERY_DESC q{};q.Query=D3D11_QUERY_EVENT;if(FAILED(g->device->CreateQuery(&q,&t.fence)))return abort();}
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  if(filament){
    if(!d3d11FilamentEncode(g,t,*plan.filament))return abort();
  } else
#endif
  {
  D3D11_MAPPED_SUBRESOURCE map{};
  if(FAILED(g->context->Map(g->constants,0,D3D11_MAP_WRITE_DISCARD,0,&map)))return abort();
  std::memcpy(map.pData,plan.liquid.get(),sizeof(lg::Params));g->context->Unmap(g->constants,0);
  g->context->CSSetConstantBuffers(0,1,&g->constants);
  g->context->CSSetShader(g->liquidShader,nullptr,0);
  g->context->CSSetUnorderedAccessViews(0,1,&t.write.uav,nullptr);
  g->context->Dispatch(static_cast<UINT>((plan.width+7)/8),static_cast<UINT>((plan.height+7)/8),1);
  ID3D11UnorderedAccessView* none=nullptr;g->context->CSSetUnorderedAccessViews(0,1,&none,nullptr);
  g->context->CSSetShader(nullptr,nullptr,0);
  }
  g->context->CopyResource(output,t.write.tex);
  g->context->End(t.fence);g->liquidPool.submitted(c.index,plan.moment);
  return display;
}
#endif
#if SDL_VERSION_ATLEAST(3,4,0)
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
static bool sdlFilamentEncode(GpuEffects* g,GpuEffects::LiquidSdlTarget& t,const fg::Plan& p,SDL_GPUCommandBuffer* cmd){
  const auto make=[&](SDL_GPUBuffer*& b,Uint32 size){
    if(b)return true;
    SDL_GPUBufferCreateInfo i{};i.usage=SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;i.size=size;
    b=SDL_CreateGPUBuffer(g->gpu,&i);return b!=nullptr;
  };
  if(!make(t.accum,static_cast<Uint32>(fg::accumBytes))||!make(t.segments,static_cast<Uint32>(fg::segmentBytes)))return false;
  if(!t.segmentUpload){SDL_GPUTransferBufferCreateInfo i{};i.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;i.size=static_cast<Uint32>(fg::segmentBytes);t.segmentUpload=SDL_CreateGPUTransferBuffer(g->gpu,&i);}
  if(!t.segmentUpload)return false;
  void* data=SDL_MapGPUTransferBuffer(g->gpu,t.segmentUpload,false);if(!data)return false;
  std::memcpy(data,p.geometry.segments.data(),fg::segmentBytes);SDL_UnmapGPUTransferBuffer(g->gpu,t.segmentUpload);
  auto* up=SDL_BeginGPUCopyPass(cmd);if(!up)return false;
  SDL_GPUTransferBufferLocation from{};from.transfer_buffer=t.segmentUpload;
  SDL_GPUBufferRegion to{};to.buffer=t.segments;to.size=static_cast<Uint32>(fg::segmentBytes);
  SDL_UploadToGPUBuffer(up,&from,&to,false);SDL_EndGPUCopyPass(up);
  SDL_GPUStorageTextureReadWriteBinding dst{};dst.texture=t.write;dst.cycle=false;
  SDL_GPUStorageBufferReadWriteBinding bufs[2]{};bufs[0].buffer=t.accum;bufs[1].buffer=t.segments;
  // A distinct compute pass per dependency, not three dispatches in one pass.
  for(Uint32 stage=0;stage<3;++stage){auto* pass=SDL_BeginGPUComputePass(cmd,&dst,1,bufs,2);if(!pass)return false;
    auto u=p.u;u.stage=stage;SDL_BindGPUComputePipeline(pass,g->filamentPipeline);
    SDL_PushGPUComputeUniformData(cmd,0,&u,sizeof u);
    SDL_DispatchGPUCompute(pass,stage==1?1u:(u.width+7)/8,stage==1?(u.count+63)/64:(u.height+7)/8,1);
    SDL_EndGPUComputePass(pass);
  }
  return true;
}
#endif
static SDL_Texture* sdlLiquidSource(GpuEffects* g,int owner,const SourcePlan& plan){
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  const bool filament=bool(plan.filament);
  if(filament ? !g->filamentPipeline : !g->liquidPipeline)return nullptr;
#else
  if(!g->liquidPipeline)return nullptr;
#endif
  for(std::size_t i=0;i<lg::kSourceSlots;++i){
    auto& lease=g->liquidPool.slots[i];auto& t=g->liquidSdlTargets[i];
    if(lease.pending&&!lease.poisoned&&t.fence&&reclaimSignaledGpuFence(g,t.fence)){
      SDL_ReleaseGPUFence(g->gpu,t.fence);t.fence=nullptr;g->liquidPool.completed(i);
    }
  }
  const auto c=g->liquidPool.claim(owner,plan.width,plan.height,plan.moment);
  if(c.decision==lg::Decision::Refuse)return nullptr;
  auto& t=g->liquidSdlTargets[c.index];if(c.decision==lg::Decision::Cached)return t.display;
  const auto abort=[&]()->SDL_Texture*{g->liquidPool.aborted(c.index);
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
    if(filament){g->filamentAvailable=false;}else
#endif
    {g->liquidAvailable=false;}
    return nullptr;};
  if(!SDL_FlushRenderer(g->renderer))return abort();
  if(!t.write||t.ww!=plan.width||t.hh!=plan.height){
    if(t.write)SDL_ReleaseGPUTexture(g->gpu,t.write);
    t.write=nullptr;t.ww=t.hh=0;
    SDL_GPUTextureCreateInfo info{};info.type=SDL_GPU_TEXTURETYPE_2D;info.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER|SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    info.width=static_cast<Uint32>(plan.width);info.height=static_cast<Uint32>(plan.height);info.layer_count_or_depth=1;info.num_levels=1;
    t.write=SDL_CreateGPUTexture(g->gpu,&info);if(!t.write)return abort();t.ww=plan.width;t.hh=plan.height;
  }
  SDL_Texture* display=ensureDisplay(g,t,plan.width,plan.height);if(!display)return abort();
  auto* output=static_cast<SDL_GPUTexture*>(SDL_GetPointerProperty(SDL_GetTextureProperties(display),SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER,nullptr));
  if(!output)return abort();
  SDL_GPUCommandBuffer* cmd=SDL_AcquireGPUCommandBuffer(g->gpu);if(!cmd)return abort();
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  if(filament){if(!sdlFilamentEncode(g,t,*plan.filament,cmd)){SDL_CancelGPUCommandBuffer(cmd);return abort();}} else
#endif
  {
  SDL_GPUStorageTextureReadWriteBinding dst{};dst.texture=t.write;dst.cycle=false;
  auto* pass=SDL_BeginGPUComputePass(cmd,&dst,1,nullptr,0);
  if(!pass){SDL_CancelGPUCommandBuffer(cmd);return abort();}
  SDL_BindGPUComputePipeline(pass,g->liquidPipeline);
  SDL_PushGPUComputeUniformData(cmd,0,plan.liquid.get(),sizeof(lg::Params));
  SDL_DispatchGPUCompute(pass,static_cast<Uint32>((plan.width+7)/8),static_cast<Uint32>((plan.height+7)/8),1);
  SDL_EndGPUComputePass(pass);
  }
  auto* copy=SDL_BeginGPUCopyPass(cmd);if(!copy){SDL_CancelGPUCommandBuffer(cmd);return abort();}
  SDL_GPUTextureLocation from{};from.texture=t.write;
  SDL_GPUTextureLocation to{};to.texture=output;
  SDL_CopyGPUTextureToTexture(copy,&from,&to,static_cast<Uint32>(plan.width),static_cast<Uint32>(plan.height),1,false);
  SDL_EndGPUCopyPass(copy);
  t.fence=SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
  if(!t.fence){g->liquidPool.poison(c.index);g->liquidAvailable=false;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
    g->filamentAvailable=false;
#endif
    return nullptr;}
  g->liquidPool.submitted(c.index,plan.moment);return display;
}
#endif
#endif
void releaseGpuLiquidSource(GpuEffects* g,int slot){
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  if(g)g->liquidPool.retire(slot);
#else
  (void)g;(void)slot;
#endif
}
SDL_Texture* runGpuSource(GpuEffects* g, int slot, const SourcePlan& plan) {
  if(plan.kind!=SourcePlan::LiquidSources)releaseGpuLiquidSource(g,slot);
  if(plan.kind==SourcePlan::LiquidSources){
    if(!g||slot<0)return nullptr;
#if defined(_WIN32) && defined(DECKBOY_EXPERIMENTAL_LIQUID_GPU)
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
    attachD3dFamilies(g,plan.filament?kFamilyFilament:kFamilyLiquid);
#else
    attachD3dFamilies(g,kFamilyLiquid);
#endif
#endif
    dropIsfSlot(g,slot);dropTrackerSlot(g,slot);
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
    if(plan.filament){
      if(!g->filamentAvailable||plan.liquid||!fg::valid(*plan.filament)||
         plan.filament->u.width!=static_cast<std::uint32_t>(plan.width)||
         plan.filament->u.height!=static_cast<std::uint32_t>(plan.height))return nullptr;
    } else
#endif
    if(!g||!g->liquidAvailable||!plan.liquid||!lg::validExtent(plan.width,plan.height)||
      plan.liquid->width!=static_cast<std::uint32_t>(plan.width)||plan.liquid->height!=static_cast<std::uint32_t>(plan.height)||
      !lg::valid(*plan.liquid))return nullptr;
#ifdef _WIN32
    if(g->device)return d3d11LiquidSource(g,slot,plan);
#endif
#if SDL_VERSION_ATLEAST(3,4,0)
    if(g->gpu)return sdlLiquidSource(g,slot,plan);
#endif
#endif
    return nullptr;
  }
  if (plan.kind != SourcePlan::Isf) dropIsfSlot(g, slot);
  if (g && plan.kind == SourcePlan::Tracker && plan.width >= 2 && plan.height >= 2) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
    if (auto it = g->sdlSlots.find(slot); it != g->sdlSlots.end()) forgetOpticalResult(it->second);
#endif
    return drawTrackerOnCard(g, slot, plan);
  }
  dropTrackerSlot(g, slot);
  if (!g || plan.kind == SourcePlan::None || plan.width < 2 || plan.height < 2 || plan.srcW < 2 ||
      plan.srcH < 2) {
    return nullptr;
  }
  if (plan.kind == SourcePlan::Isf) {
#ifdef _WIN32
    if (g->device) return d3d11Isf(g, slot, plan);
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
    if (g->gpu) return sdlIsf(g, slot, plan);
#endif
    return nullptr;
  }
#ifdef _WIN32
  if (g->device) return d3d11Source(g, slot, plan);
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g->gpu) return sdlSource(g, slot, plan);
#endif
  return nullptr;
}

bool gpuMatteCanSubmit(GpuEffects* g) {
  if(!g) return false;
#ifdef _WIN32
  if(g->device) return g->shaders[E_TRANS]!=nullptr;
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if(g->gpu) return sdlMatteCanSubmit(g);
#endif
  return false;
}
SDL_Texture* lastGpuMatte(GpuEffects* g,int slot,std::uint64_t generation,int w,int h) {
  if(!g || !generation) return nullptr;
#ifdef _WIN32
  if(g->device) {
    auto it=g->d3dSlots.find(slot);
    return it!=g->d3dSlots.end() && it->second.matteGeneration==generation &&
           it->second.w==w && it->second.h==h ? it->second.display : nullptr;
  }
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if(g->gpu) {
    auto it=g->sdlSlots.find(slot);
    return it!=g->sdlSlots.end() && it->second.matteGeneration==generation &&
           it->second.w==w && it->second.h==h ? it->second.display : nullptr;
  }
#endif
  return nullptr;
}
SDL_Texture* runGpuMatteTransitionHdr(GpuEffects* g, int slot, const TransitionSource& source,
                                      const TransitionPlan& p, std::string* whyNot) {
  std::string why = "HDR matte requires a supported renderer and valid plan";
  SDL_Texture* result = nullptr;
#ifdef _WIN32
  const bool valid = g && p.style == TransitionPlan::Matte && source.texture && source.matteGeneration &&
    p.width > 0 && p.height > 0 && p.width <= 16384 && p.height <= 16384 &&
    p.matteWidth > 0 && p.matteHeight > 0 && p.matteWidth <= 16384 && p.matteHeight <= 16384 &&
    p.matteSourceWidth > 0 && p.matteSourceHeight > 0 && p.matteSourceWidth <= 16384 && p.matteSourceHeight <= 16384 &&
    p.i[1] >= 0 && p.i[1] <= 32768 && p.i[0] >= -32768 && p.i[0] <= 98303 &&
    p.i[2] >= 0 && p.i[2] <= 2 && p.i[3] >= 0 && p.i[3] <= 255 && ((p.i[3]>>1)&3) <= 2 &&
    std::all_of(std::begin(p.matteGeometry),std::end(p.matteGeometry),[](float v){return std::isfinite(v);}) &&
    p.matteGeometry[2] > 0 && p.matteGeometry[3] > 0 && p.matteGeometry[6] > 0 && p.matteGeometry[7] > 0;
  if (valid) result = d3d11MatteTransitionHdr(g, slot, source, p, why);
#elif SDL_VERSION_ATLEAST(3, 4, 0)
  result = sdlMatteTransitionHdr(g, slot, source, p, why);
#else
  (void)g; (void)slot; (void)source; (void)p;
#endif
  if (whyNot) *whyNot = why;
  return result;
}

SDL_Texture* runGpuTransitionHdr(GpuEffects* g, int slot, SDL_Texture* linearPicture,
                                 const TransitionPlan& plan, std::string* whyNot) {
  std::string why;
  SDL_Texture* result = nullptr;
#ifdef _WIN32
  result = d3d11TransitionHdr(g, slot, linearPicture, plan, why);
#elif SDL_VERSION_ATLEAST(3, 4, 0)
  result = sdlTransitionHdr(g, slot, linearPicture, plan, why);
#else
  (void)g; (void)slot; (void)linearPicture; (void)plan;
  why = "this build has no high-precision shaders";
#endif
  if (whyNot) *whyNot = why;
  return result;
}

SDL_Texture* runGpuTransition(GpuEffects* g, int slot, const TransitionSource& source, const TransitionPlan& plan) {
  releaseGpuLiquidSource(g,slot);
  if(g && plan.style==TransitionPlan::Matte) {
    // Validate the integer arithmetic/raster contract before allocating.
    if((!source.texture && !source.rgba && !source.decoderTexture2D) || !source.matteGeneration || plan.width<1 || plan.height<1 || plan.width>16384 || plan.height>16384 ||
       plan.matteWidth<1 || plan.matteHeight<1 || plan.matteWidth>16384 || plan.matteHeight>16384 ||
       plan.i[1]<0 || plan.i[1]>32768 || plan.i[0]<-32768 || plan.i[0]>98303 ||
       plan.i[2]<0 || plan.i[2]>2 || plan.i[3]<0 || plan.i[3]>255 || ((plan.i[3]>>1)&3)>2 ||
       plan.matteSourceWidth<1 || plan.matteSourceHeight<1 || plan.matteSourceWidth>16384 || plan.matteSourceHeight>16384 ||
       !std::all_of(std::begin(plan.matteGeometry),std::end(plan.matteGeometry),[](float v){return std::isfinite(v);}) ||
       plan.matteGeometry[2]<=0 || plan.matteGeometry[3]<=0 || plan.matteGeometry[6]<=0 || plan.matteGeometry[7]<=0) return nullptr;
#ifdef _WIN32
    if(g->device) return d3d11MatteTransition(g,slot,source,plan);
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
    if(g->gpu) return sdlMatteTransition(g,slot,source,plan);
#endif
    return nullptr;
  }
  if (!g || plan.style == TransitionPlan::None || plan.width < 2 || plan.height < 2 || plan.aux.empty()) {
    return nullptr;
  }
#ifdef _WIN32
  if (g->device) return d3d11Transition(g, slot, source, plan);
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g->gpu) return sdlTransition(g, slot, source, plan);
#endif
  return nullptr;
}

#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
static SDL_Texture* liquidDisplay(GpuEffects* g,std::size_t i){
 if(!g->liquidPool.slots[i].valid)return nullptr;
#ifdef _WIN32
 if(g->device)return g->liquidD3dTargets[i].display;
#endif
#if SDL_VERSION_ATLEAST(3,4,0)
 if(g->gpu)return g->liquidSdlTargets[i].display;
#endif
 return nullptr;
}
#endif
bool readGpuEffectsResult(GpuEffects* g, int slot, std::vector<std::uint8_t>& rgba, int& w, int& h) {
  if (!g) return false;
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  if(const int i=g->liquidPool.activeIndex(slot);i>=0)return readGpuEffectsTexture(g,liquidDisplay(g,static_cast<std::size_t>(i)),rgba,w,h);
#endif
  if (auto it = g->trackerTargets.find(slot); it != g->trackerTargets.end() && it->second) {
    // The tracker's picture is a render target: read it back through the renderer.
    SDL_Renderer* r = g->renderer;
    SDL_Texture* previous = SDL_GetRenderTarget(r);
    if (!SDL_SetRenderTarget(r, it->second)) return false;
    SDL_Surface* got = SDL_RenderReadPixels(r, nullptr);
    SDL_SetRenderTarget(r, previous);
    if (!got) return false;
    SDL_Surface* rgba32 = SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(got);
    if (!rgba32) return false;
    w = rgba32->w;
    h = rgba32->h;
    rgba.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    for (int y = 0; y < h; ++y) {
      std::memcpy(rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u,
                  static_cast<const std::uint8_t*>(rgba32->pixels) + static_cast<std::size_t>(y) * rgba32->pitch,
                  static_cast<std::size_t>(w) * 4u);
    }
    SDL_DestroySurface(rgba32);
    return true;
  }
#ifdef _WIN32
  if (g->device) return d3d11Read(g, slot, rgba, w, h);
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g->gpu) return sdlRead(g, slot, rgba, w, h);
#endif
  return false;
}

SDL_Texture* copyGpuEffectsResult(GpuEffects* g, int slot) {
  if (!g) return nullptr;
  if (auto it = g->trackerTargets.find(slot); it != g->trackerTargets.end() && it->second) {
    // The tracker's picture: drawn into a texture of the caller's own.
    float tw = 0, th = 0;
    SDL_GetTextureSize(it->second, &tw, &th);
    SDL_Texture* copy = deckboyCreateTexture(g->renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET,
                                             static_cast<int>(tw), static_cast<int>(th));
    if (!copy) return nullptr;
    SDL_Renderer* r = g->renderer;
    SDL_Texture* previous = SDL_GetRenderTarget(r);
    SDL_BlendMode blend = SDL_BLENDMODE_NONE;
    SDL_GetTextureBlendMode(it->second, &blend);
    bool ok = SDL_SetRenderTarget(r, copy);
    if (ok) {
      SDL_SetTextureBlendMode(it->second, SDL_BLENDMODE_NONE);
      ok = SDL_RenderTexture(r, it->second, static_cast<const SDL_FRect*>(nullptr), static_cast<const SDL_FRect*>(nullptr));
      SDL_SetTextureBlendMode(it->second, blend);
      SDL_SetRenderTarget(r, previous);
    }
    if (!ok) {
      SDL_DestroyTexture(copy);
      return nullptr;
    }
    return copy;
  }
  SDL_Texture* display = nullptr;
  int w = 0, h = 0;
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  if(const int i=g->liquidPool.activeIndex(slot);i>=0){
    display=liquidDisplay(g,static_cast<std::size_t>(i));
    if(!display)return nullptr;
    w=g->liquidPool.slots[static_cast<std::size_t>(i)].w;h=g->liquidPool.slots[static_cast<std::size_t>(i)].h;
  }
#endif
#ifdef _WIN32
  if (!display && g->device) {
    auto it = g->d3dSlots.find(slot);
    if (it == g->d3dSlots.end() || !it->second.displayTex) return nullptr;
    display = it->second.display;
    w = it->second.w;
    h = it->second.h;
  }
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (!display && g->gpu) {
    auto it = g->sdlSlots.find(deepSlot(slot));   // only one of the two is there
    if (it == g->sdlSlots.end()) it = g->sdlSlots.find(slot);
    if (it == g->sdlSlots.end() || !it->second.display) return nullptr;
    display = it->second.display;
    w = it->second.w;
    h = it->second.h;
  }
#endif
  if (!display || w <= 0 || h <= 0) return nullptr;
  const bool half = SDL_GetNumberProperty(SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_FORMAT_NUMBER, 0) ==
                    SDL_PIXELFORMAT_RGBA64_FLOAT;
  SDL_Texture* copy = half ? halfFloatTexture(g->renderer, w, h)
                           : deckboyCreateTexture(g->renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
  if (!copy) return nullptr;
  bool ok = false;
#ifdef _WIN32
  if (g->device) {
    auto* from = static_cast<ID3D11Texture2D*>(
      SDL_GetPointerProperty(SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
    auto* to = static_cast<ID3D11Texture2D*>(
      SDL_GetPointerProperty(SDL_GetTextureProperties(copy), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
    if (from && to) {
      SDL_FlushRenderer(g->renderer);
      g->context->CopyResource(to, from);
      ok = true;
    }
  }
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g->gpu) {
    auto* from = static_cast<SDL_GPUTexture*>(
      SDL_GetPointerProperty(SDL_GetTextureProperties(display), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
    auto* to = static_cast<SDL_GPUTexture*>(
      SDL_GetPointerProperty(SDL_GetTextureProperties(copy), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
    SDL_GPUCommandBuffer* cmd = (from && to) ? SDL_AcquireGPUCommandBuffer(g->gpu) : nullptr;
    if (cmd) {
      SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
      SDL_GPUTextureLocation src {};
      src.texture = from;
      SDL_GPUTextureLocation dst {};
      dst.texture = to;
      SDL_CopyGPUTextureToTexture(pass, &src, &dst, static_cast<Uint32>(w), static_cast<Uint32>(h), 1, false);
      SDL_EndGPUCopyPass(pass);
      ok = SDL_SubmitGPUCommandBuffer(cmd);
    }
  }
#endif
  if (!ok) {
    SDL_DestroyTexture(copy);
    return nullptr;
  }
  return copy;
}

bool readGpuEffectsTexture(GpuEffects* g, SDL_Texture* texture, std::vector<std::uint8_t>& rgba, int& w, int& h) {
  if (!g || !texture) return false;
  float fw = 0.0f, fh = 0.0f;
  if (!SDL_GetTextureSize(texture, &fw, &fh) || fw < 1.0f || fh < 1.0f) return false;
  w = static_cast<int>(fw);
  h = static_cast<int>(fh);
#ifdef _WIN32
  if (g->device) {
    auto* tex = static_cast<ID3D11Texture2D*>(
      SDL_GetPointerProperty(SDL_GetTextureProperties(texture), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
    if (!tex) return false;
    D3D11_TEXTURE2D_DESC desc {};
    tex->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    ID3D11Texture2D* staging = nullptr;
    if (FAILED(g->device->CreateTexture2D(&desc, nullptr, &staging))) return false;
    SDL_FlushRenderer(g->renderer);
    g->context->CopyResource(staging, tex);
    D3D11_MAPPED_SUBRESOURCE mapped {};
    bool ok = SUCCEEDED(g->context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped));
    if (ok) {
      rowsToRgba(mapped, desc.Format, w, h, rgba);
      g->context->Unmap(staging, 0);
    }
    staging->Release();
    return ok;
  }
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (g->gpu) {
    auto* tex = static_cast<SDL_GPUTexture*>(
      SDL_GetPointerProperty(SDL_GetTextureProperties(texture), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
    if (!tex) return false;
    const Uint32 bytes = static_cast<Uint32>(w * h * 4);
    SDL_GPUTransferBufferCreateInfo info {};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size = bytes;
    SDL_GPUTransferBuffer* down = SDL_CreateGPUTransferBuffer(g->gpu, &info);
    if (!down) return false;
    bool ok = false;
    if (SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu)) {
      SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
      SDL_GPUTextureRegion region {};
      region.texture = tex;
      region.w = static_cast<Uint32>(w);
      region.h = static_cast<Uint32>(h);
      region.d = 1;
      SDL_GPUTextureTransferInfo to {down, 0, static_cast<Uint32>(w), static_cast<Uint32>(h)};
      SDL_DownloadFromGPUTexture(pass, &region, &to);
      SDL_EndGPUCopyPass(pass);
      if (SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd)) {
        SDL_WaitForGPUFences(g->gpu, true, &fence, 1);
        SDL_ReleaseGPUFence(g->gpu, fence);
        if (void* mapped = SDL_MapGPUTransferBuffer(g->gpu, down, false)) {
          rgba.assign(static_cast<const std::uint8_t*>(mapped), static_cast<const std::uint8_t*>(mapped) + bytes);
          SDL_UnmapGPUTransferBuffer(g->gpu, down);
          ok = true;
        }
      }
    }
    SDL_ReleaseGPUTransferBuffer(g->gpu, down);
    return ok;
  }
#endif
  return false;
}

bool moveGpuEffectsSlot(GpuEffects* g, int from, int to) {
  if (!g || from == to || from < 0 || to < 0) return false;
  const auto tile = g->trackerTiles.lower_bound(from * 16);
  bool exists = g->trackerTargets.count(from) || g->trackerMemory.count(from) ||
    (tile != g->trackerTiles.end() && tile->first / 16 == from);
#ifdef _WIN32
  exists = exists || g->d3dSlots.count(from);
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  exists = exists || g->sdlSlots.count(from) || g->sdlSlots.count(deepSlot(from));
#endif
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  exists=exists||g->liquidPool.activeIndex(from)>=0;
#endif
  return exists && remapGpuEffectsSlots(g, {{from, to}, {to, -1}});
}

void pruneGpuPickupHistory(GpuEffects* g,int slot,const std::vector<fx::CueEffect>* stack){
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
 if(!g)return;
 const bool active=g->pickupAvailable&&stack&&std::any_of(stack->begin(),stack->end(),[](const fx::CueEffect& e){return e.kind==CueEffectKind::PickupTube&&!e.bypassed&&(e.amount>.0005f||e.lfo[4].on);});
#ifdef _WIN32
 if(g->context){if(!active){if(auto it=g->d3dSlots.find(slot);it!=g->d3dSlots.end()&&it->second.pickupSlot.reserved)releaseD3dPickup(g,it->second);}collectD3dPickup(g);}
#endif
#if SDL_VERSION_ATLEAST(3,4,0)
 if(g->gpu){
  const auto let=[&](int s){if(auto it=g->sdlSlots.find(s);it!=g->sdlSlots.end()&&it->second.pickupSlot.reserved)releaseSdlPickup(g,it->second);};
  if(!active){let(slot);if(slot<kPartStep){let(deepSlot(slot));for(std::size_t i=0;i<static_cast<std::size_t>(kMostParts);++i)let(deepSlot(partSlot(slot,i)));}}
  collectSdlPickup(g);
 }
#endif
#else
 (void)g;(void)slot;(void)stack;
#endif
}
static void releaseGpuEffectsSlotImpl(GpuEffects* g, int slot, bool wait) {
  if (!g) return;
#ifdef _WIN32
  releaseHdrPartsFrom(g, slot, 0);
#endif
  releaseGpuLiquidSource(g,slot);
  dropIsfSlot(g, slot);
  dropTrackerSlot(g, slot);
#ifdef _WIN32
  if (auto it = g->d3dSlots.find(slot); it != g->d3dSlots.end()) {
    releaseVp(it->second);
    releaseUpscaleTimers(it->second);
    releaseNv12Views(it->second);
    for (auto& b : it->second.buf) releaseBuf(b);
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
    releaseD3dTapePhysical(g,it->second);
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
    releaseD3dPickup(g,it->second);
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
    releaseD3dRsmpsHistory(g,it->second);
#endif
    releaseCom(it->second.staging);
    releaseCom(it->second.auxSrv);
    releaseCom(it->second.auxTex);
    for (auto*& v : it->second.matteViews) releaseCom(v);
    releaseBuf(it->second.matteStill);
    for (int b = 0; b < 5; ++b) {
      releaseCom(it->second.lumiaUav[b]);
      releaseCom(it->second.lumiaBuf[b]);
    }
    releaseBuf(it->second.desk);
    for (auto*& t : it->second.deskStaging) releaseCom(t);
    if (it->second.display) SDL_DestroyTexture(it->second.display);
    g->d3dSlots.erase(it);
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
    collectD3dPickup(g);
#endif
  }
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  releaseDeepSlots(g, slot);
  if (auto it = g->sdlSlots.find(slot); it != g->sdlSlots.end()) {
    if (wait) {
      SDL_WaitForGPUIdle(g->gpu);
      reapOpticalFences(g);
    }
    sdlReleaseSlot(g, it->second);
    g->sdlSlots.erase(it);
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
    collectSdlPickup(g,wait);
#endif
  }
#endif
}

void releaseGpuEffectsSlot(GpuEffects* g, int slot) { releaseGpuEffectsSlotImpl(g, slot, true); }
void releaseGpuMatteSlot(GpuEffects* g,int slot) { releaseGpuEffectsSlotImpl(g,slot,false); }

bool remapGpuEffectsSlots(GpuEffects* g, const std::map<int, int>& asked) {
  if (!g) return true;
  using namespace deckboy::core::outputcache;
  std::map<int, int> slots = asked;
#ifdef _WIN32
  // An HDR stack's parts go where their slot goes (runGpuEffectsHdr).
  for (const auto& [old, next] : asked) {
    for (std::size_t i = 0; i < static_cast<std::size_t>(kMostParts); ++i) {
      if (g->d3dSlots.count(partSlot(old, i)) || (next >= 0 && g->d3dSlots.count(partSlot(next, i)))) {
        slots[partSlot(old, i)] = next < 0 ? -1 : partSlot(next, i);
      }
    }
  }
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  for (const auto& [old, next] : asked) {
    if (old >= kPartStep) continue;
    for (int i = -1; i < kMostParts; ++i) {
      const auto place = [&](int s) { return deepSlot(i < 0 ? s : partSlot(s, static_cast<std::size_t>(i))); };
      if (g->sdlSlots.count(place(old)) || (next >= 0 && g->sdlSlots.count(place(next)))) {
        slots[place(old)] = next < 0 ? -1 : place(next);
      }
    }
  }
#endif
  std::set<int> keys;
  const auto collect = [&](const auto& bySlot) { for (const auto& entry : bySlot) keys.insert(entry.first); };
  collect(g->trackerTargets);
  collect(g->trackerMemory);
  for (const auto& entry : g->trackerTiles) keys.insert(entry.first / 16);
#ifdef _WIN32
  collect(g->d3dSlots);
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  collect(g->sdlSlots);
#endif
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  for(const auto& s:g->liquidPool.slots)if(s.active)keys.insert(s.owner);
#endif
  std::set<int> targets;
  for (int old : keys) {
    const int next = destination(slots, old);
    if (next >= 0 && !targets.insert(next).second) return false;
  }
#if SDL_VERSION_ATLEAST(3, 4, 0)
  // One wait per affected output, and none for a pure owner permutation.
  for (const auto& entry : g->sdlSlots) {
    if (destination(slots, entry.first) < 0) {
      SDL_WaitForGPUIdle(g->gpu);
      reapOpticalFences(g);
      break;
    }
  }
#endif
  for (int old : keys) {
    if (destination(slots, old) < 0) releaseGpuEffectsSlotImpl(g, old, false);
  }
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  // Removed leases have already been retired by releaseGpuEffectsSlotImpl.
  // Rename active identities only; no transient GPU resource or fence moves.
  for(auto& s:g->liquidPool.slots)if(s.active)s.owner=destination(slots,s.owner);
#endif
  remap(g->trackerTargets, slots);
  remap(g->trackerMemory, slots);
  SlotMap tileSlots;
  for (const auto& entry : g->trackerTiles) {
    const int next = destination(slots, entry.first / 16);
    tileSlots[entry.first] = next < 0 ? -1 : next * 16 + entry.first % 16;
  }
  remap(g->trackerTiles, tileSlots);
#ifdef _WIN32
  remap(g->d3dSlots, slots);
#endif
#if SDL_VERSION_ATLEAST(3, 4, 0)
  remap(g->sdlSlots, slots);
#endif
  return true;
}

void warmGpuEffectsShaders() {
  deckboy::optical::warmGpuShader();
#ifdef _WIN32
  // Everything but the Tunneller: the outputs wait for these. Its eight are
  // compiled only when a Tunneller first asks for the card (gpuSutekhReady):
  // compiled here, at every launch, they kept the processor busy for the
  // first seconds and a dissolve taken then stalled (check_output_edges).
  for (int e = 0; e < kSutekhFirst; ++e) d3d11Bytecode(kEntryNames[e]);
  gCodeWarmComplete.store(true, std::memory_order_release);
  deepCode().ready();   // on a thread of its own, at low priority
  if (const auto optical = deckboy::optical::readyGpuShader()) warmOpticalDx11(*optical);
#endif
}

bool gpuSutekhReady() {
  if (!gSutekhGpuOk.load()) return false;
#ifdef _WIN32
  if (gSutekhCodeDone.load(std::memory_order_acquire)) return true;
  // The first ask starts the compile, on a thread of its own at low priority;
  // the Tunneller draws on the CPU until it is done.
  static std::atomic<bool> started {false};
  if (!started.exchange(true)) {
    std::thread([] {
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
      for (int e = kSutekhFirst; e < kNeonFirst; ++e) d3d11Bytecode(kEntryNames[e]);
      gSutekhCodeDone.store(true, std::memory_order_release);
    }).detach();
  }
  return false;
#else
  return true;
#endif
}

bool gpuNeonReady() {
  if (!gNeonGpuOk.load()) return false;
#ifdef _WIN32
  if (gNeonCodeDone.load(std::memory_order_acquire)) return true;
  // As the Tunneller's: the first ask compiles it on a thread of its own, at
  // low priority, and Neon Drift draws on the CPU until it is done.
  static std::atomic<bool> started {false};
  if (!started.exchange(true)) {
    std::thread([] {
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
      d3d11Bytecode(kEntryNames[E_NEON]);
      gNeonCodeDone.store(true, std::memory_order_release);
    }).detach();
  }
  return false;
#else
  return true;
#endif
}

void setGpuShadersCompileInBackground(bool background) {
  gBuildInBackground.store(background, std::memory_order_relaxed);
#ifdef _WIN32
  gCompileInBackground.store(background, std::memory_order_relaxed);
  gNoCompileThread.store(background ? GetCurrentThreadId() : 0, std::memory_order_relaxed);
#endif
}

void prepareGpuEffectsCode(const std::vector<fx::CueEffect>& stack) {
#ifdef _WIN32
  if (cpuForced()) return;
  const unsigned wanted = familiesFor(stack, false);
  if (wanted & kFamilyMosh) moshCode().ready();
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  if (wanted & kFamilyTapePhysical) (void) tapePhysicalCode().ready(), (void) deepTapePhysicalCode().ready();
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  if (wanted & kFamilyPickup) (void) pickupCode().ready(), (void) deepPickupCode().ready();
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  if (wanted & kFamilyRsmps) (void) rsmpsCode().ready(), (void) deepRsmpsCode().ready();
#endif
#else
  (void) stack;
#endif
}

void prepareGpuLiquidCode(bool filament) {
#if defined(_WIN32) && defined(DECKBOY_EXPERIMENTAL_LIQUID_GPU)
  if (cpuForced()) return;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  if (filament) {
    filamentCode().ready();
    return;
  }
#endif
  liquidCode().ready();
#endif
  (void) filament;
}

void prepareGpuShaderCueCode(const isf::Shader& shader) {
#ifdef _WIN32
  if (!cpuForced() && shader.ok() && !shader.hlsl.empty()) isfBytecode(shader);
#else
  (void) shader;
#endif
}

void keepGpuShaderCode([[maybe_unused]] const dbfs::path& folder) {
#ifdef _WIN32
  std::error_code ec;
  dbfs::create_directories(folder, ec);
  if (ec) return;
  wchar_t file[MAX_PATH] = {};
  const HMODULE compiler = LoadLibraryW(L"d3dcompiler_47.dll");
  if (!compiler || GetModuleFileNameW(compiler, file, MAX_PATH) == 0) return;
  const auto size = dbfs::file_size(file, ec);
  const auto made = dbfs::last_write_time(file, ec).time_since_epoch().count();
  if (ec) return;
  gKept.compiler = mixed(mixed(14695981039346656037ull, &size, sizeof size), &made, sizeof made);
  // What no start has read for two months goes.
  const auto old = dbfs::file_time_type::clock::now() - std::chrono::hours(24 * 60);
  for (dbfs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code each;
    if (it->is_regular_file(each) && it->last_write_time(each) < old && !each) dbfs::remove(it->path(), each);
  }
  gKept.folder = folder;
#endif
}

void useShippedGpuShaderCode([[maybe_unused]] const dbfs::path& folder) {
#ifdef _WIN32
  std::error_code ec;
  if (dbfs::is_directory(folder, ec)) gKept.shipped = folder;
#endif
}

bool gpuShadersCompiling() {
#ifdef _WIN32
  return gCompilesRunning.load(std::memory_order_relaxed) > 0;
#else
  return false;
#endif
}

int gpuShaderCode([[maybe_unused]] const dbfs::path& folder, [[maybe_unused]] bool make) {
#ifdef _WIN32
  std::error_code ec;
  if (make) dbfs::create_directories(folder, ec);
  if (!dbfs::is_directory(folder, ec)) {
    std::printf("shader code: there is no folder for it\n");
    return 1;
  }
  gKept = {};
  if (make) {
    gKept.folder = folder;
    gKept.compiler = kAnyCompiler;
  } else {
    gKept.shipped = folder;
    gNeverCompile.store(true);
  }
  deckboy::optical::warmGpuShader();
  std::vector<FamilyCode*> families {&deepCode(), &deepRsmpsCode(), &deepTapePhysicalCode(), &deepPickupCode()};
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  families.push_back(&tapePhysicalCode());
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  families.push_back(&pickupCode());
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  families.push_back(&rsmpsCode());
#endif
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  families.push_back(&liquidCode());
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  families.push_back(&filamentCode());
#endif
#endif
  const auto optical = deckboy::optical::readyGpuShader();
  std::vector<std::function<void()>> jobs;
  for (FamilyCode* family : families) jobs.push_back([family] { family->compile(); });
  if (optical) jobs.push_back([&] { warmOpticalDx11(*optical); });
  for (int e = E_COUNT - 1; e >= 0; --e) jobs.push_back([e] { d3d11Bytecode(kEntryNames[e]); });
  std::atomic<std::size_t> next {0};
  std::vector<std::thread> crew;
  for (unsigned i = 0; i < std::max(1u, std::thread::hardware_concurrency()); ++i) {
    crew.emplace_back([&] {
      for (std::size_t j; (j = next.fetch_add(1)) < jobs.size();) jobs[j]();
    });
  }
  for (std::thread& t : crew) t.join();
  int there = 0, missing = 0;
  const auto count = [&](const std::string& name, const std::vector<char>& code) {
    ++(code.empty() ? missing : there);
    if (code.empty()) std::printf("shader code: %s is MISSING\n", name.c_str());
  };
  for (int e = 0; e < E_COUNT; ++e) count(kEntryNames[e], d3d11Bytecode(kEntryNames[e]));
  for (FamilyCode* family : families) {
    if (family->code.empty()) count(family->name, {});
    for (std::size_t i = 0; i < family->code.size(); ++i) count(std::string(family->name) + " " + std::to_string(i + 1), family->code[i]);
  }
  if (optical) count("the optical lab", opticalDx11Code);
  std::printf("shader code: %d kernels %s, %d missing\n", there, make ? "made" : "came with this copy", missing);
  return missing == 0 ? 0 : 1;
#else
  std::printf("shader code: Direct3D 11 only\n");
  return 3;
#endif
}

bool gpuEffectsHdrPending([[maybe_unused]] const std::vector<fx::CueEffect>& stack) {
#ifdef _WIN32
  if (cpuForced() || !gCompileInBackground.load(std::memory_order_relaxed)) return false;
  // Every one is asked, so what is missing is under way together and nothing
  // waits for its turn.
  bool pending = !deepCode().ready();
  const unsigned wanted = familiesFor(stack, true);
  if (wanted & kFamilyRsmps) pending = !deepRsmpsCode().ready() || pending;
  if (wanted & kFamilyTapePhysical) pending = !deepTapePhysicalCode().ready() || pending;
  if (wanted & kFamilyPickup) pending = !deepPickupCode().ready() || pending;
  return gpuEffectsCodePending(stack) || pending;
#else
  return false;
#endif
}

bool gpuEffectsCodePending(const std::vector<fx::CueEffect>& stack) {
#ifdef _WIN32
  const unsigned wanted = familiesFor(stack, true);
  if ((wanted & kFamilyMosh) && !moshCode().ready()) return true;
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  if ((wanted & kFamilyTapePhysical) && !tapePhysicalCode().ready()) return true;
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  if ((wanted & kFamilyPickup) && !pickupCode().ready()) return true;
#endif
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  if ((wanted & kFamilyRsmps) && !rsmpsCode().ready()) return true;
#endif
#else
  (void) stack;
#endif
  return false;
}

bool gpuEffectsShadersReady(SDL_Renderer* renderer) {
#ifdef _WIN32
  const char* name = renderer ? SDL_GetRendererName(renderer) : nullptr;
  if (name && std::strcmp(name, "direct3d11") == 0 && !cpuForced()) {
    return gCodeWarmComplete.load(std::memory_order_acquire);
  }
#else
  (void) renderer;
#endif
  return true;
}

}  // namespace deckboy::gpu
