// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// The HDR effects' test and their price, on this computer's own card, through
// the very functions an output calls (hdr_effects_check.hpp says what is asked).

#include "engine/hdr_effects_check.hpp"

#include "core/matte_wipe.hpp"
#include "engine/media_engine.hpp"

#include "core/sdl_compat.hpp"

#include <chrono>
#include <cstring>

#ifdef _WIN32
#include <d3d11.h>
#endif

namespace deckboy::hdreffects {

namespace {

using deepfx::floatOf;
using deepfx::halfOf;

// A renderer as an HDR output's: Direct3D 11 on Windows, SDL's GPU one (Metal,
// Vulkan) elsewhere, where the picture goes in from memory as the app's does.
struct Card final : Runner {
  SDL_Window* window = nullptr;
  SDL_Renderer* renderer = nullptr;
  gpu::GpuEffects* g = nullptr;
  SDL_Texture* light = nullptr;
  SDL_Texture* bytes = nullptr;
  int lightW = 0, lightH = 0, bytesW = 0, bytesH = 0;
#ifdef _WIN32
  ID3D11Device* device = nullptr;
  ID3D11DeviceContext* context = nullptr;
#else
  SDL_GPUDevice* device = nullptr;
#endif
  std::string adapter;

  ~Card() override {
    if (g) gpu::destroyGpuEffects(g);
    if (light) SDL_DestroyTexture(light);
    if (bytes) SDL_DestroyTexture(bytes);
#ifdef _WIN32
    if (context) context->Release();
#endif
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
  }

  bool open() {
    if (!SDL_Init(SDL_INIT_VIDEO)) return false;
#ifdef _WIN32
    window = SDL_CreateWindow("hdr-effects-check", 64, 64, SDL_WINDOW_HIDDEN);
    if (!window) return false;
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, "direct3d11");
    SDL_SetNumberProperty(props, SDL_PROP_RENDERER_CREATE_OUTPUT_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB_LINEAR);
    renderer = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);
    if (!renderer) return false;
    device = static_cast<ID3D11Device*>(
      SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, nullptr));
    if (!device) return false;
    device->GetImmediateContext(&context);
    IDXGIDevice* dxgi = nullptr;
    if (SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi)))) {
      IDXGIAdapter* a = nullptr;
      DXGI_ADAPTER_DESC desc {};
      if (SUCCEEDED(dxgi->GetAdapter(&a)) && a) {
        if (SUCCEEDED(a->GetDesc(&desc))) {
          for (const WCHAR c : desc.Description) {
            if (!c) break;
            adapter += c < 128 ? static_cast<char>(c) : '?';
          }
        }
        a->Release();
      }
      dxgi->Release();
    }
#else
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, "gpu");
    SDL_SetNumberProperty(props, SDL_PROP_RENDERER_CREATE_OUTPUT_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB_LINEAR);
    renderer = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);
    if (!renderer) return false;
    device = static_cast<SDL_GPUDevice*>(
      SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, nullptr));
    if (!device) return false;
    const char* const driver = SDL_GetGPUDeviceDriver(device);
    adapter = std::string("SDL GPU, ") + (driver ? driver : "?");
#endif
    g = gpu::createGpuEffects(renderer);
    return g != nullptr;
  }

  SDL_Texture* picture(SDL_Texture*& t, int& haveW, int& haveH, int w, int h, bool half) {
    if (t && haveW == w && haveH == h) return t;
    if (t) SDL_DestroyTexture(t);
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, half ? SDL_PIXELFORMAT_RGBA64_FLOAT : SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_TARGET);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, half ? SDL_COLORSPACE_SRGB_LINEAR : SDL_COLORSPACE_SRGB);
    t = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    haveW = w;
    haveH = h;
    return t;
  }

