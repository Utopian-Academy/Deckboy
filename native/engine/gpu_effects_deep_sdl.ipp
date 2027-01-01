// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// gpu_effects_deep_sdl.ipp -- an HDR picture's effects and transitions on SDL's
// GPU renderer: Metal on a Mac, Vulkan on Linux. Part of gpu_effects.cpp.
//
// The kernels are the Direct3D ones, from the one text (gpu_effects_deep.hpp):
// compiled to SPIR-V by the glslang that compiles shader cues, and to Metal's
// language by the same SPIRV-Cross. They are made by the thread that builds the
// rest of an output's effects, before anything is drawn with them.
//
// The picture always comes from memory (DecodedFrame::hdrLinear): SDL hands its
// own draws to the card at present, so a picture it has only just drawn would
// still be the last one when these run.
// ============================================================================

namespace {

Params transitionParams(const TransitionPlan& plan, int auxW);
bool matteTextureFits(GpuEffects* g, SDL_Texture* tex, int w, int h);

struct DeepKernelPlace {
  const char* text;
  const char* entry;
  int textures;
  int threadsX, threadsY;
  SDL_GPUComputePipeline** into;
};

void releaseSdlDeep(GpuEffects* g) {
  const auto drop = [&](SDL_GPUComputePipeline*& p) {
    if (p) SDL_ReleaseGPUComputePipeline(g->gpu, p);
    p = nullptr;
  };
  for (auto*& p : g->deepPipes) drop(p);
  for (auto*& p : g->deepRsmpsPipes) drop(p);
  for (auto*& p : g->deepTapePipes) drop(p);
  for (auto*& p : g->deepPickupPipes) drop(p);
  drop(g->deepInPipe);
  drop(g->deepOutPipe);
  drop(g->deepGradePipe);
  drop(g->deepMattePipe);
  g->deepPipesReady = false;
}

void createSdlDeep(GpuEffects* g, SDL_GPUShaderFormat formats) {
  const auto began = std::chrono::steady_clock::now();
  const bool metal = (formats & SDL_GPU_SHADERFORMAT_MSL) != 0;
  const auto fail = [&](const std::string& why) {
    g->deepPipesProblem = why;
    std::cerr << "gpu-effects: no effects for HDR on this card: " << why << std::endl;
    releaseSdlDeep(g);
  };
  if (!metal && (formats & SDL_GPU_SHADERFORMAT_SPIRV) == 0) return fail("it takes neither SPIR-V nor Metal shaders");
  constexpr SDL_GPUTextureUsageFlags usage =
    SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
  if (!SDL_GPUTextureSupportsFormat(g->gpu, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTURETYPE_2D, usage)) {
    return fail("it can't write half-float pictures");
  }
  std::vector<DeepKernelPlace> places {
    {deep::kCoreHlsl, "inMain", 2, 8, 8, &g->deepInPipe},
    {deep::kCoreHlsl, "outMain", 2, 8, 8, &g->deepOutPipe},
    {deep::kCoreHlsl, "gradeMain", 2, 8, 8, &g->deepGradePipe},
    {deep::kCoreHlsl, "matteDeepMain", 2, 8, 8, &g->deepMattePipe},
    {deep::kCoreHlsl, "transDeepMain", 2, 8, 8, &g->deepPipes[E_TRANS]},
  };
  for (const int e : {E_POINT, E_DOWN, E_BOX, E_STREAK, E_TILE, E_TAPE, E_BEND, E_MELT_INIT, E_MELT_STEP, E_MELT_SHOW,
                      E_MOSH_INIT, E_MOSH_STEP, E_MOSH_SHOW, E_MOSH_EXPERIMENT}) {
    places.push_back({deep::kCoreHlsl, kEntryNames[e], 2, 8, 8, &g->deepPipes[e]});
  }
  places.push_back({deep::kCoreHlsl, kEntryNames[E_STEREO], 2, kStereoThreads, 1, &g->deepPipes[E_STEREO]});
  for (const int e : {E_MRIP_INIT, E_MRIP_STEP, E_MRIP_SHOW}) {
    places.push_back({deep::kCoreHlsl, kEntryNames[e], 3, 8, 8, &g->deepPipes[e]});   // the water grid is a third
  }
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  {
    const char* const names[] = {"rsmpsKuwaharaMain", "rsmpsAlphaReduceMain", "rsmpsDrosteMain", "rsmpsDrosteMixMain"};
    for (int i = 0; i < 4; ++i) {
      places.push_back({deep::kRsmpsHlsl, names[i], static_cast<int>(rg::samplerCount(static_cast<rg::Stage>(i))), 8, 8,
                        &g->deepRsmpsPipes[i]});
    }
  }
#endif
#ifdef DECKBOY_EXPERIMENTAL_TAPE_PHYSICAL_GPU
  {
    const char* const names[] = {"tapePhysicalDownMain", "tapePhysicalModelMain", "tapePhysicalMixMain"};
    for (int i = 0; i < 3; ++i) {
      places.push_back({deep::kTapePhysicalHlsl, names[i], static_cast<int>(tg::samplerCount(static_cast<tg::Stage>(i))),
                        8, 8, &g->deepTapePipes[i]});
    }
  }
#endif
#ifdef DECKBOY_EXPERIMENTAL_PICKUP_TUBE_GPU
  {
    static const std::string composite = std::string("#define PICKUP_COMPOSITE\n") + deep::kPickupHlsl;
    places.push_back({deep::kPickupHlsl, "pickupUpdateMain", 2, 8, 8, &g->deepPickupPipes[0]});
    places.push_back({deep::kPickupHlsl, "pickupCorrectionMain", 2, 8, 8, &g->deepPickupPipes[1]});
    places.push_back({composite.c_str(), "pickupCompositeMain", 2, 8, 8, &g->deepPickupPipes[2]});
  }
#endif
  for (const DeepKernelPlace& place : places) {
    if (g->buildAbandoned()) return;
    const auto kernel = isf::compiledKernel(place.text, place.entry, place.textures, metal);
    if (!kernel->problem.empty()) return fail(std::string(place.entry) + ": " + kernel->problem);
    SDL_GPUComputePipelineCreateInfo info {};
    if (metal) {
      info.format = SDL_GPU_SHADERFORMAT_MSL;
      info.code = reinterpret_cast<const Uint8*>(kernel->msl.data());
      info.code_size = kernel->msl.size();
    } else {
      info.format = SDL_GPU_SHADERFORMAT_SPIRV;
      info.code = reinterpret_cast<const Uint8*>(kernel->spirv.data());
      info.code_size = kernel->spirv.size() * sizeof(std::uint32_t);
    }
    info.entrypoint = place.entry;
    info.num_readonly_storage_textures = static_cast<Uint32>(place.textures);
    info.num_readwrite_storage_textures = 1;
    info.num_uniform_buffers = 1;
    info.threadcount_x = static_cast<Uint32>(place.threadsX);
    info.threadcount_y = static_cast<Uint32>(place.threadsY);
    info.threadcount_z = 1;
    *place.into = SDL_CreateGPUComputePipeline(g->gpu, &info);
    if (!*place.into) return fail(std::string(place.entry) + " would not build: " + SDL_GetError());
  }
  g->deepPipesReady = true;
  std::cerr << "gpu-effects: effects for HDR ready on " << g->backend << ", "
            << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count()
            << " ms" << std::endl;
}

// An HDR stack's own buffers, when the slot goes back to an ordinary picture or
// away. Several parts of a stack have a slot each (partSlot).
void releaseDeepSlots(GpuEffects* g, int slot) {
  if (slot >= kPartStep) return;
  const auto drop = [&](int which) {
    if (g->sdlSlots.count(which)) releaseGpuMatteSlot(g, which);
  };
  drop(deepSlot(slot));
  for (std::size_t i = 0; i < static_cast<std::size_t>(kMostParts); ++i) drop(deepSlot(partSlot(slot, i)));
}

SDL_GPUTexture* sdlTextureOf(SDL_Texture* t) {
  return t ? static_cast<SDL_GPUTexture*>(
               SDL_GetPointerProperty(SDL_GetTextureProperties(t), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr))
           : nullptr;
}
bool ensureTransfer(GpuEffects* g, SDL_GPUTransferBuffer*& buffer, std::size_t& have, std::size_t bytes) {
  if (buffer && have == bytes) return true;
  if (buffer) SDL_ReleaseGPUTransferBuffer(g->gpu, buffer);
  SDL_GPUTransferBufferCreateInfo info {};
  info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size = static_cast<Uint32>(bytes);
  buffer = SDL_CreateGPUTransferBuffer(g->gpu, &info);
  have = buffer ? bytes : 0;
  return buffer != nullptr;
}
bool fillTransfer(GpuEffects* g, SDL_GPUTransferBuffer* buffer, const void* from, std::size_t bytes) {
  void* mapped = SDL_MapGPUTransferBuffer(g->gpu, buffer, true);
  if (!mapped) return false;
  std::memcpy(mapped, from, bytes);
  SDL_UnmapGPUTransferBuffer(g->gpu, buffer);
  return true;
}
void sendTransfer(SDL_GPUCopyPass* copy, SDL_GPUTransferBuffer* buffer, SDL_GPUTexture* into, int w, int h) {
  SDL_GPUTextureTransferInfo from {buffer, 0, static_cast<Uint32>(w), static_cast<Uint32>(h)};
  SDL_GPUTextureRegion to {};
  to.texture = into;
  to.w = static_cast<Uint32>(w);
  to.h = static_cast<Uint32>(h);
  to.d = 1;
  SDL_UploadToGPUTexture(copy, &from, &to, false);
}
// One of a deep slot's buffers, at a size.
bool deepBuffer(GpuEffects* g, GpuEffects::SdlSlot& slot, int b, int w, int h) {
  if (slot.buf[b] && slot.bw[b] == w && slot.bh[b] == h) return true;
  if (slot.buf[b]) SDL_ReleaseGPUTexture(g->gpu, slot.buf[b]);
  SDL_GPUTextureCreateInfo info {};
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
  info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
  info.width = static_cast<Uint32>(w);
  info.height = static_cast<Uint32>(h);
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  slot.buf[b] = SDL_CreateGPUTexture(g->gpu, &info);
  slot.bw[b] = slot.buf[b] ? w : 0;
  slot.bh[b] = slot.buf[b] ? h : 0;
  return slot.buf[b] != nullptr;
}
void copyWhole(SDL_GPUCopyPass* copy, SDL_GPUTexture* from, SDL_GPUTexture* to, int w, int h) {
  SDL_GPUTextureLocation src {}, dst {};
  src.texture = from;
  dst.texture = to;
  SDL_CopyGPUTextureToTexture(copy, &src, &dst, static_cast<Uint32>(w), static_cast<Uint32>(h), 1, false);
}

// Half floats in linear light from memory, as `slotIndex`'s picture.
SDL_Texture* sdlPutLight(GpuEffects* g, int slotIndex, const std::uint16_t* halves, int w, int h) {
  GpuEffects::SdlSlot& slot = g->sdlSlots[deepSlot(slotIndex)];
  const std::size_t bytes = static_cast<std::size_t>(w) * h * 8;
  SDL_Texture* const display = ensureDisplay(g, slot, w, h, true);
  SDL_GPUTexture* const into = sdlTextureOf(display);
  if (!into || !ensureTransfer(g, slot.upload, slot.uploadBytes, bytes) || !fillTransfer(g, slot.upload, halves, bytes)) return nullptr;
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu);
  if (!cmd) return nullptr;
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  sendTransfer(copy, slot.upload, into, w, h);
  SDL_EndGPUCopyPass(copy);
  return SDL_SubmitGPUCommandBuffer(cmd) ? display : nullptr;
}

