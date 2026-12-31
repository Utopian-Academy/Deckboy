// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// card_picture.hpp -- a decoder's picture made ready ON THE CARD (Windows).
//
// SDL draws an upright NV12 clip and an upright HDR10 one straight from the
// decoder. A phone's clip is neither: HLG, and often on its side. Those came
// back to the processor for every frame, 25 MB each at 4K, were converted there
// on every core and went back up as 33: two laptops gave every second frame of
// a 4K60 one, and lost some of those (2026-12-31). A compute shader on the
// clip's own decoding device does it instead:
//
//   HLG or HDR10, any way up  ->  HDR10 as RGB, 10 bits a channel, BT.2020
//                                 (what an HDR output shows and SDL makes SDR)
//   SDR on its side           ->  RGBA, upright
//   any of them               ->  a small SDR picture for the desk, a few times
//                                 a second, read back when it is ready
//
// The arithmetic is core/hdr_to_sdr.hpp's, line for line: that file is the
// reference (tests/test_card_picture.cpp runs the two against each other).
// ============================================================================

#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace deckboy::cardpicture {

// Whether this computer's card has been seen to do it: the app asks in a
// process of its own once per driver (App::checkCardPictures), since a view of
// a 10-bit picture once took a driver, and Deckboy, down. Until then, and where
// it fails, the processor converts as before. DECKBOY_CARD_PICTURES=0/1 decides.
std::atomic<bool>& trustedFlag();
inline bool trusted() { return trustedFlag().load(std::memory_order_relaxed); }

enum class Transfer : std::uint32_t { Sdr = 0, Pq = 1, Hlg = 2 };
enum class Make : std::uint32_t { Hdr10 = 0, Sdr = 1 };

// The shader's constants, 16-byte rows. Kept in step with kShader's cbuffer.
struct Constants {
  std::uint32_t outWidth = 0, outHeight = 0, srcWidth = 0, srcHeight = 0;
  std::uint32_t turns = 0, transfer = 0, make = 0, bt2020 = 1;
  float yMul = 1.0f, yAdd = 0.0f, cMul = 1.0f, cAdd = 0.0f;
  float kr = 0.2126f, kb = 0.0722f;
  float texWidth = 0.0f, texHeight = 0.0f;   // the surface is taller than its picture
};

// What brings a plane's 0..1 value back to signal: `tenBit` samples sit at the
// top of 16 bits (P010).
inline void signalRange(Constants& c, bool tenBit, bool fullRange) {
  const double depthMax = tenBit ? 1023.0 : 255.0, scale = tenBit ? 4.0 : 1.0;
  const double toCode = tenBit ? 65535.0 / 64.0 : 255.0;
  const double yGain = 1.0 / (fullRange ? depthMax : 219.0 * scale);
  const double cGain = 1.0 / (fullRange ? depthMax : 224.0 * scale);
  const double yOff = fullRange ? 0.0 : 16.0 * scale;
  const double cOff = fullRange ? (depthMax + 1.0) / 2.0 : 128.0 * scale;
  c.yMul = static_cast<float>(toCode * yGain);
  c.yAdd = static_cast<float>(-yOff * yGain);
  c.cMul = static_cast<float>(toCode * cGain);
  c.cAdd = static_cast<float>(-cOff * cGain);
}

inline constexpr const char* kShader = R"hlsl(
cbuffer Constants : register(b0) {
  uint2 outSize; uint2 srcSize;
  uint turns; uint transfer; uint make; uint bt2020;
  float yMul; float yAdd; float cMul; float cAdd;
  float kr; float kb; float2 texSize;
};
Texture2D<float> lumaPlane : register(t0);
Texture2D<float2> chromaPlane : register(t1);
SamplerState smooth : register(s0);
RWTexture2D<unorm float4> made : register(u0);

