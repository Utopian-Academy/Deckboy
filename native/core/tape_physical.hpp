// SPDX-License-Identifier: GPL-3.0-or-later
// Independent Deckboy baseband VHS playback approximation from general
// magnetic recording and video signal principles; no noncommercial code.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include <limits>
namespace deckboy::tape_physical {
constexpr double pi=3.14159265358979323846;
struct RGB {float r=0,g=0,b=0;};
struct Signal {float y=0,u=0,v=0;};
struct Settings {double oxide=.22,spacing=.22,timebase=.22,chroma=.25,tracking=.12,copies=0;int speed=0,standard=0;};
inline double unit(double v,double fallback=0) noexcept{return std::isfinite(v)?std::clamp(v,0.,1.):fallback;}
inline Settings clean(Settings q) noexcept {
 q.oxide=unit(q.oxide);q.spacing=unit(q.spacing);q.timebase=unit(q.timebase);q.chroma=unit(q.chroma);q.tracking=unit(q.tracking);q.copies=unit(q.copies);
 q.speed=std::clamp(q.speed,0,2);q.standard=std::clamp(q.standard,0,1);return q;
}
// Relative readback amplitude for a spatial Fourier component; baseband detail proxy.
inline float spacingGain(double dOverLambda) noexcept{return float(std::exp(-2*pi*std::max(0.,dOverLambda)));}
inline std::uint32_t hash(std::uint32_t n) noexcept {n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;return n;}
inline float noise(std::uint32_t n) noexcept{return float(hash(n)>>8)*(1.f/16777216.f);}
inline float lerp(float a,float b,float t) noexcept{return a+(b-a)*t;}
inline float smooth(float x) noexcept{x=std::clamp(x,0.f,1.f);return x*x*(3-2*x);}
inline std::uint32_t ticks(double t) noexcept{return static_cast<std::uint32_t>(std::fmod(std::max(0.,std::floor(t)),4294967296.));}
inline float coherent(double t,std::uint32_t key) noexcept{auto k=ticks(t);auto f=float(t-std::floor(t));return lerp(noise(k*0x9e3779b9u+key),noise((k+1u)*0x9e3779b9u+key),smooth(f))*2-1;}
inline Signal encode(RGB p) noexcept{float y=.299f*p.r+.587f*p.g+.114f*p.b;return{y,(p.b-y)*.564f,(p.r-y)*.713f};}
inline RGB decode(Signal s) noexcept{return{s.y+1.403f*s.v,s.y-.344f*s.u-.714f*s.v,s.y+1.773f*s.u};}
inline std::uint8_t byte(float x) noexcept{return static_cast<std::uint8_t>(std::clamp(x,0.f,1.f)*255.f+.5f);}
struct FramePlan {Settings settings{};double time=0,fieldRate=59.94005994;unsigned lines=480;float profile=1,copy=0,lumaGain=1,lumaStep=1,chromaStep=1,chromaGain=1,delay=0,noiseGain=0;};
inline FramePlan plan(Settings settings,double seconds) noexcept {
 FramePlan p;p.settings=clean(settings);p.time=std::isfinite(seconds)&&seconds>=0?std::min(seconds,1e8):0;
 if(p.settings.standard){p.fieldRate=50;p.lines=576;}
 // Narrower LP/EP tracks reduce robust SNR; do not multiply drum speed.
 p.profile=std::array<float,3>{1.f,1.35f,1.8f}[static_cast<unsigned>(p.settings.speed)];
 p.copy=float(4*p.settings.copies);
 const double sep=.025+.19*p.settings.spacing*p.profile;
 p.lumaGain=spacingGain(sep)*std::pow(.86f,p.copy);
 p.lumaStep=.7f+.8f*float(p.settings.spacing)+.18f*(p.profile-1)+.13f*p.copy;
 p.chromaStep=2.1f+.95f*(p.profile-1)+1.2f*float(p.settings.chroma)+.32f*p.copy;
 p.delay=.9f+4.2f*float(p.settings.chroma)+.48f*p.copy;
 p.chromaGain=std::pow(.91f,p.copy);
 p.noiseGain=(.003f+.035f*float(p.settings.spacing)+.012f*float(p.settings.oxide)+.003f*p.copy)*p.profile;
 return p;
}
struct RowPlan {float shift=0,phaseCos=1,phaseSin=0,tracking=0,head=0,noise=0;float dropoutStart=0,dropoutEnd=0,dropoutStrength=0;std::uint32_t field=0,line=0,seed=0;};
// Units are nominal 640 active samples, not RF MHz. Time errors are coherent;
// tape damage is correlated in physical field and virtual line coordinates.
inline RowPlan rowPlan(const FramePlan& p,float yn) noexcept {
 RowPlan r;yn=std::clamp(yn,0.f,1.f);const auto& q=p.settings;r.field=ticks(p.time*p.fieldRate);r.line=std::min(p.lines-1,unsigned(yn*p.lines));
 const float y=yn;const auto drift=coherent(p.time*1.4,119u),flutter=coherent(p.time*6.3+y*5.,7461u),lineError=coherent(p.time*3.2+y*13.5,23227u);
 const auto switchPos=.933f+.018f*coherent(p.time*.8,899u);r.head=smooth((y-switchPos)/.045f);
 const float top=smooth((.12f-y)/.12f);const auto headDrift=coherent(p.time*.9,12331u);
 r.shift=float(q.timebase)*p.profile*(2.2f*drift+1.25f*flutter+1.7f*lineError+8.f*top*top*drift+11.f*r.head*headDrift);
 const float center=.5f+.45f*std::sin(float(std::fmod(p.time*.73,2*pi)));
 r.tracking=float(q.tracking)*smooth(1.f-std::abs(y-center)/(.055f+.07f*float(q.tracking)));
 r.shift+=r.tracking*p.profile*3.5f*lineError;
 const float alternating=(r.line&1u)?-1.f:1.f;
 const float phaseErr=float(q.chroma)*(.45f*coherent(p.time*.62+y*9,6337u)+.20f*lineError+.13f*alternating*(p.settings.standard?.35f:1.f))+.18f*r.tracking*alternating;
 r.phaseCos=std::cos(phaseErr);r.phaseSin=std::sin(phaseErr);r.noise=p.noiseGain+.045f*r.tracking+.024f*r.head*float(q.timebase);
 r.seed=hash((r.field/2u)*0x85ebca6bu+(r.line/3u)*0xc2b2ae35u);
 const float prob=float(q.oxide*q.oxide)*.22f*p.profile;
 if(q.oxide>0&&noise(r.seed+7u)<prob){r.dropoutStart=noise(r.seed+19u)*.92f;r.dropoutEnd=std::min(1.f,r.dropoutStart+.012f+.15f*float(q.oxide)*noise(r.seed+41u));r.dropoutStrength=.45f+.55f*float(q.oxide);}
 return r;
}
struct SignalPicture {const Signal* pixels=nullptr;int w=0,h=0;};
inline Signal sampleSignal(SignalPicture p,float x,int y) noexcept {
 x=std::clamp(x,0.f,float(p.w-1));y=std::clamp(y,0,p.h-1);const int a=int(x),b=std::min(a+1,p.w-1);const float t=x-a;const auto* row=p.pixels+std::size_t(y)*p.w;
 return{lerp(row[a].y,row[b].y,t),lerp(row[a].u,row[b].u,t),lerp(row[a].v,row[b].v,t)};
}
inline float sampleY(SignalPicture p,float x,int y) noexcept{x=std::clamp(x,0.f,float(p.w-1));y=std::clamp(y,0,p.h-1);const int a=int(x),b=std::min(a+1,p.w-1);const auto* row=p.pixels+std::size_t(y)*p.w;return lerp(row[a].y,row[b].y,x-a);}
inline RGB pixel(SignalPicture image,int x,int y,const FramePlan& p,const RowPlan& row) noexcept {
 const float scale=float(image.w)/640.f,sx=x-row.shift*scale;const auto raw=sampleSignal(image,sx,y);
 constexpr float w5[5]={1.f/16,4.f/16,6.f/16,4.f/16,1.f/16};float lowY=0;
 for(int k=-2;k<=2;++k)lowY+=sampleY(image,sx+k*p.lumaStep*scale,y)*w5[k+2];
 float yy=lowY+(raw.y-lowY)*p.lumaGain;
 constexpr float w7[7]={1.f/16,2.f/16,3.f/16,4.f/16,3.f/16,2.f/16,1.f/16};float u=0,v=0;
 const float cx=sx-p.delay*scale;
 for(int k=-3;k<=3;++k){const auto s=sampleSignal(image,cx+k*p.chromaStep*scale,y);u+=s.u*w7[k+3];v+=s.v*w7[k+3];}
 const float cg=p.chromaGain*(1-.53f*row.tracking),pu=(u*row.phaseCos-v*row.phaseSin)*cg,pv=(u*row.phaseSin+v*row.phaseCos)*cg;
 const int step=std::max(1,int(std::lround(2.f*image.h/p.lines)));const auto prev=sampleSignal(image,sx,y-step);const float leak=.28f*row.tracking;
 u=lerp(pu,prev.u,leak);v=lerp(pv,prev.v,leak);
 const float normx=(x+.5f)/image.w;const unsigned cell=std::min(639u,unsigned(normx*640));const auto ns=row.field*0x9e3779b9u+row.line*0x85ebca6bu;
 const float coarse=noise(ns+(cell/12u)*7877u)-.5f,fine=noise(ns+cell*104729u)-.5f;yy+=row.noise*(1.2f*coarse+.8f*fine);
 const float cn=row.noise*(noise(ns+cell*733u+99u)-.5f)*.42f;u+=cn;v-=cn*.5f;
 if(row.dropoutStrength>0&&normx>=row.dropoutStart&&normx<row.dropoutEnd){
  const float edge=smooth((normx-row.dropoutStart)*640.f/2.f)*smooth((row.dropoutEnd-normx)*640.f/2.f);
  yy=lerp(yy,prev.y,row.dropoutStrength*edge);u=lerp(u,prev.u,row.dropoutStrength*edge);v=lerp(v,prev.v,row.dropoutStrength*edge);
  const float burst=std::max(0.f,1.f-(normx-row.dropoutStart)*640.f/2.f);yy=lerp(yy,.92f,burst*row.dropoutStrength*.7f);
 }
 return decode({yy,u,v});
}
struct Axis{int a=0,b=0,f=0;};
inline Axis axis(int i,int source,int dest) noexcept{const double q=std::clamp((i+.5)*source/dest-.5,0.,double(source-1));const int a=int(q);return{a,std::min(a+1,source-1),int(std::lround((q-a)*256))};}
struct Scratch {std::vector<Signal> input;std::vector<std::uint8_t> output,horizontal;std::vector<RowPlan> rows;std::vector<Axis>xmap,ymap;};
struct Size{int w=0,h=0;};
inline Size workSize(int w,int h) noexcept{if(w<=0||h<=0||w>16384||h>16384)return{};const double k=std::min({1.,640./w,480./h});return{std::max(1,int(std::lround(w*k))),std::max(1,int(std::lround(h*k)))};}
// Row scheduler supplied by actual Deckboy pool. No RF carrier simulation;
// bounded analog raster and fixed taps. Output alpha and dry exact unchanged.
template<class Rows>
void apply(std::vector<std::uint8_t>& rgba,int w,int h,Settings settings,double time,double amount,Scratch& work,Rows rows){
 const auto s=workSize(w,h);const double mix=unit(amount);if(!s.w||!s.h||mix<=0||rgba.size()<std::size_t(w)*h*4)return;
 const auto n=std::size_t(s.w)*s.h;work.input.resize(n);work.output.resize(n*4);work.rows.resize(s.h);
 work.xmap.resize(w);work.ymap.resize(h);for(int x=0;x<w;++x)work.xmap[x]=axis(x,s.w,w);for(int y=0;y<h;++y)work.ymap[y]=axis(y,s.h,h);
 rows(s.h,s.w*4,[&](int a,int b){
  for(int y=a;y<b;++y)for(int x=0;x<s.w;++x){unsigned sum[3]{};for(int j=0;j<2;++j)for(int k=0;k<2;++k){
   const int sx=int(std::uint64_t(4*x+2*k+1)*w/(4*s.w)),sy=int(std::uint64_t(4*y+2*j+1)*h/(4*s.h));
   const auto* in=rgba.data()+(std::size_t(std::min(h-1,sy))*w+std::min(w-1,sx))*4;for(int c=0;c<3;++c)sum[c]+=in[c];}
   work.input[std::size_t(y)*s.w+x]=encode({sum[0]/1020.f,sum[1]/1020.f,sum[2]/1020.f});}
 });
 const auto p=plan(settings,time);for(int y=0;y<s.h;++y)work.rows[y]=rowPlan(p,(y+.5f)/s.h);const SignalPicture input{work.input.data(),s.w,s.h};
 rows(s.h,s.w*20,[&](int a,int b){for(int y=a;y<b;++y)for(int x=0;x<s.w;++x){const auto rgb=pixel(input,x,y,p,work.rows[y]);auto* out=work.output.data()+(std::size_t(y)*s.w+x)*4;out[0]=byte(rgb.r);out[1]=byte(rgb.g);out[2]=byte(rgb.b);out[3]=255;}});
 const int blend=int(std::lround(mix*256));
 // UHD separable interpolation, cache at most 31.5MB (16384*480*4).
 const bool separated=w>s.w*2;
 if(separated){
  work.horizontal.resize(std::size_t(w)*s.h*4);
  rows(s.h,w*4,[&](int a,int b){for(int y=a;y<b;++y){const auto* in=work.output.data()+std::size_t(y)*s.w*4;auto* dst=work.horizontal.data()+std::size_t(y)*w*4;for(int x=0;x<w;++x,dst+=4){const auto ax=work.xmap[x];const auto* p0=in+ax.a*4;const auto* p1=in+ax.b*4;for(int c=0;c<3;++c)dst[c]=std::uint8_t((p0[c]*(256-ax.f)+p1[c]*ax.f+128)>>8);dst[3]=255;}}});
  rows(h,w*4,[&](int a,int b){for(int y=a;y<b;++y){const auto ay=work.ymap[y];const auto* p0=work.horizontal.data()+std::size_t(ay.a)*w*4;const auto* p1=work.horizontal.data()+std::size_t(ay.b)*w*4;auto* q=rgba.data()+std::size_t(y)*w*4;for(int x=0;x<w;++x,q+=4,p0+=4,p1+=4){if(q[3]==0)continue;for(int c=0;c<3;++c){const int v=(p0[c]*(256-ay.f)+p1[c]*ay.f+128)>>8;q[c]=std::uint8_t((q[c]*(256-blend)+v*blend+128)>>8);}}}});
  return;
 }
 rows(h,w*4,[&](int a,int b){for(int y=a;y<b;++y){const auto ay=work.ymap[y];const auto* row0=work.output.data()+std::size_t(ay.a)*s.w*4;const auto* row1=work.output.data()+std::size_t(ay.b)*s.w*4;auto* q=rgba.data()+std::size_t(y)*w*4;for(int x=0;x<w;++x,q+=4){if(q[3]==0)continue;const auto ax=work.xmap[x];const auto* p00=row0+ax.a*4;const auto* p01=row0+ax.b*4;const auto* p10=row1+ax.a*4;const auto* p11=row1+ax.b*4;for(int c=0;c<3;++c){const int top=p00[c]*(256-ax.f)+p01[c]*ax.f,bot=p10[c]*(256-ax.f)+p11[c]*ax.f;const int v=(top*(256-ay.f)+bot*ay.f+32768)>>16;q[c]=std::uint8_t((q[c]*(256-blend)+v*blend+128)>>8);}}}});
}
}
