// SPDX-License-Identifier: GPL-3.0-or-later
// Mosh Rack: independent motion-vector operators and refresh policy.
// CPU reference for the live GPU path. No third-party plugin code.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <cstdlib>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

namespace deckboy::moshrack {
constexpr int families=13, variants=11, operators=families*variants;
constexpr int refreshCount=5, cutCount=3, presetCount=30;
inline constexpr std::array<const char*,families> familyNames{{
  "Rotate","Shear","Stretch","Radial","Vortex","Wave X","Cross wave",
  "Quantise","Reflect","Polar turn","Noise drift","Speed gate","Stripe gate"}};
inline constexpr std::array<const char*,refreshCount> refreshNames{{
  "Blend","Checker","Scanlines","Luma","Motion"}};
inline constexpr std::array<const char*,cutCount> cutNames{{"Off","Hold on cut","Refresh on cut"}};
struct Settings {
  std::array<int,3> op{{0,44,66}};
  std::array<float,3> weight{{0.55f,0.35f,0.25f}};
  int refresh=0, cut=1;
  float threshold=0.30f;
  bool operator==(const Settings&) const = default;
};
inline float sat(float x) { return std::clamp(x,0.0f,1.0f); }
inline float smooth(float a,float b,float x) {
  const float t=sat((x-a)/(b-a)); return t*t*(3.0f-2.0f*t);
}
inline int opIndex(int n) { return std::clamp(n,0,operators-1); }
inline Settings preset(int n) {
  n=std::clamp(n,0,presetCount-1);
  Settings s;
  const int family=n/refreshCount, variation=n%refreshCount;
  constexpr int first[6]={0,3,4,5,7,10};
  s.op={{first[family]*variants+variation*2, ((first[family]+4)%families)*variants+5,
         ((first[family]+8)%families)*variants+2}};
  s.weight={{0.75f,0.38f,0.22f}}; s.refresh=variation;
  s.cut=family%3; s.threshold=0.18f+0.035f*family; return s;
}
inline std::string serialize(const Settings& s) {
  std::ostringstream o; o.precision(9); o<<"MR1";
  for(int n:s.op)o<<','<<n;
  for(float w:s.weight)o<<','<<w;
  o<<','<<s.refresh<<','<<s.cut<<','<<s.threshold; return o.str();
}
inline bool parse(const std::string& text,Settings& out) {
  if(text.empty() || text.back()==',')return false;
  std::istringstream in(text); std::string token;
  if(!std::getline(in,token,',') || token!="MR1")return false;
  std::array<std::string,9> fields;
  for(auto& f:fields)if(!std::getline(in,f,','))return false;
  if(std::getline(in,token,','))return false;
  auto integer=[](const std::string& v,int lo,int hi,int& dst){
    char* end=nullptr;long n=std::strtol(v.c_str(),&end,10);
    if(end==v.c_str() || end!=v.c_str()+v.size() || n<lo || n>hi)return false;
    dst=int(n);return true;};
  auto real=[](const std::string& v,float& dst){
    char* end=nullptr;float x=std::strtof(v.c_str(),&end);
    if(end==v.c_str() || end!=v.c_str()+v.size() || !std::isfinite(x) || x<0 || x>1)return false;
    dst=x;return true;};
  Settings s;
  for(int i=0;i<3;++i)if(!integer(fields[i],0,operators-1,s.op[i]) || !real(fields[i+3],s.weight[i]))return false;
  if(!integer(fields[6],0,refreshCount-1,s.refresh) || !integer(fields[7],0,cutCount-1,s.cut) ||
     !real(fields[8],s.threshold))return false;
  out=s;return true;
}
inline std::string operatorName(int n) {
  n=opIndex(n);return std::string(familyNames[n/variants])+" "+std::to_string(n%variants+1);
}
struct Vec { float x,y; };
inline Vec mix(Vec a,Vec b,float t) { return {a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t}; }
inline float length(Vec v) { return std::sqrt(v.x*v.x+v.y*v.y); }
// Each family has eleven continuously different shape settings. They are
// selectable variations, not a claim to reproduce another product's algorithms.
inline Vec transform(Vec v,Vec uv,float t,int op) {
  op=opIndex(op); const int family=op/variants;
  const float k=float(op%variants+1)/11.0f;
  const float x=uv.x*2-1,y=uv.y*2-1,r=std::sqrt(x*x+y*y)+0.00001f;
  const float speed=length(v), pi=3.14159265f;
  float a=0,c=0,s=0;
  switch(family) {
    case 0: a=(k*2-1)*pi; c=std::cos(a); s=std::sin(a); return {c*v.x-s*v.y,s*v.x+c*v.y};
    case 1: return {v.x+(2*k-1)*v.y,v.y};
    case 2: return {v.x*(0.4f+1.2f*k),v.y*(1.6f-1.2f*k)};
    case 3: a=(2*k-1)*(x*v.x+y*v.y)/r; return {v.x+a*x,v.y+a*y};
    case 4: a=(2*k-1)*pi*r; c=std::cos(a); s=std::sin(a); return {c*v.x-s*v.y,s*v.x+c*v.y};
    case 5: return {v.x+speed*std::sin(y*(2+12*k)+t)*k,v.y};
    case 6: return {v.x+speed*std::sin(y*(3+9*k)+t)*k,
                    v.y+speed*std::cos(x*(3+9*k)-t)*k};
    case 7: a=1+7*k; return {std::floor(v.x*a+0.5f)/a,std::floor(v.y*a+0.5f)/a};
    case 8: a=k*pi; c=std::cos(a); s=std::sin(a); a=v.x*c+v.y*s; return {2*a*c-v.x,2*a*s-v.y};
    case 9: a=(2*k-1)*pi; c=std::cos(a); s=std::sin(a);
      {float radial=(v.x*x+v.y*y)/r, tangent=(-v.x*y+v.y*x)/r;
       return {(radial*c-tangent*s)*x/r-(radial*s+tangent*c)*y/r,
               (radial*c-tangent*s)*y/r+(radial*s+tangent*c)*x/r};}
    case 10: return {v.x+speed*k*std::sin(x*17+y*11+t),
                     v.y+speed*k*std::cos(y*19-x*7-t)};
    case 11: a=smooth(k*3,k*3+0.5f,speed); return {v.x*a,v.y*a};
    default: a=smooth(-0.25f,0.25f,std::sin((x+y)*(2+12*k)+t)); return {v.x*a,v.y*a};
  }
}
inline Vec rack(Vec v,Vec uv,float t,const Settings& s,float strength) {
  for(int i=0;i<3;++i) v=mix(v,transform(v,uv,t,s.op[i]),sat(s.weight[i])*sat(strength));
  return v;
}
inline float refresh(int mode,float base,float x,float y,float luma,float motion,float frame) {
  float gate=1;
  switch(std::clamp(mode,0,4)) {
    case 1: gate=0.25f+0.75f*float((int(x/16)+int(y/16)+int(frame/4))&1); break;
    case 2: gate=0.20f+0.80f*smooth(-0.4f,0.4f,std::sin(y*0.12f+frame*0.08f)); break;
    case 3: gate=0.15f+0.85f*luma; break;
    case 4: gate=0.15f+0.85f*motion; break;
    default: break;
  }
  return sat(base*gate);
}
struct Pixel { float r,g,b,l; };
inline float luma(float r,float g,float b) { return std::max(0.0f,0.2126f*r+0.7152f*g+0.0722f*b); }
inline Pixel sample(const std::vector<Pixel>& a,int w,int h,int x,int y) {
  return a[std::size_t(std::clamp(y,0,h-1))*w+std::clamp(x,0,w-1)];
}
inline Pixel bilinear(const std::vector<Pixel>& a,int w,int h,float x,float y) {
  x=std::clamp(x,0.0f,float(w-1)); y=std::clamp(y,0.0f,float(h-1));
  int ix=int(x),iy=int(y); float fx=x-ix,fy=y-iy;
  Pixel p=sample(a,w,h,ix,iy),q=sample(a,w,h,ix+1,iy),r=sample(a,w,h,ix,iy+1),s=sample(a,w,h,ix+1,iy+1);
  auto v=[&](float P,float Q,float R,float S){return (P+(Q-P)*fx)*(1-fy)+(R+(S-R)*fx)*fy;};
  return {v(p.r,q.r,r.r,s.r),v(p.g,q.g,r.g,s.g),v(p.b,q.b,r.b,s.b),v(p.l,q.l,r.l,s.l)};
}
template<typename T> inline Pixel input(const std::vector<T>& px,int w,int h,int x,int y) {
  x=std::clamp(x,0,(w+1)/2-1)*2; y=std::clamp(y,0,(h+1)/2-1)*2;
  float r=0,g=0,b=0,alpha=0;
  for(int dy=0;dy<2;++dy) for(int dx=0;dx<2;++dx) {
    const auto at=(std::size_t(std::min(h-1,y+dy))*w+std::min(w-1,x+dx))*4;
    const float a=px[at+3]/255.0f; alpha+=a;
    r+=px[at]/255.0f*a;g+=px[at+1]/255.0f*a;b+=px[at+2]/255.0f*a;
  }
  if(alpha>0.000001f){r/=alpha;g/=alpha;b/=alpha;}
  return {r,g,b,luma(r,g,b)*alpha*0.25f};
}
// State is a tagged header plus half-resolution RGB / previous input luma.
// A second consumer reads the same state without advancing it.
struct Header { std::uint64_t magic,frame; std::int32_t w,h; std::uint32_t seeded; };
template<typename T> inline bool apply(std::vector<T>& px,int w,int h,std::uint64_t frame,bool hold,
                  std::vector<std::uint8_t>* state,const Settings& settings,
                  float amount,float a,float b,float c,float d,float e,float f,float strength) {
  if(!state || w<=0 || h<=0 || !std::isfinite(amount) || amount<=0 ||
     !std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c) || !std::isfinite(d) ||
     !std::isfinite(e) || !std::isfinite(f) || !std::isfinite(strength) ||
     !std::isfinite(settings.threshold)) return false;
  for(float wgt:settings.weight) if(!std::isfinite(wgt)) return false;
  if(std::size_t(w)>std::numeric_limits<std::size_t>::max()/std::size_t(h)/4 ||
     std::size_t(w)*h>16777216 || px.size()<std::size_t(w)*h*4) return false;
  const int kw=(w+1)/2,kh=(h+1)/2;
  const std::size_t count=std::size_t(kw)*kh, bytes=sizeof(Header)+count*sizeof(Pixel);
  constexpr std::uint64_t magic=0x4d4f53485241434bull;
  Header old{}; if(state->size()==bytes) std::memcpy(&old,state->data(),sizeof(old));
  const bool valid=c<0.999f && old.magic==magic && old.w==kw && old.h==kh && frame>=old.frame && frame-old.frame<=120;
  std::vector<Pixel> prev(count),next(count);
  if(valid) std::memcpy(prev.data(),state->data()+sizeof(Header),count*sizeof(Pixel));
  const bool advance=!valid || (!hold && frame!=old.frame);
  float cutScore=0;
  if(valid && advance && settings.cut) {
    for(int sy=0;sy<4;++sy) for(int sx=0;sx<4;++sx) {
      int x=std::min(kw-1,(2*sx+1)*kw/8),y=std::min(kh-1,(2*sy+1)*kh/8);
      cutScore+=std::abs(input(px,w,h,x,y).l-sample(prev,kw,kh,x,y).l)/16.0f;
    }
  }
  const bool cut=settings.cut!=0 && cutScore>=sat(settings.threshold);
  if(!valid) {
    for(int y=0;y<kh;++y) for(int x=0;x<kw;++x) prev[std::size_t(y)*kw+x]=input(px,w,h,x,y);
  } else if(advance) {
    const int block=8*(1+int(std::lround(sat(b)*3))),stride=4+int(std::lround(sat(b)*4));
    const float phase=float(frame%240)*0.02617994f;
    std::vector<float> curlX(kh),curlY(kw);
    for(int y=0;y<kh;++y)curlX[y]=std::sin(y*0.072f+phase);
    for(int x=0;x<kw;++x)curlY[x]=std::cos(x*0.054f-phase);
    for(int by=0;by<kh;by+=block) for(int bx=0;bx<kw;bx+=block) {
      const int cx=std::min(kw-1,bx+block/2),cy=std::min(kh-1,by+block/2),z=std::max(1,block/4);
      const int dx[4]={-z,z,-z,z},dy[4]={-z,-z,z,z}; float probe[4];
      for(int j=0;j<4;++j) probe[j]=input(px,w,h,cx+dx[j],cy+dy[j]).l;
      auto cost=[&](int mx,int my) { float v=0.002f*float(std::abs(mx)+std::abs(my));
        for(int j=0;j<4;++j) v+=std::abs(sample(prev,kw,kh,cx+mx+dx[j],cy+my+dy[j]).l-probe[j]);
        return v; };
      int mx=0,my=0;float best=cost(0,0);
      for(int yy=-1;yy<=1;++yy) for(int xx=-1;xx<=1;++xx) {
        int nx=xx*stride,ny=yy*stride;float q=cost(nx,ny);if(q<best){best=q;mx=nx;my=ny;}
      }
      int ox=mx,oy=my,fine=std::max(1,stride/2);
      for(int yy=-1;yy<=1;++yy) for(int xx=-1;xx<=1;++xx) {
        int nx=std::clamp(ox+xx*fine,-12,12),ny=std::clamp(oy+yy*fine,-12,12);
        float q=cost(nx,ny);if(q<best){best=q;mx=nx;my=ny;}
      }
      Vec v=rack({float(mx),float(my)},{float(cx)/kw,float(cy)/kh},phase,settings,strength);
      const float moving=sat(length(v)*0.25f),tear=sat(d)*moving;
      float base=sat(1.0f-(0.60f+0.399f*sat(a))+sat(c));
      if(cut) base=settings.cut==1?0.0f:1.0f;
      for(int y=by;y<std::min(kh,by+block);++y) for(int x=bx;x<std::min(kw,bx+block);++x) {
        Pixel now=input(px,w,h,x,y);
        float cx2=curlX[y]*tear*2.5f,cy2=curlY[x]*tear*2.5f;
        float dx2=v.y*tear*0.65f+tear*1.5f,dy2=-v.x*tear*0.65f;
        Pixel g=bilinear(prev,kw,kh,x+v.x+cx2,y+v.y+cy2);
        Pixel rr=bilinear(prev,kw,kh,x+v.x+cx2+dx2,y+v.y+cy2+dy2);
        Pixel bb=bilinear(prev,kw,kh,x+v.x+cx2-dx2,y+v.y+cy2-dy2);
        float m=cut?base:refresh(settings.refresh,base,float(x),float(y),now.l,moving,float(frame%65536));
        Pixel out{(rr.r*(1-0.08f*sat(e)))*(1-m)+now.r*m,
                  (g.g*(1-0.08f*sat(e)))*(1-m)+now.g*m,
                  (bb.b*(1-0.08f*sat(e)))*(1-m)+now.b*m,now.l};
        if(f>0){float threshold=sat(f)*0.65f,keep=smooth(threshold,threshold+0.11f,std::max(now.l,luma(out.r,out.g,out.b)));
          out.r*=keep;out.g*=keep;out.b*=keep;}
        next[std::size_t(y)*kw+x]=out;
      }
    }
    prev.swap(next);
  }
  if(advance) {
    state->resize(bytes);Header header{magic,frame,kw,kh,valid ? 0u : 1u};
    std::memcpy(state->data(),&header,sizeof(header));
    std::memcpy(state->data()+sizeof(header),prev.data(),count*sizeof(Pixel));
  }
  if(!valid || (old.seeded && frame==old.frame)) return true; // every consumer sees the exact dry seed frame
  for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
    Pixel p=bilinear(prev,kw,kh,float(x)*0.5f-0.25f,float(y)*0.5f-0.25f);
    const auto at=(std::size_t(y)*w+x)*4;
    const float v[3]={p.r,p.g,p.b};
    for(int ch=0;ch<3;++ch) {
      const float value=float(px[at+ch])+sat(amount)*(255*v[ch]-float(px[at+ch]));
      if constexpr(std::is_same_v<T,std::uint8_t>) px[at+ch]=std::uint8_t(std::clamp(value,0.0f,255.0f)+0.5f);
      else px[at+ch]=static_cast<T>(std::clamp(value,-1400.0f,1400.0f));
    }
  }
  return true;
}
} // namespace deckboy::moshrack
