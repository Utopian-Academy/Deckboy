// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <cmath>
namespace deckboy::liquid::gpu {
constexpr std::size_t kSourceSlots=2;
constexpr std::size_t kMaxPixels=1920u*1080u;
// 2 slots * 2 RGBA8 textures. No history, staging, readback, unbounded queue.
constexpr std::size_t kMaxResidentBytes=kSourceSlots*kMaxPixels*4u*2u;
struct Extent {int w=0,h=0;};
inline bool validExtent(int w,int h){return w>=2&&h>=2&&w<=1920&&h<=1080&&std::size_t(w)*std::size_t(h)<=kMaxPixels;}
inline Extent boundedExtent(int w,int h){
 if(w<2||h<2)return {};
 const double s=std::min({1.0,1920.0/w,1080.0/h});
 return {std::max(2,int(std::round(w*s))),std::max(2,int(std::round(h*s)))};
}
struct SlotLease {int owner=-1,w=0,h=0;std::uint64_t moment=0;bool active=false,pending=false,valid=false,poisoned=false;};
enum class Decision {Refuse,Cached,Dispatch};
struct Claim {Decision decision=Decision::Refuse;std::size_t index=kSourceSlots;bool reassign=false;};
struct Pool {
 std::array<SlotLease,kSourceSlots> slots{};
 Claim claim(int owner,int w,int h,std::uint64_t moment) {
  if(owner<0||!validExtent(w,h)||moment==0)return {};
  for(std::size_t i=0;i<slots.size();++i){
   auto& s=slots[i];if(s.owner!=owner||!s.active)continue;
   if(s.poisoned)return {};
   if(s.active&&s.valid&&s.w==w&&s.h==h&&s.moment==moment)return {Decision::Cached,i,false};
   if(s.pending)return {};
   const bool changed=s.w!=w||s.h!=h||!s.active;
   s={owner,w,h,0,true,false,false,false};return {Decision::Dispatch,i,changed};
  }
  for(const auto& s:slots)if(s.owner==owner&&(s.pending||s.poisoned))return {};
  for(std::size_t i=0;i<slots.size();++i){
   auto& s=slots[i];if(s.active||s.pending||s.poisoned)continue;
   s={owner,w,h,0,true,false,false,false};return {Decision::Dispatch,i,true};
  }
  return {};
 }
 void submitted(std::size_t i,std::uint64_t m){auto& s=slots[i];s.moment=m;s.valid=true;s.pending=true;}
 void completed(std::size_t i){slots[i].pending=false;}
 void aborted(std::size_t i){auto& s=slots[i];s.valid=false;}
 // Submission with unconfirmed fence may already be queued. Never reuse
 // that slot or mint more GPU work; device teardown owns final lifetime.
 void poison(std::size_t i){auto& s=slots[i];s.valid=false;s.pending=true;s.poisoned=true;}
 int activeIndex(int owner) const {for(std::size_t i=0;i<slots.size();++i)if(slots[i].owner==owner&&slots[i].active)return static_cast<int>(i);return -1;}
 void retire(int owner){for(auto& s:slots)if(s.owner==owner){s.active=false;s.valid=false;}}
 std::size_t reservedBytes()const {std::size_t n=0;for(const auto& s:slots)if(s.owner>=0)n+=std::size_t(s.w)*s.h*8u;return n;}
};
} // namespace deckboy::liquid::gpu
