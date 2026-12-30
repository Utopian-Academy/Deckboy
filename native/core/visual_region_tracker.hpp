// SPDX-License-Identifier: MIT
// RSMPS contributors (c) 2026; adapted concepts from pinned
// 06db7beb39cfdf6ba681ab3812fd95abf3711032 track-tracker.ts, track-core.ts,
// track-detect.ts, detect-color.node.ts, detect-blobs.node.ts, region-shape.ts.
// See THIRD_PARTY_RSMPS_MIT.txt. CPU prototype, not a learned object detector.
#pragma once
#include "region_masks.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <limits>

namespace deckboy::visual_tracking {
inline constexpr unsigned gridSide=256,gridPixels=gridSide*gridSide,capacity=64,maxMarkers=4;
using Box=std::array<double,4>;
enum class Mode:unsigned { Bright,Dark,Vivid,Markers };
enum class PixelFormat:unsigned { Rgba8,Bgra8 };
struct Frame {
 int width=0,height=0;
 std::size_t stride=0;
 std::span<const std::uint8_t> pixels{};
 PixelFormat format=PixelFormat::Rgba8;
};
struct Marker {
 std::array<std::uint8_t,3> rgb{255,0,0};
 double tolerance=.15;
 bool operator==(const Marker&)const=default;
};
struct Settings {
 Mode mode=Mode::Bright;
 double threshold=.8, minArea=.0005,maxArea=.6;
 double maxMove=.06, ambiguity=.012, lightness=.5;
 unsigned maxCount=8,hold=4,markerCount=1;
 std::array<Marker,maxMarkers> markers{};
 bool operator==(const Settings&)const=default;
};
struct OwnedOutline {
 unsigned width=0,height=0;
 std::array<std::uint8_t,512> bits{};
 regions::Outline view()const noexcept {
  return {static_cast<int>(width),static_cast<int>(height),std::span(bits).first((width*height+7)/8)};
 }
};
struct Observation {
 std::uint64_t id=0; unsigned label=0;
 Box box{}; double confidence=0;
 unsigned missed=0; bool visible=false;
 OwnedOutline outline{};
};
enum class Status { Ok,Duplicate,InvalidFrame,InvalidSettings,IdExhausted };
struct Snapshot {
 Status status=Status::Ok;
 std::uint64_t source=0,frame=0;
 unsigned count=0,visibleCount=0,ambiguousCount=0;
 std::array<Observation,capacity> observations{};
 // The only path into region-mask rasterization: fresh, associated detections.
 // No blind predicted/held geometry can darken or cut the picture.
 unsigned freshRegions(std::span<regions::Region> dest,double minConfidence=.25) const noexcept {
  if((status!=Status::Ok&&status!=Status::Duplicate)||!std::isfinite(minConfidence)||minConfidence<0||minConfidence>1)return 0;
  unsigned n=0;
  for(unsigned i=0;i<count&&n<dest.size();++i){
   const auto& t=observations[i];if(!t.visible||t.confidence<minConfidence)continue;
   dest[n++]={t.box,t.outline.view()};
  }
  return n;
 }
};
namespace detail {
inline bool validFrame(const Frame& f) noexcept {
 if(f.width<=0||f.height<=0||f.width>8192||f.height>8192||
    static_cast<unsigned>(f.format)>1||f.stride<std::size_t(f.width)*4)return false;
 if(f.stride>std::numeric_limits<std::size_t>::max()/std::size_t(f.height))return false;
 return f.pixels.size()>=std::size_t(f.height-1)*f.stride+std::size_t(f.width)*4;
}
inline bool validSettings(const Settings& s) noexcept {
 auto unit=[](double v){return std::isfinite(v)&&v>=0&&v<=1;};
 if(static_cast<unsigned>(s.mode)>3||!unit(s.threshold)||!unit(s.minArea)||!unit(s.maxArea)||
    s.minArea>s.maxArea||!unit(s.maxMove)||s.maxMove<.001||s.maxMove>.25||
    !unit(s.ambiguity)||s.ambiguity>.1||!unit(s.lightness)||
    !s.maxCount||s.maxCount>capacity||s.hold>60||!s.markerCount||s.markerCount>maxMarkers)return false;
 for(unsigned i=0;i<s.markerCount;++i)
   if(!unit(s.markers[i].tolerance)||s.markers[i].tolerance<.01)return false;
 return true;
}
inline std::array<double,3> lab(double r,double g,double b) noexcept {
 // Standard OKLab transform; unlike upstream GPU path, this CPU detector
 // converts the bounded averaged grid samples, not every original pixel.
 auto lin=[](double v){return v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4);};
 r=lin(r);g=lin(g);b=lin(b);
 const auto l=std::cbrt(.4122214708*r+.5363325363*g+.0514459929*b);
 const auto m=std::cbrt(.2119034982*r+.6806995451*g+.1073969566*b);
 const auto s=std::cbrt(.0883024619*r+.2817188376*g+.6299787005*b);
 return {.2104542553*l+.7936177850*m-.0040720468*s,
         1.9779984951*l-2.4285922050*m+.4505937099*s,
         .0259040371*l+.7827717662*m-.8086757660*s};
}
inline double cx(const Box& b) noexcept{return (b[0]+b[2])*.5;}
inline double cy(const Box& b) noexcept{return (b[1]+b[3])*.5;}
inline double area(const Box& b) noexcept{return std::max(0.,b[2]-b[0])*std::max(0.,b[3]-b[1]);}
inline double iou(const Box& a,const Box& b) noexcept {
 const auto i=std::max(0.,std::min(a[2],b[2])-std::max(a[0],b[0]))*
              std::max(0.,std::min(a[3],b[3])-std::max(a[1],b[1]));
 const auto u=area(a)+area(b)-i;return u>0?i/u:0;
}
}
class Tracker {
 struct Detection {
  Box box{}; unsigned label=0,component=0,x0=0,y0=0,x1=0,y1=0,area=0;
  double score=0;OwnedOutline outline{};
 };
 struct Track {
  Observation obs{};double vx=0,vy=0;std::uint64_t lastSeen=0;
 };
 std::array<std::uint8_t,gridPixels> labels_{},strength_{};
 std::array<std::uint32_t,gridPixels> components_{},queue_{};
 std::array<Detection,capacity> dets_{};
 std::array<Track,capacity> tracks_{};
 std::array<double,capacity*capacity> cost_{};
 std::array<bool,capacity> usedTrack_{},usedDet_{},blockedTrack_{},blockedDet_{};
 Snapshot output_{};
 Settings settings_{};
 unsigned gw_=0,gh_=0,nDet_=0,nTrack_=0;
 int width_=0,height_=0;
 std::uint64_t source_=0,lastFrame_=0,nextId_=1;
 bool active_=false;

