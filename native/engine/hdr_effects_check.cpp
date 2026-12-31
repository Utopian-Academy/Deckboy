// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// The HDR effects' test and their price, on this computer's own card, through
// the very functions an output calls (hdr_effects_check.hpp says what is asked).

#include "engine/hdr_effects_check.hpp"

#include "core/sdl_compat.hpp"

#include <chrono>
#include <cstring>

#ifdef _WIN32
#include <d3d11.h>
#endif

namespace deckboy::hdreffects {

#ifndef _WIN32

int runCheck(const std::vector<std::string>&) {
  std::printf("hdr effects: only Direct3D 11 has them in high precision; here an HDR clip's effects run in SDR\n");
  return 3;
}
int runCost(int, int, const std::vector<std::string>&) {
  std::printf("effect cost: Direct3D 11 only\n");
  return 3;
}

#else

namespace {

std::uint16_t halfOf(float v) {
  std::uint32_t b = 0;
  std::memcpy(&b, &v, 4);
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
  const float v = e == 31 ? (m ? NAN : INFINITY) : e ? std::ldexp(static_cast<float>(m + 1024), e - 25) : std::ldexp(static_cast<float>(m), -24);
  return h & 0x8000 ? -v : v;
}

// A hidden window's renderer, as an HDR output's.
struct Card final : Runner {
  SDL_Window* window = nullptr;
  SDL_Renderer* renderer = nullptr;
  gpu::GpuEffects* g = nullptr;
  SDL_Texture* light = nullptr;
  SDL_Texture* bytes = nullptr;
  int lightW = 0, lightH = 0, bytesW = 0, bytesH = 0;
  ID3D11Device* device = nullptr;
  ID3D11DeviceContext* context = nullptr;
  std::string adapter;

  ~Card() override {
    if (g) gpu::destroyGpuEffects(g);
    if (light) SDL_DestroyTexture(light);
    if (bytes) SDL_DestroyTexture(bytes);
    if (context) context->Release();
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
  }

  bool open() {
    if (!SDL_Init(SDL_INIT_VIDEO)) return false;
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
    if (!stack.empty() && !supported(stack, why)) return false;
    std::vector<std::uint16_t> half(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) half[i] = halfOf(in[i]);
    SDL_Texture* const from = picture(light, lightW, lightH, w, h, true);
    if (!from || !put(from, half.data(), w * 8)) {
      why = "there is no half-float texture on this card";
      return false;
    }
    SDL_Texture* const made = waited([&] { return gpu::runGpuEffectsHdr(g, 1, from, w, h, toSdr, stack, ctx, look, &why); }, &why);
    if (!made) return false;
    if (readHalf(made, w, h, out)) return true;
    why = "the result is not a half-float picture";
    return false;
  }

  void fresh() override {
    gpu::releaseGpuEffectsSlot(g, 0);
    gpu::releaseGpuEffectsSlot(g, 1);
  }
};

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

}  // namespace

int runCheck(const std::vector<std::string>& only) {
  Card card;
  if (!card.open()) {
    std::printf("hdr effects: no Direct3D 11 renderer here: %s\n", SDL_GetError());
    return 2;
  }
  std::printf("hdr effects: on %s\n", card.adapter.c_str());
  return checkAll(card, only);
}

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
