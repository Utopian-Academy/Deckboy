#pragma once
// Experimental, source-side only GPU pass contract for Deckboy 988f.
// No pipeline admission, no CPU fallback and no frozen shaderpack changes.
// RSMPS adaptation: MIT copyright 2026 RSMPS contributors, ../core/rsmps_LICENSE.txt.
#include "../core/rsmps_droste.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>
namespace deckboy::rsmps::gpu {
// Identical row layout to gpu_effects.cpp/hlsl Params, including untouched
// 768-byte LUT and 256 scalar table slots. Separate struct until integration.
struct Params {
  std::uint32_t kind=0,width=0,height=0,frame=0;
  std::uint32_t srcW=0,srcH=0,auxW=0,auxH=0;
  std::int32_t i0=0,i1=0,i2=0,i3=0;
  float amt=0,pA=0,pB=0,pC=0;
  float pD=0,f0=0,f1=0,f2=0;
  float f3=0,f4=0,f5=0,f6=0;
  float f7=0,f8=0,f9=0,f10=0;
  float f11=0,f12=0,f13=0,f14=0;
  std::uint8_t lut[768]={};
  float tab[256]={};
};
static_assert(sizeof(Params)==128+768+1024);
enum class Stage { Kuwahara, AlphaReduce, DrosteLayers, DrosteMix };
inline int samplerCount(Stage s){return s==Stage::Kuwahara||s==Stage::AlphaReduce?1:2;}
enum class Resource { Current, History, OpacityA, OpacityB, AccumA, AccumB, Result, Unbound };
struct Ref { Resource resource=Resource::Unbound;int slot=-1;bool operator==(const Ref&)const=default; };
enum class Opacity { Opaque, HasTransparency, Unknown };
struct Dispatch {
  Stage stage=Stage::Kuwahara;
  Ref source{},aux{},destination{};
  int groupsX=0,groupsY=0;
  Params params{};
};
struct Plan { bool admitted=false;const char* reason="not admitted";std::vector<Dispatch> passes; };
constexpr std::size_t MaxHistoryBytes=48u*1024u*1024u;
constexpr int MaxAge=8,MaxLayers=10;
constexpr std::size_t SharedTileBytes=36u*36u*16u;
static_assert(SharedTileBytes<32u*1024u);
inline bool validSize(int w,int h){return w>0&&h>0&&w<=8192&&h<=8192&&static_cast<std::size_t>(w)*h<=3840u*2160u;}
// Renderer must supply its shared remaining budget plus this owner's old
// reservation. The per-owner hard cap remains 48MiB even on larger cards.
inline int historyCapacity(int w,int h,std::size_t allowance=MaxHistoryBytes) {
  if(!validSize(w,h))return 0;
  return static_cast<int>(std::min<std::size_t>(MaxAge+1,std::min(MaxHistoryBytes,allowance)/(static_cast<std::size_t>(w)*h*4)));
}
struct HistoryCursor {
  std::uint64_t owner=0,last=0;
  int w=0,h=0,cap=0,count=0,next=0;
  bool valid=false;
};
struct HistoryStep { bool write=false,reset=false;int slot=-1; };
inline HistoryStep stepHistory(HistoryCursor& c,std::uint64_t owner,int w,int h,std::uint64_t frame,bool hold,int delay,std::size_t allowance=MaxHistoryBytes){
  const int cap=delay>0?historyCapacity(w,h,allowance):0;
  if(hold)return {}; // do not mutate owner or index for second consumer
  if(cap<2){const bool reset=c.valid;c={};return {false,reset,-1};}
  const bool sameOwner=c.valid&&c.owner==owner&&c.w==w&&c.h==h&&c.cap==cap;
  if(sameOwner&&c.count>0&&c.last==frame)return {};
  const bool reset=!sameOwner||c.count==0||frame<=c.last||frame-c.last!=1;
  if(reset)c={owner,frame,w,h,cap,0,0,true};
  const int slot=c.next;c.next=(c.next+1)%cap;c.count=std::min(c.count+1,cap);c.last=frame;
  return {true,reset,slot};
}
inline int slotForAge(const HistoryCursor& c,std::uint64_t owner,int w,int h,std::uint64_t frame,int age){
  if(!c.valid||c.owner!=owner||c.w!=w||c.h!=h||c.last!=frame||c.cap<2||c.count<=0||age<=0||age>=c.count)return -1;
  return (c.next+c.cap-1-age)%c.cap;
}
inline void size(Dispatch& d,int w,int h,int sw,int sh,int aw=0,int ah=0,int tile=8){
  d.params.width=w;d.params.height=h;d.params.srcW=sw;d.params.srcH=sh;d.params.auxW=aw;d.params.auxH=ah;
  d.groupsX=(w+tile-1)/tile;d.groupsY=(h+tile-1)/tile;
}
inline Plan kuwaharaPlan(int w,int h,int radius,double amount,bool kernelsReady){
  Plan p;if(!kernelsReady){p.reason="GPU kernels not qualified; leave dry";return p;}
  if(!validSize(w,h)||!std::isfinite(amount)){p.reason="invalid size or amount";return p;}
  radius=std::clamp(radius,0,16);amount=std::clamp(amount,0.,1.);
  p.admitted=true;p.reason="bounded GPU plan";
  if(radius==0||amount==0)return p;
  Dispatch d;d.stage=Stage::Kuwahara;d.source={Resource::Current};d.destination={Resource::Result};
  d.params.i0=radius;d.params.amt=static_cast<float>(amount);
  size(d,w,h,w,h,0,0,radius<=12?8:4);p.passes.push_back(d);return p;
}
inline Plan drostePlan(int w,int h,DrosteParams p,Opacity opacity,const HistoryCursor* history,
                       std::uint64_t owner,std::uint64_t frame,bool kernelsReady){
  Plan out;if(!kernelsReady){out.reason="GPU kernels not qualified; leave dry";return out;}
  if(!validSize(w,h)||!std::isfinite(p.phase)||!std::isfinite(p.scale)||!std::isfinite(p.rotation)
     ||!std::isfinite(p.centerX)||!std::isfinite(p.centerY)||!std::isfinite(p.mix)){out.reason="invalid size or parameters";return out;}
  p.mix=std::clamp(p.mix,0.,1.);out.admitted=true;out.reason="bounded GPU plan";
  if(p.mix==0)return out;
  p.scale=std::clamp(p.scale,.15,.68);p.rotation=std::clamp(p.rotation,-1.5707963267948966,1.5707963267948966);
  p.centerX=std::clamp(p.centerX,0.,1.);p.centerY=std::clamp(p.centerY,0.,1.);
  p.levels=std::clamp(p.levels,1,MaxLayers);p.delay=std::clamp(p.delay,0,MaxAge);
  const double phase=p.phase-std::floor(p.phase);
  const double qc=p.scale*std::cos(p.rotation),qs=p.scale*std::sin(p.rotation);
  const double hx=w*.5,hy=h*.5,cx=p.centerX*w,cy=p.centerY*h;
  const double er=1.-qc,ei=-qs,den=er*er+ei*ei,nr=cx-qc*hx+qs*hy,ni=cy-qs*hx-qc*hy;
  const double fx=(nr*er+ni*ei)/den,fy=(ni*er-nr*ei)/den;
  const bool historyOk=history&&history->valid&&history->owner==owner&&history->w==w&&history->h==h&&history->last==frame&&history->count>0;
  // Reduction uses only the GPU. The final 1x1 texture is bound as aux of
  // the first layer pass; if known opaque/transparent skip all reductions.
  Ref flag{Resource::Unbound};
  if(opacity==Opacity::Unknown){
    int sw=w,sh=h;Ref previous{Resource::Current};bool a=true;
    do{
      const int dw=(sw+15)/16,dh=(sh+15)/16;
      Dispatch d;d.stage=Stage::AlphaReduce;d.source=previous;
      d.destination={a?Resource::OpacityA:Resource::OpacityB};
      size(d,dw,dh,sw,sh);out.passes.push_back(d);
      previous=d.destination;sw=dw;sh=dh;a=!a;
    }while(sw>1||sh>1);
    flag=previous;
  }
  struct Layer {float scale=0,ic=0,is=0,weight=0;int age=0;};
  std::vector<Layer> layers;layers.reserve(12);
  for(int k=0;k<=p.levels+1;++k){
    const double depth=k-phase;
    double wt=std::clamp(p.levels+1.-depth,0.,1.);
    if(depth<0){const double v=std::clamp(depth+1.,0.,1.);wt*=v*v*(3-2*v);}
    if(wt<=0)continue;
    const double s=std::pow(p.scale,depth);if(s*std::max(w,h)<.18)continue;
    const double theta=p.rotation*depth;
    const int age=historyOk?std::min(history->count-1,std::min(MaxAge,static_cast<int>(std::lround(std::max(depth,0.)*p.delay)))):0;
    layers.push_back({static_cast<float>(s),static_cast<float>(std::cos(theta)/s),static_cast<float>(std::sin(theta)/s),static_cast<float>(wt),age});
  }
  if(layers.empty()||layers.front().age!=0){out.admitted=false;out.reason="no initial current-frame layer";out.passes.clear();return out;}
  Ref prev{Resource::Unbound};bool a=true;
  for(std::size_t start=0;start<layers.size();){
    std::size_t end=start+1;while(end<layers.size()&&layers[end].age==layers[start].age)++end;
    Dispatch d;d.stage=Stage::DrosteLayers;
    const int age=layers[start].age;
    d.source={Resource::Current};
    if(age>0){
      const int slot=slotForAge(*history,owner,w,h,frame,age);
      if(slot<0){out.admitted=false;out.reason="invalid history binding";out.passes.clear();return out;}
      d.source={Resource::History,slot};
    }
    d.aux=start==0?(opacity==Opacity::Unknown?flag:Ref{Resource::Current}):prev;
    const bool last=end==layers.size();
    d.destination=last&&p.mix==1?Ref{Resource::Result}:Ref{a?Resource::AccumA:Resource::AccumB};
    size(d,w,h,w,h,start==0?(opacity==Opacity::Unknown?1:w):w,start==0?(opacity==Opacity::Unknown?1:h):h);
    d.params.i0=opacity==Opacity::Opaque?1:opacity==Opacity::Unknown?2:0;
    d.params.i1=static_cast<int>(end-start);d.params.i2=0;d.params.i3=start==0?0:1;
    d.params.f0=static_cast<float>(fx);d.params.f1=static_cast<float>(fy);
    for(std::size_t j=start;j<end;++j){const auto& l=layers[j];const auto off=4*(j-start);d.params.tab[off]=l.scale;d.params.tab[off+1]=l.ic;d.params.tab[off+2]=l.is;d.params.tab[off+3]=l.weight;}
    out.passes.push_back(d);prev=d.destination;a=!a;start=end;
  }
  if(p.mix<1){
    Dispatch d;d.stage=Stage::DrosteMix;d.source={Resource::Current};d.aux=prev;d.destination={Resource::Result};
    d.params.amt=static_cast<float>(p.mix);size(d,w,h,w,h,w,h);
    out.passes.push_back(d);
  }
  return out;
}
} // namespace deckboy::rsmps::gpu
