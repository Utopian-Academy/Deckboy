// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
#include "liquid_gpu_plan.hpp"
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
#include "filament_gpu_plan.hpp"
#endif
#endif
#include <map>
// PICTURE EFFECTS ON THE GRAPHICS CARD.
//
// The CPU effects (core/cue_effects.hpp) stay the reference and the fallback:
// a stack runs here only when EVERY effect in it has a GPU version and the
// output's renderer is one this can reach (Direct3D 11, or SDL_GPU on Metal or
// Direct3D 12 -- Vulkan too once the build has SPIR-V). Anything else, and
// DECKBOY_CPU_EFFECTS=1, takes the CPU path exactly as before.
//
// tools/check_gpu_effects.py compares the two on the same pictures.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <memory>

#include "../core/cue_effects.hpp"
#include "../core/fs.hpp"
#include "isf.hpp"

struct SDL_Renderer;
struct SDL_Texture;

namespace deckboy::music { struct DrawList; }

namespace deckboy::gpu {

struct GpuEffects;

// Whether every effect in this (already LFO-modulated) stack has a GPU
// version. Bypassed and zero-amount effects do not count: they do nothing on
// either path.
bool gpuEffectsSupportStack(const std::vector<deckboy::effects::CueEffect>& stack);
// Actual device admission. The generic test above is a decoder routing hint.
bool gpuEffectsSupportStackFor(GpuEffects* g,const std::vector<deckboy::effects::CueEffect>& stack);
// Drop only inactive Pickup Tube history without touching other effects or waiting.
void pruneGpuPickupHistory(GpuEffects* g,int slot,const std::vector<deckboy::effects::CueEffect>* stack);

// Null when the renderer is not one this can drive, or its shaders would not
// build (the reason goes to the log once).
GpuEffects* createGpuEffects(SDL_Renderer* renderer);
void destroyGpuEffects(GpuEffects* g);
// The same on a worker, for an output in a live show: null when this renderer's
// are quick to make in place (Direct3D 11) or building in the background is off
// (setGpuShadersCompileInBackground). finish: true once, when they are done, and
// `made` is then what createGpuEffects would have returned. abandon: before the
// renderer goes, if finish has not been true.
struct GpuEffectsBuild;
GpuEffectsBuild* startGpuEffects(SDL_Renderer* renderer);
bool finishGpuEffects(GpuEffectsBuild*& build, GpuEffects*& made);
void abandonGpuEffects(GpuEffectsBuild*& build);
std::string gpuEffectsBackend(const GpuEffects* g);
// Opt-in DECKBOY_GPU_TIMING=1 diagnostic, true D3D11 GPU pass spans only.
// Empty by default, explicit partial/unsupported/unavailable coverage.
std::string gpuEffectsPassTimingStatus(const GpuEffects* g);

// Runs `stack` over an RGBA picture (w x h) for `slot` (one per playlist) and
// returns a texture holding the result, owned by `g` and valid until the next
// run for the same slot. Null on any failure: the caller then runs the CPU
// path, so a GPU fault costs speed, never the picture.
SDL_Texture* runGpuEffects(GpuEffects* g, int slot, const std::uint8_t* rgba, int w, int h,
                           const std::vector<deckboy::effects::CueEffect>& stack,
                           const deckboy::effects::CueEffectContext& ctx);

// The same, straight from a decoded NV12 picture already on the GPU (`nv12`,
// an SDL NV12 texture on the output's renderer: the zero-copy wrap, or an
// NV12 upload). It is converted with `colorspace`'s own matrix and range and
// reduced by `shrink` on the card, so the frame never comes back to the CPU.
// Direct3D 11 only for now; null elsewhere (the caller then uses RGBA).
SDL_Texture* runGpuEffectsNv12(GpuEffects* g, int slot, SDL_Texture* nv12, int srcW, int srcH, int shrink,
                               unsigned colorspace, const std::vector<deckboy::effects::CueEffect>& stack,
                               const deckboy::effects::CueEffectContext& ctx);
// The same, straight from the DECODER's surface (`texture2D`: its
// ID3D11Texture2D array, `subresource` the slice), NV12 or 10-bit P010: the
// slice is GPU-copied into a texture of the effects' own. For the 10-bit SDR
// frames SDL cannot wrap, which otherwise came back to the CPU every frame
// (~12 ms at 4K). Direct3D 11 only; null elsewhere.
SDL_Texture* runGpuEffectsDecoded(GpuEffects* g, int slot, void* texture2D, int subresource, int srcW, int srcH,
                                  int shrink, unsigned colorspace,
                                  const std::vector<deckboy::effects::CueEffect>& stack,
                                  const deckboy::effects::CueEffectContext& ctx);
// The same, from an RGBA picture this renderer has just drawn (`picture`, a
// render target of its own, already at the size the effects run at): an HDR10
// clip, whose colour SDL turns to SDR on the card. Direct3D 11 only; null
// elsewhere.
SDL_Texture* runGpuEffectsDrawn(GpuEffects* g, int slot, SDL_Texture* picture, int w, int h,
                                const std::vector<deckboy::effects::CueEffect>& stack,
                                const deckboy::effects::CueEffectContext& ctx);
// A cue's own colour controls and key, for an HDR picture (runGpuEffectsHdr).
struct HdrLook {
  float brightness = 1.0f, contrast = 1.0f, saturation = 1.0f, hueShift = 0.0f;
  bool key = false;
  float keyColour[3] = {0.0f, 0.0f, 0.0f}, keyTolerance = 0.0f, keySoftness = 0.0f;
  bool active() const {
    return key || brightness != 1.0f || contrast != 1.0f || saturation != 1.0f || hueShift != 0.0f;
  }
};
// The same, for an HDR picture and without making it SDR: `picture` is linear
// light in half floats (BT.709 primaries, 1.0 = SDR white, highlights above it,
// wide colours below 0), a render target of this renderer's, w x h. The effects
// run on half floats all the way (gpu_effects_deep.hpp) and the result is a
// half-float texture in the same units. `toSdr`: for an SDR output, the
// highlights are rolled off first, once, as core/hdr_to_sdr.hpp does it.
// Null with the reason when it can't: the caller SAYS SO and runs them in SDR.
SDL_Texture* runGpuEffectsHdr(GpuEffects* g, int slot, SDL_Texture* picture, int w, int h, bool toSdr,
                              const std::vector<deckboy::effects::CueEffect>& stack,
                              const deckboy::effects::CueEffectContext& ctx, const HdrLook& look = {},
                              std::string* whyNot = nullptr, const std::uint16_t* inMemory = nullptr);
// The effects only the processor draws are in it too (engine/deep_effects.hpp):
// the picture comes back from the card for them, and goes up again after. From
// `inMemory` (RGBA, w x h, the same light) when it starts with one: `picture`
// may then be null. Whether every effect of `stack` can be drawn in HDR here,
// and whether some of them are on the processor.
bool gpuEffectsHdrSupportStackFor(GpuEffects* g, const std::vector<deckboy::effects::CueEffect>& stack);
bool gpuEffectsHdrOnProcessor(const std::vector<deckboy::effects::CueEffect>& stack);
// Whether the processor's come before anything the card does.
bool gpuEffectsHdrBeginOnProcessor(const std::vector<deckboy::effects::CueEffect>& stack, const HdrLook& look);
// Whether runGpuEffectsNv12 can run on this one.
bool gpuEffectsTakeNv12(const GpuEffects* g);
// Whether an HDR picture in memory (linear light in half floats) keeps its HDR
// through effects and transitions on SDL's GPU renderer here, and why not.
bool gpuEffectsTakeLight(const GpuEffects* g);
const char* gpuEffectsNoLight(const GpuEffects* g);
// One put on the card as `slot`'s picture, for runGpuTransitionHdr and
// runGpuMatteTransitionHdr there. Null where gpuEffectsTakeLight is false.
// `stamp`: the same one again is the same picture, and is not sent twice (0: send it).
SDL_Texture* putGpuLight(GpuEffects* g, int slot, const std::uint16_t* halves, int w, int h, std::uint64_t stamp = 0);
// The same from an SDR picture: RGBA in memory, or a texture of this renderer
// (one that SDL draws into is handed to the card first, which waits for it).
SDL_Texture* putGpuLightOfBytes(GpuEffects* g, int slot, SDL_Texture* texture, const std::uint8_t* rgba, int w, int h,
                                std::uint64_t stamp = 0);

// ---------------------------------------------------------------------------
// LIVE UPSCALE (Cue::liveUpscale): the graphics card's own video super
// resolution, on the decoder's frame, as the output draws it. Direct3D 11's
// video processor, with the extension each maker publishes: NVIDIA's RTX
// Video Super Resolution and Intel's video super resolution. A driver can
// take the request and do nothing (NVIDIA's needs Video Super Resolution
// turned on in the NVIDIA app), so the probe scales a test picture with it off
// and on, and only a picture that changed counts as working.
enum class LiveUpscaleEngine : int { None = 0, Nvidia = 1, Intel = 2 };
struct LiveUpscaleReport {
  LiveUpscaleEngine engine = LiveUpscaleEngine::None;
  std::string adapter;        // the graphics card's name
  bool accepted = false;      // the driver took the request
  bool works = false;         // and the test picture came out different
  double difference = 0.0;    // mean |on - off| per channel, 0-255
  double offMs = 0.0;         // one scale of the test picture, read back, without
  double onMs = 0.0;          // and with the card's upscaler
  std::string problem;        // why not, for the operator; empty when it works
};
// "RTX Video Super Resolution", "Intel video super resolution", or "".
const char* liveUpscaleEngineName(LiveUpscaleEngine engine);
// What this output's card offers. Probed once; `again` probes afresh (the
// operator may have turned the NVIDIA setting on since).
LiveUpscaleReport liveUpscaleProbe(GpuEffects* g, bool again = false);
// The decoder's 8-bit NV12 slice scaled to w x h by the card's upscaler, in a
// texture owned by `g` (the slot's, as runGpuEffectsDecoded's). Null when the
// probe found no working upscaler, or on any failure: the caller then draws
// the frame as it always has.
SDL_Texture* runGpuUpscaleDecoded(GpuEffects* g, int slot, void* texture2D, int subresource, int srcW, int srcH,
                                  int w, int h, unsigned colorspace);
// What upscaling `slot`'s frames costs on the card, in ms a frame (smoothed;
// 0 until measured). Timestamp queries, read frames later, never waited for.
double liveUpscaleGpuMs(GpuEffects* g, int slot);
// Measure afresh (after the output stopped upscaling a while).
void resetLiveUpscaleGpuTime(GpuEffects* g, int slot);
// For --live-upscale-check: the probe on EVERY graphics card in the machine
// (not only the one the desk draws on), on `nv12` (w x h; empty: a built-in
// test picture). With `outDir`, each card's two pictures are written there as
// PPM. Windows only; elsewhere one report saying why.
std::vector<LiveUpscaleReport> liveUpscaleProbeEveryAdapter(const std::string& outDir,
                                                            const std::vector<std::uint8_t>& nv12, int w, int h);

// The last result for `slot`, read back to the CPU (for a transition, which
// needs the outgoing picture's pixels). Waits for the GPU; once per cue change.
bool readGpuEffectsResult(GpuEffects* g, int slot, std::vector<std::uint8_t>& rgba, int& w, int& h);
void releaseGpuEffectsSlot(GpuEffects* g, int slot);
// Simultaneous injective remap: negative destinations retire; unlisted slots stay.
bool remapGpuEffectsSlots(GpuEffects* g, const std::map<int, int>& slots);
// Everything `from` holds (its buffers, Melt's kept picture, its last result)
// moved to `to`, which is released first; `from` is then empty. For a cue
// that leaves a playlist's slot but keeps playing (the outgoing tail).
bool moveGpuEffectsSlot(GpuEffects* g, int from, int to);

// A copy of `slot`'s last result in a texture of its own, made on the card
// (no wait): the outgoing look a transition draws while the slot moves on to
// the next cue. Owned by the caller (SDL_DestroyTexture). Null on failure.
SDL_Texture* copyGpuEffectsResult(GpuEffects* g, int slot);
// Any texture this made (a result or a copy), read back to the CPU. Waits.
bool readGpuEffectsTexture(GpuEffects* g, SDL_Texture* texture, std::vector<std::uint8_t>& rgba, int& w, int& h);

// ---------------------------------------------------------------------------
// TRANSITIONS: portal, shatter, clouds and ghastly's per-pixel pass (transMain).
// The CPU works out each frame's small inputs -- MediaEngine::planGpuTransition,
// the same code its builders run -- and the kernel does the pixels. The CPU
// builders stay the reference: --gpu-transition-dump against --transition-dump.
struct TransitionPlan {
  enum Style : int { None = 0, Portal = 1, Shatter = 2, Clouds = 3, Ghastly = 4, Matte = 5 };
  int style = None;
  int width = 0, height = 0;      // the outgoing picture's size, and the result's
  std::int32_t i[4] = {};
  float f[8] = {};
  std::vector<float> aux;         // read by the kernel as one flat array
  // Matte uses a sampled texture rather than an auxiliary CPU float table.
  // i = cutoff, half-feather, phase, flags (invert/layout/builtin).
  int matteWidth = 0, matteHeight = 0;
  int matteSourceWidth = 0, matteSourceHeight = 0;
  // Actual texture-space crop XYWH, output-space destination XYWH,
  // and inverse rotation cos/sin. The output grid receives each matte
  // sample independently even when the outgoing picture is scaled.
  float matteGeometry[10] = {};
  std::uint32_t matteTick = 0;
};

// The outgoing picture, width x height, from one of three places. `stamp`
// non-zero and the same as last time for this slot: the picture on the card
// is still current and is not fetched again (a held frame, every frame of a
// transition).
struct TransitionSource {
  SDL_Texture* texture = nullptr;        // RGBA on this renderer (a kept GPU look)
  SDL_Texture* matteTexture = nullptr;   // GPU-submitted same-renderer straight RGBA8 field
  const std::uint8_t* matteRgba = nullptr; // already prepared still; direct upload, never a download
  std::uint64_t matteStamp = 0;          // immutable still identity
  std::uint64_t matteGeneration = 0;     // logical TAKE, independent of outgoing frame stamp
  void* decoderTexture2D = nullptr;      // Direct3D 11: the decoder's NV12/P010 array
  int decoderSubresource = 0;
  unsigned colorspace = 0;               // the decoder frame's
  const std::uint8_t* rgba = nullptr;    // RGBA bytes in memory
  std::uint64_t stamp = 0;
};

// The outgoing layer, RGBA with its alpha, in a texture owned by `g` and valid
// until the next run for the same slot. Null on any failure: the caller then
// builds it on the CPU.
SDL_Texture* runGpuTransition(GpuEffects* g, int slot, const TransitionSource& source, const TransitionPlan& plan);

// THE SAME FOR AN HDR OUTPUT (after Diver's proposal, 2026-12-31): the outgoing
// picture in linear light and half floats (runGpuEffectsHdr's units) on this
// renderer, and the layer in the same, straight alpha, for its float
// compositor. Direct3D 11. Null with the reason: the caller SAYS SO before it
// draws an SDR transition in its place. `linearPicture` is plan-sized; the
// matte's is `source.texture`, the matte itself 8 bits.
SDL_Texture* runGpuMatteTransitionHdr(GpuEffects* g, int slot, const TransitionSource& source,
                                      const TransitionPlan& plan, std::string* whyNot = nullptr);

SDL_Texture* runGpuTransitionHdr(GpuEffects* g, int slot, SDL_Texture* linearPicture,
                                 const TransitionPlan& plan, std::string* whyNot = nullptr);
// Mate preflight and reuse: a bounded outstanding queue must not turn a
// busy frame into an allocation storm. Call before dispatching its field.
bool gpuMatteCanSubmit(GpuEffects* g);
SDL_Texture* lastGpuMatte(GpuEffects* g, int slot, std::uint64_t generation, int w, int h);
// Matte/field slots never request desk staging. GPU releases are deferred;
// don't block the render tick waiting for the slot's texture copies.
void releaseGpuMatteSlot(GpuEffects* g, int slot);

// ---------------------------------------------------------------------------
// GENERATED SOURCES MADE ON THE CARD. An Illusion is one pass (illusionMain,
// from the numbers MediaEngine::planGpuSource takes from illusionStep), and so is
// Swirl's Echo, Strata and Paint (swirlEchoMain, swirlStrataMain, swirlPaintMain;
// Strata's layers go up in `data`). Lumia is traced and drawn here
// (gpu_effects.hlsl lumia*Main, sourceMain); the CPU only works out each
// moment's numbers -- MediaEngine::planGpuSource, from lumiaStep, the code its
// CPU builder runs -- so the output never fills, uploads or traces a frame.
// The CPU builder stays the reference: --gpu-source-dump against
// --pattern-dump (tools/check_gpu_sources.py).
struct SourcePlan {
  enum Kind : int { None = 0, Lumia = 1, Isf = 2, Illusion = 3, Sutekh = 4, Tracker = 5, SwirlEcho = 6,
                    SwirlStrata = 7, SwirlPaint = 8, NeonDrift = 9, LiquidSources = 10 };
  int kind = None;
  int width = 0, height = 0;     // the picture to make
  int srcW = 0, srcH = 0;        // the traced source
  std::uint64_t moment = 0;      // a new number for each moment to trace
  std::uint64_t opticalGeneration = 0;  // unique TAKE/seek, never reuse an older generation
  bool reset = false;            // the trail starts afresh (a new cue, a scrub)
  // The desk's copy (0: none): the same moment drawn again at this size and
  // read back without waiting -- the desk's preview, scopes and Web Monitor
  // take it from readGpuSourceDesk a frame or two later.
  int deskW = 0, deskH = 0;
  // The trace (planGpuSource has the layout): ti water rays across, down;
  // prism rays across, down, beams; blur radii prism, water. tf the ripple
  // size, the water's bend and five phases, the jet, the thresholds and
  // gains, the halo and the trail. beams: ten to a beam.
  std::int32_t ti[8] = {};
  float tf[16] = {};
  float beams[60] = {};
  // The draw (sourceMain).
  std::int32_t i[4] = {};
  float f[8] = {};
  float tab[256] = {};
  // A SHADER (kind Isf): the compiled program and what goes in its block
  // for this moment: four floats per input (already moved by any
  // oscillator), the clock, and the frame number. The runner packs the block
  // itself, once at the full size and once at the desk copy's.
  std::shared_ptr<const deckboy::isf::Shader> shader;
  std::vector<float> isfValues;
  double isfTime = 0.0, isfDelta = 0.0;
  std::int64_t isfFrame = 0;
  std::uint64_t isfGeneration = 0;
  deckboy::isf::Date isfDate {};  // same date snapshot for every dispatch of this moment
  std::shared_ptr<const deckboy::isf::SpectrumFrame> isfSpectrum;
  // THE SUTEKH TIME TUNNELLER (kind Sutekh): tab holds the frame's numbers
  // (sutekh::packForCard), srcW x srcH/4 is its internal raster (the buffers
  // are four rasters each), i the stages it runs (i[0]: 1 scan lines, 2 glow,
  // 4 composite), the echoes' gap, the scan lines' rows and the glow's
  // radius; seed the snow's; beam the beam's light, a float a raster pixel
  // (empty without a beam), drawn on the CPU and sent with the moment.
  std::uint32_t seed = 0;
  std::vector<float> beam;
  // SWIRL'S STRATA (kind SwirlStrata): the frame's layers, laid in lumiaA from
  // its start, float4s (gpu_effects.hlsl swirlStrataMain has the layout).
  std::vector<float> data;
  // THE TRACKER'S SONG (kind Tracker): the moment as a list of tiles to draw
  // (core/music_engine.hpp), placed at (trackerX, trackerY) in the picture.
  // Drawn with the output's own renderer: textured quads, no kernel.
  std::shared_ptr<const deckboy::music::DrawList> tracker;
  int trackerX = 0, trackerY = 0;
  // NEON DRIFT (kind NeonDrift): tab holds the frame's numbers
  // (neondrift::packForCard), seed the cue's dice. srcW x srcH is a token size,
  // or, with the operator's own, as big as they need: words (the picture's
  // frame, then the logo's colours) go to the word buffer and floats (the
  // logo's outline, then the models' fields) to lumiaA, each sent only when
  // its key changes.
  std::shared_ptr<const std::vector<std::uint32_t>> neonWords;
  std::shared_ptr<const std::vector<float>> neonFloats;
  std::uint64_t neonWordsKey = 0, neonFloatsKey = 0;
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  std::shared_ptr<const deckboy::liquid::gpu::Params> liquid;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  std::shared_ptr<const deckboy::liquid::gpu::filament::Plan> filament;
#endif
#endif
};

// Whether this device can run a shader (ISF) and, when it cannot, why.
// Read-only queue counters for the native audioFFT stress diagnostic.
struct IsfAudioQueueStats { std::size_t pending = 0, peak = 0, retired = 0, cap = 0; };
IsfAudioQueueStats gpuIsfAudioQueueStats(const GpuEffects* g);
bool gpuEffectsRunIsf(const GpuEffects* g, std::string* why);
// A precompiled built-in also has a DXIL payload; check its actual formats
// without claiming that arbitrary editable ISF files run on D3D12.
bool gpuEffectsRunPrecompiledShader(const GpuEffects* g, const deckboy::isf::Shader& shader, std::string* why);
// The reason a shader's own pipeline failed on this device, or empty.
std::string gpuIsfProblem(const GpuEffects* g, const deckboy::isf::Shader& shader);

// The picture, in a texture owned by `g` and valid until the next run for the
// same slot. Null on any failure: the caller then draws the CPU picture.
SDL_Texture* runGpuSource(GpuEffects* g, int slot, const SourcePlan& plan);
void releaseGpuLiquidSource(GpuEffects* g,int slot);
// Back-pressure is nonblocking. Retry an overloaded optical plan when the
// device has retired a submission, even if the cue is paused at that moment.
bool gpuOpticalSourceCanRetry(GpuEffects* g, int slot, const SourcePlan& plan);
struct OpticalGpuStats {
  bool bounded = false;  // SDL GPU path; D3D11 measurements remain separate
  std::uint64_t submitted = 0, dropped = 0;
  unsigned inFlight = 0, peakInFlight = 0;
};
OpticalGpuStats gpuOpticalSourceStats(GpuEffects* g);
// A slot no longer draws a shader source (even if it goes straight to video
// with no GPU effect). Release its immutable imported image textures.
void releaseGpuSourceImports(GpuEffects* g, int slot);
// The newest desk copy whose read-back has finished, RGBA w x h, and the
// moment it shows. Never waits: false when none has finished since the last
// call.
bool readGpuSourceDesk(GpuEffects* g, int slot, std::vector<std::uint8_t>& rgba, int& w, int& h,
                       std::uint64_t& moment);

// Compile the Direct3D 11 shaders now, on any thread, so the first effect does
// not. The app calls it on a background thread at launch.
void warmGpuEffectsShaders();
// THE LIVE SHOW NEVER WAITS FOR A SHADER COMPILER. With this on, the code a show
// needs beyond the core effects (Flow Mosh, the experiments, a shader cue's) is
// compiled by low-priority threads, and until it is ready the effect or source
// is simply not available. Off (the default) a caller waits for it: right for a
// command line dump that draws one picture. The running app turns it on.
void setGpuShadersCompileInBackground(bool background);
// Ask for that code ahead of the TAKE: as soon as a cue that needs it is in the
// show. Cheap to call again. Only Direct3D 11 compiles anything here.
void prepareGpuEffectsCode(const std::vector<deckboy::effects::CueEffect>& stack);
void prepareGpuLiquidCode(bool filament);
void prepareGpuShaderCueCode(const deckboy::isf::Shader& shader);
// True while code this stack draws with is still compiling: it is missing for
// the moment, not refused by the card.
bool gpuEffectsCodePending(const std::vector<deckboy::effects::CueEffect>& stack);
// The same for its HDR version (runGpuEffectsHdr): a moment's wait, not a card
// that can't.
bool gpuEffectsHdrPending(const std::vector<deckboy::effects::CueEffect>& stack);
// Where compiled shaders are kept between starts (Direct3D 11). Before
// warmGpuEffectsShaders.
void keepGpuShaderCode(const dbfs::path& folder);
// The code that came with Deckboy, so a first start compiles nothing of its own.
// Before keepGpuShaderCode's.
void useShippedGpuShaderCode(const dbfs::path& folder);
// Make those files (the package does), or check with no compiler that every one
// is there. 0 = all of them.
int gpuShaderCode(const dbfs::path& folder, bool make);
// True while any shader is being compiled: the processor is busy with that, and
// says nothing about what a clip costs.
bool gpuShadersCompiling();
// False while this renderer's background compilation is unfinished. The
// live desk can keep its CPU path and retry without waiting on the compiler.
bool gpuEffectsShadersReady(SDL_Renderer* renderer);
// False while the Time Tunneller cannot run on the card: its kernels failed to
// build, or (Direct3D 11) they are still compiling -- the first call starts
// that, in the background. The live path then draws it on the CPU.
bool gpuSutekhReady();
// The same for Neon Drift's march (neonMain).
bool gpuNeonReady();

}  // namespace deckboy::gpu