#ifndef _WIN32
// A picture of ours on the card into deep bytes. Waits for the card.
bool sdlReadDeep(GpuEffects* g, SDL_Texture* from, int w, int h, std::vector<float>& deepBytes) {
  SDL_GPUTexture* const texture = sdlTextureOf(from);
  if (!texture) return false;
  SDL_GPUTransferBufferCreateInfo info {};
  info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  info.size = static_cast<Uint32>(static_cast<std::size_t>(w) * h * 8);
  SDL_GPUTransferBuffer* const buffer = SDL_CreateGPUTransferBuffer(g->gpu, &info);
  if (!buffer) return false;
  bool ok = false;
  if (SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu)) {
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion region {};
    region.texture = texture;
    region.w = static_cast<Uint32>(w);
    region.h = static_cast<Uint32>(h);
    region.d = 1;
    SDL_GPUTextureTransferInfo into {};
    into.transfer_buffer = buffer;
    SDL_DownloadFromGPUTexture(copy, &region, &into);
    SDL_EndGPUCopyPass(copy);
    if (SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd)) {
      ok = SDL_WaitForGPUFences(g->gpu, true, &fence, 1);
      SDL_ReleaseGPUFence(g->gpu, fence);
    }
  }
  if (const void* mapped = ok ? SDL_MapGPUTransferBuffer(g->gpu, buffer, false) : nullptr) {
    deckboy::deepfx::fromLight(static_cast<const std::uint16_t*>(mapped), w, h, static_cast<std::size_t>(w) * 4, deepBytes);
    SDL_UnmapGPUTransferBuffer(g->gpu, buffer);
  } else {
    ok = false;
  }
  SDL_ReleaseGPUTransferBuffer(g->gpu, buffer);
  return ok;
}