float3 pqToLight(float3 e) {                 // in units of the 203-nit reference white
  const float m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
  const float c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
  float3 p = pow(saturate(e), 1.0 / m2);
  return 10000.0 / 203.0 * pow(max(p - c1, 0.0) / (c2 - c3 * p), 1.0 / m1);
}
float3 lightToPq(float3 light) {
  const float m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
  const float c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
  float3 p = pow(saturate(light * 203.0 / 10000.0), m1);
  return pow((c1 + c2 * p) / (1.0 + c3 * p), m2);
}
float hlgToScene(float e) {
  e = saturate(e);
  return e <= 0.5 ? e * e / 3.0 : (exp((e - 0.55991073) / 0.17883277) + 0.28466892) / 12.0;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  if (id.x >= outSize.x || id.y >= outSize.y) return;
  // Where this pixel is in the picture as it was stored, 0..1.
  float2 at = (float2(id.xy) + 0.5) / float2(outSize);
  if (turns == 1) at = float2(at.y, 1.0 - at.x);
  else if (turns == 2) at = 1.0 - at;
  else if (turns == 3) at = float2(1.0 - at.y, at.x);
  // A surface has rows past the picture (1088 for 1080): never into them.
  const float2 toTexture = float2(srcSize) / texSize, last = (float2(srcSize) - 1.0) / texSize;
  const bool whole = (turns % 2 == 1) ? all(outSize == srcSize.yx) : all(outSize == srcSize);
  float y;
  if (whole) {
    y = lumaPlane.Load(int3(min(uint2(at * float2(srcSize)), srcSize - 1), 0));
  } else {                                   // smaller: the mean of a few over its area
    float2 step = 1.0 / float2((turns % 2 == 1) ? outSize.yx : outSize) / 4.0;
    y = 0.0;
    for (int j = 0; j < 4; ++j)
      for (int i = 0; i < 4; ++i)
        y += lumaPlane.SampleLevel(smooth, min((at + (float2(i, j) - 1.5) * step) * toTexture, last), 0);
    y /= 16.0;
  }
  // Each chroma sample stands in the middle of its two by two.
  float2 c = chromaPlane.SampleLevel(smooth, min(at * toTexture, last), 0);
  y = y * yMul + yAdd;
  const float cb = c.x * cMul + cAdd, cr = c.y * cMul + cAdd;
  const float kg = 1.0 - kr - kb;
  float3 rgb;
  rgb.r = y + 2.0 * (1.0 - kr) * cr;
  rgb.b = y + 2.0 * (1.0 - kb) * cb;
  rgb.g = (y - kr * rgb.r - kb * rgb.b) / kg;
  if (transfer == 0) {
    made[id.xy] = float4(saturate(rgb), 1.0);
    return;
  }
  float3 light;
  if (transfer == 1) {
    light = pqToLight(rgb);
  } else {
    light = float3(hlgToScene(rgb.r), hlgToScene(rgb.g), hlgToScene(rgb.b));
    const float ys = max(dot(light, float3(kr, kg, kb)), 1e-6);
    light *= 1000.0 / 203.0 * pow(ys, 0.2);
  }
  if (make == 0) {
    if (bt2020 == 0) {
      light = float3(0.6274 * light.r + 0.3293 * light.g + 0.0433 * light.b,
                     0.0691 * light.r + 0.9195 * light.g + 0.0114 * light.b,
                     0.0164 * light.r + 0.0880 * light.g + 0.8956 * light.b);
    }
    made[id.xy] = float4(lightToPq(max(light, 0.0)), 1.0);
    return;
  }
  if (bt2020 != 0) {
    light = float3( 1.6605 * light.r - 0.5876 * light.g - 0.0728 * light.b,
                   -0.1246 * light.r + 1.1329 * light.g - 0.0083 * light.b,
                   -0.0182 * light.r - 0.1006 * light.g + 1.1187 * light.b);
  }
  light = max(light, 0.0);
  const float most = max(light.r, max(light.g, light.b));
  if (most > 0.9) light *= (0.9 + 0.1 * (1.0 - exp(-(most - 0.9) / 0.1))) / most;
  made[id.xy] = float4(pow(saturate(light), 1.0 / 2.4), 1.0);
}
)hlsl";

}  // namespace deckboy::cardpicture

