#include "../native/core/cue_effects.hpp"
#include <iostream>
using namespace deckboy::effects;
using namespace deckboy::experimental::musical;
void ck(bool b,const char* s){if(!b){std::cerr<<"FAIL "<<s<<"\n";std::exit(1);}}
int main(){
  MultiRouteHub bounded;RouteConfig c;
  for(unsigned i=0;i<maxMultiRoutes;i++)ck(bounded.bind({"cue-"+std::to_string(i),i+1,1,4},c),"bounded bind");
  ck(!bounded.bind({"overflow",99,1,4},c)&&bounded.snapshot()->count==64,"bounded overflow");
  const auto old=bounded.snapshot();Frame frame;frame.bass=.8f;bounded.advance(frame,2);
  ck(bounded.value(*old,0)>.79f,"generation envelope");
  ck(bounded.eraseOwner("cue-0")&&bounded.snapshot()->count==63&&bounded.value(*old,0)==0,"stale snapshot generation neutral");
  ck(bounded.bind({"new",999,1,4},c),"capacity reused");
  // Reclaim stale definitions repeatedly; no leaked fixed-slot capacity.
  for(unsigned turn=0;turn<20;++turn){
    ck(bounded.prune([](const RouteKey&){return false;})&&bounded.snapshot()->count==0,"owner prunes orphans");
    for(unsigned i=0;i<maxMultiRoutes;++i)ck(bounded.bind({"turn-"+std::to_string(turn)+"-"+std::to_string(i),i+1,1,4},c),"bounded turnover rebind");
  }
  ck(bounded.clear()&&bounded.snapshot()->count==0,"owner clear");
  // Replacing a cue's effect stack cannot retire independently owned source routes.
  const RouteKey sourceKey{"generator",0,0x10000u,0,123u};
  const RouteKey oldEffect{"generator",5,1,4},otherEffect{"other",6,1,4};
  ck(bounded.bind(sourceKey,c)&&bounded.bind(oldEffect,c)&&bounded.bind(otherEffect,c),"mixed source/effect owners");
  const auto priorDefs=bounded.snapshot();bounded.advance(frame,4);
  ck(bounded.eraseEffectOwner("generator")&&bounded.snapshot()->count==2,"effect replacement only retires effects");
  auto remaining=bounded.snapshot();
  ck(remaining->entries[0].key==sourceKey&&remaining->entries[1].key==otherEffect,"source and other effect preserved");
  ck(bounded.value(*priorDefs,1)==0,"retired effect generation neutral");
  ck(bounded.eraseOwner("generator")&&bounded.snapshot()->count==1&&bounded.snapshot()->entries[0].key==otherEffect,"full cue deletion still retires source");
  ck(bounded.clear(),"clear mixed owners");
  ck(programMusicalAdmission(true,false)&&!programMusicalAdmission(true,true)&&
     !programMusicalAdmission(false,false)&&!programMusicalAdmission(false,true),"program vs held-off admission truth table");
  Runtime rt;rt.setChladniSessionEnabled(true);rt.setMultiRouteMode(true);
  CueEffect vignette;vignette.kind=CueEffectKind::Vignette;vignette.amount=.45f;vignette.paramA=.3f;vignette.paramB=.4f;
  CueEffect solar;solar.kind=CueEffectKind::Solarise;solar.amount=.45f;solar.paramA=.4f;solar.paramB=.3f;
  CueEffect ripple;ripple.kind=CueEffectKind::Ripple;ripple.amount=.45f;ripple.paramA=.3f;
  std::vector<CueEffect> stack{vignette,solar,ripple},out;
  c={};c.depth=4;ck(bindMusicalRoute("cue-1",stack,0,0,c),"vignette A route");
  c.depth=0;c.attack=1;c.release=2;ck(bindMusicalRoute("cue-1",stack,0,4,c),"same effect independent amount route");
  c.source=RouteSource::Mids;c.depth=2;c.attack=0;c.release=0;ck(bindMusicalRoute("cue-1",stack,1,1,c),"mid solarise route");
  c.source=RouteSource::Highs;c.depth=1;ck(bindMusicalRoute("cue-1",stack,2,0,c),"high ripple route");
  ck(stack[0]==vignette&&stack[1]==solar&&stack[2]==ripple,"runtime token not look equality");
  ck(!bindMusicalRoute("cue-1",stack,2,1,c),"ripple speed not admitted");
  CueEffect bad;bad.kind=CueEffectKind::Strobe;ck(musicalContinuousSlots(bad)==0,"strobe excluded");
  bad.kind=CueEffectKind::Kaleidoscope;ck(!musicalSlotEligible(bad,0)&&!musicalSlotEligible(bad,1),"discrete/rotation excluded");
  ck(!modulateCueEffectStack(stack,0,0,out,0,true,"different-cue"),"wrong cue no alias");
  ck(!modulateCueEffectStack(stack,0,0,out),"offline no bind");
  // Audition/preload may own a decoded still, but are held off program. The
  // preview's own resolver must neither animate nor demand a musical feed.
  const bool audition=programMusicalAdmission(true,true);
  ck(!cueEffectStackHasLfo(stack,audition,"cue-1")&&!modulateCueEffectStack(stack,0,0,out,0,audition,"cue-1"),"held-off preview dry");
  constexpr Source held{Feed::Playlist,313,48000};
  rt.selectChladni(1,held);ck(!rt.wanted(Feed::Playlist),"held-off preview creates no worker demand");
  ck(modulateCueEffectStack(stack,0,0,out,0,programMusicalAdmission(true,false),"cue-1"),"actual scoped native resolver demand");
  constexpr Source source{Feed::Live,209,48000};rt.selectChladni(1,source);ck(rt.wanted(Feed::Live),"demand worker");
  std::array<int16_t,512> pcm{};std::uint64_t now=2;
  for(unsigned j=0;j<100;j++) {
    for(unsigned k=0;k<256;k++){const double t=(j*256+k)/48000.;
      const double v=.42*std::sin(2*pi*80*t)+.25*std::sin(2*pi*1200*t)+.17*std::sin(2*pi*6500*t);
      pcm[k*2]=pcm[k*2+1]=static_cast<int16_t>(v*30000.);}
    rt.push(source.feed,source.identity,pcm.data(),256,now);std::this_thread::sleep_for(std::chrono::milliseconds(2));rt.poll(now);now+=5;
  }
  ck(modulateCueEffectStack(stack,0,0,out,0,true,"cue-1"),"four simultaneous routes");
  ck(out[0].paramA>stack[0].paramA&&out[0].amount>stack[0].amount&&out[1].paramB>stack[1].paramB&&out[2].paramA>stack[2].paramA,"four independent real PCM envelopes");
  ck(out[0].paramA-stack[0].paramA>out[0].amount-stack[0].amount,"same source different depth");
  std::array<MusicalBaseLive,maxMultiRoutes> display{};ck(musicalRouteReadout("cue-1",stack,display)==4,"display four routes");
  for(unsigned i=0;i<4;++i){
    bool match=false;for(const auto& fx:out)if(fx.musicalRouteToken==display[i].effectToken){match=musicalSlotBase(fx,display[i].slot)==display[i].live;break;}
    ck(match,"base/live readout exact");
  }
  CueEffectContext ctx;ctx.width=64;ctx.height=48;std::vector<uint8_t> a(64*48*4),b;for(size_t i=0;i<a.size();++i)a[i]=static_cast<uint8_t>(i*29+3);
  b=a;applyCueEffectStack(a,stack,ctx);applyCueEffectStack(b,out,ctx);ck(a!=b,"actual native pixels change");
  auto token=stack[0].musicalRouteToken;
  std::swap(stack[0],stack[2]);ck(modulateCueEffectStack(stack,0,0,out,0,true,"cue-1")&&out[2].musicalRouteToken==token&&out[2].paramA>stack[2].paramA,"reorder follows stable token");
  stack[2].lfo[0].on=true;ck(musicalRouteReadout("cue-1",stack,display)==3,"manual slot overrides only one route");stack[2].lfo[0].on=false;
  stack.push_back(stack[2]);ck(musicalRouteReadout("cue-1",stack,display)==2,"duplicate token fails neutral");stack.pop_back();
  auto copy=stack;clearMusicalEffectTokens(copy);ck(musicalRouteReadout("cue-1",copy,display)==0,"explicit pasted stack dry");
  auto replaced=stack;replaced[2].musicalRouteToken=nextEffectRouteToken();ck(musicalRouteReadout("cue-1",replaced,display)==2,"replacement token not alias");
  rt.poll(now+300);ck(musicalRouteReadout("cue-1",stack,display)==4,"stale readout available");for(unsigned i=0;i<4;i++)ck(display[i].base==display[i].live,"stale base only");
  // When the focused playlist is held off output, owner selection is empty,
  // so the previously selected input and route envelopes cannot leak.
  rt.selectChladni(now+301,{});ck(!rt.wanted(Feed::Live)&&!rt.wanted(Feed::Playlist),"empty/held-off feed selection stops worker");
  ck(!modulateCueEffectStack(stack,0,0,out,0,audition,"cue-1"),"audition remains dry after active signal");
  rt.setMultiRouteMode(false);ck(!modulateCueEffectStack(stack,0,0,out,0,true,"cue-1"),"global mode leaves per-cue routes dry");
  ck(!rt.wanted(Feed::Live),"scope change stops worker");
  rt.setMultiRouteMode(true);rt.selectChladni(now+301,source);ck(!rt.wanted(Feed::Live),"scope rearm no stale demand");
  rt.setChladniSessionEnabled(false);ck(!modulateCueEffectStack(stack,0,0,out,0,true,"cue-1"),"off dry");
  rt.setMultiRouteMode(false);ck(multiRouteHub().clear(),"clear definitions");std::cout<<"PASS 64 bounded immutable routes, actual simultaneous 4 routes/3 effects with real PCM, exact base/live, pixels, stale generation/cue/token, reorder, duplicate/copy/replacement/manual/off/offline\n";
}
