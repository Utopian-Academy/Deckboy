// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// Clean-room analytical visual generators. No source imported from other projects.
// Experimental portable CPU oracle; intended GPU translation after qualification.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string_view>
#include <vector>
#include "core/liquid_settings.hpp"

namespace deckboy::liquid {
constexpr float pi=3.14159265358979323846f;
struct RGB {float r,g,b;};
inline RGB operator+(RGB a,RGB b){return {a.r+b.r,a.g+b.g,a.b+b.b};}
inline RGB operator*(RGB a,float k){return {a.r*k,a.g*k,a.b*k};}
inline RGB lerp(RGB a,RGB b,float t){return a*(1-t)+b*t;}
inline float smooth(float a,float b,float x){const float t=clamp01((x-a)/(b-a));return t*t*(3-2*t);}
inline float fract(double v){return static_cast<float>(v-std::floor(v));}
inline float hash(std::uint32_t n){n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;return float(n>>8)*(1.f/16777216.f);}
inline RGB spectral(float a,float hue){
  const float p=2*pi*(a+hue);
  return {0.50f+0.50f*std::cos(p),0.50f+0.50f*std::cos(p-2.0943951f),0.50f+0.50f*std::cos(p+2.0943951f)};
}
struct Raster {int w,h;};
inline Raster boundedRaster(int w,int h) {
  if(w<1||h<1) return {0,0};
  const double s=std::min({1.0,480.0/double(w),270.0/double(h),std::sqrt(129600.0/(double(w)*double(h)))});
  return {std::max(1,int(std::round(w*s))),std::max(1,int(std::round(h*s)))};
}
inline Raster pilotRaster(int w,int h) {
  if(w<1||h<1)return {0,0};
  const double a=std::min({1.0,320.0/double(w),180.0/double(h)});
  return {std::max(1,int(std::round(w*a))),std::max(1,int(std::round(h*a)))};
}
inline Raster pilotRasterFor(Mode m,int w,int h) {
  if(w<1||h<1)return {0,0};
  if(m!=Mode::Ferrofluid&&m!=Mode::InkFlow)return pilotRaster(w,h);
  const double a=std::min({1.0,256.0/double(w),144.0/double(h)});
  return {std::max(1,int(std::round(w*a))),std::max(1,int(std::round(h*a)))};
}
inline std::uint8_t outByte(float v){
  // Bounded display-ready opacity, no exposure blow-outs.
  return std::uint8_t(std::lround(clamp01(v)*255.f));
}
struct Blob {float x,y,r,k,phase;};
struct Gate {float co,si,sx,sy,r,z,presence; RGB colour;};
struct Moment {
  Mode mode; Settings p; double t; float hue;
  std::array<Blob,12> blob{};
  std::array<Gate,12> gate{};
  explicit Moment(Mode m,Settings s,double sec,bool integratedPhase=false):mode(m),p(forCue(s,{})),t(integratedPhase?(std::isfinite(sec)?std::clamp(sec,-1.0e8,1.0e8):0.0):clockSeconds(sec,s.speed)),hue(clamp01(s.colour)*.75f){
    p.speed=clamp01(p.speed);p.scale=clamp01(p.scale);p.density=clamp01(p.density);p.turbulence=clamp01(p.turbulence);p.intensity=clamp01(p.intensity);
    for(int i=0;i<12;++i){
      const auto n=p.seed+std::uint32_t(i)*11u;
      float a=hash(n)*2*pi;float b=hash(n+1)*2*pi;
      blob[std::size_t(i)]={float(1.22*std::sin(a+t*(.13+.013*i))),float(.72*std::cos(b+t*(.17+.009*i))),(.16f+.24f*hash(n+2))*(.8f+.6f*p.scale),.2f+hash(n+3),hash(n+4)*2*pi};
    }
    const int gateCount=6+int(p.density*6);
    for(int i=0;i<gateCount;++i) {
      const float phase=fract((float(i)+t*1.7)/gateCount),z=.19f+phase*2.6f;
      const float size=.30f/z,rot=float(.26f*std::sin(float(i)*.55f+t*.21f+hash(p.seed)*.4f)+.12f*p.turbulence);
      gate[std::size_t(i)]={std::cos(rot),std::sin(rot),size*1.25f,size*.78f,.11f*size,z,smooth(0,.07f,phase)*(1.f-smooth(.84f,1.f,phase)),spectral(.12f*float(i)+.2f*phase,hue)};
    }
  }
  RGB ferro(float x,float y) const {
    // Magnetic Rosensweig-like raised ridges from rotating pole groups.
    // Height/ridge normal is approximated analytically (no expensive raymarch).
    float metal=0, light=0, rim=0;
    const int count=4+int(p.density*3);
    for(int i=0;i<count;++i){
      const auto& b=blob[std::size_t(i)];float dx=x-b.x*.83f,dy=y-b.y*.84f;
      const float r=std::sqrt(dx*dx+dy*dy)+1e-5f;
      const float a=std::atan2(dy,dx), spikes=7.f+float(i%4)*2;
      const float ridge=float(.70f+.30f*std::cos(a*spikes+b.phase+t*.45f+p.turbulence*std::sin(r*8.f+t*.31f)));
      const float rad=b.r*(1.10f+.25f*p.scale);
      const float envelope=1.f-smooth(rad*.63f,rad*1.52f,r);
      const float z=std::max(0.f,ridge),Ros=z*z*z*z;
      const float h=(1.f-smooth(rad*(.63f+.45f*Ros),rad*(1.12f+.35f*Ros),r))*(.67f+.33f*Ros);
      metal=std::max(metal,h);
      const float arc=.5f+.5f*std::cos(a+.67f);
      light=std::max(light,h*(.24f+.76f*Ros)*arc*(.45f+.55f*std::sin(5.8f*r+b.phase)*std::sin(5.8f*r+b.phase)));
      rim=std::max(rim,(1.f-std::min(1.f,std::abs(r-rad*(.76f+.28f*ridge))/.045f))*envelope*arc);
    }
    RGB bg=lerp({.055f,.095f,.12f},{.13f,.19f,.21f},smooth(-1,1,y));
    RGB dark=lerp({.012f,.022f,.03f},{.045f,.070f,.085f},metal);
    RGB shine=lerp({.33f,.72f,.79f},spectral(hue+.10f,.17f),.24f);
    return bg*(1-metal*.93f)+dark*metal+shine*(light*.84f+rim*.61f)*(0.5f+p.intensity*.75f);
  }
  RGB ink(float x,float y) const {
    // Independent cloth-like dye field: analytic advection through smooth
    // incompressible-style sinusoidal shear, then stretched pigment bands.
    const float sway=.32f+.48f*p.turbulence;
    float u=x+.08f*(hash(p.seed)-.5f),v=y+.08f*(hash(p.seed+1u)-.5f);
    for(int k=0;k<3;++k){
      const float f=(2.0f+1.5f*k)*(.75f+.5f*p.density);
      float ox=u,oy=v;
      u=float(ox+sway/(k+1)*std::sin(oy*f+t*(.35f+.1f*k)+1.1f*k));
      v=float(oy+sway/(k+1)*std::cos(ox*(f*.84f)-t*.27f+2.3f*k));
    }
    const float cloud=float(.46f*std::sin(u*3.6f+v*1.2f+t*.23f)+.34f*std::cos(v*4.4f-u*.9f)+.20f*std::sin(u*9.1f+v*4.2f-t*.13f));
    const float f=cloud+.22f*std::sin(u*14.4f-v*10.8f);
    const float core=smooth(-.21f,.42f,f), edge=std::exp(-std::abs(f-.08f)*18.f);
    RGB paper={.83f,.79f,.70f};
    RGB C1=lerp({.06f,.055f,.15f},spectral(.65f,hue),.40f);RGB C2=lerp({.34f,.08f,.14f},spectral(.16f,hue),.35f);
    const float dye=smooth(-.8f,.5f,float(std::sin(v*2.1f+u*.8f+t*.22f)));
    const float grain=.012f*std::sin((x*137.1f+y*233.7f)+std::sin(x*121.3f-y*182.2f));
    return lerp(paper,lerp(C1,C2,dye),core*.96f)*(.9f+.10f*p.intensity)+RGB{grain,grain,grain}+RGB{.13f,.08f,.03f}*edge*.48f;
  }
  RGB liquid(float x,float y) const {
    // Oil-and-water light show: individual lenses with thickness bands,
    // rounded specular rims and separate larger pools. No generic kaleidoscope.
    float field=0,second=0;int winner=0,runner=0;
    const int count=6+int(p.density*5);
    const float wx=float(x+.17f*p.turbulence*std::sin(y*5.f+t*.32f));
    const float wy=float(y+.13f*p.turbulence*std::cos(x*4.f-t*.27f));
    for(int i=0;i<count;++i){
      const auto& b=blob[std::size_t(i)];
      const float dx=wx-b.x,dy=wy-b.y;
      const float d=(dx*dx+dy*dy)/(b.r*b.r+.001f);
      const float f=1.f/(1.f+d*d*1.1f);
      if(f>field){second=field;runner=winner;field=f;winner=i;}else if(f>second){second=f;runner=i;}
    }
    const float blended=field+second*.32f;
    const float fill=smooth(.18f,.32f,blended);
    const float rim=(smooth(.16f,.24f,blended)-smooth(.30f,.42f,blended));
    auto lens=[&](int id){
      const auto& b=blob[std::size_t(id)];const float dx=wx-b.x,dy=wy-b.y;
      const float rad=(dx*dx+dy*dy)/(b.r*b.r*1.7f);
      const float h=std::sqrt(std::max(0.f,1.f-std::min(1.f,rad)));
      const float thickness=float(1.9f*h+.13f*std::sin(dx*11.f+dy*6.f+b.phase+t*.31f)+.13f*std::sin(t*.28f+b.phase));
      const RGB film=spectral(thickness*.62f+hash(p.seed+std::uint32_t(id)*11u)*.73f,hue);
      // Scattered colour is a saturated but warm translucent pigment, not RGB prisms.
      const float spec=std::exp(-((dx+b.r*.42f)*(dx+b.r*.42f)+(dy+b.r*.52f)*(dy+b.r*.52f))/(b.r*b.r*.095f+.0001f));
      return lerp({.045f,.026f,.12f},film,.73f)+RGB{.92f,.92f,.80f}*spec*.56f;
    };
    const float blend=smooth(.55f,1.f,second/std::max(field,.00001f))*.50f;
    RGB base=lerp(lens(winner),lens(runner),blend);
    const float pool=float(.5f+.5f*std::sin(2.7f*wx+3.2f*wy+t*.22f));
    RGB bg=lerp({.055f,.027f,.14f},{.33f,.07f,.26f},pool);
    RGB color=lerp(bg,base,fill*.92f)+spectral(.32f*blended+.18f,hue)*rim*.57f;
    return color*(.78f+.31f*p.intensity);
  }

