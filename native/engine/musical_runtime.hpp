// SPDX-License-Identifier: MIT
#pragma once
#include "musical_worker.hpp"
namespace deckboy::experimental::musical {
enum class Signal : unsigned { Level,Bass,Mid,Treble,Energy,Beat,Hit,Drop,Centroid,Width,Silence,Flux,Count };
class SignalHub {
  static_assert(std::atomic<float>::is_always_lock_free);
  std::atomic<bool> asked_{false};
  std::array<std::atomic<float>,static_cast<unsigned>(Signal::Count)> values_{};
  std::uint64_t lastAsk_=0;
  bool seen_=false;
public:
  SignalHub(){publish(Frame{});}
  float request(Signal s) noexcept {
    auto i=static_cast<unsigned>(s);
    if(i>=values_.size())return 0;
    asked_.store(true,std::memory_order_relaxed);
    return values_[i].load(std::memory_order_relaxed);
  }
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_WITNESS)
  // Owner-side diagnostic reads never create demand.
  float witnessPeek(Signal s) const noexcept {
    const auto i=static_cast<unsigned>(s);
    return i<values_.size()?values_[i].load(std::memory_order_relaxed):0;
  }
#endif
  bool begin(std::uint64_t now) noexcept {
    if(asked_.exchange(false,std::memory_order_relaxed)){seen_=true;lastAsk_=now;}
    return seen_&&now>=lastAsk_&&now-lastAsk_<1000;
  }
  void publish(const Frame& f) noexcept {
    const float v[]{f.level,f.bass,f.mid,f.treble,f.energy,f.beat,f.hit,f.drop,f.centroid,f.width,f.silence,f.flux};
    for(unsigned i=0;i<values_.size();++i)values_[i].store(v[i],std::memory_order_relaxed);
  }
};
inline SignalHub& signalHub(){static SignalHub h;return h;}
struct Source {
  Feed feed=Feed::Live;
  // Stable identity of the engine's shared slot object (not its mutable deck index).
  std::uintptr_t identity=0;
  unsigned rate=0;
  bool operator==(const Source&) const=default;
};
class Runtime {
  static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
  static_assert(std::atomic<std::uintptr_t>::is_always_lock_free);
  static constexpr std::size_t maxTapFrames=8*packetFrames;
  Worker worker_;
  struct Producer {
    std::uint64_t epoch=0,next=0,at=0;
    std::atomic<std::uint64_t> version{0},stamp{0},end{0},tag{0};
    std::atomic<std::uint64_t> droppedFrames{0};
    // Single serialized producer, bounded seqlock write. Owner never spins.
    void report(std::uint64_t e) noexcept {
      version.fetch_add(1,std::memory_order_seq_cst);
      stamp.store(at,std::memory_order_seq_cst);
      end.store(next,std::memory_order_seq_cst);
      tag.store(e,std::memory_order_seq_cst);
      version.fetch_add(1,std::memory_order_seq_cst);
    }
    bool clock(std::uint64_t e,std::uint64_t& t,std::uint64_t& n) const noexcept {
      auto a=version.load(std::memory_order_seq_cst);
      if(a&1)return false;
      t=stamp.load(std::memory_order_seq_cst);n=end.load(std::memory_order_seq_cst);
      auto p=tag.load(std::memory_order_seq_cst);
      return p==e&&a==version.load(std::memory_order_seq_cst);
    }
  };
  std::array<Producer,2> producers_{};
  // Epoch is published LAST when enabling and cleared FIRST when disabling.
  std::atomic<std::uint64_t> selected_{0};
  std::atomic<std::uintptr_t> identity_{0};
  std::atomic<unsigned> feed_{0},rate_{0};
  std::uint64_t epoch_=0;
  Source source_{};
  Snapshot latest_{};
  bool have_=false;
public:
  Runtime()=default;Runtime(const Runtime&)=delete;Runtime& operator=(const Runtime&)=delete;
  ~Runtime(){stop();}
  bool wanted(Feed f) const noexcept {
    return selected_.load(std::memory_order_acquire)!=0&&feed_.load(std::memory_order_relaxed)==static_cast<unsigned>(f);
  }
  // Owner only. Zero is disabled. No producer can call this or join a worker.
  void stop() noexcept {
    if(selected_.exchange(0,std::memory_order_acq_rel))worker_.stop();
    source_={};have_=false;signalHub().publish(Frame{});
  }
  void invalidate(Feed f, std::uintptr_t id=0) noexcept {
    if(source_.identity&&source_.feed==f&&(!id||source_.identity==id))stop();
  }
  void select(std::uint64_t now,Source s) {
    const bool demand=signalHub().begin(now);
    if(!demand||!s.identity||s.rate<8000||s.rate>192000){
      if(source_.identity)stop();
      return;
    }
    if(source_==s)return;
    stop();
    if(epoch_==std::numeric_limits<std::uint64_t>::max())return;
    if(!worker_.start(s.feed,++epoch_))return;
    source_=s;
    identity_.store(s.identity,std::memory_order_relaxed);
    feed_.store(static_cast<unsigned>(s.feed),std::memory_order_relaxed);
    rate_.store(s.rate,std::memory_order_relaxed);
    selected_.store(epoch_,std::memory_order_release);
  }
  // Each feed has ONE logical producer. Live is desk-only; playlist is
  // serialized by App's existing vuSamplesMutex_, not by this class.
  void push(Feed f,std::uintptr_t id,const std::int16_t* pcm,std::size_t n,std::uint64_t now) noexcept {
    auto e=selected_.load(std::memory_order_acquire);
    if(!e||!pcm||!n||feed_.load(std::memory_order_relaxed)!=static_cast<unsigned>(f)||
       identity_.load(std::memory_order_relaxed)!=id)return;
    auto rate=rate_.load(std::memory_order_relaxed);
    if(e!=selected_.load(std::memory_order_acquire))return;
    auto& p=producers_[static_cast<unsigned>(f)];
    if(p.epoch!=e){p.epoch=e;p.next=0;p.at=now;}
    // Long discontinuity resets analysis rather than treating a resumed
    // fragment as a contiguous beat. Do not synthesize missing audio.
    if(now<p.at||now-p.at>150){if(p.next==UINT64_MAX)return;++p.next;}
    if(n>UINT64_MAX-p.next)return;
    const auto count=std::min(n,maxTapFrames);
    std::size_t dropped=n-count;
    for(std::size_t off=0;off<count;off+=packetFrames){
      auto len=std::min(packetFrames,count-off);
      if(!worker_.push(f,pcm+2*off,len,rate,p.next+off,e))dropped+=len;
    }
    p.next+=n;p.at=now;
    p.droppedFrames.fetch_add(dropped,std::memory_order_relaxed);
    p.report(e);
  }
  // Owner consumes and validates both producer wall-clock and audio sample
  // ages. Never publish a snapshot from a former selection.
  void poll(std::uint64_t now) noexcept {
    if(!source_.identity)return;
    Snapshot s;
    if(worker_.poll(s)){latest_=s;have_=true;}
    std::uint64_t at=0,end=0;
    auto& p=producers_[static_cast<unsigned>(source_.feed)];
    if(!have_||!p.clock(epoch_,at,end)||now<at||now-at>150||
       !Worker::fresh(latest_,epoch_,source_.rate,end,source_.rate*150u/1000u)){
      signalHub().publish(Frame{});return;
    }
    signalHub().publish(latest_.frame);
  }
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_WITNESS)
  // Read only, on the owner/desk thread; no producer calls or pointer identity exposed.
  struct Witness {
    bool selected=false,have=false,fresh=false,clockOK=false;
    unsigned feed=0,rate=0;
    std::uint64_t epoch=0,frameEpoch=0,at=0,end=0,frameEnd=0,discontinuities=0;
  };
  Witness witness(std::uint64_t now) const noexcept {
    Witness out;
    out.selected=selected_.load(std::memory_order_acquire)!=0;
    out.have=have_;out.epoch=epoch_;
    if(!out.selected || !source_.identity)return out;
    out.feed=static_cast<unsigned>(source_.feed);out.rate=source_.rate;
    const auto& p=producers_[out.feed];
    out.clockOK=p.clock(epoch_,out.at,out.end);
    if(have_){out.frameEpoch=latest_.epoch;out.frameEnd=latest_.frame.sampleEnd;out.discontinuities=latest_.discontinuities;}
    out.fresh=have_&&out.clockOK&&now>=out.at&&now-out.at<=150&&Worker::fresh(latest_,epoch_,source_.rate,out.end,source_.rate*150u/1000u);
    return out;
  }
#endif
  std::uint64_t droppedFrames(Feed f) const noexcept {
    return producers_[static_cast<unsigned>(f)].droppedFrames.load(std::memory_order_relaxed);
  }
};
}
