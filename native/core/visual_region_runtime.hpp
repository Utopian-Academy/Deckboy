// SPDX-License-Identifier: MIT
#pragma once
#include "visual_region_tracker.hpp"
#include <atomic>
#include <chrono>
#include <thread>
namespace deckboy::visual_tracking {
struct Stamp { std::uint64_t source=0, frame=0, at=0, ticket=0; };
// UI arm is a session fence, not a persisted project option. Identity pointers
// are compared only, never dereferenced. A recreated renderer/compositor or
// a cue load/seek changes the fence and must require explicit re-arming.
struct SessionFence {
 std::uint64_t source=0;
 const void* renderer=nullptr;
 const void* compositor=nullptr;
 bool matches(std::uint64_t s,const void* r,const void* c) const noexcept {
  return source!=0&&renderer!=nullptr&&compositor!=nullptr&&s==source&&r==renderer&&c==compositor;
 }
};
struct MaskResult {
 Stamp stamp{};
 int width=0,height=0;
 bool visible=false;
 std::array<std::uint8_t,gridPixels*4> rgba{};
};
// One owner producer/consumer, one worker. Never block the render owner;
// at most one in-flight input and one result, with explicit slot ownership.
class MaskWorker {
 enum Slot:unsigned { Empty, Writing, Ready, Reading };
 static_assert(std::atomic<unsigned>::is_always_lock_free);
 std::atomic<unsigned> in_{Empty},out_{Empty};
 std::atomic<bool> run_{false};
 struct Input {Stamp stamp{};int w=0,h=0;std::array<std::uint8_t,gridPixels*4> bytes{};} input_;
 MaskResult result_,latest_;
 Tracker tracker_;
 std::array<std::uint8_t,gridPixels> alpha_{};
 std::thread worker_;
 Settings settings_;
 regions::Settings mask_;
 std::uint64_t ticket_=0,submittedSource_=0,submittedFrame_=0;
 bool have_=false;
 std::uint64_t dropped_=0;
 void loop() noexcept {
  while(run_.load(std::memory_order_acquire)){
   if(out_.load(std::memory_order_acquire)!=Empty){
    std::this_thread::sleep_for(std::chrono::milliseconds(1));continue;
   }
   unsigned expected=Ready;
   if(!in_.compare_exchange_strong(expected,Reading,std::memory_order_acquire)){
    std::this_thread::sleep_for(std::chrono::milliseconds(1));continue;
   }
   const auto& snap=tracker_.process({input_.w,input_.h,std::size_t(input_.w)*4,
     std::span(input_.bytes).first(std::size_t(input_.w)*input_.h*4),PixelFormat::Rgba8},
     input_.stamp.source,input_.stamp.frame,settings_);
   expected=Empty;
   if(out_.compare_exchange_strong(expected,Writing,std::memory_order_acquire)){
    result_.stamp=input_.stamp;result_.width=input_.w;result_.height=input_.h;result_.visible=false;
    std::array<regions::Region,capacity> r{};
    const auto n=snap.freshRegions(r);
    const auto count=std::size_t(input_.w)*input_.h;
    if(n&&regions::rasterize(std::span(r).first(n),mask_,input_.w,input_.h,std::span(alpha_).first(count))==regions::Result::Ok){
     result_.visible=regions::planeToRgba(std::span(alpha_).first(count),std::span(result_.rgba).first(count*4),false,1);
    }
    out_.store(Ready,std::memory_order_release);
   }
   in_.store(Empty,std::memory_order_release);
  }
 }
public:
 MaskWorker(Settings s={},regions::Settings m={}):settings_(s),mask_(m){}
 MaskWorker(const MaskWorker&)=delete;MaskWorker& operator=(const MaskWorker&)=delete;
 ~MaskWorker(){stop();}
 bool start(){
  if(run_.load())return true;
  if(!detail::validSettings(settings_))return false;
  run_.store(true);
  try{worker_=std::thread([this]{loop();});}catch(...){run_.store(false);return false;}
  return true;
 }
 void stop() noexcept {
  run_.store(false,std::memory_order_release);if(worker_.joinable())worker_.join();
  in_.store(Empty);out_.store(Empty);have_=false;submittedSource_=0;tracker_.reset();
 }
 // Owner only. Input already resides on CPU. Compact nearest samples copied
 // before current frame can be retired; no GPU readback, heap, waiting or filters.
 bool submit(Frame f,std::uint64_t source,std::uint64_t frame,std::uint64_t now) noexcept {
  if(!run_.load(std::memory_order_acquire)||!source||!detail::validFrame(f)||
      (submittedSource_==source&&submittedFrame_==frame)||ticket_==UINT64_MAX)return false;
  unsigned expected=Empty;
  if(!in_.compare_exchange_strong(expected,Writing,std::memory_order_acquire)){++dropped_;return false;}
  const int side=std::max(f.width,f.height),g=std::min(side,int(gridSide));
  input_.w=std::max(1,int(std::lround(double(f.width)*g/side)));
  input_.h=std::max(1,int(std::lround(double(f.height)*g/side)));
  input_.stamp={source,frame,now,++ticket_};
  for(int y=0;y<input_.h;++y)for(int x=0;x<input_.w;++x){
   int sy=int((std::uint64_t(2*y+1)*f.height)/(2*input_.h));
   int sx=int((std::uint64_t(2*x+1)*f.width)/(2*input_.w));
   const auto* p=f.pixels.data()+std::size_t(sy)*f.stride+std::size_t(sx)*4;
   auto* q=input_.bytes.data()+(std::size_t(y)*input_.w+x)*4;
   q[0]=p[f.format==PixelFormat::Bgra8?2:0];q[1]=p[1];q[2]=p[f.format==PixelFormat::Bgra8?0:2];q[3]=p[3];
  }
  submittedSource_=source;submittedFrame_=frame;
  in_.store(Ready,std::memory_order_release);return true;
 }
 // Owner only. Explicit freshness and source token; a lost observation is a
 // newer neutral result. Skip masks for unsupported/paused/transition sources.
 const MaskResult* current(std::uint64_t source,std::uint64_t frame,std::uint64_t now) noexcept {
  unsigned expected=Ready;
  if(out_.compare_exchange_strong(expected,Reading,std::memory_order_acquire)){
   latest_=result_;have_=true;out_.store(Empty,std::memory_order_release);
  }
  if(!have_||!latest_.visible||!source||latest_.stamp.source!=source||
     frame<latest_.stamp.frame||frame-latest_.stamp.frame>3||
     now<latest_.stamp.at||now-latest_.stamp.at>100)return nullptr;
  return &latest_;
 }
 std::uint64_t dropped() const noexcept{return dropped_;}
};
}
