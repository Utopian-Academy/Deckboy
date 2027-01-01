#pragma once
// Experimental native CPU adaptation of RSMPS Kuwahara (MIT).
// Copyright (c) 2026 RSMPS contributors; see rsmps_LICENSE.txt.
// Upstream 06db7beb39cfdf6ba681ab3812fd95abf3711032,
// src/engine/nodes/stylize/kuwahara.node.ts. Four-quadrant minimum variance.
// This is a new sliding-window implementation for Deckboy's straight BGRA8.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>
namespace deckboy::rsmps {
namespace kuwahara_detail {
struct Stats {
  // Weighted straight colour and luminance; alpha=0 contributes no colour.
  std::int64_t r=0,g=0,b=0,a=0,l=0,l2=0;
  Stats& operator+=(const Stats& x) { r+=x.r;g+=x.g;b+=x.b;a+=x.a;l+=x.l;l2+=x.l2;return *this; }
  Stats& operator-=(const Stats& x) { r-=x.r;g-=x.g;b-=x.b;a-=x.a;l-=x.l;l2-=x.l2;return *this; }
};
inline Stats read(const std::uint8_t* p) {
  const std::int64_t a=p[3],l=(19*p[0]+183*p[1]+54*p[2]+128)>>8;
  return {a*p[0],a*p[1],a*p[2],a,a*l,a*l*l};
}
inline double variance(const Stats& s) {
  if(s.a<=0) return std::numeric_limits<double>::infinity();
  const double m=double(s.l)/double(s.a);
  return std::max(0.0,double(s.l2)/double(s.a)-m*m);
}
inline std::uint8_t rounded(double x){return static_cast<std::uint8_t>(std::clamp(std::lround(x),0L,255L));}
} // namespace kuwahara_detail
// Radius <=16 reference pixels; all four quadrants include center. Border clamp.
// O(W*H) via two sliding vertical bands and four rolling horizontal windows;
// scratch O(W)+one source copy, not an unbounded integral-image allocation.
// Deterministic near-tie blend (<= one code-value squared variance) limits
// hard quadrant toggling without flattening clearly separated edges.
inline bool kuwahara(std::vector<std::uint8_t>& rgba,int w,int h,int radius,double mix) {
  using namespace kuwahara_detail;
  if(w<=0||h<=0||w>8192||h>8192||!std::isfinite(mix))return false;
  const auto n=static_cast<std::size_t>(w)*h;
  if(n>3840u*2160u||rgba.size()<n*4)return false;
  radius=std::clamp(radius,0,16); mix=std::clamp(mix,0.,1.);
  if(radius==0||mix==0)return true;
  const auto src=std::vector<std::uint8_t>(rgba.begin(),rgba.begin()+static_cast<std::ptrdiff_t>(n*4));
  const auto row=[&](int y){return src.data()+static_cast<std::size_t>(std::clamp(y,0,h-1))*w*4;};
  std::vector<Stats> top(static_cast<std::size_t>(w)),bottom(static_cast<std::size_t>(w));
  for(int j=0;j<=radius;++j){
    const auto* a=row(-j);const auto* b=row(j);
    for(int x=0;x<w;++x){top[x]+=read(a+4*x);bottom[x]+=read(b+4*x);}
  }
  for(int y=0;y<h;++y){
    std::array<Stats,4> q{};
    for(int j=0;j<=radius;++j){
      q[0]+=top[0];q[1]+=top[std::min(j,w-1)];
      q[2]+=bottom[0];q[3]+=bottom[std::min(j,w-1)];
    }
    for(int x=0;x<w;++x){
      auto* d=rgba.data()+(static_cast<std::size_t>(y)*w+x)*4;
      const auto* c=src.data()+(static_cast<std::size_t>(y)*w+x)*4;
      if(c[3]!=0){
        std::array<double,4> var{};double best=std::numeric_limits<double>::infinity();
        for(int j=0;j<4;++j){var[j]=variance(q[j]);best=std::min(best,var[j]);}
        double sum=0,rr=0,gg=0,bb=0;
        for(int j=0;j<4;++j)if(q[j].a>0&&var[j]<=best+1.0){
          const double wt=std::max(0.,1.-(var[j]-best));sum+=wt;
          rr+=wt*double(q[j].r)/q[j].a;gg+=wt*double(q[j].g)/q[j].a;bb+=wt*double(q[j].b)/q[j].a;
        }
        if(sum>0){
          d[0]=rounded(c[0]+mix*(rr/sum-c[0]));d[1]=rounded(c[1]+mix*(gg/sum-c[1]));d[2]=rounded(c[2]+mix*(bb/sum-c[2]));
        }
      } // center alpha and transparent RGB untouched, including at bypass
      if(x+1<w){
        int oldL=std::clamp(x-radius,0,w-1),newL=x+1,oldR=x,newR=std::min(x+radius+1,w-1);
        q[0]-=top[oldL];q[0]+=top[newL];q[1]-=top[oldR];q[1]+=top[newR];
        q[2]-=bottom[oldL];q[2]+=bottom[newL];q[3]-=bottom[oldR];q[3]+=bottom[newR];
      }
    }
    if(y+1<h){
      const auto* ot=row(y-radius);const auto* nt=row(y+1);const auto* ob=row(y);const auto* nb=row(y+radius+1);
      for(int x=0;x<w;++x){top[x]-=read(ot+4*x);top[x]+=read(nt+4*x);bottom[x]-=read(ob+4*x);bottom[x]+=read(nb+4*x);}
    }
  }
  return true;
}
} // namespace deckboy::rsmps