#ifdef _WIN32
  static ID3D11Texture2D* textureOf(SDL_Texture* t) {
    return t ? static_cast<ID3D11Texture2D*>(
                 SDL_GetPointerProperty(SDL_GetTextureProperties(t), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr))
             : nullptr;
  }

  // Straight into the texture: what SDL would do to a picture on its way there
  // is not what is being tested.
  bool put(SDL_Texture* t, const void* rows, int pitch) {
    ID3D11Texture2D* const into = textureOf(t);
    if (!into) return false;
    SDL_FlushRenderer(renderer);
    context->UpdateSubresource(into, 0, nullptr, rows, static_cast<UINT>(pitch), 0);
    return true;
  }

  bool readHalf(SDL_Texture* t, int w, int h, Light& out) {
    ID3D11Texture2D* const from = textureOf(t);
    if (!from) return false;
    D3D11_TEXTURE2D_DESC desc {};
    from->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || desc.Width != static_cast<UINT>(w) || desc.Height != static_cast<UINT>(h)) return false;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    ID3D11Texture2D* staging = nullptr;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, &staging))) return false;
    context->CopyResource(staging, from);
    D3D11_MAPPED_SUBRESOURCE map {};
    const bool ok = SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &map));
    if (ok) {
      out.resize(static_cast<std::size_t>(w) * h * 4);
      for (int y = 0; y < h; ++y) {
        const auto* row = reinterpret_cast<const std::uint16_t*>(static_cast<const std::uint8_t*>(map.pData) + static_cast<std::size_t>(y) * map.RowPitch);
        for (int x = 0; x < w * 4; ++x) out[static_cast<std::size_t>(y) * w * 4 + x] = floatOf(row[x]);
      }
      context->Unmap(staging, 0);
    }
    staging->Release();
    return ok;
  }

