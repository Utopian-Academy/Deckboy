// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// `Deckboy --card-check`: does this computer's graphics card make a clip's
// pictures (engine/card_picture.hpp), and make them right? Deckboy runs it as a
// process of its own before it trusts the card with a show, because what it is
// wary of is not a wrong picture but a driver that falls over: on 2026-11-12 a
// shader's view of a 10-bit picture took one down, and Deckboy with it. If this
// process dies, the show never hears of it, and the processor goes on
// converting as it did.
//
// Every step is named BEFORE it is taken, so the last line of a run that died
// is the one that did it. `views` also makes the views the way that crashed.

#include "engine/card_picture_check.hpp"

#ifdef _WIN32

#include "core/hdr_to_sdr.hpp"
#include "engine/card_picture.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace deckboy::cardpicture {

namespace {

void step(const char* what) {
  std::printf("card check: %s\n", what);
  std::fflush(stdout);
}

struct Device {
  bool software = false, apart = false;
  ID3D11Device* device = nullptr;
  ID3D11DeviceContext* context = nullptr;
  ~Device() {
    if (context) context->Release();
    if (device) device->Release();
  }
};

// The picture of a test: a 10-bit ramp in the middle of the range and past
// both its ends, with colour that runs the other way.
constexpr int kW = 256, kH = 144;

std::vector<std::uint16_t> testPicture() {
  std::vector<std::uint16_t> p(static_cast<std::size_t>(kW) * kH * 3 / 2);
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; ++x) p[static_cast<std::size_t>(y) * kW + x] = static_cast<std::uint16_t>((x * 4 + (y & 3)) << 6);
  std::uint16_t* c = p.data() + static_cast<std::size_t>(kW) * kH;
  for (int y = 0; y < kH / 2; ++y)
    for (int x = 0; x < kW / 2; ++x) {
      c[static_cast<std::size_t>(y) * kW + x * 2] = static_cast<std::uint16_t>((512 + (y - kH / 4) * 5) << 6);
      c[static_cast<std::size_t>(y) * kW + x * 2 + 1] = static_cast<std::uint16_t>((512 - (x - kW / 4) * 3) << 6);
    }
  return p;
}

// One picture through the card and back, as 32-bit pixels. Empty: refused.
std::vector<std::uint32_t> through(Device& d, Maker& maker, const std::vector<std::uint16_t>& picture, Constants c, DXGI_FORMAT format) {
  std::vector<std::uint32_t> out;
  if (d.apart || !maker.take(d.device, d.context, kW, kH, true, picture.data(), kW * 2)) {
    // A card that can't hold the picture is no card for this. Windows' software
    // device can't on some systems, and there only the arithmetic is on trial.
    if (!d.software || !maker.takeApart(d.device, d.context, kW, kH, picture.data())) return out;
    if (!d.apart) std::printf("card check:   this software device has no 10-bit video pictures: its planes apart\n");
    d.apart = true;
  }
  D3D11_TEXTURE2D_DESC t {};
  t.Width = c.outWidth;
  t.Height = c.outHeight;
  t.MipLevels = t.ArraySize = 1;
  t.Format = format;
  t.SampleDesc.Count = 1;
  t.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
  ID3D11Texture2D* to = nullptr;
  ID3D11UnorderedAccessView* view = nullptr;
  ID3D11Texture2D* back = nullptr;
  if (SUCCEEDED(d.device->CreateTexture2D(&t, nullptr, &to)) && SUCCEEDED(d.device->CreateUnorderedAccessView(to, nullptr, &view))) {
    t.BindFlags = 0;
    t.Usage = D3D11_USAGE_STAGING;
    t.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    D3D11_MAPPED_SUBRESOURCE map {};
    if (SUCCEEDED(d.device->CreateTexture2D(&t, nullptr, &back)) && maker.make(d.context, view, c)) {
      d.context->CopyResource(back, to);
      if (SUCCEEDED(d.context->Map(back, 0, D3D11_MAP_READ, 0, &map))) {
        out.resize(static_cast<std::size_t>(c.outWidth) * c.outHeight);
        for (std::uint32_t y = 0; y < c.outHeight; ++y) {
          std::memcpy(out.data() + static_cast<std::size_t>(y) * c.outWidth,
                      static_cast<const std::uint8_t*>(map.pData) + static_cast<std::size_t>(y) * map.RowPitch,
                      static_cast<std::size_t>(c.outWidth) * 4);
        }
        d.context->Unmap(back, 0);
      }
    }
  }
  if (back) back->Release();
  if (view) view->Release();
  if (to) to->Release();
  return out;
}

double nitsToPq(double nits) {
  const double m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
  const double c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
  const double p = std::pow(std::clamp(nits / 10000.0, 0.0, 1.0), m1);
  return std::pow((c1 + c2 * p) / (1.0 + c3 * p), m2);
}