#ifdef _WIN32

#include <d3d11_3.h>
// Windows' own headers call a char "small", and pictures here have small ones.
#ifdef small
#undef small
#endif

#include <cstring>
#include <string>
#include <vector>

namespace deckboy::cardpicture {

// The shader's code, compiled once for the process; empty when this Windows has
// no compiler. The first call takes a few tens of milliseconds: a worker's.
inline const std::vector<std::uint8_t>& shaderCode() {
  static const std::vector<std::uint8_t> code = [] {
    std::vector<std::uint8_t> made;
    using Compile = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const void*, void*, LPCSTR, LPCSTR, UINT, UINT, ID3D10Blob**,
                                     ID3D10Blob**);
    const HMODULE lib = LoadLibraryW(L"d3dcompiler_47.dll");
    const auto compile = lib ? reinterpret_cast<Compile>(reinterpret_cast<void*>(GetProcAddress(lib, "D3DCompile"))) : nullptr;
    if (!compile) return made;
    ID3D10Blob* blob = nullptr;
    ID3D10Blob* said = nullptr;
    const HRESULT hr = compile(kShader, std::strlen(kShader), "card_picture", nullptr, nullptr, "main", "cs_5_0",
                               1u << 15 /* optimise fully */, 0, &blob, &said);
    if (SUCCEEDED(hr) && blob) {
      const auto* from = static_cast<const std::uint8_t*>(blob->GetBufferPointer());
      made.assign(from, from + blob->GetBufferSize());
    } else {
      std::fprintf(stderr, "card picture: the shader did not compile: %s\n",
                   said ? static_cast<const char*>(said->GetBufferPointer()) : "no reason given");
    }
    if (blob) blob->Release();
    if (said) said->Release();
    return made;
  }();
  return code;
}

// One decoder's, on its device. Used by its worker alone, with the device's
// lock held by the caller around every call that takes the context.
class Maker {
 public:
  ~Maker() { release(); }

  // The planes of `source` (NV12 or P010), whose slice is copied into a texture
  // of this one's own first: a decoder's surfaces cannot be read by a shader.
  bool take(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* source, UINT slice) {
    D3D11_TEXTURE2D_DESC of {};
    source->GetDesc(&of);
    if (!ready(device, of)) return false;
    ctx->CopySubresourceRegion(planes_, 0, 0, 0, 0, source, slice, nullptr);
    return true;
  }
  // The same from memory (the tests' road, with no hardware decoder).
  bool take(ID3D11Device* device, ID3D11DeviceContext* ctx, int width, int height, bool tenBit, const void* pixels, UINT pitch) {
    D3D11_TEXTURE2D_DESC of {};
    of.Width = static_cast<UINT>(width);
    of.Height = static_cast<UINT>(height);
    of.Format = tenBit ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
    if (!ready(device, of)) return false;
    ctx->UpdateSubresource(planes_, 0, nullptr, pixels, pitch, 0);
    return true;
  }

  // Its two planes as two textures, for a test on a device that has no 10-bit
  // video pictures (Windows' software one): the arithmetic is the same.
  bool takeApart(ID3D11Device* device, ID3D11DeviceContext* ctx, int width, int height, const std::uint16_t* pixels) {
    if (!shader_ || device_ != device) return false;
    if (luma_) { luma_->Release(); luma_ = nullptr; }
    if (chroma_) { chroma_->Release(); chroma_ = nullptr; }
    of_ = {};
    of_.Width = static_cast<UINT>(width);
    of_.Height = static_cast<UINT>(height);
    bool made = true;
    for (int plane = 0; plane < 2 && made; ++plane) {
      D3D11_TEXTURE2D_DESC d {};
      d.Width = static_cast<UINT>(width >> plane);
      d.Height = static_cast<UINT>(height >> plane);
      d.MipLevels = d.ArraySize = 1;
      d.Format = plane ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R16_UNORM;
      d.SampleDesc.Count = 1;
      d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      ID3D11Texture2D* texture = nullptr;
      made = SUCCEEDED(device->CreateTexture2D(&d, nullptr, &texture)) &&
             SUCCEEDED(device->CreateShaderResourceView(texture, nullptr, plane ? &chroma_ : &luma_));
      if (made) {
        ctx->UpdateSubresource(texture, 0, nullptr, pixels + (plane ? static_cast<std::size_t>(width) * height : 0),
                               static_cast<UINT>(width) * 2, 0);
      }
      if (texture) texture->Release();
    }
    return made;
  }

