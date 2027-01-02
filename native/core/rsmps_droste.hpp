#pragma once
// Experimental native CPU adaptation of RSMPS Infinite Zoom / Droste (MIT).
// Copyright (c) 2026 RSMPS contributors; see rsmps_LICENSE.txt.
// Upstream 06db7beb39cfdf6ba681ab3812fd95abf3711032,
// src/engine/nodes/transform/infinite-zoom.node.ts.
// Rewritten for straight BGRA8, opaque pictures as well as alpha logos:
// repeating affine nested copies, fractional level phase and bounded history.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
namespace deckboy::rsmps {
struct DrosteParams {
  double scale=.42, centerX=.5,centerY=.5,rotation=0.; // radians per level
  double phase=0.,mix=1.;
  int levels=7,delay=0;
};
namespace droste_detail {
constexpr std::size_t MaxHistoryBytes=48u*1024u*1024u;
constexpr int MaxHistoryAge=8,MaxLevels=10;
struct HistoryHeader {
  std::uint32_t magic=0,w=0,h=0,cap=0,count=0,next=0;
  std::uint64_t last=0;
};
constexpr std::uint32_t Magic=0x44525331u; // DRS1, per effect slot only
inline bool valid(const std::vector<std::uint8_t>& s,const HistoryHeader& h,int w,int ht,int cap,std::size_t bytes) {
  return h.magic==Magic&&h.w==static_cast<std::uint32_t>(w)&&h.h==static_cast<std::uint32_t>(ht)
    &&h.cap==static_cast<std::uint32_t>(cap)&&h.count<=h.cap&&h.next<h.cap
    &&s.size()==sizeof(h)+static_cast<std::size_t>(cap)*bytes;
}
inline HistoryHeader update(std::vector<std::uint8_t>* state,const std::uint8_t* frame,int w,int h,std::size_t bytes,int delay,std::uint64_t index,bool hold) {
  HistoryHeader hdr{};
  if(!state)return hdr;
  if(delay<=0){if(!hold&&!state->empty())std::vector<std::uint8_t>().swap(*state);return hdr;}
  const int cap=static_cast<int>(std::min<std::size_t>(MaxHistoryAge+1,MaxHistoryBytes/bytes));
  if(cap<2){if(!hold&&!state->empty())std::vector<std::uint8_t>().swap(*state);return hdr;}
  if(state->size()>=sizeof(hdr))std::memcpy(&hdr,state->data(),sizeof(hdr));
  const bool ok=valid(*state,hdr,w,h,cap,bytes);
  if(hold)return ok&&hdr.last==index?hdr:HistoryHeader{};
  const bool same=ok&&hdr.count>0&&hdr.last==index;
  if(same)return hdr; // a second consumer must not push another copy
  if(!ok||hdr.count==0||index<=hdr.last||index-hdr.last!=1){
    hdr={};hdr.magic=Magic;hdr.w=static_cast<std::uint32_t>(w);hdr.h=static_cast<std::uint32_t>(h);hdr.cap=static_cast<std::uint32_t>(cap);
    state->resize(sizeof(hdr)+static_cast<std::size_t>(cap)*bytes);
  }
  std::memcpy(state->data()+sizeof(hdr)+static_cast<std::size_t>(hdr.next)*bytes,frame,bytes);
  hdr.next=(hdr.next+1)%hdr.cap;hdr.count=std::min(hdr.count+1,hdr.cap);hdr.last=index;
  std::memcpy(state->data(),&hdr,sizeof(hdr));return hdr;
}
inline const std::uint8_t* history(const std::vector<std::uint8_t>* state,const HistoryHeader& h,std::size_t bytes,int age,const std::uint8_t* current) {
  if(age<=0||!state||!h.cap||static_cast<std::uint32_t>(age)>=h.count)return current;
  const auto slot=(h.next+h.cap-1-static_cast<std::uint32_t>(age))%h.cap;
  return state->data()+sizeof(h)+static_cast<std::size_t>(slot)*bytes;
}
using Pixel=std::array<double,4>; // premultiplied components 0..1
inline Pixel premul(const std::uint8_t* p) {
  const double a=p[3]/255.;return {p[0]*a/255.,p[1]*a/255.,p[2]*a/255.,a};
}
inline Pixel bilinear(const std::uint8_t* src,int w,int h,double x,double y) {
  x=std::clamp(x-.5,0.,double(w-1));y=std::clamp(y-.5,0.,double(h-1));
  const int x0=static_cast<int>(x),y0=static_cast<int>(y),x1=std::min(x0+1,w-1),y1=std::min(y0+1,h-1);
  const double dx=x-x0,dy=y-y0;
  auto at=[&](int xx,int yy){return premul(src+(static_cast<std::size_t>(yy)*w+xx)*4);};
  const auto a=at(x0,y0),b=at(x1,y0),c=at(x0,y1),d=at(x1,y1);Pixel p{};
  for(int k=0;k<4;++k)p[k]=((1-dx)*a[k]+dx*b[k])*(1-dy)+((1-dx)*c[k]+dx*d[k])*dy;
  return p;
}
inline std::uint8_t byte(double f){return static_cast<std::uint8_t>(std::clamp(std::lround(f*255.),0L,255L));}
inline void straight(std::uint8_t* d,const Pixel& p){
  const double a=std::clamp(p[3],0.,1.);
  const auto alphaByte=byte(a);
  if(alphaByte==0){d[0]=d[1]=d[2]=d[3]=0;return;}
  for(int k=0;k<3;++k)d[k]=byte(std::clamp(p[k]/a,0.,1.));
  d[3]=alphaByte;
}
inline double smooth(double t){t=std::clamp(t,0.,1.);return t*t*(3-2*t);}
} // namespace droste_detail
// Bounded render: layer footprints shrink geometrically, inverse map each
// rectangle, draw outer to inner. For a transparent source the compositing
// is alpha-correct; for an opaque source the inner copies visibly replace
// the corresponding rectangle rather than being hidden behind it.
// Phase is fractional level travel, reindexed every whole level. At wrap the
// outer departing layer fades to zero and the deepest entering layer does too.
inline bool droste(std::vector<std::uint8_t>& rgba,int w,int h,DrosteParams p,
                   std::vector<std::uint8_t>* state,std::uint64_t frameIndex,bool stateHold) {
  using namespace droste_detail;
  if(w<=0||h<=0||w>8192||h>8192||!std::isfinite(p.phase)||!std::isfinite(p.scale)
     ||!std::isfinite(p.rotation)||!std::isfinite(p.centerX)||!std::isfinite(p.centerY)||!std::isfinite(p.mix))return false;
  const auto n=static_cast<std::size_t>(w)*h,bytes=n*4;
  if(n>3840u*2160u||rgba.size()<bytes)return false;
  p.mix=std::clamp(p.mix,0.,1.);if(p.mix==0)return true;
  p.scale=std::clamp(p.scale,.15,.68);p.rotation=std::clamp(p.rotation,-1.5707963267948966,1.5707963267948966);
  p.centerX=std::clamp(p.centerX,0.,1.);p.centerY=std::clamp(p.centerY,0.,1.);
  p.levels=std::clamp(p.levels,1,MaxLevels);p.delay=std::clamp(p.delay,0,MaxHistoryAge);
  const double phase=p.phase-std::floor(p.phase);
  const std::vector<std::uint8_t> src(rgba.begin(),rgba.begin()+static_cast<std::ptrdiff_t>(bytes));
  const auto hdr=update(state,src.data(),w,h,bytes,p.delay,frameIndex,stateHold);
  bool opaque=true;
  for(std::size_t i=3;i<bytes;i+=4)if(src[i]!=255){opaque=false;break;}
  // An opaque picture must not pump its alpha during the outer-level dissolve.
  // The original frame supplies the uncovered background; for keyed pictures
  // keep a transparent canvas and composite their genuine alpha.
  std::vector<std::uint8_t> layers=opaque?src:std::vector<std::uint8_t>(bytes,0);
  const double qc=p.scale*std::cos(p.rotation),qs=p.scale*std::sin(p.rotation);
  const double hx=w*.5,hy=h*.5,cx=p.centerX*w,cy=p.centerY*h;
  // Fixed point f=(c-q*h)/(1-q), safe because scale <= .68.
  const double er=1.-qc,ei=-qs,den=er*er+ei*ei;
  const double nr=cx-qc*hx+qs*hy,ni=cy-qs*hx-qc*hy;
  const double fx=(nr*er+ni*ei)/den,fy=(ni*er-nr*ei)/den;
  for(int k=0;k<=p.levels+1;++k){
    const double depth=k-phase;
    double wt=std::clamp(p.levels+1.-depth,0.,1.);
    if(depth<0)wt*=smooth(depth+1.);
    if(wt<=0)continue;
    const double s=std::pow(p.scale,depth),theta=p.rotation*depth,cs=std::cos(theta),sn=std::sin(theta);
    if(s*std::max(w,h)<.18)continue;
    double xmin=1e12,xmax=-1e12,ymin=1e12,ymax=-1e12;
    for(int y:{0,h})for(int x:{0,w}){
      const double u=fx+s*(cs*(x-fx)-sn*(y-fy)),v=fy+s*(sn*(x-fx)+cs*(y-fy));
      xmin=std::min(xmin,u);xmax=std::max(xmax,u);ymin=std::min(ymin,v);ymax=std::max(ymax,v);
    }
    const int l=static_cast<int>(std::floor(std::clamp(xmin-1.,0.,double(w)))),r=static_cast<int>(std::ceil(std::clamp(xmax+1.,0.,double(w))));
    const int t=static_cast<int>(std::floor(std::clamp(ymin-1.,0.,double(h)))),b=static_cast<int>(std::ceil(std::clamp(ymax+1.,0.,double(h))));
    // Delay is clamped by actual memory capacity. Missing/pre-seek history
    // uses current input, not stale pixels from another cue/resolution.
    const int age=hdr.count?std::min(static_cast<int>(hdr.count)-1,std::min(MaxHistoryAge,static_cast<int>(std::lround(std::max(depth,0.)*p.delay)))):0;
    const auto* picture=history(state,hdr,bytes,age,src.data());
    for(int y=t;y<b;++y)for(int x=l;x<r;++x){
      const double px=x+.5-fx,py=y+.5-fy;
      const double u=fx+(cs*px+sn*py)/s,v=fy+(-sn*px+cs*py)/s;
      const double cov=std::clamp(.5+s*std::min(u,w-u),0.,1.)*std::clamp(.5+s*std::min(v,h-v),0.,1.)*wt;
      if(cov<=0)continue;
      auto q=bilinear(picture,w,h,u,v);for(double& z:q)z*=cov;
      auto* dest=layers.data()+(static_cast<std::size_t>(y)*w+x)*4;
      auto prev=premul(dest);
      for(int j=0;j<4;++j)q[j]+=prev[j]*(1.-q[3]);
      straight(dest,q);
    }
  }
  for(std::size_t i=0;i<bytes;i+=4){
    if(p.mix==1){std::memcpy(rgba.data()+i,layers.data()+i,4);continue;}
    auto a=premul(src.data()+i),b=premul(layers.data()+i);
    for(int k=0;k<4;++k)a[k]+=(b[k]-a[k])*p.mix;
    straight(rgba.data()+i,a);
  }
  return true;
}
} // namespace deckboy::rsmps
