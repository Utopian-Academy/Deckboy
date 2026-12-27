// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once

// Deterministic reference for an opt-in luminance matte wipe. Both
// source-coordinate tests and production output-space mapping use this plan. Straight RGBA8 values are
// interpreted as display-code Rec.709 luma; transparent parts count as black.
// The outgoing RGB stays straight and untouched. Only its original alpha is
// scaled, so the existing compositor can overlay it on the incoming picture.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

namespace deckboy::matte_wipe {

using Rgba = std::array<std::uint8_t, 4>;
enum class Layout : int { Stretch, Fit, Fill };
struct Settings {
  // Empty means the original built-in animated field; external shader/image
  // assets are prepared off the render path. No network source.
  std::string path;
  Layout layout = Layout::Fit;
  double feather = 0.08;
  bool invert = false;
};
inline constexpr std::uint32_t kKeyMax = 65535;
inline constexpr int kMaxDimension = 16384;

// 16-bit display-code luma, integer weights summing to 65535. Quantization is
// deliberate: the exact same 32-bit operations fit D3D11/HLSL, Metal and GLSL.
// Alpha is straight; composite the mask against black, then optionally invert.
inline std::uint32_t key(Rgba matte, bool invert = false) {
  const std::uint32_t luma = (13933u * matte[0] + 46871u * matte[1] + 4731u * matte[2] + 127u) / 255u;
  const std::uint32_t againstBlack = (luma * matte[3] + 127u) / 255u;
  return invert ? kKeyMax - againstBlack : againstBlack;
}

struct Plan {
  enum class Phase : int { Start, Running, End };
  int width = 0, height = 0, matteWidth = 0, matteHeight = 0;
  std::int32_t cutoff = 0;
  std::int32_t halfFeather = 0;
  bool invert = false;
  Layout layout = Layout::Stretch;
  Phase phase = Phase::Start;
};

// Feather is a half-width in normalized luma, not a distance in pixels.
// Sweep the cutoff from -feather to 1+feather, giving exact complete starts
// and endings even for a flat black/white mask or the widest feather.
inline std::optional<Plan> makePlan(int width, int height, int matteWidth, int matteHeight,
                                    double progress, double feather, bool invert = false, Layout layout = Layout::Stretch) {
  const auto goodSize = [](int n) { return n >= 1 && n <= kMaxDimension; };
  if (!goodSize(width) || !goodSize(height) || !goodSize(matteWidth) || !goodSize(matteHeight) ||
      !std::isfinite(progress) || !std::isfinite(feather) ||
      progress < 0.0 || progress > 1.0 || feather < 0.0 || feather > 0.5 ||
      static_cast<int>(layout) < 0 || static_cast<int>(layout) > 2) return std::nullopt;
  Plan p;
  p.width = width; p.height = height; p.matteWidth = matteWidth; p.matteHeight = matteHeight;
  p.halfFeather = static_cast<std::int32_t>(std::lround(feather * kKeyMax));
  p.cutoff = static_cast<std::int32_t>(std::lround(progress * (kKeyMax + 2.0 * p.halfFeather) - p.halfFeather));
  p.invert = invert; p.layout = layout;
  p.phase = progress == 0.0 ? Plan::Phase::Start : progress == 1.0 ? Plan::Phase::End : Plan::Phase::Running;
  return p;
}

// Deterministic nearest sample of a stretched matte at an outgoing pixel's
// centre, top-left origin. Ties select the higher index. Dimensions and
// coordinate must already have passed the plan's preflight. Maximum checked
// product at 16384 is < 2^31. No wrap; 1x1 and odd sizes are well-defined.
inline std::uint32_t centreSample(std::uint32_t pixel, std::uint32_t outputSize, std::uint32_t matteSize) {
  return std::min(matteSize - 1, ((2u * pixel + 1u) * matteSize) / (2u * outputSize));
}

struct Sample {
  int x=0,y=0;
  bool inside=true;
};

// Output-space aspect mapping. Rational pixel-centre coordinates eliminate
// rounded virtual rectangles and keep all signed intermediates < 2^31 at
// the validated 16384 dimension limit. Fit outside is transparent black.
inline Sample mapSample(int x,int y,const Plan& p) {
  const int w=p.width,h=p.height,mw=p.matteWidth,mh=p.matteHeight;
  Sample a{static_cast<int>(centreSample(x,w,mw)),static_cast<int>(centreSample(y,h,mh)),true};
  if(p.layout==Layout::Stretch || w*mh==h*mw) return a;
  const bool wide=w*mh>h*mw;
  if(p.layout==Layout::Fit) {
    if(wide) {
      const int n=(2*x+1-w)*mh+h*mw;
      if(n<0 || n>=2*h*mw) return {0,0,false};
      a.x=n/(2*h);
    } else {
      const int n=(2*y+1-h)*mw+w*mh;
      if(n<0 || n>=2*w*mh) return {0,0,false};
      a.y=n/(2*w);
    }
  } else if(wide) {
    a.y=std::clamp((mh*w-mw*h+mw*(2*y+1))/(2*w),0,mh-1);
  } else {
    a.x=std::clamp((mw*h-mh*w+mh*(2*x+1))/(2*h),0,mw-1);
  }
  return a;
}

// Original integer animated field; generated at a fixed logical moment,
// not from wall-clock timing separately on each output. The image's luma
// is a slanted ribbon with a triangle wave phase. Use scaled cell centres
// so its composition is stable across modest raster changes.
inline Rgba generated(int x,int y,int w,int h,std::uint32_t tick) {
  const auto u=static_cast<std::uint32_t>((2*x+1)*4096/(2*w));
  const auto v=static_cast<std::uint32_t>((2*y+1)*4096/(2*h));
  const auto t=(tick*23u)&4095u;
  const auto stripe=(u*3u+v*2u+t)&4095u;
  const auto triangle=stripe<2048u?stripe:4095u-stripe;
  const auto level=static_cast<std::uint8_t>((triangle*255u+1023u)/2047u);
  return {level,level,level,255};
}

struct Projection {
  float cropX=0,cropY=0,cropW=0,cropH=0;
  float x=0,y=0,w=0,h=0;
  float cosAngle=1,sinAngle=0;
  bool opaqueBars=false,flipX=false,flipY=false,nearest=false;
};
// CPU reference only: output-space affine projection and scale sampling.
// Renderer uses the actual matching GPU kernel, not this per-pixel helper.
inline Rgba projectPixel(const std::uint8_t* rgba,int sw,int sh,int x,int y,const Projection& p) {
  const float rx=float(x)+.5f-(p.x+p.w*.5f),ry=float(y)+.5f-(p.y+p.h*.5f);
  float u=(rx*p.cosAngle+ry*p.sinAngle)/p.w+.5f;
  float v=(-rx*p.sinAngle+ry*p.cosAngle)/p.h+.5f;
  if(!(u>=0&&u<1&&v>=0&&v<1))return {0,0,0,static_cast<std::uint8_t>(p.opaqueBars?255:0)};
  if(p.flipX)u=1-u;
  if(p.flipY)v=1-v;
  const float sx=p.cropX+u*p.cropW,sy=p.cropY+v*p.cropH;
  const auto at=[&](int xx,int yy,int c){return rgba[(std::size_t(yy)*sw+xx)*4+c];};
  if(p.nearest) {
    const int xx=std::clamp(int(sx),0,sw-1),yy=std::clamp(int(sy),0,sh-1);
    return {at(xx,yy,0),at(xx,yy,1),at(xx,yy,2),at(xx,yy,3)};
  }
  const float fx=std::clamp(sx-.5f,0.f,float(sw-1)),fy=std::clamp(sy-.5f,0.f,float(sh-1));
  const int x0=int(fx),y0=int(fy),x1=std::min(x0+1,sw-1),y1=std::min(y0+1,sh-1);
  Rgba out{};
  for(int c=0;c<4;++c) {
    const float a=at(x0,y0,c)+(float(at(x1,y0,c))-at(x0,y0,c))*(fx-x0);
    const float b=at(x0,y1,c)+(float(at(x1,y1,c))-at(x0,y1,c))*(fx-x0);
    out[c]=static_cast<std::uint8_t>(std::clamp(std::floor(a+(b-a)*(fy-y0)+.5f),0.f,255.f));
  }
  return out;
}

inline std::uint8_t retainedAlpha(std::uint8_t oldAlpha, std::uint32_t matteKey, const Plan& p) {
  if (p.phase == Plan::Phase::Start) return oldAlpha;
  if (p.phase == Plan::Phase::End) return 0;
  const auto distance = static_cast<std::int32_t>(matteKey) - p.cutoff;
  if (p.halfFeather == 0) return distance >= 0 ? oldAlpha : 0;
  const auto span = 2 * p.halfFeather;
  const auto kept = std::clamp(distance + p.halfFeather, 0, span);
  return static_cast<std::uint8_t>((static_cast<std::int32_t>(oldAlpha) * kept + span / 2) / span);
}

inline Rgba outgoingLayer(Rgba old, Rgba matte, const Plan& p) {
  old[3] = retainedAlpha(old[3], key(matte, p.invert), p);
  return old;
}

} // namespace deckboy::matte_wipe
