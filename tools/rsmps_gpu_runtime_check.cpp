#include "engine/rsmps_gpu_runtime.hpp"
#include "core/cue_effects.hpp"
#include <iostream>
#include <stdexcept>
using namespace deckboy::rsmps::gpu;
using namespace deckboy::effects;
static int checksMade=0;
static void check(bool b,const char* m){if(!b)throw std::runtime_error(m);++checksMade;}
int main(){
 try{
  check(static_cast<int>(CueEffectKind::FlowMosh)==62&&static_cast<int>(CueEffectKind::Kuwahara)==63&&static_cast<int>(CueEffectKind::Droste)==64,"stable appended effect IDs");
  for(auto k:{CueEffectKind::Kuwahara,CueEffectKind::Droste})check(cueEffectFromToken(cueEffectToken(k))==k,"persist token in all builds");
#ifdef DECKBOY_EXPERIMENTAL_RSMPS_GPU
  check(cueEffectSelectable(CueEffectKind::Kuwahara)&&cueEffectSelectable(CueEffectKind::Droste),"opt-in picker");
#else
  check(!cueEffectSelectable(CueEffectKind::Kuwahara)&&!cueEffectSelectable(CueEffectKind::Droste),"hidden in default picker");
#endif
  RuntimeRequest k;k.mode=RuntimeRequest::Mode::Kuwahara;k.radius=16;k.amount=.8;
  check(!livePlan(1920,1080,k,nullptr,false).admitted,"device not ready dry");
  check(!livePlan(3840,2160,k,nullptr,true).admitted,"conservative cap");
  auto kw=livePlan(1920,1080,k,nullptr,true);
  check(kw.admitted&&kw.passes.size()==1&&kw.passes[0].params.i0==12&&kw.passes[0].groupsX==240,"radius and actual group geometry");
  check(bind(kw.passes[0].source).resource==Physical::Current&&bind(kw.passes[0].destination).resource==Physical::Alternate,"CUR to ALT");
  const std::size_t bytes=1920u*1080u*4u;
  check(reservation(1920,1080,RuntimeHistoryBudget,2)==3*bytes,"three owned frames max");
  check(reservation(1920,1080,2*bytes,2)==2*bytes,"aggregate remaining budget");
  check(reservation(1920,1080,bytes,2)==0&&reservation(1920,1080,3*bytes,0)==0,"no lone/disabled history allocation");
  RuntimeRequest d;d.mode=RuntimeRequest::Mode::Droste;d.owner=17;d.frame=0;d.droste.delay=8;d.droste.phase=.32;
  HistoryCursor c;
  for(std::uint64_t f=0;f<8;++f){
    d.frame=f;auto step=stepHistory(c,d.owner,1920,1080,f,false,d.droste.delay,3*bytes);
    check(step.write&&step.slot>=0&&step.slot<=2,"one GPU source copy per unique frame");
    check(!stepHistory(c,d.owner,1920,1080,f,false,d.droste.delay,3*bytes).write,"duplicate consumer no second copy");
    auto plan=livePlan(1920,1080,d,&c,true);
    check(plan.admitted&&!plan.passes.empty(),"actual native request plan");
    int reductions=0,groups=0;
    for(auto& p:plan.passes){
      auto a=bind(p.source),b=bind(p.destination);
      check(p.source!=p.destination&&p.aux!=p.destination,"no GPU read-write alias");
      check(a.resource!=Physical::None&&b.resource!=Physical::None,"actual slot binding");
      if(p.stage==Stage::AlphaReduce){++reductions;check(b.resource==Physical::Small1||b.resource==Physical::Small2,"opacity reduction in designated scratch corner");}
      if(p.stage==Stage::DrosteLayers){++groups;if(a.resource==Physical::OwnedHistory)check(a.slot>=0&&a.slot<=2,"history bounded binding");}
    }
    check(reductions==3&&groups<=3,"native bounded passes");
  }
  check(stepHistory(c,99,1920,1080,2,false,2,3*bytes).reset,"reset owner");
  check(stepHistory(c,99,1280,720,0,false,2,3*bytes).reset,"reset dimensions/seek");
  CueEffect a,b;a.kind=CueEffectKind::Kuwahara;b.kind=CueEffectKind::Droste;
  applyCueEffectArrivalDefaults(a);applyCueEffectArrivalDefaults(b);a.amount=b.amount=1;
  std::vector<std::uint8_t> pix(32*32*4,123),original=pix;
  CueEffectContext ctx;ctx.width=ctx.height=32;ctx.seconds=1;applyCueEffectStack(pix,{a,b},ctx);
  check(pix==original,"no experimental CPU fallback in default or GPU build");
  std::cout<<"PASS "<<checksMade<<" native runtime policy/binding/persistence/dry checks\n";
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