// runGpuEffectsHdr here. `picture`: a result of ours on the card; with
// `inMemory` it isn't looked at.
SDL_Texture* sdlEffectsHdr(GpuEffects* g, int slot, SDL_Texture* picture, int w, int h, bool toSdr, const std::vector<fx::CueEffect>& stack,
                           const fx::CueEffectContext& ctx, const HdrLook& look, const std::uint16_t* inMemory, std::string& why) {
  if (!gpuEffectsTakeLight(g)) {
    why = g && !g->deepPipesProblem.empty() ? g->deepPipesProblem : "its high-precision shaders are not there";
    return nullptr;
  }
  if (w < 2 || h < 2 || (!inMemory && !sdlTextureOf(picture))) {
    why = "there is no high-precision picture to work on";
    return nullptr;
  }
  std::vector<HdrPart> parts;
  const bool possible = hdrParts(stack, parts);
  if ((toSdr || look.active() || parts.empty()) && (parts.empty() || !parts.front().card)) {
    HdrPart first {true, stack};
    for (auto& e : first.stack) e.bypassed = true;
    parts.insert(parts.begin(), std::move(first));
  }
  if (!possible || parts.size() > static_cast<std::size_t>(kMostParts)) {
    why = "this card can't take one of them";
    return nullptr;
  }
  if (g->sdlSlots.count(slot)) releaseGpuMatteSlot(g, slot);   // what an SDR picture had there
  releaseGpuLiquidSource(g, slot);
  dropTrackerSlot(g, slot);
  for (std::size_t i = parts.size() - 1; i < static_cast<std::size_t>(kMostParts); ++i) {   // what a longer stack used
    if (g->sdlSlots.count(deepSlot(partSlot(slot, i)))) releaseGpuMatteSlot(g, deepSlot(partSlot(slot, i)));
  }
  fx::CueEffectContext sized = ctx;
  sized.width = w;
  sized.height = h;
  SDL_Texture* at = picture;                  // the picture so far: on the card, in
  const std::uint16_t* light = inMemory;      // memory as it came, or
  bool here = false;                          // in g->deepPixels
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const HdrPart& part = parts[i];
    const int into = i + 1 == parts.size() ? slot : partSlot(slot, i);
    if (part.card) {
      if (here) {
        deckboy::deepfx::toLight(g->deepPixels, g->deepHalves);
        light = g->deepHalves.data();
        here = false;
      }
      bool ok = false;
      const std::vector<Pass> plan = makePlan(part.stack, w, h, sized, ok, g->moshExperimentAvailable, g->rsmpsAvailable,
                                              g->tapePhysicalAvailable, g->pickupAvailable, true);
      if (!ok) {
        why = "the card can't take these effects together";
        return nullptr;
      }
      at = sdlRun(g, into, nullptr, w, h, plan, light, light ? nullptr : sdlTextureOf(at), i == 0 ? &look : nullptr,
                  i == 0 && toSdr);
      light = nullptr;
      if (!at) {
        why = "a pass of theirs would not run on this card";
        return nullptr;
      }
      continue;
    }
    if (!here) {
      if (light) {
        deckboy::deepfx::fromLight(light, w, h, static_cast<std::size_t>(w) * 4, g->deepPixels);
      } else if (!sdlReadDeep(g, at, w, h, g->deepPixels)) {
        why = "the picture would not come back from the card";
        return nullptr;
      }
      light = nullptr;
      here = true;
    }
    for (std::size_t k = 0; k < part.stack.size(); ++k) {
      if (part.stack[k].bypassed) continue;
      deckboy::deepfx::apply(g->deepPixels, part.stack[k], sized,
                             ctx.effectState && k < ctx.effectState->size() ? &(*ctx.effectState)[k] : nullptr);
    }
  }
  if (here) {
    deckboy::deepfx::toLight(g->deepPixels, g->deepHalves);
    at = sdlPutLight(g, slot, g->deepHalves.data(), w, h);
    if (!at) why = "this card won't take the picture back";
  }
  return at;
}