  bool make(ID3D11DeviceContext* ctx, ID3D11UnorderedAccessView* into, Constants c) {
    if (!shader_ || !into) return false;
    c.texWidth = static_cast<float>(of_.Width);
    c.texHeight = static_cast<float>(of_.Height);
    ctx->UpdateSubresource(constants_, 0, nullptr, &c, 0, 0);
    ID3D11ShaderResourceView* const views[2] = {luma_, chroma_};
    ctx->CSSetShader(shader_, nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &constants_);
    ctx->CSSetSamplers(0, 1, &sampler_);
    ctx->CSSetShaderResources(0, 2, views);
    ctx->CSSetUnorderedAccessViews(0, 1, &into, nullptr);
    ctx->Dispatch((c.outWidth + 7) / 8, (c.outHeight + 7) / 8, 1);
    ID3D11UnorderedAccessView* const none = nullptr;
    ID3D11ShaderResourceView* const noViews[2] = {nullptr, nullptr};
    ctx->CSSetUnorderedAccessViews(0, 1, &none, nullptr);
    ctx->CSSetShaderResources(0, 2, noViews);
    return true;
  }

  // THE DESK'S SMALL PICTURE. small() draws it and sets it on its way back;
  // smallBack() brings it when it has arrived, without waiting unless told to.
  bool small(ID3D11Device* device, ID3D11DeviceContext* ctx, Constants c) {
    if (waiting_ || !smallReady(device, static_cast<int>(c.outWidth), static_cast<int>(c.outHeight))) return false;
    c.make = static_cast<std::uint32_t>(Make::Sdr);
    if (!make(ctx, smallView_, c)) return false;
    ctx->CopyResource(smallBack_, small_);
    waiting_ = true;
    return true;
  }
  bool smallBack(ID3D11DeviceContext* ctx, bool wait, std::vector<std::uint8_t>& rgba, int& width, int& height) {
    if (!waiting_) return false;
    D3D11_MAPPED_SUBRESOURCE map {};
    const HRESULT hr = ctx->Map(smallBack_, 0, D3D11_MAP_READ, wait ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &map);
    if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return false;
    waiting_ = false;
    if (FAILED(hr)) return false;
    width = smallW_;
    height = smallH_;
    rgba.resize(static_cast<std::size_t>(smallW_) * smallH_ * 4);
    for (int y = 0; y < smallH_; ++y) {
      std::memcpy(rgba.data() + static_cast<std::size_t>(y) * smallW_ * 4,
                  static_cast<const std::uint8_t*>(map.pData) + static_cast<std::size_t>(y) * map.RowPitch,
                  static_cast<std::size_t>(smallW_) * 4);
    }
    ctx->Unmap(smallBack_, 0);
    return true;
  }

  void release() {
    const auto drop = [](auto*& one) { if (one) { one->Release(); one = nullptr; } };
    drop(luma_); drop(chroma_); drop(planes_);
    drop(smallView_); drop(small_); drop(smallBack_);
    drop(shader_); drop(constants_); drop(sampler_);
    device_ = nullptr;
    waiting_ = false;
  }

