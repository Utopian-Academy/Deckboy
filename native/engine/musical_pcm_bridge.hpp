// SPDX-License-Identifier: MIT
#pragma once
#include "musical_feature_bus.hpp"
#include <atomic>
#include <cstring>
// Prototype transport: one queue PER existing single-producer audio tap.
// These are NOT wired into any app callback. No new allocation/mutex/filter
// processing is allowed there. Enable gating and source epoch are owner-defined.
namespace deckboy::experimental::musical {
inline constexpr std::size_t packetFrames=256, packetSlots=16;
struct PcmPacket {
  std::uint64_t first=0,sourceEpoch=0;std::uint32_t sampleRate=0,count=0;
  std::array<std::int16_t,packetFrames*channels> stereo{};
};
class PcmQueue {
  static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
  static_assert(std::atomic<bool>::is_always_lock_free);
  static_assert(packetSlots && !(packetSlots&(packetSlots-1)));
  std::array<PcmPacket,packetSlots> slots_{};
  alignas(64) std::atomic<std::uint32_t> write_{0};
  alignas(64) std::atomic<std::uint32_t> read_{0};
  alignas(64) std::atomic<std::uint32_t> dropped_{0};
  alignas(64) std::atomic<bool> wanted_{false};
public:
  // Default OFF. Producer never waits. Owner issues a new sourceEpoch after
  // enable/restart/seek/source change, and worker rejects older epochs.
  void setWanted(bool v) noexcept {wanted_.store(v,std::memory_order_release);}
  bool wanted() const noexcept {return wanted_.load(std::memory_order_acquire);}
  std::uint32_t dropped() const noexcept {return dropped_.load(std::memory_order_relaxed);}
  // Producer call only: exact int16 stereo copy, maximum 256 sample frames.
  // Caller must advance its own clock even if queue full; worker then resets
  // on detected gap. Do not retry or split unbounded input on audio thread.
  bool tryPush(const std::int16_t* stereo,std::size_t n,std::uint32_t rate,
               std::uint64_t first,std::uint64_t epoch) noexcept {
    if(!wanted()||!stereo||!n||n>packetFrames||rate<8000||rate>192000||
       n>std::numeric_limits<std::uint64_t>::max()-first)return false;
    const auto w=write_.load(std::memory_order_relaxed);
    if(w-read_.load(std::memory_order_acquire)>=packetSlots){
      dropped_.fetch_add(1,std::memory_order_relaxed);return false;
    }
    auto& p=slots_[w&(packetSlots-1)];
    p.first=first;p.sourceEpoch=epoch;p.sampleRate=rate;p.count=static_cast<std::uint32_t>(n);
    std::memcpy(p.stereo.data(),stereo,n*channels*sizeof(std::int16_t));
    write_.store(w+1,std::memory_order_release);return true;
  }
  // Single consumer only. Packet copies never reference storage after pop.
  bool pop(PcmPacket& out) noexcept {
    const auto r=read_.load(std::memory_order_relaxed);
    if(r==write_.load(std::memory_order_acquire))return false;
    out=slots_[r&(packetSlots-1)];
    read_.store(r+1,std::memory_order_release);return true;
  }
};
class PacketConsumer {
  Bus bus_;
  std::uint64_t epoch_=0;
  std::uint32_t rate_=0;
  bool selected_=false;
public:
  // Worker only. A source-selection event is delivered out-of-band before
  // packets for its epoch are accepted. Older queued packets cannot leak.
  void select(std::uint64_t epoch) noexcept {epoch_=epoch;rate_=0;selected_=true;bus_.stop();}
  void stop() noexcept {selected_=false;rate_=0;bus_.stop();}
  const Bus& bus() const noexcept {return bus_;}
  template<class Emit> bool consume(const PcmPacket& p,Emit&& emit) {
    if(!selected_||p.sourceEpoch!=epoch_||!p.count||p.count>packetFrames||
       p.sampleRate<8000||p.sampleRate>192000||
       p.count>std::numeric_limits<std::uint64_t>::max()-p.first)return false;
    if(rate_!=p.sampleRate){rate_=p.sampleRate;if(!bus_.start(rate_,p.first))return false;}
    std::array<float,packetFrames> l{},r{};
    for(std::size_t i=0;i<p.count;++i){l[i]=float(p.stereo[2*i])/32768.f;r[i]=float(p.stereo[2*i+1])/32768.f;}
    return bus_.process(l.data(),r.data(),p.count,p.first,emit);
  }
};
}