// Portal, Shatter, Clouds and Ghastly out of an HDR picture of ours.
SDL_Texture* sdlTransitionHdr(GpuEffects* g, int slotIndex, SDL_Texture* picture, const TransitionPlan& plan, std::string& why) {
  const auto fail = [&](const char* reason) -> SDL_Texture* {
    why = reason;
    return nullptr;
  };
  if (!gpuEffectsTakeLight(g)) return fail("its high-precision shaders are not there");
  const int w = plan.width, h = plan.height;
  float pw = 0.0f, ph = 0.0f;
  SDL_GPUTexture* const input = sdlTextureOf(picture);
  if (!input || !SDL_GetTextureSize(picture, &pw, &ph) || static_cast<int>(pw) != w || static_cast<int>(ph) != h ||
      SDL_GetNumberProperty(SDL_GetTextureProperties(picture), SDL_PROP_TEXTURE_FORMAT_NUMBER, 0) != SDL_PIXELFORMAT_RGBA64_FLOAT) {
    return fail("there is no high-precision picture to work on");
  }
  if (plan.style < TransitionPlan::Portal || plan.style > TransitionPlan::Ghastly || w < 2 || h < 2 || w > 16384 || h > 16384 ||
      plan.aux.empty()) {
    return fail("it can't be planned at this size");
  }
  GpuEffects::SdlSlot& slot = g->sdlSlots[deepSlot(slotIndex)];
  g->sdlDeep = true;
  struct Over { GpuEffects* g; ~Over() { g->sdlDeep = false; } } over {g};
  slot.matteGeneration = 0;
  SDL_Texture* const display = ensureDisplay(g, slot, w, h, true);
  SDL_GPUTexture* const displayTex = sdlTextureOf(display);
  if (!displayTex || !deepBuffer(g, slot, CUR, w, h) || !deepBuffer(g, slot, ALT, w, h) || !deepBuffer(g, slot, F1, w, h)) {
    return fail("the card has no room for it");
  }
  int tw = 0, th = 0;
  auxShape(plan.aux.size(), tw, th);
  if (!slot.auxTex || slot.auxW != tw || slot.auxH != th) {
    if (slot.auxTex) SDL_ReleaseGPUTexture(g->gpu, slot.auxTex);
    SDL_GPUTextureCreateInfo info {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
    info.usage = readUsage(g);
    info.width = static_cast<Uint32>(tw);
    info.height = static_cast<Uint32>(th);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    slot.auxTex = SDL_CreateGPUTexture(g->gpu, &info);
    slot.auxW = slot.auxTex ? tw : 0;
    slot.auxH = slot.auxTex ? th : 0;
  }
  const std::size_t auxBytes = static_cast<std::size_t>(tw) * th * 16;
  if (!slot.auxTex || !ensureTransfer(g, slot.auxUpload, slot.auxUploadBytes, auxBytes) ||
      !fillTransfer(g, slot.auxUpload, auxPadded(plan.aux, tw, th, slot.auxPad), auxBytes)) {
    return fail("the card has no room for its tables");
  }
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu);
  if (!cmd) return fail("the card takes no more work");
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  copyWhole(copy, input, slot.buf[ALT], w, h);
  sendTransfer(copy, slot.auxUpload, slot.auxTex, tw, th);
  SDL_EndGPUCopyPass(copy);
  const auto dispatch = [&](SDL_GPUComputePipeline* pipe, const Params& params, SDL_GPUTexture* from, SDL_GPUTexture* aux, int into) {
    SDL_GPUStorageTextureReadWriteBinding out {};
    out.texture = slot.buf[into];
    SDL_GPUComputePass* cp = SDL_BeginGPUComputePass(cmd, &out, 1, nullptr, 0);
    SDL_BindGPUComputePipeline(cp, pipe);
    const SDL_GPUTextureSamplerBinding views[2] = {{from, g->sampler}, {aux, g->sampler}};
    bindRead(g, cp, views, 2);
    SDL_PushGPUComputeUniformData(cmd, 0, &params, sizeof(Params));
    SDL_DispatchGPUCompute(cp, static_cast<Uint32>((w + 7) / 8), static_cast<Uint32>((h + 7) / 8), 1);
    SDL_EndGPUComputePass(cp);
  };
  Params convert;
  convert.width = convert.srcW = static_cast<std::uint32_t>(w);
  convert.height = convert.srcH = static_cast<std::uint32_t>(h);
  dispatch(g->deepInPipe, convert, slot.buf[ALT], slot.buf[ALT], CUR);
  dispatch(g->deepPipes[E_TRANS], transitionParams(plan, tw), slot.buf[CUR], slot.auxTex, ALT);
  dispatch(g->deepOutPipe, convert, slot.buf[ALT], slot.buf[ALT], F1);
  copy = SDL_BeginGPUCopyPass(cmd);
  copyWhole(copy, slot.buf[F1], displayTex, w, h);
  SDL_EndGPUCopyPass(copy);
  if (!SDL_SubmitGPUCommandBuffer(cmd)) return fail("the card refused it");
  why.clear();
  return display;
}

