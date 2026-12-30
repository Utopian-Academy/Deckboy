#include "../native/core/cue_effects.hpp"
#include <iostream>
#include <cstdlib>
using namespace deckboy::effects;
void ck(bool b,const char* p){if(!b){std::cerr<<"FAIL "<<p<<"\n";std::exit(1);}}
int main(int argc,char**){
  CueEffect fx; fx.kind=CueEffectKind::Chladni; fx.amount=0.9f;
  fx.paramA=.25f;fx.paramB=.7f;fx.paramC=.5f;fx.paramD=.15f;fx.paramE=0;
  std::vector<CueEffect> original{fx}, result;
  if(argc==1){
    ck(!cueEffectStackHasLfo(original,true),"default off gate");
    ck(!modulateCueEffectStack(original,0,0,result,0,true),"default off no copy");
    std::cout<<"PASS default off\n"; return 0;
  }
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
  using namespace deckboy::experimental::musical;
  Runtime rt;constexpr Source source{Feed::Live,123,48000};
  rt.selectChladni(0,source);ck(!rt.wanted(Feed::Live),"not requested");
  ck(!experimentalMusicalChladniEnabled(),"session starts off");
  rt.setChladniSessionEnabled(true);
  ck(experimentalMusicalChladniEnabled(),"settings owner enables");
  rt.selectChladni(0,source);ck(!rt.wanted(Feed::Live),"UI toggle does not create demand");
  ck(!rt.freshSignal(0),"waiting before actual PCM");
  ck(!cueEffectStackHasLfo(original),"offline gate unchanged");
  ck(!modulateCueEffectStack(original,0,0,result),"offline render no musical copy");
  ck(cueEffectStackHasLfo(original,true),"moving still gate");
  ck(modulateCueEffectStack(original,0,0,result,0,true),"real resolved stack");
  ck(result[0].paramD==fx.paramD,"neutral exact");
  rt.selectChladni(1,source);ck(rt.wanted(Feed::Live),"effect activates source");
  std::array<std::int16_t,512> pcm{};
  for(unsigned i=0;i<48;i++){
    for(unsigned k=0;k<256;k++)pcm[2*k]=pcm[2*k+1]=static_cast<int16_t>(20000*std::sin((i*256+k)*2*3.141592653589793*80/48000));
    rt.push(Feed::Live,123,pcm.data(),256,2+i*5);
    std::this_thread::sleep_for(std::chrono::milliseconds(3));rt.poll(2+i*5);
  }
  ck(rt.freshSignal(237),"fresh UI status from actual PCM");
  ck(modulateCueEffectStack(original,0,0,result,0,true),"live resolved");
  ck(result[0].paramD>fx.paramD && result[0].paramD<=.533f,"bounded bass glow");
  ck(original[0].paramD==fx.paramD,"immutable stored cue");
  std::vector<CueEffect> offline;ck(!modulateCueEffectStack(original,0,0,offline),"active bus cannot alter offline render");
  CueEffectContext c;c.width=64;c.height=48;
  std::vector<uint8_t> a(64*48*4,128),b=a;
  applyCueEffectStack(a,original,c);applyCueEffectStack(b,result,c);
  ck(a!=b,"actual native pixels differ");
  auto glow=result[0].paramD;
  rt.poll(500);ck(!rt.freshSignal(500),"stale UI returns waiting");modulateCueEffectStack(original,0,0,result,0,true);ck(result[0].paramD==fx.paramD,"stale neutral");
  original[0].bypassed=true;ck(!cueEffectStackHasLfo(original,true),"bypass");
  original[0]=fx; original[0].paramE=.5f;ck(!cueEffectStackHasLfo(original,true),"other styles untouched");
  original[0]=fx; original[0].lfo[3].on=true;ck(!experimentalMusicalChladniEligible(original[0]),"manual LFO wins");
  original[0]=fx; original[0].amount=0;ck(!cueEffectStackHasLfo(original,true),"zero effect unarmed");
  original[0]=fx;rt.setChladniSessionEnabled(false);
  ck(!experimentalMusicalChladniEnabled()&&!rt.wanted(Feed::Live)&&!rt.freshSignal(501),"settings owner disables immediately");
  ck(!modulateCueEffectStack(original,0,0,result,0,true),"off returns dry still gate");
  rt.setChladniSessionEnabled(true);rt.selectChladni(502,source);
  ck(!rt.wanted(Feed::Live),"re-enable has no stale demand");
  rt.setChladniSessionEnabled(false);std::cout<<"PASS real live producer to Chladni D/pixels, base="<<fx.paramD<<" glow="<<glow<<" stale/bypass/style/manual/off\n";
#else
  ck(false,"active build required");
#endif
}
