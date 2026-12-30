// SPDX-License-Identifier: MIT
#pragma once
#include "musical_worker.hpp"
#include "../core/shared_slot.hpp"
#include <bit>
#include <memory>
#include <string>
#include <string_view>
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
  bool begin(std::uint64_t now) noexcept {
    if(asked_.exchange(false,std::memory_order_relaxed)){seen_=true;lastAsk_=now;}
    return seen_&&now>=lastAsk_&&now-lastAsk_<1000;
  }
  void clearDemand() noexcept { asked_.store(false,std::memory_order_relaxed);seen_=false;lastAsk_=0; }
  void publish(const Frame& f) noexcept {
    const float v[]{f.level,f.bass,f.mid,f.treble,f.energy,f.beat,f.hit,f.drop,f.centroid,f.width,f.silence,f.flux};
    for(unsigned i=0;i<values_.size();++i)values_[i].store(v[i],std::memory_order_relaxed);
  }
};
inline SignalHub& signalHub(){static SignalHub h;return h;}
// Owner-only session selector; never persisted or enabled by environment.
inline std::atomic<bool>& chladniSessionSelection() noexcept {
  static std::atomic<bool> enabled{false};return enabled;
}
inline bool chladniSessionEnabled() noexcept {
  return chladniSessionSelection().load(std::memory_order_acquire);
}
// One bounded session route. Immutable packed configuration avoids an index
// into editable cue stacks; all matching active effects are explicitly scoped
// by selected kind/parameter. No project serialization or callback work.
enum class RouteTarget : unsigned { ChladniGlow, VignetteAmount, RippleAmount, SolariseAmount, Count };
enum class RouteSource : unsigned { Bass, KickOnset, Mids, Highs, Count };
struct RouteConfig {
  RouteTarget target=RouteTarget::ChladniGlow;
  RouteSource source=RouteSource::Bass;
  unsigned depth=1,attack=0,release=0;
  bool operator==(const RouteConfig&) const=default;
};
inline constexpr unsigned routeDepths[]={25,45,65,85,100};
inline constexpr unsigned routeAttacks[]={0,20,60,120};
inline constexpr unsigned routeReleases[]={0,80,200,400};
inline bool validRoute(RouteConfig c) noexcept {
  return static_cast<unsigned>(c.target)<static_cast<unsigned>(RouteTarget::Count)&&
    static_cast<unsigned>(c.source)<static_cast<unsigned>(RouteSource::Count)&&
    c.depth<std::size(routeDepths)&&c.attack<std::size(routeAttacks)&&c.release<std::size(routeReleases);
}
inline unsigned packRoute(RouteConfig c) noexcept {
  return static_cast<unsigned>(c.target)|(static_cast<unsigned>(c.source)<<4)|(c.depth<<8)|(c.attack<<12)|(c.release<<16);
}
inline RouteConfig unpackRoute(unsigned x) noexcept {
  RouteConfig c{static_cast<RouteTarget>(x&15),static_cast<RouteSource>((x>>4)&15),(x>>8)&15,(x>>12)&15,(x>>16)&15};
  return validRoute(c)?c:RouteConfig{};
}
inline std::atomic<unsigned>& routeSelection() noexcept {static std::atomic<unsigned> v{packRoute({})};return v;}
inline RouteConfig routeConfig() noexcept {return unpackRoute(routeSelection().load(std::memory_order_acquire));}
inline std::atomic<float>& routeEnvelope() noexcept {static std::atomic<float> v{0};return v;}
inline Signal routeSignal(RouteSource s) noexcept {
  switch(s){case RouteSource::KickOnset:return Signal::Beat;case RouteSource::Mids:return Signal::Mid;case RouteSource::Highs:return Signal::Treble;default:return Signal::Bass;}
}
inline float routeRaw(const Frame& f,RouteSource s) noexcept {
  switch(s){case RouteSource::KickOnset:return f.beat;case RouteSource::Mids:return f.mid;case RouteSource::Highs:return f.treble;default:return f.bass;}
}
inline float shapeRoute(float previous,float raw,unsigned elapsedMs,RouteConfig c) noexcept {
  if(!validRoute(c)||!std::isfinite(previous)||!std::isfinite(raw))return 0;
  raw=std::clamp(raw,0.f,1.f);previous=std::clamp(previous,0.f,1.f);
  const unsigned tau=raw>previous?routeAttacks[c.attack]:routeReleases[c.release];
  return tau?previous+(raw-previous)*static_cast<float>(1.-std::exp(-double(std::min(elapsedMs,150u))/tau)):raw;
}
inline float routeValue(float base,float envelope,RouteConfig c) noexcept {
  if(!validRoute(c)||!std::isfinite(base)||base<0||base>1||!std::isfinite(envelope)||envelope<=0)return base;
  return base+(1.f-base)*(routeDepths[c.depth]/100.f)*std::clamp(envelope,0.f,1.f);
}
inline float routePreview() noexcept {return routeEnvelope().load(std::memory_order_acquire);}
inline float requestRoute(RouteConfig c) noexcept {
  (void)signalHub().request(routeSignal(c.source));return routePreview();
}
// Per-cue session definitions are immutable between owner edits. Envelope
// slots carry generation tags; a reader of an old definition can never read
// a new route's value after an edit. The PCM callback does not touch this.
struct RouteKey {
  std::string cueUuid;
  std::uint64_t effectToken=0;
  unsigned effectKind=0,slot=0;
  // Source targets reserve a separate domain; zero effect token is never an effect.
  std::uint32_t sourceSeed=0;
  bool operator==(const RouteKey&) const=default;
};
struct MultiRouteEntry {RouteKey key;RouteConfig config;};
inline constexpr unsigned maxMultiRoutes=64;
struct MultiRouteDefinitions {
  std::uint32_t generation=1;unsigned count=0;
  std::array<MultiRouteEntry,maxMultiRoutes> entries{};
};
class MultiRouteHub {
  const std::shared_ptr<const MultiRouteDefinitions> empty_=std::make_shared<const MultiRouteDefinitions>();
  SharedSlot<const MultiRouteDefinitions> defs_;
  std::array<std::atomic<std::uint64_t>,maxMultiRoutes> values_{};
  std::uint64_t lastTick_=0;
  std::uint32_t generation_=1; // owner thread only, never wraps
  static std::uint64_t tagged(std::uint32_t g,float v) noexcept {
    return (static_cast<std::uint64_t>(g)<<32)|std::bit_cast<std::uint32_t>(v);
  }
  void zero(std::uint32_t g) noexcept {
    lastTick_=0;for(auto& v:values_)v.store(tagged(g,0.f),std::memory_order_release);
  }
  bool publish(std::shared_ptr<MultiRouteDefinitions> d) noexcept {
    if(generation_==UINT32_MAX)return false;
    d->generation=++generation_;zero(d->generation);defs_.store(std::move(d),std::memory_order_release);return true;
  }
public:
  MultiRouteHub(){defs_.store(empty_);zero(1);}
  auto snapshot() const noexcept {return defs_.load(std::memory_order_acquire);}
  static bool validKey(const RouteKey& k) noexcept {
    if(k.cueUuid.empty()||k.cueUuid.size()>96)return false;
    if(k.effectToken==0)return k.effectKind>=0x10000u&&k.effectKind<0x10005u&&k.slot<3&&k.sourceSeed!=0;
    return k.effectKind!=0&&k.effectKind<0x10000u&&k.slot<7&&k.sourceSeed==0;
  }
  // Owner edits allocate only bounded definitions. All other paths are read-only.
  bool bind(RouteKey k,RouteConfig c) {
    if(!validKey(k)||!validRoute(c))return false;
    c.target=RouteTarget::ChladniGlow; // target is the typed key, not pilot selection
    auto old=snapshot();unsigned i=0;for(;i<old->count;++i)if(old->entries[i].key==k)break;
    if(i==maxMultiRoutes)return false;
    if(i<old->count&&old->entries[i].config==c)return true;
    try {auto d=std::make_shared<MultiRouteDefinitions>(*old);
      d->entries[i]={std::move(k),c};if(i==d->count)++d->count;return publish(std::move(d));
    }catch(...){return false;}
  }
  bool erase(const RouteKey& k){
    auto old=snapshot();unsigned i=0;for(;i<old->count;++i)if(old->entries[i].key==k)break;
    if(i==old->count)return false;
    try{auto d=std::make_shared<MultiRouteDefinitions>(*old);
      for(unsigned j=i;j+1<d->count;++j)d->entries[j]=std::move(d->entries[j+1]);
      d->entries[--d->count]={};return publish(std::move(d));
    }catch(...){return false;}
  }
  // Remove all routes belonging to a replaced effect/cue in one bounded edit.
  bool eraseOwner(std::string_view cue,std::uint64_t token=0){
    auto old=snapshot();unsigned kept=0;for(unsigned i=0;i<old->count;++i)
      if(old->entries[i].key.cueUuid!=cue||(token&&old->entries[i].key.effectToken!=token))++kept;
    if(kept==old->count)return true;
    try{auto d=std::make_shared<MultiRouteDefinitions>();for(unsigned i=0;i<old->count;++i){const auto& e=old->entries[i];
      if(e.key.cueUuid!=cue||(token&&e.key.effectToken!=token))d->entries[d->count++]=e;}
      return publish(std::move(d));
    }catch(...){return false;}
  }
  // Explicit owner maintenance (before a bind menu), not a render or PCM
  // callback scan. Keep definitions for live identities even if bypassed or
  // temporarily manually modulated; discard only unowned/stale identities.
  template<class Keep> bool prune(Keep keep) {
    try{auto old=snapshot();std::array<bool,maxMultiRoutes> retained{};unsigned n=0;
      for(unsigned i=0;i<old->count;++i){retained[i]=keep(old->entries[i].key);if(retained[i])++n;}
      if(n==old->count)return true;
      auto d=std::make_shared<MultiRouteDefinitions>();
      for(unsigned i=0;i<old->count;++i)if(retained[i])d->entries[d->count++]=old->entries[i];
      return publish(std::move(d));
    }catch(...){return false;}
  }
  // Replacing the effect stack is not replacing its source. Zero token is
  // reserved for source targets; retain those while retiring effect identities.
  bool eraseEffectOwner(std::string_view cue) {
    return prune([&](const RouteKey& key){return key.cueUuid!=cue||key.effectToken==0;});
  }
  bool clear() noexcept {
    // Even an exhausted generation/allocation cannot retain old definitions
    // across a project restore. The preallocated empty snapshot has no entries.
    try{if(publish(std::make_shared<MultiRouteDefinitions>()))return true;}catch(...){}
    zero(0);defs_.store(empty_,std::memory_order_release);return false;
  }
  float value(const MultiRouteDefinitions& d,unsigned i) const noexcept {
    if(i>=d.count)return 0;
    const auto x=values_[i].load(std::memory_order_acquire);
    return static_cast<std::uint32_t>(x>>32)==d.generation?std::bit_cast<float>(static_cast<std::uint32_t>(x)):0.f;
  }
  float request(const MultiRouteDefinitions& d,unsigned i) noexcept {
    if(i>=d.count)return 0;
    (void)signalHub().request(routeSignal(d.entries[i].config.source));return value(d,i);
  }
  void clearValues() noexcept {auto d=snapshot();zero(d->generation);}
  void advance(const Frame& f,std::uint64_t now) noexcept {
    auto d=snapshot();if(!d->count)return;
    const auto dt=lastTick_&&now>=lastTick_?static_cast<unsigned>(std::min<std::uint64_t>(now-lastTick_,150)):4u;
    lastTick_=now;
    for(unsigned i=0;i<d->count;++i){const auto c=d->entries[i].config;
      values_[i].store(tagged(d->generation,shapeRoute(value(*d,i),routeRaw(f,c.source),dt,c)),std::memory_order_release);}
  }
};
inline MultiRouteHub& multiRouteHub(){static MultiRouteHub h;return h;}
inline std::atomic<bool>& multiRouteModeState() noexcept {static std::atomic<bool> v{false};return v;}
inline bool multiRouteMode() noexcept {return multiRouteModeState().load(std::memory_order_acquire);}
inline std::uint64_t nextEffectRouteToken() noexcept {
  static std::uint64_t token=0; // owner only; fail closed on exhaustion
  return token==UINT64_MAX?0:++token;
}
// The program monitor fallback may consume modulation; an audition/preload
// deliberately held off output may not request it or become a playlist feed.
inline constexpr bool programMusicalAdmission(bool onAir,bool heldOffOutput) noexcept {
  return onAir&&!heldOffOutput;
}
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
  std::uint64_t routeTick_=0;
  void clearRoute() noexcept {routeTick_=0;routeEnvelope().store(0,std::memory_order_release);multiRouteHub().clearValues();}