// A matte out of any picture of ours in linear light.
SDL_Texture* sdlMatteTransitionHdr(GpuEffects* g, int slotIndex, const TransitionSource& source, const TransitionPlan& plan,
                                   std::string& why) {
  const auto fail = [&](const char* reason) -> SDL_Texture* {
    why = reason;
    return nullptr;
  };
  if (!gpuEffectsTakeLight(g)) return fail("its high-precision shaders are not there");
  const int w = plan.width, h = plan.height, sw = plan.matteSourceWidth, sh = plan.matteSourceHeight;
  float pw = 0.0f, ph = 0.0f;
  SDL_GPUTexture* const input = sdlTextureOf(source.texture);
  if (plan.style != TransitionPlan::Matte || !input || !SDL_GetTextureSize(source.texture, &pw, &ph) ||
      static_cast<int>(pw) != sw || static_cast<int>(ph) != sh || w < 1 || h < 1 || w > 16384 || h > 16384 ||
      SDL_GetNumberProperty(SDL_GetTextureProperties(source.texture), SDL_PROP_TEXTURE_FORMAT_NUMBER, 0) != SDL_PIXELFORMAT_RGBA64_FLOAT) {
    return fail("there is no high-precision picture to work on");
  }
  GpuEffects::SdlSlot& slot = g->sdlSlots[deepSlot(slotIndex)];
  g->sdlDeep = true;
  struct Over { GpuEffects* g; ~Over() { g->sdlDeep = false; } } over {g};
  slot.matteGeneration = 0;
  const bool builtin = (plan.i[3] & 8) != 0;
  const int mw = plan.matteWidth, mh = plan.matteHeight;
  SDL_Texture* const display = ensureDisplay(g, slot, w, h, true);
  SDL_GPUTexture* const displayTex = sdlTextureOf(display);
  if (!displayTex || !deepBuffer(g, slot, CUR, sw, sh) || !deepBuffer(g, slot, ALT, w, h)) return fail("the card has no room for it");
  // The matte itself is an ordinary picture: a still from memory, or a shader's.
  SDL_GPUTexture* field = nullptr;
  if (!builtin) {
    field = source.matteTexture && matteTextureFits(g, source.matteTexture, mw, mh) ? sdlTextureOf(source.matteTexture) : nullptr;
    if (!field && !source.matteRgba) return fail("there is no matte to work with");
    if (!slot.matteStill || slot.matteW != mw || slot.matteH != mh) {
      if (slot.matteStill) SDL_ReleaseGPUTexture(g->gpu, slot.matteStill);
      SDL_GPUTextureCreateInfo info {};
      info.type = SDL_GPU_TEXTURETYPE_2D;
      info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
      info.usage = readUsage(g);
      info.width = static_cast<Uint32>(mw);
      info.height = static_cast<Uint32>(mh);
      info.layer_count_or_depth = 1;
      info.num_levels = 1;
      slot.matteStill = SDL_CreateGPUTexture(g->gpu, &info);
      slot.matteW = slot.matteStill ? mw : 0;
      slot.matteH = slot.matteStill ? mh : 0;
      slot.matteStamp = 0;
      if (!slot.matteStill) return fail("the card has no room for the matte");
    }
  }
  const bool sendMatte = !builtin && !field && (!source.matteStamp || source.matteStamp != slot.matteStamp);
  if (sendMatte) {
    const std::size_t bytes = static_cast<std::size_t>(mw) * mh * 4;
    if (!ensureTransfer(g, slot.matteUpload, slot.matteUploadBytes, bytes) || !fillTransfer(g, slot.matteUpload, source.matteRgba, bytes)) {
      return fail("the card has no room for the matte");
    }
  }
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu);
  if (!cmd) return fail("the card takes no more work");
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  copyWhole(copy, input, slot.buf[CUR], sw, sh);
  if (field) copyWhole(copy, field, slot.matteStill, mw, mh);
  if (sendMatte) sendTransfer(copy, slot.matteUpload, slot.matteStill, mw, mh);
  SDL_EndGPUCopyPass(copy);
  SDL_GPUStorageTextureReadWriteBinding out {};
  out.texture = slot.buf[ALT];
  SDL_GPUComputePass* cp = SDL_BeginGPUComputePass(cmd, &out, 1, nullptr, 0);
  SDL_BindGPUComputePipeline(cp, g->deepMattePipe);
  const SDL_GPUTextureSamplerBinding views[2] = {{slot.buf[CUR], g->sampler}, {builtin ? slot.buf[CUR] : slot.matteStill, g->sampler}};
  bindRead(g, cp, views, 2);
  const Params params = transitionParams(plan, 0);
  SDL_PushGPUComputeUniformData(cmd, 0, &params, sizeof(Params));
  SDL_DispatchGPUCompute(cp, static_cast<Uint32>((w + 7) / 8), static_cast<Uint32>((h + 7) / 8), 1);
  SDL_EndGPUComputePass(cp);
  copy = SDL_BeginGPUCopyPass(cmd);
  copyWhole(copy, slot.buf[ALT], displayTex, w, h);
  SDL_EndGPUCopyPass(copy);
  if (!SDL_SubmitGPUCommandBuffer(cmd)) return fail("the card refused it");
  if (!builtin) slot.matteStamp = field ? 0 : source.matteStamp;
  slot.matteGeneration = source.matteGeneration;
  why.clear();
  return display;
}
#endif

}  // namespace