#else
  bool readHalf(SDL_Texture* t, int w, int h, Light& out) {
    auto* const from = static_cast<SDL_GPUTexture*>(
      SDL_GetPointerProperty(SDL_GetTextureProperties(t), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
    float tw = 0.0f, th = 0.0f;
    if (!from || !SDL_GetTextureSize(t, &tw, &th) || static_cast<int>(tw) != w || static_cast<int>(th) != h ||
        SDL_GetNumberProperty(SDL_GetTextureProperties(t), SDL_PROP_TEXTURE_FORMAT_NUMBER, 0) != SDL_PIXELFORMAT_RGBA64_FLOAT) {
      return false;
    }
    SDL_GPUTransferBufferCreateInfo info {};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size = static_cast<Uint32>(w * h * 8);
    SDL_GPUTransferBuffer* const down = SDL_CreateGPUTransferBuffer(device, &info);
    SDL_GPUCommandBuffer* const cmd = down ? SDL_AcquireGPUCommandBuffer(device) : nullptr;
    bool ok = false;
    if (cmd) {
      SDL_GPUCopyPass* const copy = SDL_BeginGPUCopyPass(cmd);
      SDL_GPUTextureRegion region {};
      region.texture = from;
      region.w = static_cast<Uint32>(w);
      region.h = static_cast<Uint32>(h);
      region.d = 1;
      SDL_GPUTextureTransferInfo to {};
      to.transfer_buffer = down;
      SDL_DownloadFromGPUTexture(copy, &region, &to);
      SDL_EndGPUCopyPass(copy);
      if (SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd)) {
        SDL_WaitForGPUFences(device, true, &fence, 1);
        SDL_ReleaseGPUFence(device, fence);
        if (const auto* got = static_cast<const std::uint16_t*>(SDL_MapGPUTransferBuffer(device, down, false))) {
          out.resize(static_cast<std::size_t>(w) * h * 4);
          for (std::size_t i = 0; i < out.size(); ++i) out[i] = floatOf(got[i]);
          SDL_UnmapGPUTransferBuffer(device, down);
          ok = true;
        }
      }
    }
    if (down) SDL_ReleaseGPUTransferBuffer(device, down);
    return ok;
  }
#endif

  // The shaders of an experiment and of the HDR versions are made on a worker,
  // so that a show never waits for them. A test does.
  template <class F>
  SDL_Texture* waited(F&& run, std::string* why) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(8);
    for (;;) {
      if (SDL_Texture* made = run()) return made;
      if (!why || why->find("still being made") == std::string::npos || std::chrono::steady_clock::now() > until) return nullptr;
      SDL_Delay(50);
    }
  }

  bool supported(const std::vector<effects::CueEffect>& stack, std::string& why) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(8);
    while (!gpu::gpuEffectsSupportStackFor(g, stack)) {
      if (!gpu::gpuEffectsSupportStack(stack) || std::chrono::steady_clock::now() > until) {
        why = "this card, or this build, does not have the effect";
        return false;
      }
      SDL_Delay(50);
    }
    return true;
  }

  bool sdr(const Bytes& in, int w, int h, const std::vector<effects::CueEffect>& stack,
           const effects::CueEffectContext& ctx, Bytes& out) override {
    std::string why;
    if (!supported(stack, why)) {
      std::printf("  %s\n", why.c_str());
      return false;
    }
    int rw = 0, rh = 0;
    return gpu::runGpuEffects(g, 0, in.data(), w, h, stack, ctx) && gpu::readGpuEffectsResult(g, 0, out, rw, rh) && rw == w && rh == h;
  }

  bool hdr(const Light& in, int w, int h, const std::vector<effects::CueEffect>& stack,
           const effects::CueEffectContext& ctx, bool toSdr, const gpu::HdrLook& look, Light& out, std::string& why) override {
    if (!stack.empty()) {
      const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(8);
      for (;;) {
        const bool pending = gpu::gpuEffectsHdrPending(stack);
        if (gpu::gpuEffectsHdrSupportStackFor(g, stack)) break;
        if (!pending || std::chrono::steady_clock::now() > until) {
          why = "this card, or this build, does not have the effect";
          return false;
        }
        SDL_Delay(50);
      }
    }
    std::vector<std::uint16_t> half(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) half[i] = halfOf(in[i]);
#ifdef _WIN32
    SDL_Texture* const from = picture(light, lightW, lightH, w, h, true);
    if (!from || !put(from, half.data(), w * 8)) {
      why = "there is no half-float texture on this card";
      return false;
    }
    SDL_Texture* const made = waited([&] { return gpu::runGpuEffectsHdr(g, 1, from, w, h, toSdr, stack, ctx, look, &why); }, &why);
#else
    SDL_Texture* const made = gpu::runGpuEffectsHdr(g, 1, nullptr, w, h, toSdr, stack, ctx, look, &why, half.data());
#endif
    if (!made) return false;
    if (readHalf(made, w, h, out)) return true;
    why = "the result is not a half-float picture";
    return false;
  }

  bool takesParts() const override { return true; }

  // THE TRANSITIONS WITH SHADERS OF THEIR OWN (portal, shatter, clouds, ghastly,
  // a matte), each half float one against the 8-bit one on an SDR picture, and
  // on an HDR one that what leaves still has its brightest light.
  bool transitions(int w, int h) override {
    struct Style {
      const char* name;
      ::TransitionStyle style;
    };
    const Style styles[] = {{"portal", ::TransitionStyle::Portal}, {"shatter", ::TransitionStyle::Shatter},
                            {"clouds", ::TransitionStyle::Clouds}, {"ghastly", ::TransitionStyle::Ghastly},
                            {"matte", ::TransitionStyle::Matte}};
    Bytes sdrBytes;
    Light plain, bright;
    sdrPicture(w, h, 0, sdrBytes, plain);
    hdrPicture(w, h, bright);
    const float inTop = look(bright, w, h).top;
    std::vector<std::uint8_t> field(static_cast<std::size_t>(w) * h * 4, 255);
    for (int i = 0; i < w * h; ++i) {
      for (int c = 0; c < 3; ++c) field[static_cast<std::size_t>(i) * 4 + c] = static_cast<std::uint8_t>((i % w) * 255 / (w - 1));
    }
    const auto leave = [&](const Light& from, gpu::TransitionSource source, const gpu::TransitionPlan& plan, Light& out, std::string& why) {
      std::vector<std::uint16_t> half(from.size());
      for (std::size_t i = 0; i < from.size(); ++i) half[i] = halfOf(from[i]);
#ifdef _WIN32
      SDL_Texture* const t = picture(light, lightW, lightH, w, h, true);
      const bool there = t && put(t, half.data(), w * 8);
#else
      SDL_Texture* const t = gpu::putGpuLight(g, 5, half.data(), w, h);
      const bool there = t != nullptr;
#endif
      if (!there) {
        why = "there is no half-float texture on this card";
        return false;
      }
      source.rgba = nullptr;
      source.texture = t;
      SDL_Texture* const made = waited([&] {
        return plan.style == gpu::TransitionPlan::Matte ? gpu::runGpuMatteTransitionHdr(g, 4, source, plan, &why)
                                                        : gpu::runGpuTransitionHdr(g, 4, t, plan, &why);
      }, &why);
      if (made && readHalf(made, w, h, out)) return true;
      if (made) why = "the result is not a half-float picture";
      return false;
    };
    bool right = true;
    std::uint64_t serial = 0;
    for (const Style& s : styles) {
      for (const double progress : {0.15, 0.5, 0.85}) {
        gpu::TransitionPlan plan;
        gpu::TransitionSource source;
        source.rgba = sdrBytes.data();
        source.stamp = ++serial;
        bool planned = false;
        if (s.style == ::TransitionStyle::Matte) {
          const auto key = matte_wipe::makePlan(w, h, w, h, progress, 0.1, false, matte_wipe::Layout::Stretch);
          planned = key.has_value();
          if (planned) {
            plan.style = gpu::TransitionPlan::Matte;
            plan.width = plan.matteWidth = plan.matteSourceWidth = w;
            plan.height = plan.matteHeight = plan.matteSourceHeight = h;
            plan.i[0] = key->cutoff;
            plan.i[1] = key->halfFeather;
            plan.i[2] = static_cast<int>(key->phase);
            plan.i[3] = 128;   // hard pixels: drawn at its own size
            const float geometry[] = {0, 0, static_cast<float>(w), static_cast<float>(h), 0, 0, static_cast<float>(w), static_cast<float>(h), 1, 0};
            std::copy(std::begin(geometry), std::end(geometry), plan.matteGeometry);
            source.matteRgba = field.data();
            source.matteStamp = 1;
            source.matteGeneration = serial;
          }
        } else {
          planned = MediaEngine::planGpuTransition(s.style, w, h, progress, progress * 2.0, 7, plan);
        }
        Bytes sdrOut;
        Light hdrOut, brightOut;
        int rw = 0, rh = 0;
        std::string why = "it could not be planned";
        bool ran = planned && gpu::runGpuTransition(g, 3, source, plan) && gpu::readGpuEffectsResult(g, 3, sdrOut, rw, rh) && rw == w && rh == h;
        if (planned && !ran) why = "its 8-bit version did not run";
        ran = ran && leave(plain, source, plan, hdrOut, why) && leave(bright, source, plan, brightOut, why);
        double worst = 0.0;
        float top = 0.0f;
        std::size_t off = 0;
        for (std::size_t i = 0; ran && i < sdrOut.size(); i += 4) {
          const double alpha = hdrOut[i + 3] * 255.0;
          double d = std::abs(alpha - sdrOut[i + 3]);
          for (int c = 0; c < 3; ++c) d = std::max(d, std::abs(encoded(hdrOut[i + c]) * 255.0 - sdrOut[i + c]) * std::min(alpha, static_cast<double>(sdrOut[i + 3])) / 255.0);
          worst = std::max(worst, d);
          off += d > 2.0;
          for (int c = 0; c < 3; ++c) top = std::max(top, brightOut[i + c] * brightOut[i + 3]);
        }
        const bool same = ran && off * 400 < sdrOut.size();   // one pixel in a hundred
        // Early on most of it is still there; a ghost has thinned by then.
        const bool kept = progress > 0.2 || (ran && top > inTop * (s.style == ::TransitionStyle::Ghastly ? 0.3f : 0.95f));
        std::printf("  leaving by %-8s %.2f   worst %5.2f, %zu pixels off | HDR to %5.0f nits (in: %.0f)  %s%s%s\n", s.name, progress, worst, off,
                    top * 203.0, inTop * 203.0, same && kept ? "ok" : "", ran ? (same ? "" : "NOT THE SAME TRANSITION ") : why.c_str(),
                    kept ? "" : "LOST ITS HDR");
        right = right && same && kept;
      }
    }
    gpu::releaseGpuEffectsSlot(g, 3);
    gpu::releaseGpuEffectsSlot(g, 4);
    gpu::releaseGpuEffectsSlot(g, 5);
    return right;
  }
  void fresh() override {
    gpu::releaseGpuEffectsSlot(g, 0);
    gpu::releaseGpuEffectsSlot(g, 1);
  }
};

