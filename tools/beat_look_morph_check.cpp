#include "core/beat_look_morph.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace deckboy::look_morph;
static int checksMade=0;
static void check(bool v,const char* what){++checksMade;if(!v){std::fprintf(stderr,"FAIL %s\n",what);std::exit(1);}}
int main(){
  for(int len:{4,8,16}) for(double bpm:{20.,60.,103.,120.,300.}) {
    Clock c;check(c.arm(100,4.25,bpm,len),"arm");
    double start=100+.75*60/bpm,duration=len*60/bpm;
    auto beat=[&](double now){return 4.25+(now-100)*bpm/60;};
    check(c.step(100,beat(100),bpm)==0,"wait");
    for(int k=0;k<=1000;++k){
      double now=start+duration*k/1000.;
      double f=c.step(now,beat(now),bpm);
      check(std::abs(f-k/1000.)<1e-10,"absolute beat fraction");
    }
    if(c.phase!=Phase::Finished) check(c.step(start+duration+0.01,beat(start+duration+0.01),bpm)==1,"finish rounding");
    check(c.phase==Phase::Finished,"complete");
  }
  Clock c;check(!c.arm(0,0,0,4),"zero BPM");
  check(!c.arm(0,0,120,5),"bad length");
  check(c.arm(1,1,120,4),"arm exact");
  check(c.step(1.5,2,120)==.25,"exact clock");
  check(c.step(1.6,2.2,121)<0 && c.phase==Phase::Cancelled,"tempo cancellation");
  check(c.arm(1,1,120,4),"rearm");
  check(c.step(1.5,4,120)<0,"phase reset");
  check(c.arm(1,1,120,4),"rearm");
  check(c.step(.9,.8,120)<0,"clock reversal");
  Look a,b; a.geometry[4]=170; b.geometry[4]=-170;
  a.grade[3]=170;b.grade[3]=-170;b.grade[0]=1.8f; b.geometry[0]=2;
  b.fit=2;b.key=true;b.color={255,127,0,255};
  CueEffect x,y;x.kind= y.kind=CueEffectKind::Tape;x.amount=.2f;y.amount=.8f;x.paramA=.2f;y.paramA=.8f;
  a.fx={x};b.fx={y};
  check(compatible(a,b),"valid plans");
  check(interpolate(a,b,0)==a && interpolate(a,b,1)==b,"exact endpoints");
  auto mid=interpolate(a,b,.5);
  check(std::abs(mid.grade[0]-1.4f)<1e-6 && mid.geometry[0]==1.5f,"native grade and geometry");
  check(std::abs(mid.geometry[4])==180 && std::abs(mid.grade[3])==180,"shortest angles");
  check(mid.fit==2 && mid.key && mid.color[0]==128,"discrete midpoint plus typed color");
  check(std::abs(mid.fx[0].amount-.5f)<1e-6 && std::abs(mid.fx[0].paramA-.5f)<1e-6,"native effect params");
  b.fx[0].choiceA=1;mid=interpolate(a,b,.5);
  check(mid.fx[0].amount==0 && mid.fx[0].choiceA==1,"choice only at dry midpoint");
  b.fx[0].kind=CueEffectKind::Glow;check(!compatible(a,b),"stateful topology held");
  a.fx[0].kind=CueEffectKind::Invert;check(compatible(a,b),"stateless topology allowed");
  mid=interpolate(a,b,.5);
  check(mid.fx[0].amount==0 && mid.fx[0].kind==CueEffectKind::Glow,"topology dry");
  y.kind=CueEffectKind::Invert; b.fx.push_back(y);
  check(interpolate(a,b,.49).fx.size()==1 && interpolate(a,b,.51).fx.size()==2,"bounded topology");
  b.fx[0].kind=CueEffectKind::Strobe;check(!compatible(a,b),"strobe rejected");
  b.fx[0].kind=CueEffectKind::Glow;b.fx[0].lfo[0].on=true;check(!compatible(a,b),"active oscillator rejected");
  b.fx[0].lfo[0].on=false;b.geometryLfo[0].on=true;check(!compatible(a,b),"changed geometry oscillator rejected");
  b.geometryLfo[0].on=false;b.grade[1]=std::numeric_limits<float>::quiet_NaN();check(!compatible(a,b),"nonfinite rejected");
  b.grade[1]=1;b.fx.resize(maxEffects+1);check(!compatible(a,b),"stack bound");
  // Actual native effect executor, not a whole-image crossfade.
  Look v0,v1; CueEffect inv;inv.kind=CueEffectKind::Invert;inv.amount=0;inv.paramA=.5f;
  v0.fx={inv}; inv.amount=1;v1.fx={inv};
  std::vector<std::uint8_t> pixels(32*24*4,64);
  for(std::size_t i=3;i<pixels.size();i+=4) pixels[i]=255;
  deckboy::effects::CueEffectContext ctx;ctx.width=32;ctx.height=24;
  std::uint8_t last=0;
  for(int i=0;i<=100;++i) {
    auto p=pixels;deckboy::effects::applyCueEffectStack(p,interpolate(v0,v1,i/100.).fx,ctx);
    check(p[0]>=last && p[3]==255,"actual native effect progression and alpha");last=p[0];
  }
  check(last>pixels[0],"actual final pixels differ");
#if defined(DECKBOY_EXPERIMENTAL_MUSICAL_BUS)
  // Same-kind morph assignment retains every live owner token, including
  // 13-16; imported/scratch tokens cannot replace them. A real topology
  // commit clears all tokens. A temporary probe restores exactly on failure.
  std::vector<CueEffect> live(maxEffects), target(maxEffects);
  for(std::size_t i=0;i<maxEffects;++i) {
    live[i].kind=target[i].kind=CueEffectKind::Invert;
    live[i].musicalRouteToken=100+i; target[i].musicalRouteToken=999+i;
    target[i].amount=.8f;
  }
  replaceEffects(live,target);
  for(std::size_t i=0;i<maxEffects;++i)
    check(live[i].musicalRouteToken==100+i&&live[i].amount==.8f,"same topology preserves real owner");
  auto before=live;
  target[0].kind=CueEffectKind::Glow;
  replaceEffects(live,target);
  for(const auto& fx:live)check(fx.musicalRouteToken==0,"topology commit clears all owners");
  // Probe/rollback uses the exact untouched vector, not token-stripped Look.
  live=before;
  auto saved=live;
  replaceEffects(live,target);replaceEffects(live,before);live=std::move(saved);
  check(live==before,"temporary probe rollback visual values");
  for(std::size_t i=0;i<maxEffects;++i)
    check(live[i].musicalRouteToken==before[i].musicalRouteToken,"temporary probe rollback exact owner");
#endif
  std::printf("beat look morph %d checks PASS\n",checksMade);
}
