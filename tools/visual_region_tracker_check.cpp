// SPDX-License-Identifier: MIT
#include "core/visual_region_tracker.hpp"
#include <iostream>
#include <vector>
#include <memory>
#include <chrono>
#include <cstdlib>
#include <atomic>
#include <new>
#include <cstring>
using namespace deckboy::visual_tracking;
std::atomic<unsigned long long> allocs{0};
void* operator new(std::size_t n){allocs.fetch_add(1);if(auto* p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}
unsigned checks=0;
void ck(bool b,const char* why){++checks;if(!b){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
struct Canvas {
 int w,h;std::vector<std::uint8_t> pixels;
 Canvas(int W,int H):w(W),h(H),pixels(std::size_t(w)*h*4){clear();}
 void clear(){for(std::size_t k=0;k<pixels.size();k+=4){pixels[k]=pixels[k+1]=pixels[k+2]=0;pixels[k+3]=255;}}
 void rect(int x,int y,int ww,int hh,std::array<std::uint8_t,3> c,std::uint8_t a=255){
  for(int yy=std::max(0,y);yy<std::min(h,y+hh);++yy)for(int xx=std::max(0,x);xx<std::min(w,x+ww);++xx){
   auto* p=pixels.data()+(std::size_t(yy)*w+xx)*4;std::copy(c.begin(),c.end(),p);p[3]=a;
  }
 }
 Frame view() const{return {w,h,std::size_t(w)*4,pixels,PixelFormat::Rgba8};}
};
const Observation* byLabel(const Snapshot& s,unsigned l){for(unsigned i=0;i<s.count;++i)if(s.observations[i].label==l)return &s.observations[i];return nullptr;}
const Observation* byId(const Snapshot& s,std::uint64_t id){for(unsigned i=0;i<s.count;++i)if(s.observations[i].id==id)return &s.observations[i];return nullptr;}
int main(){
 auto t=std::make_unique<Tracker>();Canvas c(160,100);
 Settings s;s.mode=Mode::Markers;s.markerCount=2;s.markers[0]={{255,32,22},.12};s.markers[1]={{18,240,44},.12};s.hold=3;s.maxMove=.08;
 const auto red=s.markers[0].rgb,green=s.markers[1].rgb;
 std::uint64_t rid=0,gid=0;
 for(unsigned f=0;f<20;++f){
  c.clear();
  if(f!=8&&f!=9)c.rect(10+3*int(f),18,18+int(f/4),20,red);
  c.rect(125-3*int(f),55,18,19,green);
  const auto before=allocs.load();const auto& snap=t->process(c.view(),1,f,s);
  ck(allocs.load()==before,"no allocation worker processing");
  ck(snap.status==Status::Ok,"valid frame");
  const auto* r=byLabel(snap,1);const auto* g=byLabel(snap,2);
  ck(r&&g,"both labels retained inside hold");
  if(!f){rid=r->id;gid=g->id;ck(rid!=gid,"unique IDs");}
  ck(r->id==rid&&g->id==gid,"moving IDs stable across scale, crossing and occlusion");
  ck(g->visible&&g->confidence>.5,"green confident");
  if(f==8||f==9)ck(!r->visible&&r->missed==f-7&&snap.visibleCount==1,"loss hidden, confidence age");
  else {
   ck(r->visible&&snap.visibleCount==2&&r->confidence>.5,"reacquired same ID");
   const double wanted=(10+3*int(f)+(18+int(f/4))*.5)/160;
   ck(std::abs((r->box[0]+r->box[2])*.5-wanted)<.012,"actual detection center");
  }
  std::array<deckboy::regions::Region,capacity> maskRegions{};
  const auto n=snap.freshRegions(maskRegions);
  ck(n==(f==8||f==9?1u:2u),"mask excludes stale observations");
  std::vector<std::uint8_t> mask(160*100);
  deckboy::regions::Settings ms;ms.shape=deckboy::regions::Shape::Object;
  ck(deckboy::regions::rasterize(std::span(maskRegions).first(n),ms,160,100,mask)==deckboy::regions::Result::Ok,"actual previous native mask raster");
  if(f==8||f==9)ck(mask[28*160+10+3*f+8]==0,"occlusion not painted");
 }
 // Duplicate frame identity is invariant; seek and source switch get new IDs.
 const auto& duplicate=t->process(c.view(),1,19,s);
 ck(duplicate.status==Status::Duplicate&&byLabel(duplicate,1)->id==rid,"duplicate cached");
 const auto& seek=t->process(c.view(),1,3,s);
 ck(seek.status==Status::Ok&&byLabel(seek,1)->id>rid,"backward seek resets");
 const auto seekId=byLabel(seek,1)->id;
 auto& switched=t->process(c.view(),2,0,s);
 ck(byLabel(switched,1)->id>seekId,"source switch new lifetime");
 const auto switchId=byLabel(switched,1)->id;
 for(unsigned f=1;f<=5;++f){
  c.clear();const auto& snap=t->process(c.view(),2,f,s);
  ck(snap.visibleCount==0,"lost no visible masks");
  std::array<deckboy::regions::Region,capacity> rs{};
  ck(snap.freshRegions(rs)==0,"held mask suppressed");
  if(f<=s.hold){const auto* r=byId(snap,switchId);ck(r&&!r->visible&&r->missed==f,"held ID");}
  else ck(!byId(snap,switchId),"expired ID retired");
 }
 c.rect(35,20,20,20,red);auto& again=t->process(c.view(),2,6,s);
 ck(byLabel(again,1)&&byLabel(again,1)->id>switchId,"after expiry new ID");
 // Actual outline producer and existing mask consumption, with a hole/notch.
 Canvas shape(128,96);shape.rect(20,20,40,12,red);shape.rect(20,20,12,40,red);
 auto& ls=t->process(shape.view(),3,0,s);
 ck(ls.visibleCount==1,"connected L blob");
 std::array<deckboy::regions::Region,capacity> rs{};
 unsigned n=ls.freshRegions(rs);ck(n==1&&rs[0].outline.valid(),"outline owned");
 std::vector<std::uint8_t> mask(128*96);
 deckboy::regions::Settings ms;ms.shape=deckboy::regions::Shape::Object;
 ck(deckboy::regions::rasterize(std::span(rs).first(n),ms,128,96,mask)==deckboy::regions::Result::Ok,"actual mask path");
 ck(mask[25*128+25]>240&&mask[55*128+25]>240&&mask[55*128+55]<15,"actual tracked L silhouette, not just rectangle");
 // Full overlap merge of same label must be withheld rather than jump an ID.
 auto m=std::make_unique<Tracker>();Canvas merge(100,80);Settings b;b.hold=3;b.maxMove=.12;b.mode=Mode::Bright;
 const std::array<std::uint8_t,3> white{255,255,255};
 std::uint64_t left=0,right=0;
 for(unsigned f=0;f<4;++f){
  merge.clear();merge.rect(10+3*int(f),25,20,20,white);merge.rect(58-3*int(f),25,20,20,white);
  const auto& sn=m->process(merge.view(),4,f,b);
  ck(sn.visibleCount==2,"separated same-color objects");
  if(f==0){left=sn.observations[0].id;right=sn.observations[1].id;}
 }
 merge.clear();merge.rect(22,25,44,20,white);
 auto& merged=m->process(merge.view(),4,4,b);
 ck(merged.visibleCount==0&&merged.ambiguousCount==1,"merged identity withheld");
 ck(byId(merged,left)&&byId(merged,right),"old identities hidden during merge");
 ck(merged.freshRegions(rs)==0,"ambiguous masks suppressed");
 // A clear re-split within hold reacquires the original separate IDs.
 merge.clear();merge.rect(24,25,20,20,white);merge.rect(48,25,20,20,white);
 auto& split=m->process(merge.view(),4,5,b);
 ck(split.visibleCount==2&&byId(split,left)&&byId(split,right),"clear split reacquires");
 ck(byId(split,left)->box[0]<byId(split,right)->box[0],"clear split does not swap");

 // Resolution scaling: same normalized marker at double raster.
 auto a=std::make_unique<Tracker>();auto d=std::make_unique<Tracker>();
 Canvas lo(160,100),hi(320,200);lo.rect(30,22,24,18,red);hi.rect(60,44,48,36,red);
 auto& low=a->process(lo.view(),10,0,s);auto& high=d->process(hi.view(),10,0,s);
 ck(low.visibleCount==1&&high.visibleCount==1,"scaled marker");
 for(unsigned i=0;i<4;++i)ck(std::abs(low.observations[0].box[i]-high.observations[0].box[i])<=.008,"scale box stable within grid cell");
 // Explicit BGRA and stride; RGB alpha remains meaningful.
 for(std::size_t k=0;k<hi.pixels.size();k+=4)std::swap(hi.pixels[k],hi.pixels[k+2]);
 Frame bg=hi.view();bg.format=PixelFormat::Bgra8;
 auto& bgr=d->process(bg,11,0,s);ck(bgr.visibleCount==1&&bgr.observations[0].label==1,"BGRA actual channels");
 std::vector<std::uint8_t> padded(std::size_t(lo.h)*(std::size_t(lo.w)*4+17),199);
 for(int y=0;y<lo.h;++y)std::memcpy(padded.data()+std::size_t(y)*(std::size_t(lo.w)*4+17),
      lo.pixels.data()+std::size_t(y)*lo.w*4,std::size_t(lo.w)*4);
 Frame pad{lo.w,lo.h,std::size_t(lo.w)*4+17,padded,PixelFormat::Rgba8};
 auto& padSnap=d->process(pad,18,0,s);
 ck(padSnap.visibleCount==1&&padSnap.observations[0].box==low.observations[0].box,"padded row stride exact");

 Canvas alpha(100,80);alpha.rect(20,20,20,20,red,0);
 ck(d->process(alpha.view(),12,0,s).visibleCount==0,"transparent pixels excluded");
 // Bright/dark/vivid modes from image pixels; no external detections.
 Canvas modes(100,80);modes.rect(20,20,20,20,white);
 ck(d->process(modes.view(),13,0,b).visibleCount==1,"bright blob");
 modes.rect(0,0,100,80,white);modes.rect(20,20,20,20,{0,0,0});b.mode=Mode::Dark;
 ck(d->process(modes.view(),14,0,b).visibleCount==1,"dark blob");
 modes.clear();modes.rect(20,20,20,20,{255,0,0});b.mode=Mode::Vivid;
 ck(d->process(modes.view(),15,0,b).visibleCount==1,"vivid blob");
 Frame bad=modes.view();bad.stride=1;
 auto& invalid=d->process(bad,15,1,b);ck(invalid.status==Status::InvalidFrame&&invalid.freshRegions(rs)==0,"invalid input fails closed");
 b.threshold=std::numeric_limits<double>::quiet_NaN();
 auto& invalidSettings=d->process(modes.view(),15,2,b);ck(invalidSettings.status==Status::InvalidSettings&&invalidSettings.freshRegions(rs)==0,"NaN settings fail closed");
 // Dense speckles bound the detector and output capacity without allocation.
 Canvas noisy(256,256);for(int y=0;y<254;y+=4)for(int x=0;x<254;x+=4)noisy.rect(x,y,2,2,white);
 b={};b.minArea=0;b.maxCount=64;
 const auto pre=allocs.load();auto& dense=d->process(noisy.view(),16,0,b);
 ck(allocs.load()==pre&&dense.count<=64&&dense.visibleCount==64,"dense speckle capped and allocation free");
 // Determinism on independent replay, same monotonically ordered inputs.
 auto replay1=std::make_unique<Tracker>(),replay2=std::make_unique<Tracker>();
 for(unsigned f=0;f<12;++f){
  c.clear();c.rect(10+int(f)*3,20,18,20,red);c.rect(100-int(f),50,20,20,green);
  const auto& x=replay1->process(c.view(),1,f,s);const auto& y=replay2->process(c.view(),1,f,s);
  ck(x.count==y.count&&x.visibleCount==y.visibleCount,"replay counts");
  for(unsigned i=0;i<x.count;++i){const auto& p=x.observations[i];const auto& q=y.observations[i];
   ck(p.id==q.id&&p.label==q.label&&p.box==q.box&&p.confidence==q.confidence&&p.outline.bits==q.outline.bits,"deterministic replay");
  }
 }
 Canvas hd(1920,1080);hd.rect(250,200,160,140,red);hd.rect(1200,600,150,120,green);
 auto start=std::chrono::steady_clock::now();
 for(unsigned f=0;f<5;++f)ck(d->process(hd.view(),17,f,s).visibleCount==2,"1080p frame analysis");
 auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/5;
 std::cout<<"PASS "<<checks<<" assertions; Tracker bytes "<<sizeof(Tracker)<<"; 1080p sampled marker mean "<<elapsed<<"ms; zero measured C++ allocations in worker\n";
}
