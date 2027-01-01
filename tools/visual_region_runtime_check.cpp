// SPDX-License-Identifier: MIT
#include "core/visual_region_runtime.hpp"
#include <iostream>
#include <memory>
#include <vector>
#include <atomic>
#include <cstdlib>
#include <new>
using namespace deckboy::visual_tracking;
std::atomic<unsigned> allocations{0};
void* operator new(std::size_t n){++allocations;if(void* p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void operator delete(void* p) noexcept {std::free(p);}
void operator delete(void* p,std::size_t) noexcept {std::free(p);}
unsigned tests=0;
void ck(bool ok,const char* why){++tests;if(!ok){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
int main(){
 int renderer=0,compositor=0,other=0;
 SessionFence fence{};
 ck(!fence.matches(0,nullptr,nullptr),"unarmed fence");
 fence={7,&renderer,&compositor};
 ck(fence.matches(7,&renderer,&compositor),"exact arm identity");
 ck(!fence.matches(8,&renderer,&compositor),"seek/new cue source fenced");
 ck(!fence.matches(7,&other,&compositor),"renderer recreation fenced");
 ck(!fence.matches(7,&renderer,&other),"compositor replacement fenced");
 fence={};ck(!fence.matches(7,&renderer,&compositor),"disable invalidates fence");
 Settings s;s.mode=Mode::Markers;s.markers[0]={{255,32,22},.12};
 deckboy::regions::Settings shape;shape.shape=deckboy::regions::Shape::Object;shape.featherPx=3;
 auto w=std::make_unique<MaskWorker>(s,shape);
 constexpr int W=320,H=180;
 std::vector<std::uint8_t> bytes(W*H*4);
 auto paint=[&](bool on){
  for(std::size_t i=0;i<bytes.size();i+=4){bytes[i]=bytes[i+1]=bytes[i+2]=0;bytes[i+3]=255;}
  if(on)for(int y=30;y<90;++y)for(int x=40;x<120;++x){auto* p=bytes.data()+(y*W+x)*4;p[0]=255;p[1]=32;p[2]=22;}
 };
 Frame f{W,H,W*4,bytes};
 paint(true);
 ck(!w->submit(f,1,1,10),"dormant no submit");
 ck(w->start(),"start");
 auto push=[&](std::uint64_t source,std::uint64_t serial,std::uint64_t at){
  for(int i=0;i<500;++i){
   const auto pre=allocations.load();
   if(w->submit(f,source,serial,at)){ck(allocations.load()==pre,"owner submit no allocation");return;}
   w->current(source,serial,at);std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  ck(false,"submit timeout");
 };
 auto waitVisible=[&](std::uint64_t source,std::uint64_t frame,std::uint64_t at){
  for(int i=0;i<500;++i){
   if(auto* r=w->current(source,frame,at);r&&r->stamp.frame==frame)return r;
   std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  ck(false,"worker result timeout");return static_cast<const MaskResult*>(nullptr);
 };
 push(1,1,10);auto* r=waitVisible(1,1,11);ck(r->width==256&&r->height==144,"bounded sample grid");
 auto alpha=[&](const MaskResult* p,int x,int y){return p->rgba[(std::size_t(y)*p->width+x)*4+3];};
 ck(alpha(r,60,45)>220&&alpha(r,200,100)==0,"actual frame marker matte");
 ck(!w->current(2,1,12),"wrong source denied");
 ck(!w->current(1,5,12),"frame age denied");
 ck(!w->current(1,1,111),"wall age denied");
 ck(!w->current(1,0,11),"future frame denied");
 ck(!w->current(1,1,9),"future wall time denied");
 ck(!w->submit(f,1,1,12),"repeat frame ignored");
 paint(false);push(1,2,20);
 // A loss result must replace the last visible mailbox; allow worker to finish.
 for(int i=0;i<500&&w->current(1,2,21);++i)std::this_thread::sleep_for(std::chrono::milliseconds(1));
 ck(!w->current(1,2,21),"loss clears actual mask");
 paint(true);push(2,1,22);r=waitVisible(2,1,23);ck(r->stamp.source==2,"new source visible only after new result");
 // Busy-input refusal bounded, stop/join with an in-flight packet.
 push(2,2,24);for(unsigned i=3;i<20;++i)w->submit(f,2,i,25);
 ck(w->dropped()>0,"bounded mailbox drop accounting");
 w->stop();ck(!w->current(2,2,26),"stop clears");ck(!w->submit(f,2,50,26),"stopped no submit");
 ck(w->start(),"restart");push(3,1,27);ck(waitVisible(3,1,28)->stamp.source==3,"restart no stale prior result");
 w->stop();
 std::cout<<"PASS "<<tests<<" assertions; worker bytes "<<sizeof(MaskWorker)<<"\n";
}
