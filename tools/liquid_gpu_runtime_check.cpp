#include "engine/liquid_gpu_runtime.hpp"
#include "engine/liquid_gpu_plan.hpp"
#include <iostream>
#include <cstring>
#include <limits>
#include <random>
using namespace deckboy::liquid;
using namespace deckboy::liquid::gpu;
int main(){
 unsigned checks=0;auto ck=[&](bool x){++checks;if(!x){std::cerr<<"fail "<<checks<<"\n";std::exit(1);}};
 ck(kMaxResidentBytes==33177600u);
 ck(validExtent(1920,1080)&&!validExtent(3840,2160)&&!validExtent(-1,1080));
 ck(!boundedExtent(1,1000).w&&boundedExtent(3840,2160).w==1920&&boundedExtent(3840,2160).h==1080);
 Pool p;auto a=p.claim(1,1920,1080,1);ck(a.decision==Decision::Dispatch);p.submitted(a.index,1);
 ck(p.claim(1,1920,1080,1).decision==Decision::Cached);
 ck(p.claim(1,1920,1080,2).decision==Decision::Refuse);
 auto b=p.claim(2,1920,1080,2);ck(b.decision==Decision::Dispatch&&b.index!=a.index);p.submitted(b.index,2);
 ck(p.reservedBytes()==kMaxResidentBytes&&p.claim(3,1920,1080,3).decision==Decision::Refuse);
 p.retire(1);ck(p.activeIndex(1)<0&&p.claim(3,1920,1080,3).decision==Decision::Refuse);
 p.completed(a.index);auto c=p.claim(3,1280,720,3);ck(c.decision==Decision::Dispatch&&c.reassign&&c.index==a.index);
 p.aborted(c.index);ck(p.activeIndex(3)==int(c.index)&&!p.slots[c.index].valid);
 p.retire(3);p.completed(b.index);p.retire(2);
 c=p.claim(4,1920,1080,4);ck(c.decision==Decision::Dispatch);p.poison(c.index);p.retire(4);
 ck(p.claim(4,1920,1080,5).decision==Decision::Refuse);
 // Retired pending work must never be recycled; another independently
 // signalled slot remains usable.
 c=p.claim(5,1920,1080,6);ck(c.decision==Decision::Dispatch);p.submitted(c.index,6);
 ck(p.claim(6,1920,1080,7).decision==Decision::Refuse);
 std::mt19937 rng(717);Pool q;
 for(unsigned n=1;n<100001;++n){
  const int owner=int(rng()%8u);const auto index=std::size_t(rng()%kSourceSlots);
  switch(rng()%6u){
   case 0:q.retire(owner);break;
   case 1:if(!q.slots[index].poisoned)q.completed(index);break;
   default:{int w=(rng()%2u)?1920:960,h=(w==1920)?1080:540;
    const auto old=q;
    const auto j=q.claim(owner,w,h,n);
    if(j.decision==Decision::Dispatch){
     ck(j.index<kSourceSlots&&!old.slots[j.index].pending);
     if(rng()%5u)q.submitted(j.index,n);else q.aborted(j.index);
    }
    break;}
  }
  ck(q.reservedBytes()<=kMaxResidentBytes);
  ck(!(q.slots[0].active&&q.slots[1].active&&q.slots[0].owner==q.slots[1].owner));
 }
 // Actual C++ CPU oracle moment and packed fields share cue identity, phase
 // and controls. This is plan ABI, not hardware/pixel dispatch evidence.
 Settings s; s.density=.17f; s.seed=0;PhaseClock clock;
 ck(clock.tick(10,s.speed)==0);
 const double phase=clock.tick(10.125,s.speed);const auto effective=forCue(s,"cue-unique-123");
 Params u,v;
 for(Mode m:{Mode::Ferrofluid,Mode::InkFlow,Mode::LiquidLight,Mode::EndlessGates}){
  ck(make(m,effective,phase,1920,1080,u,true)&&valid(u));
  ck(make(m,effective,phase,1920,1080,v,true)&&std::memcmp(&u,&v,sizeof(u))==0);
  Moment cpu(m,effective,phase,true);
  ck(u.seed==cpu.p.seed&&u.timeHueScaleIntensity.x==float(cpu.t));
  for(std::size_t i=0;i<12;++i)ck(u.blobs[i].x==cpu.blob[i].x&&u.blobs[i].y==cpu.blob[i].y&&u.blobs[i].z==cpu.blob[i].r&&u.blobs[i].w==cpu.blob[i].phase);
  auto bad=u;bad.densityTurbulence.x=std::numeric_limits<float>::quiet_NaN();ck(!valid(bad));
  bad=u;bad.mode=3;ck(!valid(bad));bad=u;bad.width=0;ck(!valid(bad));bad=u;bad.blobs[0].z=0;ck(!valid(bad));
 }
 ck(!make(Mode::FilamentTrails,s,0,1920,1080,u));ck(!make(Mode::LiquidLight,s,0,3840,2160,u));
 std::cout<<checks<<" source lease/queue/cap/phase/ABI assertions passed; hardware dispatch unverified\n";
}