#ifdef _WIN32
// The card's own clock around a frame's work.
struct Clock {
  ID3D11DeviceContext* context = nullptr;
  ID3D11Query* span = nullptr;
  ID3D11Query* from = nullptr;
  ID3D11Query* to = nullptr;
  bool make(ID3D11Device* d, ID3D11DeviceContext* c) {
    context = c;
    const D3D11_QUERY_DESC disjoint {D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, stamp {D3D11_QUERY_TIMESTAMP, 0};
    return SUCCEEDED(d->CreateQuery(&disjoint, &span)) && SUCCEEDED(d->CreateQuery(&stamp, &from)) && SUCCEEDED(d->CreateQuery(&stamp, &to));
  }
  ~Clock() {
    for (ID3D11Query* q : {span, from, to}) if (q) q->Release();
  }
  void start() {
    context->Begin(span);
    context->End(from);
  }
  // ms, or below 0 when the card changed speed under it.
  double stop() {
    context->End(to);
    context->End(span);
    context->Flush();
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT rate {};
    UINT64 a = 0, b = 0;
    while (context->GetData(span, &rate, sizeof rate, 0) == S_FALSE) SDL_Delay(0);
    while (context->GetData(from, &a, sizeof a, 0) == S_FALSE) SDL_Delay(0);
    while (context->GetData(to, &b, sizeof b, 0) == S_FALSE) SDL_Delay(0);
    return rate.Disjoint || !rate.Frequency || b < a ? -1.0 : 1000.0 * static_cast<double>(b - a) / static_cast<double>(rate.Frequency);
  }
};

#endif
}  // namespace