// The views of a 10-bit picture's planes made as they were on the day a driver
// fell over (named by format alone), on each kind of picture that could have
// been: to find which, on a computer that shows it.
int viewsByFormat(Device& d) {
  struct Kind { const char* what; UINT bind, misc, array; };
  const Kind kinds[] = {
    {"a plain 10-bit picture", D3D11_BIND_SHADER_RESOURCE, 0, 1},
    {"one that is drawn into too", D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, 1},
    {"one shared between two devices", D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX, 1},
    {"one of an array", D3D11_BIND_SHADER_RESOURCE, 0, 8},
    {"a decoder's own array", D3D11_BIND_DECODER, 0, 8},
    {"a decoder's array that says it can be read", D3D11_BIND_DECODER | D3D11_BIND_SHADER_RESOURCE, 0, 8},
  };
  for (const Kind& k : kinds) {
    D3D11_TEXTURE2D_DESC t {};
    t.Width = 3840;
    t.Height = 2176;
    t.MipLevels = 1;
    t.ArraySize = k.array;
    t.Format = DXGI_FORMAT_P010;
    t.SampleDesc.Count = 1;
    t.BindFlags = k.bind;
    t.MiscFlags = k.misc;
    ID3D11Texture2D* texture = nullptr;
    step((std::string("making ") + k.what).c_str());
    const HRESULT made = d.device->CreateTexture2D(&t, nullptr, &texture);
    if (FAILED(made) || !texture) { std::printf("  not offered (%08lx)\n", static_cast<unsigned long>(made)); continue; }
    for (const DXGI_FORMAT format : {DXGI_FORMAT_R16_UNORM, DXGI_FORMAT_R16G16_UNORM}) {
      D3D11_SHADER_RESOURCE_VIEW_DESC v {};
      v.Format = format;
      if (k.array > 1) {
        v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        v.Texture2DArray.MipLevels = 1;
        v.Texture2DArray.ArraySize = 1;
      } else {
        v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        v.Texture2D.MipLevels = 1;
      }
      ID3D11ShaderResourceView* view = nullptr;
      step(format == DXGI_FORMAT_R16_UNORM ? "  its brightness, viewed by format" : "  its colour, viewed by format");
      const HRESULT hr = d.device->CreateShaderResourceView(texture, &v, &view);
      std::printf("  %s (%08lx)\n", SUCCEEDED(hr) ? "fine" : "refused", static_cast<unsigned long>(hr));
      if (view) view->Release();
    }
    d.context->Flush();
    texture->Release();
  }
  return 0;
}

}  // namespace