 void sample(const Frame& f,const Settings& s) noexcept {
  const auto longSide=std::max(f.width,f.height);
  const auto longGrid=std::min(static_cast<int>(gridSide),longSide);
  gw_=static_cast<unsigned>(std::max(1,int(std::lround(double(f.width)*longGrid/longSide))));
  gh_=static_cast<unsigned>(std::max(1,int(std::lround(double(f.height)*longGrid/longSide))));
  const unsigned nx=std::min(8u,(static_cast<unsigned>(f.width)+gw_-1)/gw_);
  const unsigned ny=std::min(8u,(static_cast<unsigned>(f.height)+gh_-1)/gh_);
  const auto div=255.*nx*ny;
  std::array<std::array<double,3>,maxMarkers> targets{};
  if(s.mode==Mode::Markers)for(unsigned i=0;i<s.markerCount;++i){
   const auto& rgb=s.markers[i].rgb; targets[i]=detail::lab(rgb[0]/255.,rgb[1]/255.,rgb[2]/255.);
  }
  for(unsigned y=0;y<gh_;++y)for(unsigned x=0;x<gw_;++x){
   unsigned rs=0,gs=0,bs=0,as=0;
   for(unsigned j=0;j<ny;++j)for(unsigned k=0;k<nx;++k){
    const auto sx=std::min<unsigned>(static_cast<unsigned>(f.width-1),
       static_cast<unsigned>((std::uint64_t(2*x*nx+2*k+1)*unsigned(f.width))/(2*nx*gw_)));
    const auto sy=std::min<unsigned>(static_cast<unsigned>(f.height-1),
       static_cast<unsigned>((std::uint64_t(2*y*ny+2*j+1)*unsigned(f.height))/(2*ny*gh_)));
    const auto* p=f.pixels.data()+std::size_t(sy)*f.stride+std::size_t(sx)*4;
    const bool bgra=f.format==PixelFormat::Bgra8;
    rs+=p[bgra?2:0];gs+=p[1];bs+=p[bgra?0:2];as+=p[3];
   }
   const auto r=rs/div,g=gs/div,b=bs/div,alpha=as/div;
   unsigned label=0;double score=0;
   if(alpha>.5){
    if(s.mode==Mode::Markers){
     const auto val=detail::lab(r,g,b);double best=0;
     for(unsigned i=0;i<s.markerCount;++i){
      const auto& t=targets[i];const auto d0=(val[0]-t[0])*s.lightness,d1=val[1]-t[1],d2=val[2]-t[2];
      const auto d=std::sqrt(d0*d0+d1*d1+d2*d2);
      if(d<s.markers[i].tolerance){
       const auto fit=1.-d/s.markers[i].tolerance;
       if(fit>best){best=fit;label=i+1;score=fit;}
      }
     }
    }else{
     const auto lum=.2126*r+.7152*g+.0722*b;
     const auto v=s.mode==Mode::Bright?lum:s.mode==Mode::Dark?1-lum:std::max({r,g,b})-std::min({r,g,b});
     if(v>=s.threshold){label=1;score=v;}
    }
   }
   const auto at=y*gw_+x;labels_[at]=static_cast<std::uint8_t>(label);
   strength_[at]=static_cast<std::uint8_t>(std::lround(std::clamp(score,0.,1.)*255));
   components_[at]=0;
  }
 }
 static bool better(const Detection& a,const Detection& b) noexcept {
  // Prefer strong then large blobs; deterministic raster order for ties.
  const auto as=std::lround(a.score*100),bs=std::lround(b.score*100);
  if(as!=bs)return as>bs;
  if(a.area!=b.area)return a.area>b.area;
  if(a.y0!=b.y0)return a.y0<b.y0;
  return a.x0<b.x0;
 }
 void outline(Detection& d) const noexcept {
  const unsigned bw=d.x1-d.x0+1,bh=d.y1-d.y0+1;
  auto& o=d.outline;o.width=std::min(64u,bw);o.height=std::min(64u,bh);o.bits.fill(0);
  for(unsigned y=0;y<o.height;++y)for(unsigned x=0;x<o.width;++x){
   const auto x0=d.x0+x*bw/o.width,x1=d.x0+( (x+1)*bw+o.width-1)/o.width;
   const auto y0=d.y0+y*bh/o.height,y1=d.y0+( (y+1)*bh+o.height-1)/o.height;
   unsigned on=0,total=0;
   for(unsigned yy=y0;yy<y1;++yy)for(unsigned xx=x0;xx<x1;++xx){
    ++total;if(components_[yy*gw_+xx]==d.component)++on;
   }
   if(on*2>=total){const auto n=y*o.width+x;o.bits[n/8]|=static_cast<std::uint8_t>(1u<<(n%8));}
  }
 }
 void detect(const Settings& s) noexcept {
  nDet_=0;unsigned component=0;
  const unsigned minCells=std::max(2u,unsigned(std::ceil(s.minArea*gw_*gh_)));
  const double maxCells=s.maxArea*gw_*gh_;
  for(unsigned y=0;y<gh_;++y)for(unsigned x=0;x<gw_;++x){
   const auto at=y*gw_+x;const unsigned label=labels_[at];
   if(!label||components_[at])continue;
   ++component;unsigned head=0,tail=1;queue_[0]=at;components_[at]=component;
   Detection d;d.label=label;d.component=component;d.x0=d.x1=x;d.y0=d.y1=y;
   std::uint64_t sum=0;
   while(head<tail){
    const auto k=queue_[head++],px=k%gw_,py=k/gw_;sum+=strength_[k];++d.area;
    d.x0=std::min(d.x0,px);d.y0=std::min(d.y0,py);d.x1=std::max(d.x1,px);d.y1=std::max(d.y1,py);
    for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
     if(!dx&&!dy)continue;
     const int xx=static_cast<int>(px)+dx,yy=static_cast<int>(py)+dy;
     if(xx<0||yy<0||xx>=static_cast<int>(gw_)||yy>=static_cast<int>(gh_))continue;
     const auto t=static_cast<unsigned>(yy)*gw_+static_cast<unsigned>(xx);
     if(labels_[t]==label&&!components_[t]){components_[t]=component;queue_[tail++]=t;}
    }
   }
   const auto boxCells=(d.x1-d.x0+1)*(d.y1-d.y0+1);
   if(d.area<minCells||boxCells>maxCells)continue;
   d.score=double(sum)/(255*d.area);d.box={double(d.x0)/gw_,double(d.y0)/gh_,double(d.x1+1)/gw_,double(d.y1+1)/gh_};
   // Bounded shortlist, insertion without unbounded dynamic allocation.
   unsigned pos=0;while(pos<nDet_&&!better(d,dets_[pos]))++pos;
   if(pos>=s.maxCount)continue;
   if(nDet_<s.maxCount)++nDet_;
   for(unsigned j=nDet_-1;j>pos;--j)dets_[j]=dets_[j-1];
   dets_[pos]=d;
  }
  for(unsigned i=0;i<nDet_;++i)outline(dets_[i]);
 }
 Box predicted(const Track& t,std::uint64_t frame) const noexcept {
  auto b=t.obs.box;const double gap=double(frame-t.lastSeen);
  b[0]+=t.vx*gap;b[2]+=t.vx*gap;b[1]+=t.vy*gap;b[3]+=t.vy*gap;return b;
 }
 void retire(std::uint64_t frame,unsigned hold,bool before) noexcept {
  unsigned out=0;
  for(unsigned i=0;i<nTrack_;++i){
   // A detection after N absent frames may still be associated on the
   // following frame. Missing tracks disappear from mask output immediately.
   if(frame-tracks_[i].lastSeen>std::uint64_t(hold)+(before?1:0))continue;
   if(i!=out)tracks_[out]=tracks_[i];
   ++out;
  }
  nTrack_=out;
 }
 void updateTrack(Track& t,const Detection& d,std::uint64_t frame,double cost,const Settings& s) noexcept {
  const double dt=double(frame-t.lastSeen);
  const double vx=(detail::cx(d.box)-detail::cx(t.obs.box))/dt;
  const double vy=(detail::cy(d.box)-detail::cy(t.obs.box))/dt;
  t.vx=std::clamp(.5*t.vx+.5*vx,-s.maxMove,s.maxMove);
  t.vy=std::clamp(.5*t.vy+.5*vy,-s.maxMove,s.maxMove);
  t.obs.box=d.box;t.obs.outline=d.outline;t.obs.confidence=d.score*std::clamp(1.-cost/(2*s.maxMove*dt),.15,1.);
  t.obs.visible=true;t.obs.missed=0;t.lastSeen=frame;
 }
 void associate(std::uint64_t frame,const Settings& s) noexcept {
  retire(frame,s.hold,true);
  constexpr double inf=std::numeric_limits<double>::infinity();
  cost_.fill(inf);usedTrack_.fill(false);usedDet_.fill(false);blockedTrack_.fill(false);blockedDet_.fill(false);
  for(unsigned i=0;i<nTrack_;++i){
   const auto& t=tracks_[i];const auto pred=predicted(t,frame);const double gap=double(frame-t.lastSeen);
   const double gate=std::min(.25,s.maxMove*gap);
   for(unsigned j=0;j<nDet_;++j){
    const auto& d=dets_[j];if(d.label!=t.obs.label)continue;
    const double ratio=detail::area(d.box)/std::max(1e-12,detail::area(t.obs.box));
    if(ratio<.4||ratio>2.5)continue;
    const double dist=std::hypot(detail::cx(d.box)-detail::cx(pred),detail::cy(d.box)-detail::cy(pred));
    if(dist>gate&&detail::iou(pred,d.box)<.1)continue;
    const double size=std::abs((d.box[2]-d.box[0])-(pred[2]-pred[0]))+
      std::abs((d.box[3]-d.box[1])-(pred[3]-pred[1]));
    cost_[i*capacity+j]=dist+.25*size;
   }
  }
  // When a single merged component covers multiple predictions, withholding is
  // safer than inventing an identity. Ambiguous near ties also withhold.
  for(unsigned j=0;j<nDet_;++j){
   double best=inf,second=inf;unsigned overlaps=0;bool merged=false;
   for(unsigned i=0;i<nTrack_;++i){
    const auto& t=tracks_[i];if(t.obs.label!=dets_[j].label)continue;
    const auto p=predicted(t,frame);
    if(detail::iou(p,dets_[j].box)>.10){++overlaps;merged=merged||detail::area(dets_[j].box)>1.4*detail::area(t.obs.box);}
    const double c=cost_[i*capacity+j];if(c<best){second=best;best=c;}else if(c<second)second=c;
   }
   if((overlaps>1&&merged)||(std::isfinite(second)&&second-best<s.ambiguity))blockedDet_[j]=true;
  }
  for(unsigned i=0;i<nTrack_;++i){
   double best=inf,second=inf;
   for(unsigned j=0;j<nDet_;++j){
    const auto c=blockedDet_[j]?inf:cost_[i*capacity+j];
    if(c<best){second=best;best=c;}else if(c<second)second=c;
   }
   if(std::isfinite(second)&&second-best<s.ambiguity)blockedTrack_[i]=true;
  }
  for(;;){
   double best=inf;unsigned bi=0,bj=0;
   for(unsigned i=0;i<nTrack_;++i)if(!usedTrack_[i]&&!blockedTrack_[i])
    for(unsigned j=0;j<nDet_;++j)if(!usedDet_[j]&&!blockedDet_[j]&&cost_[i*capacity+j]<best)
      {best=cost_[i*capacity+j];bi=i;bj=j;}
   if(!std::isfinite(best))break;
   usedTrack_[bi]=usedDet_[bj]=true;updateTrack(tracks_[bi],dets_[bj],frame,best,s);
  }
  for(unsigned i=0;i<nTrack_;++i)if(!usedTrack_[i]){
   auto& t=tracks_[i];t.obs.visible=false;
   t.obs.missed=static_cast<unsigned>(frame-t.lastSeen);
  }
  for(unsigned j=0;j<nDet_;++j)if(!usedDet_[j]){
   bool plausible=false;
   for(unsigned i=0;i<nTrack_;++i)if(std::isfinite(cost_[i*capacity+j])){plausible=true;break;}
   if(plausible||blockedDet_[j]){++output_.ambiguousCount;continue;}
   if(nTrack_>=s.maxCount)continue;
   if(nextId_==std::numeric_limits<std::uint64_t>::max()){output_.status=Status::IdExhausted;continue;}
   const auto& d=dets_[j];auto& t=tracks_[nTrack_++];t={};
   t.obs.id=nextId_++;t.obs.label=d.label;t.obs.box=d.box;t.obs.outline=d.outline;
   t.obs.confidence=d.score;t.obs.visible=true;t.lastSeen=frame;
  }
  retire(frame,s.hold,false);
  for(unsigned i=0;i<nTrack_;++i){
   auto o=tracks_[i].obs;
   if(o.visible)++output_.visibleCount;
   else o.confidence*=std::max(0.,1.-double(o.missed)/(s.hold+1));
   output_.observations[output_.count++]=o;
  }
 }