int runCheck(const std::vector<std::string>& only) {
  Card card;
  if (!card.open()) {
#ifdef _WIN32
    std::printf("hdr effects: no Direct3D 11 renderer here: %s\n", SDL_GetError());
    return 2;
#else
    std::printf("hdr effects: no renderer on a graphics card here (%s), so the processor's\n", SDL_GetError());
    return checkAll(nullptr, only);
#endif
  }
  if (!gpu::gpuEffectsTakeNv12(card.g) && !gpu::gpuEffectsTakeLight(card.g)) {
    std::printf("hdr effects: %s can't keep HDR in effects: %s\n", card.adapter.c_str(), gpu::gpuEffectsNoLight(card.g));
    return 1;
  }
  std::printf("hdr effects: on %s\n", card.adapter.c_str());
  return checkAll(&card, only);
}

#ifndef _WIN32
int runCost(int, int, const std::vector<std::string>&) {
  std::printf("effect cost: Direct3D 11 only\n");
  return 3;
}
#else
int runCost(int w, int h, const std::vector<std::string>& only) {
  Card card;
  Clock clock;
  if (!card.open() || !clock.make(card.device, card.context)) {
    std::printf("effect cost: no Direct3D 11 renderer here: %s\n", SDL_GetError());
    return 2;
  }
  std::printf("effect cost: %dx%d on %s. The card's own time for a frame, middle of 40 and slowest, ms; 60 a second is 16.67 for everything\n",
              w, h, card.adapter.c_str());
  Bytes bytes;
  Light light;
  sdrPicture(w, h, 0, bytes, light);
  std::vector<std::uint16_t> half(light.size());
  for (std::size_t i = 0; i < light.size(); ++i) half[i] = halfOf(light[i] * 4.0f);
  SDL_Texture* const sdr = card.picture(card.bytes, card.bytesW, card.bytesH, w, h, false);
  SDL_Texture* const hdr = card.picture(card.light, card.lightW, card.lightH, w, h, true);
  if (!sdr || !hdr || !card.put(sdr, bytes.data(), w * 4) || !card.put(hdr, half.data(), w * 8)) {
    std::printf("effect cost: no textures of that size\n");
    return 2;
  }
  // Each effect once: at its first setting in the test's list, as it arrives.
  std::vector<std::string> specs {""};
  if (only.empty()) {
    std::set<std::string> seen;
    for (const Case& c : cases())
      if (seen.insert(c.spec.substr(0, c.spec.find(':'))).second) specs.push_back(c.spec);
  } else {
    specs.insert(specs.end(), only.begin(), only.end());
  }
  int failed = 0;
  for (const std::string& spec : specs) {
    std::vector<effects::CueEffect> stack;
    effects::CueEffect e;
    int frames = 1;
    if (!spec.empty()) {
      if (!parseSpec(spec, e, frames)) {
        std::printf("  %-44s UNKNOWN\n", spec.c_str());
        ++failed;
        continue;
      }
      stack.push_back(e);
    }
    std::string line, why;
    card.fresh();
    if (!stack.empty() && !card.supported(stack, why)) {
      std::printf("  %-44s %s\n", spec.c_str(), why.c_str());
      ++failed;
      continue;
    }
    for (int deep = stack.empty() ? 1 : 0; deep < 2; ++deep) {
      std::vector<std::vector<std::uint8_t>> state(1);
      std::vector<double> ms;
      bool ran = true;
      for (int f = 0; f < 52 && ran; ++f) {
        const auto ctx = contextAt(w, h, f, state);
        if (f == 0) {   // its shaders and pictures are made here, outside the clock
          ran = card.waited([&] { return deep ? gpu::runGpuEffectsHdr(card.g, 1, hdr, w, h, false, stack, ctx, {}, &why)
                                              : gpu::runGpuEffectsDrawn(card.g, 0, sdr, w, h, stack, ctx); }, &why) != nullptr;
          continue;
        }
        clock.start();
        ran = (deep ? gpu::runGpuEffectsHdr(card.g, 1, hdr, w, h, false, stack, ctx, {}, &why)
                    : gpu::runGpuEffectsDrawn(card.g, 0, sdr, w, h, stack, ctx)) != nullptr;
        const double t = clock.stop();
        if (f >= 12 && t >= 0.0) ms.push_back(t);
      }
      char text[96];
      if (!ran || ms.size() < 20) {
        std::snprintf(text, sizeof text, "  %s did not run %s", deep ? "HDR" : "8 bit", why.c_str());
        ++failed;
      } else {
        std::sort(ms.begin(), ms.end());
        std::snprintf(text, sizeof text, "  %s %6.2f (%6.2f)", deep ? "HDR" : "8 bit", ms[ms.size() / 2], ms.back());
      }
      line += text;
    }
    std::printf("  %-44s%s\n", spec.empty() ? "nothing: in and out" : spec.c_str(), line.c_str());
    std::fflush(stdout);
  }
  return failed ? 1 : 0;
}

#endif

}  // namespace deckboy::hdreffects