public:
  Runtime()=default;Runtime(const Runtime&)=delete;Runtime& operator=(const Runtime&)=delete;
  ~Runtime(){stop();}
  bool wanted(Feed f) const noexcept {
    return selected_.load(std::memory_order_acquire)!=0&&feed_.load(std::memory_order_relaxed)==static_cast<unsigned>(f);
  }
  // Owner only. Zero is disabled. No producer can call this or join a worker.
  void stop() noexcept {
    if(selected_.exchange(0,std::memory_order_acq_rel))worker_.stop();
    source_={};have_=false;clearRoute();signalHub().publish(Frame{});
  }
  // Owner-only. Clear stale demand, including across disable/re-enable.
  void setChladniSessionEnabled(bool enabled) noexcept {
    if(chladniSessionEnabled()==enabled)return;
    chladniSessionSelection().store(false,std::memory_order_release);
    stop();signalHub().clearDemand();
    chladniSessionSelection().store(enabled,std::memory_order_release);
  }
  void setMultiRouteMode(bool enabled) noexcept {
    if(multiRouteMode()==enabled)return;
    stop();signalHub().clearDemand();multiRouteModeState().store(enabled,std::memory_order_release);
  }
  bool setRouteConfig(RouteConfig c) noexcept {
    if(!validRoute(c))return false;
    if(c==routeConfig())return true;
    routeTick_=0;routeEnvelope().store(0,std::memory_order_release);routeSelection().store(packRoute(c),std::memory_order_release);return true;
  }
  void selectChladni(std::uint64_t now,Source s) {
    if(chladniSessionEnabled())select(now,s);
  }
  // Same source/clock validity as poll; no UI demand or worker creation.
  bool freshSignal(std::uint64_t now) const noexcept {
    if(!source_.identity||!have_)return false;
    std::uint64_t at=0,end=0;
    const auto& p=producers_[static_cast<unsigned>(source_.feed)];
    return p.clock(epoch_,at,end)&&now>=at&&now-at<=150&&
      Worker::fresh(latest_,epoch_,source_.rate,end,source_.rate*150u/1000u)&&
      latest_.frame.level>.001f&&latest_.frame.silence<.5f;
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
      clearRoute();signalHub().publish(Frame{});return;
    }
    signalHub().publish(latest_.frame);
    if(!chladniSessionEnabled()||latest_.frame.silence>=.5f||latest_.frame.level<=.001f){clearRoute();return;}
    const auto c=routeConfig();
    const unsigned dt=routeTick_&&now>=routeTick_?static_cast<unsigned>(std::min<std::uint64_t>(now-routeTick_,150)):4u;
    routeTick_=now;
    routeEnvelope().store(shapeRoute(routePreview(),routeRaw(latest_.frame,c.source),dt,c),std::memory_order_release);
    if(multiRouteMode())multiRouteHub().advance(latest_.frame,now);
  }
  std::uint64_t droppedFrames(Feed f) const noexcept {
    return producers_[static_cast<unsigned>(f)].droppedFrames.load(std::memory_order_relaxed);
  }
};
}
