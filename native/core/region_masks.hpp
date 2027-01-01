// SPDX-License-Identifier: MIT
// Adapted from RSMPS contributors (c) 2026, MIT; see THIRD_PARTY_RSMPS_MIT.txt.
// RSMPS pinned 06db7beb39cfdf6ba681ab3812fd95abf3711032:
// regions-to-mask.node.ts, track-gpu.ts, region-shape.ts.
// Private CPU region-mask reference; no tracking/model/RT/GPU inference.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <limits>

namespace deckboy::regions {
inline constexpr std::size_t maxRegions=64, maxInputs=4096;
inline constexpr int maxGrid=64, maxSide=8192;
inline constexpr std::uint64_t maxPixels=3840ull*2160ull*4ull;
inline constexpr std::uint64_t maxVisits=64ull*1024ull*1024ull;
enum class Shape : unsigned { Rectangle, Rounded, Ellipse, Object };
struct Outline {
  int width=0,height=0;
  std::span<const std::uint8_t> bits{};
  bool valid() const noexcept {
    return width>0&&width<=maxGrid&&height>0&&height<=maxGrid&&
      bits.size()==(static_cast<unsigned>(width)*static_cast<unsigned>(height)+7u)/8u;
  }
};
struct Region {
  // Normalized x0,y0,x1,y1; never clip the geometry to its view first.
  std::array<double,4> box{};
  Outline outline{};
};
struct Settings {
  Shape shape=Shape::Rectangle;
  double cornerPx=24,featherPx=0;
  unsigned limit=0;  // valid regions, zero means all, capped to 64
  bool invert=false;
};
enum class Result { Ok, InvalidSize, InvalidSettings, BudgetExceeded };
namespace detail {
inline double mix(double a,double b,double t) noexcept {return a+(b-a)*t;}
inline double smooth(double a,double b,double x) noexcept {
  const auto t=std::clamp((x-a)/(b-a),0.,1.);return t*t*(3-2*t);
}
inline double boxDistance(double x,double y,double hx,double hy) noexcept {
  const double qx=std::abs(x)-hx,qy=std::abs(y)-hy;
  return std::hypot(std::max(0.,qx),std::max(0.,qy))+std::min(0.,std::max(qx,qy));
}
inline double ellipseDistance(double x,double y,double hx,double hy) noexcept {
  const auto rx=std::max(hx,.5),ry=std::max(hy,.5);
  const auto k0=std::hypot(x/rx,y/ry),k1=std::hypot(x/(rx*rx),y/(ry*ry));
  return k1<1e-6 ? -std::min(rx,ry) : k0*(k0-1)/k1;
}
inline double bit(const Outline& s,int x,int y) noexcept {
  if(x<0||x>=s.width||y<0||y>=s.height)return 0;
  const unsigned k=static_cast<unsigned>(y*s.width+x);return double((s.bits[k/8]>>(k%8))&1);
}
inline double bilinear(const Outline& s,double u,double v) noexcept {
  const double x=u*s.width-.5,y=v*s.height-.5;
  // Feather taps may outside the box; out-of-range cells are transparently zero.
  if(x<-1||y<-1||x>=s.width||y>=s.height)return 0;
  const auto fx=std::floor(x),fy=std::floor(y);
  const int ix=static_cast<int>(fx),iy=static_cast<int>(fy);
  return mix(mix(bit(s,ix,iy),bit(s,ix+1,iy),x-fx),
             mix(bit(s,ix,iy+1),bit(s,ix+1,iy+1),x-fx),y-fy);
}
struct Prepared {
  double cx=0,cy=0,hx=0,hy=0,r=0;
  int x0=0,y0=0,x1=0,y1=0;
  Outline outline{};
  bool object=false,nearest=false,wide=false;
  double soft=.3,dx=0,dy=0;
};
inline double objectCoverage(const Prepared& p,double x,double y) noexcept {
  const double u=x/(2*std::max(.5,p.hx))+.5,v=y/(2*std::max(.5,p.hy))+.5;
  if(std::abs(x)>p.hx||std::abs(y)>p.hy||u<0||u>1||v<0||v>1)return 0;
  if(p.nearest)return bit(p.outline,static_cast<int>(std::floor(u*p.outline.width)),
                                    static_cast<int>(std::floor(v*p.outline.height)));
  double value=0;
  if(p.dx<=0)value=bilinear(p.outline,u,v);
  else {
    for(int j=-1;j<=1;++j)for(int k=-1;k<=1;++k)
      value+=bilinear(p.outline,u+k*p.dx,v+j*p.dy);
    value/=9;
  }
  return smooth(.5-p.soft,.5+p.soft,value);
}
inline bool valid(const Region& r) noexcept {
  for(auto v:r.box)if(!std::isfinite(v)||std::abs(v)>16)return false;
  return r.box[0]<r.box[2]&&r.box[1]<r.box[3];
}
inline int edge(double v,int limit) noexcept {return static_cast<int>(std::clamp(v,0.,double(limit)));}
inline std::uint8_t quantize(double v) noexcept {
  return static_cast<std::uint8_t>(std::lround(255*std::clamp(v,0.,1.)));
}
} // namespace detail

// Single call is transactional on failure: only write the caller-owned alpha
// plane after dimensions, settings, selected regions and cost are validated.
// R8 255 keeps, 0 cuts. Union=max, invert after composition. Pixel centres;
// rounding to 8-bit is documented reader output, not claimed shader bit parity.
inline Result rasterize(std::span<const Region> regions,Settings settings,int w,int h,
                        std::span<std::uint8_t> alpha) noexcept {
  if(w<=0||h<=0||w>maxSide||h>maxSide||
     std::uint64_t(w)*h>maxPixels||alpha.size()!=std::size_t(w)*h)return Result::InvalidSize;
  if(static_cast<unsigned>(settings.shape)>static_cast<unsigned>(Shape::Object)||
     !std::isfinite(settings.cornerPx)||settings.cornerPx<0||settings.cornerPx>500||
     !std::isfinite(settings.featherPx)||settings.featherPx<0||settings.featherPx>300)
    return Result::InvalidSettings;
  if(regions.size()>maxInputs)return Result::BudgetExceeded;
  const double feather=std::max(1.,settings.featherPx);
  const unsigned cap=settings.limit?std::min<unsigned>(settings.limit,maxRegions):maxRegions;
  std::array<detail::Prepared,maxRegions> prepared{};
  unsigned n=0;std::uint64_t visits=0;
  for(const auto& r:regions){
    if(!detail::valid(r))continue;
    if(n>=cap)break;
    auto& p=prepared[n++];
    const double x0=r.box[0]*w,y0=r.box[1]*h,x1=r.box[2]*w,y1=r.box[3]*h;
    p.cx=(x0+x1)*.5;p.cy=(y0+y1)*.5;p.hx=(x1-x0)*.5;p.hy=(y1-y0)*.5;
    p.r=std::min({settings.cornerPx,p.hx,p.hy});
    p.object=settings.shape==Shape::Object&&r.outline.valid();p.outline=r.outline;
    if(p.object){
      const auto cell=std::max(.5*(2*p.hx/r.outline.width+2*p.hy/r.outline.height),.5);
      p.wide=feather>cell*1.5;
      const auto e=p.wide?feather:cell;
      p.nearest=!p.wide&&cell<=1;
      p.soft=p.wide?.5:.3;
      if(!p.nearest){p.dx=.5*e/std::max(2*p.hx,1.);p.dy=.5*e/std::max(2*p.hy,1.);}
    }
    double padX=p.object?0.:feather*.5,padY=padX;
    if(settings.shape==Shape::Ellipse) {
      // k0/k1 >= min(rx,ry). Positive coverage implies
      // k0 < 1+feather/(2*min(rx,ry)), including very thin ellipses.
      const auto rx=std::max(.5,p.hx),ry=std::max(.5,p.hy),rmin=std::min(rx,ry);
      padX=rx-p.hx+rx*feather/(2*rmin);padY=ry-p.hy+ry*feather/(2*rmin);
    }
    p.x0=detail::edge(std::floor(x0-padX),w);p.y0=detail::edge(std::floor(y0-padY),h);
    p.x1=detail::edge(std::ceil(x1+padX),w);p.y1=detail::edge(std::ceil(y1+padY),h);
    const auto area=std::uint64_t(p.x1-p.x0)*std::uint64_t(p.y1-p.y0);
    const auto cost=area*(p.object&&!p.nearest?9u:1u);
    if(cost>maxVisits-visits)return Result::BudgetExceeded;
    visits+=cost;
  }
  std::fill(alpha.begin(),alpha.end(),std::uint8_t(0));
  for(unsigned i=0;i<n;++i){
    const auto& p=prepared[i];
    for(int y=p.y0;y<p.y1;++y)for(int x=p.x0;x<p.x1;++x){
      const double px=x+.5-p.cx,py=y+.5-p.cy;
      double a=0;
      if(p.object)a=detail::objectCoverage(p,px,py);
      else {
        double distance=0;
        if(settings.shape==Shape::Rounded)
          distance=detail::boxDistance(px,py,p.hx-p.r,p.hy-p.r)-p.r;
        else if(settings.shape==Shape::Ellipse)distance=detail::ellipseDistance(px,py,p.hx,p.hy);
        else distance=detail::boxDistance(px,py,p.hx,p.hy);
        a=std::clamp(.5-distance/feather,0.,1.);
      }
      auto& out=alpha[std::size_t(y)*w+x];out=std::max(out,detail::quantize(a));
    }
  }
  if(settings.invert)for(auto& a:alpha)a=static_cast<std::uint8_t>(255u-a);
  return Result::Ok;
}
// Existing Deckboy mask/matte adapter: white colour + alpha, 255 keeps.
// The app's current matte strength equation, losslessly shared with R8 source.
// Separate buffers required; no per-pixel allocation.
inline bool planeToRgba(std::span<const std::uint8_t> alpha,std::span<std::uint8_t> rgba,
                        bool matte,double opacity) noexcept {
  if(alpha.size()>std::numeric_limits<std::size_t>::max()/4||rgba.size()!=alpha.size()*4||
     !std::isfinite(opacity))return false;
  const double strength=std::clamp(opacity,0.,1.);
  for(std::size_t i=0;i<alpha.size();++i){
    const auto a=alpha[i];auto* dst=rgba.data()+i*4;
    dst[0]=dst[1]=dst[2]=255;
    dst[3]=matte?static_cast<std::uint8_t>(std::lround(255.0*(1.0-strength*(1.0-a/255.0)))):a;
  }
  return true;
}
}