int runCheck(bool software, bool views) {
  Device d;
  d.software = software;
  step("a device");
  const HRESULT hr = D3D11CreateDevice(nullptr, software ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                       software ? 0u : static_cast<UINT>(D3D11_CREATE_DEVICE_VIDEO_SUPPORT), nullptr, 0,
                                       D3D11_SDK_VERSION, &d.device, nullptr, &d.context);
  if (FAILED(hr)) {
    std::printf("card check: no Direct3D 11 device (%08lx)\n", static_cast<unsigned long>(hr));
    return 3;
  }
  // Which card: a laptop has two, and the answer is for this one alone.
  IDXGIDevice* dxgi = nullptr;
  IDXGIAdapter* adapter = nullptr;
  if (SUCCEEDED(d.device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi))) &&
      SUCCEEDED(dxgi->GetAdapter(&adapter))) {
    DXGI_ADAPTER_DESC desc {};
    LARGE_INTEGER v {};
    if (SUCCEEDED(adapter->GetDesc(&desc))) {
      adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &v);
      const auto high = static_cast<unsigned long>(v.HighPart), low = static_cast<unsigned long>(v.LowPart);
      std::printf("card check: %ls, driver %lu.%lu.%lu.%lu\n", desc.Description, high >> 16, high & 0xffffUL,
                  low >> 16, low & 0xffffUL);
      std::fflush(stdout);
    }
  }
  if (adapter) adapter->Release();
  if (dxgi) dxgi->Release();
  if (views && viewsByFormat(d) != 0) return 1;
  namespace h = deckboy::core::hdr;
  const std::vector<std::uint16_t> picture = testPicture();
  Maker maker;
  int bad = 0;
  for (const bool hlg : {false, true}) {
    Constants c;
    c.srcWidth = c.outWidth = kW;
    c.srcHeight = c.outHeight = kH;
    c.transfer = static_cast<std::uint32_t>(hlg ? Transfer::Hlg : Transfer::Pq);
    c.kr = 0.2627f;
    c.kb = 0.0593f;
    signalRange(c, true, false);

    // SDR, against the processor's own conversion of the same picture.
    c.make = static_cast<std::uint32_t>(Make::Sdr);
    step(hlg ? "HLG to SDR" : "HDR10 to SDR");
    const std::vector<std::uint32_t> sdr = through(d, maker, picture, c, DXGI_FORMAT_R8G8B8A8_UNORM);
    if (sdr.empty()) { std::printf("card check: refused\n"); return 2; }
    h::Source source;
    source.transfer = hlg ? h::Transfer::Hlg : h::Transfer::Pq;
    const h::Converter converter(source);
    h::Converter::Planes420 in;
    in.y = picture.data();
    in.cb = picture.data() + static_cast<std::size_t>(kW) * kH;
    in.cr = in.cb + 1;
    in.yStride = in.cStride = kW;
    in.step = 2;
    in.down = 6;
    std::vector<std::uint8_t> reference(static_cast<std::size_t>(kW) * kH * 4);
    std::vector<std::uint16_t> linear(static_cast<std::size_t>(kW) * kH * 4);
    converter.convert420(in, kW, kH, reference.data(), kW * 4, linear.data());
    int worst = 0;
    double sum = 0.0;
    for (std::size_t i = 0; i < sdr.size(); ++i) {
      for (int k = 0; k < 3; ++k) {
        const int mine = static_cast<int>((sdr[i] >> (k * 8)) & 255), theirs = reference[i * 4 + static_cast<std::size_t>(k)];
        const int off = std::abs(mine - theirs);
        sum += off;
        // Next to black a display's curve is so steep that 0 and 4 are the same
        // light to a fiftieth of a nit: there, the light is what is compared.
        const double light = std::abs(std::pow(mine / 255.0, 2.4) - std::pow(theirs / 255.0, 2.4)) * 203.0;
        if (light > 0.02) worst = std::max(worst, off);
      }
    }
    std::printf("card check:   at most %d of 255 from the processor's, %.3f on average\n", worst, sum / (3.0 * static_cast<double>(sdr.size())));
    if (worst > 3 || sum / (3.0 * static_cast<double>(sdr.size())) > 0.5) ++bad;

    // HDR10 out. A grey pixel's light is known exactly: the ramp's rows where
    // the colour is nothing. HDR10 in comes back as the code it went in with.
    std::vector<std::uint16_t> grey = picture;
    std::fill(grey.begin() + static_cast<std::ptrdiff_t>(kW) * kH, grey.end(), static_cast<std::uint16_t>(512 << 6));
    c.make = static_cast<std::uint32_t>(Make::Hdr10);
    step(hlg ? "HLG to HDR10" : "HDR10 to HDR10 as RGB");
    const std::vector<std::uint32_t> pq = through(d, maker, grey, c, DXGI_FORMAT_R10G10B10A2_UNORM);
    if (pq.empty()) { std::printf("card check: refused\n"); return 2; }
    worst = 0;
    int levels = 0, before = -1;
    for (int x = 0; x < kW; ++x) {
      const double e = std::clamp((x * 4.0 - 64.0) / 876.0, 0.0, 1.0);
      const double nits = hlg ? 1000.0 * std::pow(h::hlgToScene(e), 1.2) : h::pqToNits(e);
      const int want = static_cast<int>(std::lround(1023.0 * nitsToPq(nits)));
      const std::uint32_t got = pq[static_cast<std::size_t>(x)];
      for (int k = 0; k < 3; ++k) worst = std::max(worst, std::abs(static_cast<int>((got >> (k * 10)) & 1023) - want));
      if (static_cast<int>(got & 1023) != before) { before = static_cast<int>(got & 1023); ++levels; }
    }
    std::printf("card check:   at most %d of 1023 from the arithmetic, %d steps of grey in %d columns\n", worst, levels, kW);
    if (worst > 2 || levels < 200) ++bad;

    // On its side: the corners go where a phone's do.
    for (std::uint32_t turns = 1; turns < 4; ++turns) {
      Constants t = c;
      t.make = static_cast<std::uint32_t>(Make::Sdr);
      t.turns = turns;
      if (turns % 2 == 1) { t.outWidth = kH; t.outHeight = kW; }
      const std::vector<std::uint32_t> turned = through(d, maker, picture, t, DXGI_FORMAT_R8G8B8A8_UNORM);
      if (turned.size() != sdr.size()) { std::printf("card check: refused\n"); return 2; }
      worst = 0;
      for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
          const int ox = turns == 1 ? kH - 1 - y : turns == 2 ? kW - 1 - x : y;
          const int oy = turns == 1 ? x : turns == 2 ? kH - 1 - y : kW - 1 - x;
          const std::uint32_t a = sdr[static_cast<std::size_t>(y) * kW + x], b = turned[static_cast<std::size_t>(oy) * t.outWidth + ox];
          for (int k = 0; k < 24; k += 8) worst = std::max(worst, std::abs(static_cast<int>((a >> k) & 255) - static_cast<int>((b >> k) & 255)));
        }
      }
      if (worst > 1) { std::printf("card check:   turned %u quarters: %d off\n", turns, worst); ++bad; }
    }
  }
  std::printf(bad ? "card check: %d FAILED\n" : "card check: this card makes them right (%d)\n", bad);
  return bad ? 1 : 0;
}

}  // namespace deckboy::cardpicture

#else

#include <cstdio>

namespace deckboy::cardpicture {
int runCheck(bool, bool) {
  std::printf("card check: only for Windows\n");
  return 0;
}
}  // namespace deckboy::cardpicture

#endif
