// SPDX-License-Identifier: MIT
#pragma once
#include "musical_pcm_bridge.hpp"
#include <chrono>
#include <thread>
namespace deckboy::experimental::musical {
// Optional owner-thread lifecycle prototype, not the application integration.
// Two independent producer queues: live and playlist. One worker and one
// owner-consumer (render/control thread). Never call start/stop on audio RT.
// Each selection uses a fresh epoch from Deckboy's source identity/generation.
struct Snapshot { Frame frame{}; std::uint64_t epoch=0; std::uint64_t discontinuities=0; };
enum class Feed : std::size_t { Live=0,Playlist=1 };
class Worker {
  static constexpr std::uint32_t snapshotSlots=8;
  std::array<PcmQueue,2> queues_{};
  std::array<Snapshot,snapshotSlots> snapshots_{};
  alignas(64) std::atomic<std::uint32_t> w_{0};
  alignas(64) std::atomic<std::uint32_t> r_{0};
  alignas(64) std::atomic<bool> running_{false};
  std::thread thread_;
  // Only owner thread accesses selection and epoch. Worker receives captured
  // values by value; producer simply consults its queue's acquire demand gate.
  std::uint64_t epoch_=0;
  bool active_=false,everStarted_=false;
  void publish(const Snapshot& s) noexcept {
    const auto w=w_.load(std::memory_order_relaxed);
    if(w-r_.load(std::memory_order_acquire)>=snapshotSlots)return;
    snapshots_[w&(snapshotSlots-1)]=s;w_.store(w+1,std::memory_order_release);
  }
  bool popSnapshot(Snapshot& s) noexcept {
    const auto r=r_.load(std::memory_order_relaxed);
    if(r==w_.load(std::memory_order_acquire))return false;
    s=snapshots_[r&(snapshotSlots-1)];r_.store(r+1,std::memory_order_release);return true;
  }
  void drain() noexcept {
    // Worker already joined. Producer may have one in-flight packet after
    // gate-off; stale-epoch rejection protects the next session.
    PcmPacket p;for(auto& q:queues_)for(unsigned i=0;i<packetSlots&&q.pop(p);++i){}
    Snapshot s;for(unsigned i=0;i<snapshotSlots&&popSnapshot(s);++i){}
  }
public:
  Worker()=default;Worker(const Worker&)=delete;Worker& operator=(const Worker&)=delete;
  ~Worker(){stop();}
  bool start(Feed feed,std::uint64_t epoch) {
    const auto ix=static_cast<std::size_t>(feed);
    if(ix>=queues_.size()||(everStarted_&&epoch<=epoch_))return false;
    stop();epoch_=epoch;running_.store(true,std::memory_order_release);
    try {
      thread_=std::thread([this,ix,epoch]{
        PacketConsumer c;c.select(epoch);PcmPacket p;
        while(running_.load(std::memory_order_acquire)){
          if(queues_[ix].pop(p)){
            c.consume(p,[&](const Frame& f){publish({f,epoch,c.bus().discontinuities()});});
          }else std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        c.stop();
      });
    } catch(...) {running_.store(false,std::memory_order_release);return false;}
    active_=everStarted_=true;queues_[ix].setWanted(true);return true;
  }
  void stop() noexcept {
    for(auto& q:queues_)q.setWanted(false);
    running_.store(false,std::memory_order_release);
    if(thread_.joinable())thread_.join();
    active_=false;drain();
  }
  // RT tap: the caller can consult wanted() using existing demand gate. Only
  // exact <=256-frame stereo copy and lock-free atomics, no thread signal,
  // allocation, filter or mutex. Calls with larger blocks are refused.
  bool wanted(Feed feed) const noexcept {
    const auto ix=static_cast<std::size_t>(feed);return ix<queues_.size()&&queues_[ix].wanted();
  }
  bool push(Feed feed,const std::int16_t* stereo,std::size_t count,std::uint32_t rate,
            std::uint64_t first,std::uint64_t epoch) noexcept {
    const auto ix=static_cast<std::size_t>(feed);
    return ix<queues_.size()&&queues_[ix].tryPush(stereo,count,rate,first,epoch);
  }
  std::uint32_t dropped(Feed feed) const noexcept {
    const auto ix=static_cast<std::size_t>(feed);return ix<queues_.size()?queues_[ix].dropped():0;
  }
  // Owner only, same audio sample clock as producer. Candidate timestamps
  // neither from a future sample nor >= a policy-limited stale age.
  static bool fresh(const Snapshot& s,std::uint64_t epoch,std::uint32_t rate,
                    std::uint64_t currentSample,std::uint64_t maxAgeSamples) noexcept {
    return rate>0 && s.epoch==epoch && s.frame.sampleRate==rate &&
           s.frame.sampleEnd<=currentSample && currentSample-s.frame.sampleEnd<=maxAgeSamples;
  }
  // Owner only. Bounded drain; returns latest available snapshot for current
  // epoch. If false, do not reuse indefinitely: application needs its own
  // sample-clock freshness gate, or explicitly treat source as silent.
  bool poll(Snapshot& out) noexcept {
    if(!active_)return false;
    bool found=false;Snapshot s;
    for(unsigned i=0;i<snapshotSlots&&popSnapshot(s);++i)if(s.epoch==epoch_){out=s;found=true;}
    return found;
  }
};
}