public:
 Tracker()=default;Tracker(const Tracker&)=delete;Tracker& operator=(const Tracker&)=delete;
 void reset() noexcept {active_=false;nTrack_=0;output_={};}
 // Owner/worker only, no allocation or data retained from caller's frame.
 // Unique source generation required; duplicate frame IDs are immutable by
 // contract. Backward frame IDs, resolution or settings changes reset tracks.
 const Snapshot& process(Frame f,std::uint64_t source,std::uint64_t frame,Settings settings) noexcept {
  if(!source||!detail::validFrame(f)){
   output_={};output_.source=source;output_.frame=frame;output_.status=Status::InvalidFrame;
   active_=false;nTrack_=0;return output_;
  }
  if(!detail::validSettings(settings)){
   output_={};output_.source=source;output_.frame=frame;output_.status=Status::InvalidSettings;
   active_=false;nTrack_=0;return output_;
  }
  const bool same=active_&&source_==source&&width_==f.width&&height_==f.height&&settings_==settings;
  if(same&&frame==lastFrame_){if(output_.status==Status::Ok)output_.status=Status::Duplicate;return output_;}
  if(!same||frame<lastFrame_){nTrack_=0;source_=source;width_=f.width;height_=f.height;settings_=settings;}
  output_={};output_.source=source;output_.frame=frame;
  sample(f,settings);detect(settings);associate(frame,settings);
  lastFrame_=frame;active_=true;
  return output_;
 }
};
}