// Linear light from memory as a picture the transitions above can take.
SDL_Texture* putGpuLight(GpuEffects* g, int slot, const std::uint16_t* halves, int w, int h, std::uint64_t stamp) {
  if (!gpuEffectsTakeLight(g) || !halves || w < 2 || h < 2) return nullptr;
  GpuEffects::SdlSlot& kept = g->sdlSlots[deepSlot(slot)];
  if (stamp && kept.lightStamp == stamp && kept.display && kept.displayHalf && kept.w == w && kept.h == h) return kept.display;
  SDL_Texture* const made = sdlPutLight(g, slot, halves, w, h);
  kept.lightStamp = made ? stamp : 0;
  return made;
}

// An SDR picture's 8 bits are the effects' own scale already: outMain alone
// makes them light.
SDL_Texture* putGpuLightOfBytes(GpuEffects* g, int slotIndex, SDL_Texture* texture, const std::uint8_t* rgba, int w, int h,
                                std::uint64_t stamp) {
  if (!gpuEffectsTakeLight(g) || w < 2 || h < 2 || (!texture && !rgba)) return nullptr;
  GpuEffects::SdlSlot& slot = g->sdlSlots[deepSlot(slotIndex)];
  if (stamp && slot.lightStamp == stamp && slot.display && slot.displayHalf && slot.w == w && slot.h == h) return slot.display;
  slot.lightStamp = 0;
  SDL_GPUTexture* const from = sdlTextureOf(texture);
  if (texture) {
    float tw = 0.0f, th = 0.0f;
    const SDL_PropertiesID props = SDL_GetTextureProperties(texture);
    if (!from || !SDL_GetTextureSize(texture, &tw, &th) || static_cast<int>(tw) != w || static_cast<int>(th) != h ||
        SDL_GetNumberProperty(props, SDL_PROP_TEXTURE_FORMAT_NUMBER, 0) != SDL_PIXELFORMAT_RGBA32) {
      return nullptr;
    }
    if (SDL_GetNumberProperty(props, SDL_PROP_TEXTURE_ACCESS_NUMBER, 0) == SDL_TEXTUREACCESS_TARGET) {
      // SDL hands its draws to the card at present; reading one pixel back is
      // what makes it do so now.
      SDL_Texture* const was = SDL_GetRenderTarget(g->renderer);
      const SDL_Rect one {0, 0, 1, 1};
      SDL_Surface* read = SDL_SetRenderTarget(g->renderer, texture) ? SDL_RenderReadPixels(g->renderer, &one) : nullptr;
      SDL_SetRenderTarget(g->renderer, was);
      if (!read) return nullptr;
      SDL_DestroySurface(read);
    }
  }
  SDL_Texture* const display = ensureDisplay(g, slot, w, h, true);
  SDL_GPUTexture* const displayTex = sdlTextureOf(display);
  if (!displayTex || !deepBuffer(g, slot, F1, w, h)) return nullptr;
  if (!slot.matteStill || slot.matteW != w || slot.matteH != h) {
    if (slot.matteStill) SDL_ReleaseGPUTexture(g->gpu, slot.matteStill);
    SDL_GPUTextureCreateInfo info {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ;
    info.width = static_cast<Uint32>(w);
    info.height = static_cast<Uint32>(h);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    slot.matteStill = SDL_CreateGPUTexture(g->gpu, &info);
    slot.matteW = slot.matteStill ? w : 0;
    slot.matteH = slot.matteStill ? h : 0;
    if (!slot.matteStill) return nullptr;
  }
  const std::size_t bytes = static_cast<std::size_t>(w) * h * 4;
  if (!from && (!ensureTransfer(g, slot.matteUpload, slot.matteUploadBytes, bytes) || !fillTransfer(g, slot.matteUpload, rgba, bytes))) {
    return nullptr;
  }
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g->gpu);
  if (!cmd) return nullptr;
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  if (from) copyWhole(copy, from, slot.matteStill, w, h);
  else sendTransfer(copy, slot.matteUpload, slot.matteStill, w, h);
  SDL_EndGPUCopyPass(copy);
  SDL_GPUStorageTextureReadWriteBinding out {};
  out.texture = slot.buf[F1];
  SDL_GPUComputePass* cp = SDL_BeginGPUComputePass(cmd, &out, 1, nullptr, 0);
  SDL_BindGPUComputePipeline(cp, g->deepOutPipe);
  SDL_GPUTexture* const views[2] = {slot.matteStill, slot.matteStill};
  SDL_BindGPUComputeStorageTextures(cp, 0, views, 2);
  Params params;
  params.width = params.srcW = static_cast<std::uint32_t>(w);
  params.height = params.srcH = static_cast<std::uint32_t>(h);
  SDL_PushGPUComputeUniformData(cmd, 0, &params, sizeof(Params));
  SDL_DispatchGPUCompute(cp, static_cast<Uint32>((w + 7) / 8), static_cast<Uint32>((h + 7) / 8), 1);
  SDL_EndGPUComputePass(cp);
  copy = SDL_BeginGPUCopyPass(cmd);
  copyWhole(copy, slot.buf[F1], displayTex, w, h);
  SDL_EndGPUCopyPass(copy);
  if (!SDL_SubmitGPUCommandBuffer(cmd)) return nullptr;
  slot.lightStamp = stamp;
  return display;
}
