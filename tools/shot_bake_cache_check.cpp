// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/shot_bake_cache.hpp"
#include <array>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <thread>

using namespace deckboy::core::shotbake;
namespace {
int checks = 0;
void check(bool pass, const char* what) {
  ++checks;
  if (!pass) { std::cerr << "FAIL: " << what << "\n"; std::exit(1); }
}
Digest digest(std::uint8_t v) { Digest d{}; d.fill(v); return d; }
Key key(std::uint8_t revision = 1) {
  Key k;
  k.projectId = "show-uuid";
  k.cueUuid = "cue-uuid";
  k.inputs = Inputs::Deterministic;
  k.sourceContent = digest(1);
  k.orderedEffects = digest(2);
  k.parameterValues = digest(revision);
  k.masksAndAssets = digest(4);
  k.inputSequence = digest(5);
  k.renderer = digest(6);
  k.firstFrame = 17;
  k.frameCount = 3;
  k.fpsNumerator = 24;
  k.fpsDenominator = 1;
  k.width = 4;
  k.height = 2;
  return k;
}
std::array<std::uint8_t,32> pixels(std::uint8_t marker) {
  std::array<std::uint8_t,32> p{};
  p.fill(marker);
  return p;
}
void fill(Stage& stage, std::uint8_t marker) {
  for (std::uint32_t i=0; i<3; ++i) {
    const auto p = pixels(static_cast<std::uint8_t>(marker+i));
    check(stage.put(i,p), "put each exact frame");
  }
}
bool allFrames(const Read& r, std::uint8_t marker) {
  if (!r.clip) return false;
  for (std::uint32_t i=0;i<3;++i) {
    const auto p = r.clip->frame(i);
    if (p.size()!=32 || !std::all_of(p.begin(),p.end(),[&](auto x){return x==marker+i;})) return false;
  }
  return true;
}
}
int main() {
  auto k = key();
  check(payloadBytes(k) == 96, "exact packed RGBA8 byte count");
  auto invalid = k; invalid.width = 0; check(!payloadBytes(invalid), "zero width rejected");
  invalid = k; invalid.width = 8192; invalid.height = 8192; invalid.frameCount=3600;
  check(!payloadBytes(invalid), "oversize and overflow bounded");
  invalid = k; invalid.firstFrame = std::numeric_limits<std::int64_t>::max();
  check(!payloadBytes(invalid), "frame range overflow rejected");
  invalid = k; invalid.projectId.assign(97,'x'); check(!payloadBytes(invalid), "oversized identity rejected");
  invalid = k; invalid.cueUuid = "bad\n"; check(!payloadBytes(invalid), "control character rejected");
  invalid = k; invalid.inputs=Inputs::LiveExternal; check(!payloadBytes(invalid), "unfrozen live inputs rejected");
  invalid = k; invalid.inputSequence={}; check(!payloadBytes(invalid), "missing frozen/none dependency fingerprint rejected");
  invalid = k; invalid.domain=Domain::EffectGroup; check(!payloadBytes(invalid), "group ID required");
  invalid.effectGroupUuid="group-uuid"; check(payloadBytes(invalid)==96, "staged group key valid");
  invalid.inputs=Inputs::FrozenExternal; check(payloadBytes(invalid)==96, "explicitly frozen live sequence valid");
  invalid = k; invalid.formatVersion=2; check(!payloadBytes(invalid), "unknown pixel schema rejected");
  invalid = k; invalid.fpsDenominator=0; check(!payloadBytes(invalid), "invalid clock rejected");
  Cache cache(65536);
  check(cache.read(k,Use::PreferFresh,Purpose::Program).result==Result::Live,"unbaked live");
  auto s = cache.begin(k,Quality::ExactPixels);
  check(bool(s), "explicit bounded stage begins");
  check(cache.residentBytes()==96+3+metadataCharge,"stage budget charged");
  check(cache.read(k,Use::PreferFresh,Purpose::Program).result==Result::Live,"no partial publication");
  auto p=pixels(10);
  check(!s->put(3,p),"out of range frame rejected");
  check(!s->put(0,std::span<const std::uint8_t>(p.data(),31)),"wrong stride rejected");
  check(s->put(0,p),"valid frame");
  check(!s->put(0,p),"duplicate rejected");
  check(!cache.publish(std::move(*s)),"incomplete generation rejected");
  check(s->put(1,pixels(11)) && s->put(2,pixels(12)),"remaining frames");
  check(cache.publish(std::move(*s)),"complete publication");
  check(!cache.publish(std::move(*s)),"cannot publish twice");
  auto pinned=cache.read(k,Use::PreferFresh,Purpose::Program);
  check(pinned.result==Result::Fresh && allFrames(pinned,10),"fresh program exact immutable frames");
  check(pinned.clip->frame(3).empty(),"out of range read rejected");
  check(cache.read(k,Use::AlwaysLive,Purpose::Preview).result==Result::Live,"compare bypass retains bake");
  check(cache.read(k,Use::PreferFresh,Purpose::Export).result==Result::Fresh,"exact fresh export");
  auto k2=key(7);
  cache.desire(k2);
  check(cache.read(k,Use::PreferFresh,Purpose::Program).result==Result::Live,"stale caller key denied after edit");
  check(cache.read(k2,Use::PreferFresh,Purpose::Program).result==Result::Live,"new key live");
  check(cache.read(k2,Use::HoldStalePreview,Purpose::Program).result==Result::Live,"never stale program");
  check(cache.read(k2,Use::HoldStalePreview,Purpose::Export).result==Result::Live,"never stale export");
  check(cache.read(k2,Use::PreferFresh,Purpose::Preview).result==Result::Live,"stale preview requires explicit hold");
  auto old=cache.read(k2,Use::HoldStalePreview,Purpose::Preview);
  check(old.result==Result::StalePreview && allFrames(old,10),"explicit stale preview same owner and geometry");
  auto live=k2;live.inputs=Inputs::LiveExternal;cache.desire(live);
  check(cache.read(k,Use::PreferFresh,Purpose::Program).result==Result::Live,"live edit explicitly invalidates prior cache");
  check(cache.read(live,Use::HoldStalePreview,Purpose::Preview).result==Result::Live,"live input cannot substitute stale preview");
  auto other=k2;other.cueUuid="another-cue";cache.desire(other);
  check(cache.read(other,Use::HoldStalePreview,Purpose::Preview).result==Result::Live,"cross-cue stale preview denied");
  other=k2;other.width=5;cache.desire(other);
  check(cache.read(other,Use::HoldStalePreview,Purpose::Preview).result==Result::Live,"cross-shape stale preview denied");
  // Every key field changes identity, even if owner/range match.
  auto mutate=[&](Key changed){check(changed!=k,"every identity dimension compares exactly");};
  other=k;other.projectId="other";mutate(other);
  other=k;other.sourceContent=digest(8);mutate(other);
  other=k;other.orderedEffects=digest(8);mutate(other);
  other=k;other.parameterValues=digest(8);mutate(other);
  other=k;other.masksAndAssets=digest(8);mutate(other);
  other=k;other.inputSequence=digest(8);mutate(other);
  other=k;other.renderer=digest(8);mutate(other);
  other=k;other.fpsNumerator=25;mutate(other);
  other=k;other.firstFrame=18;mutate(other);
  other=k;other.frameCount=4;mutate(other);
  other=k;other.domain=Domain::EffectGroup;other.effectGroupUuid="group";mutate(other);
  // Stale workers, cancellation, supersession, foreign owner.
  auto stale=cache.begin(k2,Quality::ExactPixels);check(bool(stale),"first new worker");fill(*stale,20);
  auto newer=cache.begin(k2,Quality::PreviewOnly);check(bool(newer),"second new worker");fill(*newer,30);
  check(!cache.publish(std::move(*stale)),"superseded same-key generation rejected");
  check(cache.publish(std::move(*newer)),"new approximate preview published");
  check(allFrames(cache.read(k2,Use::PreferFresh,Purpose::Preview),30),"approximate preview accepted");
  check(cache.read(k2,Use::PreferFresh,Purpose::Program).result==Result::Live,"approximate never program");
  check(cache.read(k2,Use::PreferFresh,Purpose::Export).result==Result::Live,"approximate never export");
  check(allFrames(pinned,10),"old pinned reader bytes remain immutable");
  auto cancelled=cache.begin(k2,Quality::ExactPixels);check(bool(cancelled),"cancel target begins");fill(*cancelled,40);
  check(cache.cancel(cancelled->generation()),"cancel current generation");
  check(!cache.publish(std::move(*cancelled)),"cancelled generation rejected");
  auto changed=cache.begin(k2,Quality::ExactPixels);check(bool(changed),"edit target begins");fill(*changed,50);
  cache.desire(other);
  check(!cache.publish(std::move(*changed)),"changed identity invalidates in-flight bake");
  Cache foreign(65536);
  auto alien=foreign.begin(k2,Quality::ExactPixels);check(bool(alien),"foreign worker");fill(*alien,60);
  check(!cache.publish(std::move(*alien)),"foreign budget/owner rejected");
  // Tight budget includes old snapshots pinned by readers and in-flight stages.
  const std::size_t charge=96+3+metadataCharge;
  Cache tight(charge*2);
  auto a=tight.begin(k,Quality::ExactPixels);check(bool(a),"tight first stage");fill(*a,70);
  check(tight.publish(std::move(*a)),"tight first publish");
  auto held=tight.read(k,Use::PreferFresh,Purpose::Program);
  auto b=tight.begin(k2,Quality::ExactPixels);check(bool(b),"budget fits current+stage");fill(*b,80);
  check(tight.publish(std::move(*b)),"tight second publish");
  check(tight.residentBytes()==charge*2,"reader-pinned older generation counted");
  auto denied=tight.begin(key(9),Quality::ExactPixels);
  check(!denied,"third generation budget refused");
  check(tight.read(k2,Use::PreferFresh,Purpose::Program).result==Result::Live,"failed new desired bake fails live, not old program");
  held={};
  check(tight.residentBytes()==charge,"old reader releases budget");
  auto allowed=tight.begin(key(9),Quality::ExactPixels);check(bool(allowed),"budget liberated after reader drops");
  tight.discard();
  check(tight.read(key(9),Use::PreferFresh,Purpose::Preview).result==Result::Live,"discard clears published state");
  check(tight.residentBytes()==charge,"discard retains only staging charge");
  allowed.reset();check(tight.residentBytes()==0,"abandoned stage releases budget");
  // Concurrent writer/reader: every visible publication contains exactly all
  // three frames for one generation, and readers never see staged bytes.
  Cache race(1024*1024);std::atomic<bool> done{false};std::atomic<bool> good{true};
  std::thread reader([&] {
    while(!done.load(std::memory_order_acquire)) {
      auto r=race.read(k,Use::PreferFresh,Purpose::Program);
      if (r.clip) {
        const auto p0=r.clip->frame(0);
        if (p0.empty() || !allFrames(r,p0[0])) good.store(false,std::memory_order_release);
      }
    }
  });
  for (unsigned i=1;i<=100;++i) {
    auto stage=race.begin(k,Quality::ExactPixels);
    check(bool(stage),"concurrent bounded stage");
    fill(*stage,static_cast<std::uint8_t>(i));
    check(race.publish(std::move(*stage)),"concurrent complete publish");
  }
  done.store(true,std::memory_order_release);reader.join();
  check(good.load(std::memory_order_acquire),"concurrent readers see coherent complete generations");
  check(allFrames(race.read(k,Use::PreferFresh,Purpose::Program),100),"last generation exact");
  race.discard();check(race.residentBytes()==0,"all final references released");
  // A second independent reader sees either a complete correct current key
  // or Live while desired identity changes. No same-slot aliasing.
  Cache cycling(1024*1024);std::atomic<bool> stop{false};std::atomic<bool> matched{true};
  std::thread changingReader([&] {
    while(!stop.load(std::memory_order_acquire)) {
      for (auto request : {k,k2}) {
        auto r=cycling.read(request,Use::PreferFresh,Purpose::Program);
        if (r.clip && (r.clip->key()!=request || !allFrames(r,request==k ? 10 : 20)))
          matched.store(false,std::memory_order_release);
      }
    }
  });
  for (unsigned i=0;i<60;i++) {
    const auto request=i%2 ? k2 : k;
    auto stage=cycling.begin(request,Quality::ExactPixels);
    check(bool(stage),"different-key concurrent stage");
    fill(*stage,request==k ? 10 : 20);
    check(cycling.publish(std::move(*stage)),"different-key complete publish");
  }
  stop.store(true,std::memory_order_release);changingReader.join();
  check(matched.load(std::memory_order_acquire),"concurrent changing identity never aliases a cache");
  cycling.discard();check(cycling.residentBytes()==0,"cycling references released");
  std::shared_ptr<const Clip> escaped;
  {
    Cache shortLife(65536);auto stage=shortLife.begin(k,Quality::ExactPixels);
    check(bool(stage),"lifetime stage");fill(*stage,90);check(shortLife.publish(std::move(*stage)),"lifetime publish");
    escaped=shortLife.read(k,Use::PreferFresh,Purpose::Preview).clip;
  }
  check(escaped && escaped->frame(2)[0]==92,"reader lease remains valid after controller destroyed");
  escaped.reset();
  std::cout << "PASS " << checks << " shot-bake cache checks\n";
}