 private:
  bool ready(ID3D11Device* device, const D3D11_TEXTURE2D_DESC& of) {
    if (refused_) return false;
    if (device_ != device) release();
    device_ = device;
    if (!shader_) {
      const auto& code = shaderCode();
      D3D11_BUFFER_DESC b {};
      b.ByteWidth = sizeof(Constants);
      b.Usage = D3D11_USAGE_DEFAULT;
      b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
      D3D11_SAMPLER_DESC s {};
      s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
      s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
      s.ComparisonFunc = D3D11_COMPARISON_NEVER;
      if (code.empty() || FAILED(device->CreateComputeShader(code.data(), code.size(), nullptr, &shader_)) ||
          FAILED(device->CreateBuffer(&b, nullptr, &constants_)) || FAILED(device->CreateSamplerState(&s, &sampler_))) {
        refused_ = true;
        return false;
      }
    }
    if (planes_ && of_.Width == of.Width && of_.Height == of.Height && of_.Format == of.Format) return true;
    if (luma_) { luma_->Release(); luma_ = nullptr; }
    if (chroma_) { chroma_->Release(); chroma_ = nullptr; }
    if (planes_) { planes_->Release(); planes_ = nullptr; }
    of_ = {};
    of_.Width = of.Width;
    of_.Height = of.Height;
    of_.Format = of.Format;
    of_.MipLevels = of_.ArraySize = 1;
    of_.SampleDesc.Count = 1;
    of_.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    // One view per plane, each named by its slice: a P010 view asked for by its
    // format alone crashed inside the NVIDIA driver (2026-11-12, gpu_effects.cpp).
    ID3D11Device3* device3 = nullptr;
    bool made = SUCCEEDED(device->QueryInterface(__uuidof(ID3D11Device3), reinterpret_cast<void**>(&device3))) && device3 &&
                SUCCEEDED(device->CreateTexture2D(&of_, nullptr, &planes_));
    if (made) {
      const bool ten = of.Format == DXGI_FORMAT_P010;
      D3D11_SHADER_RESOURCE_VIEW_DESC1 view {};
      view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
      view.Texture2D.MipLevels = 1;
      view.Format = ten ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
      ID3D11ShaderResourceView1* one = nullptr;
      made = SUCCEEDED(device3->CreateShaderResourceView1(planes_, &view, &one));
      luma_ = one;
      one = nullptr;
      view.Format = ten ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
      view.Texture2D.PlaneSlice = 1;
      made = made && SUCCEEDED(device3->CreateShaderResourceView1(planes_, &view, &one));
      chroma_ = one;
    }
    if (device3) device3->Release();
    refused_ = !made;
    return made;
  }

  bool smallReady(ID3D11Device* device, int w, int h) {
    if (small_ && smallW_ == w && smallH_ == h) return true;
    if (smallView_) { smallView_->Release(); smallView_ = nullptr; }
    if (small_) { small_->Release(); small_ = nullptr; }
    if (smallBack_) { smallBack_->Release(); smallBack_ = nullptr; }
    D3D11_TEXTURE2D_DESC d {};
    d.Width = static_cast<UINT>(w);
    d.Height = static_cast<UINT>(h);
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &small_)) ||
        FAILED(device->CreateUnorderedAccessView(small_, nullptr, &smallView_))) return false;
    d.BindFlags = 0;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &smallBack_))) return false;
    smallW_ = w;
    smallH_ = h;
    return true;
  }

  ID3D11Device* device_ = nullptr;   // the decoder's: it outlives this
  ID3D11ComputeShader* shader_ = nullptr;
  ID3D11Buffer* constants_ = nullptr;
  ID3D11SamplerState* sampler_ = nullptr;
  ID3D11Texture2D* planes_ = nullptr;
  ID3D11ShaderResourceView* luma_ = nullptr;
  ID3D11ShaderResourceView* chroma_ = nullptr;
  D3D11_TEXTURE2D_DESC of_ {};
  ID3D11Texture2D* small_ = nullptr;
  ID3D11UnorderedAccessView* smallView_ = nullptr;
  ID3D11Texture2D* smallBack_ = nullptr;
  int smallW_ = 0, smallH_ = 0;
  bool waiting_ = false;
  bool refused_ = false;
};

}  // namespace deckboy::cardpicture
#endif
