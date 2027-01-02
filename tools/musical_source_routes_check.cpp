#include "../native/core/musical_source_routes.hpp"
#include "../native/engine/liquid_generators.hpp"
#include "../native/engine/liquid_gpu_plan.hpp"
#include "../native/engine/filament_gpu_plan.hpp"
#include <cstring>
#include <memory>
#include <iostream>
namespace sm=deckboy::source_music;
namespace music=deckboy::experimental::musical;
namespace liquid=deckboy::liquid;
void ck(bool b,const char* s){if(!b){std::cerr<<"FAIL "<<s<<'\n';std::exit(1);}}
int main(){
  music::Runtime rt;
  music::RouteConfig cfg;cfg.depth=4;
  std::array<sm::Reading,3> readings{};
  unsigned checked=0;
  std::array<std::string,5> uuids;
  std::array<liquid::Settings,5> bases;
  std::array<sm::Identity,5> sources;
  for(unsigned m=0;m<5;++m){
    uuids[m]="source-"+std::to_string(m);
    auto base=bases[m];auto& cue=sources[m];cue=sm::identity(uuids[m],liquid::ids[m],base,0);
    ck(cue.mode==static_cast<int>(m),"mode exact");
    ck(sm::resolve(cue,base,readings,true)==0,"default off");
    ck(!music::MultiRouteHub::validKey(sm::key(cue,3)),"discrete/history not admitted");
    for(unsigned slot=0;slot<3;++slot){
      auto k=sm::key(cue,slot);cfg.source=static_cast<music::RouteSource>(slot);
      ck(sm::owns(cue,k)&&sm::bind(cue,k,cfg),"typed bind");
      auto wrong=cue;wrong.cueUuid="copied-cue";ck(!sm::owns(wrong,k),"wrong UUID");
      wrong=cue;wrong.mode=(m+1)%5;ck(!sm::owns(wrong,k),"wrong mode");
      wrong=cue;wrong.seed=1234u;ck(!sm::owns(wrong,k),"wrong seed");
      wrong=cue;wrong.mode=-1;ck(!sm::owns(wrong,k),"wrong kind");
    }
  }
  // Shared table supports effects and sources without domain collision.
  ck(music::multiRouteHub().bind({"source-0",99,1,1},cfg),"effect domain still valid");
  ck(music::multiRouteHub().snapshot()->count==16,"shared bounded capacity");
  rt.setChladniSessionEnabled(true);rt.setMultiRouteMode(true);
  auto live=bases[0];ck(sm::resolve(sources[0],live,readings,true)==3,"actual demand");
  const music::Source source{music::Feed::Live,209,48000};
  rt.selectChladni(1,source);ck(rt.wanted(music::Feed::Live),"selected worker demanded");
  std::array<int16_t,512> pcm{};std::uint64_t now=2;
  for(unsigned j=0;j<100;j++){
    for(unsigned k=0;k<256;k++){const double t=(j*256+k)/48000.;
      const double v=.44*std::sin(2*liquid::pi*80*t)+.27*std::sin(2*liquid::pi*1200*t)+.17*std::sin(2*liquid::pi*6500*t);
      pcm[k*2]=pcm[k*2+1]=static_cast<int16_t>(v*30000.);}
    rt.push(source.feed,source.identity,pcm.data(),256,now);std::this_thread::sleep_for(std::chrono::milliseconds(2));rt.poll(now);now+=5;
  }
  live=bases[0];sm::resolve(sources[0],live,readings,true);
  ck(live.scale>bases[0].scale&&live.intensity>bases[0].intensity,"actual PCM bass and mids source values");
  // Inject independent valid feature frames to prove every actual renderer
  // output responds (including the transient-based Kick route) deterministically.
  music::Frame f;f.bass=.72f;f.beat=.81f;f.mid=.66f;f.treble=.82f;
  music::multiRouteHub().advance(f,now);
  for(unsigned m=0;m<5;++m){
    auto& cue=sources[m];auto base=bases[m];live=base;
    ck(sm::resolve(cue,live,readings,true)==3,"three routes on source");
    std::array<sm::Reading,3> passive{};auto offline=base;
    ck(sm::resolve(cue,offline,passive,false)==3,"non-demanding preview");
    ck(offline.scale==base.scale&&offline.turbulence==base.turbulence&&offline.intensity==base.intensity,"offline no mutation");
    ck(live.seed==base.seed&&live.speed==base.speed&&live.density==base.density&&live.colour==base.colour,"unsafe controls untouched");
    std::vector<uint8_t>a,b;
    ck(liquid::render(static_cast<liquid::Mode>(m),liquid::forCue(base,cue.cueUuid),2.4,96,64,a,true),"base render");
    for(unsigned slot=0;slot<3;++slot){
      auto one=base;*sm::control(one,slot)=*sm::control(live,slot);
      ck(*sm::control(one,slot)>*sm::control(base,slot),"live > base");
      ck(readings[slot].live==passive[slot].live,"readout exact");
      ck(liquid::render(static_cast<liquid::Mode>(m),liquid::forCue(one,cue.cueUuid),2.4,96,64,b,true)&&a!=b,"actual pixels respond");
      const auto mode=static_cast<liquid::Mode>(m);
      auto effective=liquid::forCue(one,cue.cueUuid);
      if(mode!=liquid::Mode::FilamentTrails){
        liquid::gpu::Params gpu{};
        ck(liquid::gpu::make(mode,effective,2.4,96,64,gpu,true)&&liquid::gpu::valid(gpu),"GPU4 exact valid plan");
        ck(gpu.seed==cue.seed&&gpu.timeHueScaleIntensity.x==2.4f&&gpu.timeHueScaleIntensity.z==one.scale&&
           gpu.timeHueScaleIntensity.w==one.intensity&&gpu.densityTurbulence.x==base.density&&
           gpu.densityTurbulence.y==one.turbulence,"GPU4 same seed, integrated phase, controls");
      }else {
        liquid::gpu::SegmentPlan before{},after{};
        ck(liquid::gpu::makeFilaments(liquid::forCue(base,cue.cueUuid),2.4,before,true)&&
           liquid::gpu::makeFilaments(effective,2.4,after,true)&&before.size==after.size,"Filament same topology");
        bool changed=false;for(std::size_t i=0;i<before.size;++i){
          const auto& p=before.segments[i];const auto& q=after.segments[i];
          if(p.endpoints.x!=q.endpoints.x||p.endpoints.y!=q.endpoints.y||
             p.endpoints.z!=q.endpoints.z||p.endpoints.w!=q.endpoints.w||p.colourAlpha.w!=q.colourAlpha.w){changed=true;break;}
        }ck(changed,"Filament plan responds to same setting");
        // The merged native backend consumes the bounded typed Filament
        // wrapper, not just the independent analytical SegmentPlan.
        auto nativePlan=std::make_unique<liquid::gpu::filament::Plan>();
        ck(liquid::gpu::filament::make(effective,2.4,96,64,*nativePlan,true)&&
           liquid::gpu::filament::valid(*nativePlan),"Filament native dispatch ABI valid");
        ck(nativePlan->u.width==96&&nativePlan->u.height==64&&nativePlan->u.stage==0&&
           nativePlan->u.count==after.size&&std::memcmp(nativePlan->geometry.segments.data(),
           after.segments.data(),after.size*sizeof(liquid::gpu::Segment))==0,
           "Filament native dispatch consumes exact modulated geometry");
      }
      cue.manualMask=1u<<slot;
      auto manual=base;sm::resolve(cue,manual,readings,true);
      ck(*sm::control(manual,slot)==*sm::control(base,slot),"manual priority");
      cue.manualMask=0;auto inspectBase=base;sm::resolve(cue,inspectBase,readings,false);
      ++checked;
    }
  }
  // Owner retires route on effective-seed replacement; restoring the old
  // source does not revive the discarded route. Effects survive source prune.
  const auto old=sources[1];sources[1].seed=1234u;
  ck(music::multiRouteHub().prune([&](const music::RouteKey& k){
    if(!sm::isSource(k))return true;
    for(const auto& id:sources)if(sm::owns(id,k))return true;
    return false;
  }),"owner source retirement");
  sources[1]=old;live=bases[1];ck(sm::resolve(sources[1],live,readings,true)==0,"no revive after source replaced");
  ck(music::multiRouteHub().snapshot()->count==13,"effect retained");
  rt.poll(now+400);live=bases[0];sm::resolve(sources[0],live,readings,true);
  ck(live.scale==bases[0].scale&&live.intensity==bases[0].intensity,"stale signal returns base");
  rt.setChladniSessionEnabled(false);live=bases[0];ck(sm::resolve(sources[0],live,readings,true)==0,"master off");
  ck(music::multiRouteHub().eraseOwner(sources[0].cueUuid)&&music::multiRouteHub().snapshot()->count==9,"cue owner clear removes effect and source");
  ck(music::multiRouteHub().clear(),"clear");
  std::cout<<"PASS "<<checked<<" native liquid source parameter pixel and GPU-plan proofs; exact mode, UUID, seed; manual precedence; stale and off dry; offline no mutation\n";
}