  RGB gates(float x,float y) const {
    // A 3D-flight illusion with near/far fade and 12 moving, independently
    // parameterised rectangular light apertures. No feedback or state ever.
    RGB color={.012f,.011f,.038f};
    float cx=float(.11f*std::sin(t*.28f)),cy=float(.085f*std::cos(t*.24f));
    x-=cx;y-=cy;
    for(const auto& g:gate){
      if(g.presence<=0.f)continue;
      const float u=x*g.co-y*g.si,v=x*g.si+y*g.co;
      const float qx=std::abs(u)-g.sx,qy=std::abs(v)-g.sy;
      const float r=g.r,ax=std::max(0.f,qx+r),ay=std::max(0.f,qy+r);
      const float dist=std::sqrt(ax*ax+ay*ay)+std::min(0.f,std::max(qx+r,qy+r))-r;
      const float edge=std::abs(dist);
      const float a=1.f+(22.f+34.f*g.z)*edge,b=1.f+(4.f+9.f*g.z)*edge;
      const float highlight=.73f/(a*a)+.14f/(b*b);
      color=color+g.colour*highlight*g.presence*(.5f+.75f*p.intensity);
    }
    return color;
  }
  RGB pixel(float x,float y) const {
    const float sc=.76f+.48f*p.scale;x*=sc;y*=sc;
    switch(mode){case Mode::Ferrofluid:return ferro(x,y);case Mode::InkFlow:return ink(x,y);case Mode::LiquidLight:return liquid(x,y);case Mode::EndlessGates:return gates(x,y);default:return {.015f,.012f,.036f};}
  }
};
inline void addPixel(std::vector<std::uint8_t>& out,int w,int h,int x,int y,RGB c,float a){
  if(x<0||x>=w||y<0||y>=h)return;
  auto at=(std::size_t(y)*std::size_t(w)+std::size_t(x))*4;
  out[at]=outByte(float(out[at])/255.f+c.r*a);out[at+1]=outByte(float(out[at+1])/255.f+c.g*a);out[at+2]=outByte(float(out[at+2])/255.f+c.b*a);
}
inline void filament(const Moment& m,int w,int h,std::vector<std::uint8_t>& out){
  // Analytic closed-form bounded trail history. 144 paths, 32 segments;
  // no persistent buffers, no dependence on previous frames, no rewind drift.
  const int count=64+int(m.p.density*80);const int steps=32;
  auto point=[&](int i,double time){
    const float a=hash(m.p.seed+std::uint32_t(i)*17u)*2*pi;
    const float b=hash(m.p.seed+std::uint32_t(i)*17u+1u)*2*pi;
    const float r=(.19f+.72f*hash(m.p.seed+std::uint32_t(i)*17u+2u))*(.75f+.5f*m.p.scale);
    const float z=float(time*(.42f+.13f*std::sin(a)));
    return std::array<float,2>{.5f+(.49f*r)*std::sin(z+a)+.09f*std::sin(2.3f*z+b),.5f+(.49f*r)*std::cos(z*1.08f+b)+.08f*std::cos(2.1f*z+a)};
  };
  for(int i=0;i<count;++i) {
    const RGB c=spectral(float(float(i)/float(count)+.05f*m.t),m.hue);
    for(int j=steps-1;j>=0;--j){
      const float lag=float(j)*(.040f+.025f*m.p.turbulence);
      auto a=point(i,m.t-lag),b=point(i,m.t-lag-.04f);
      const float x=a[0]*w,y=a[1]*h,x1=b[0]*w,y1=b[1]*h;
      const int n=std::clamp(int(std::ceil(std::max(std::abs(x-x1),std::abs(y-y1)))),1,8);
      const float alpha=(.23f+.65f*m.p.intensity)*std::pow(1.f-float(j)/steps,1.32f);
      for(int k=0;k<=n;++k){
        float q=float(k)/n;const float px=x+(x1-x)*q,py=y+(y1-y)*q;int ix=int(std::floor(px)),iy=int(std::floor(py));float dx=px-ix,dy=py-iy;
        addPixel(out,w,h,ix-1,iy,c,alpha*.12f);addPixel(out,w,h,ix+2,iy,c,alpha*.12f);addPixel(out,w,h,ix,iy-1,c,alpha*.10f);addPixel(out,w,h,ix,iy+2,c,alpha*.10f);
        addPixel(out,w,h,ix,iy,c,alpha*(1-dx)*(1-dy));addPixel(out,w,h,ix+1,iy,c,alpha*dx*(1-dy));addPixel(out,w,h,ix,iy+1,c,alpha*(1-dx)*dy);addPixel(out,w,h,ix+1,iy+1,c,alpha*dx*dy);
      }
    }
  }
}
inline bool render(Mode mode,const Settings& p,double seconds,int w,int h,std::vector<std::uint8_t>& out,bool integratedPhase=false){
  if(w<1||h<1||w>480||h>270||std::size_t(w)*std::size_t(h)>129600u||int(mode)<0||int(mode)>4)return false;
  out.resize(std::size_t(w)*std::size_t(h)*4u);
  const Moment m(mode,p,seconds,integratedPhase);
  for(int y=0;y<h;++y)for(int x=0;x<w;++x){
    const float u=(2.f*(x+.5f)-w)/h,v=(2.f*(y+.5f)-h)/h;
    const RGB c=m.pixel(u,v);auto at=(std::size_t(y)*w+x)*4;
    out[at]=outByte(c.r);out[at+1]=outByte(c.g);out[at+2]=outByte(c.b);out[at+3]=255;
  }
  if(mode==Mode::FilamentTrails)filament(m,w,h,out);
  return true;
}
} // namespace deckboy::liquid
