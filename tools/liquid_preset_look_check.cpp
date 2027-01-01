#include "core/liquid_preset_look.hpp"
#include "core/beat_look_morph.hpp"
#include "engine/liquid_generators.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
namespace lp=deckboy::liquid::preset;
namespace liquid=deckboy::liquid;
namespace bm=deckboy::look_morph;
int checksMade=0;void ck(bool v,const char* m){++checksMade;if(!v){std::cerr<<"FAIL "<<m<<"\n";std::exit(1);}}
std::vector<std::string> split(const std::string& s) {
  std::vector<std::string> r;std::size_t start=0;
  for(;;){auto pos=s.find('\t',start);r.push_back(s.substr(start,pos-start));if(pos==std::string::npos)return r;start=pos+1;}
}
int main() {
  for(std::string_view type:liquid::ids) {
    liquid::Settings a,b;a.seed=0;a.density=.5f;
    b=a;b.speed=.92f;b.scale=.88f;b.turbulence=.8f;b.colour=.12f;b.intensity=.2f;
    // Density within a fixed topology except Ink Flow's continuous full range.
    b.density=type=="ink-flow"?.92f:.501f;
    auto x=lp::capture(type,a,"cue-a"),y=lp::capture(type,b,"cue-a");
    ck(x&&y&&lp::compatible(*x,*y),"capture typed source identity");
    ck(x->values.seed==liquid::seedFrom("cue-a"),"explicit stable effective seed");
    auto old=std::vector<std::string>(28,"prior");
    ck(!lp::parse(old,28)&&lp::suffix({}).empty(),"old preset has no source subsection");
    auto f=split(lp::suffix(x));
    old.insert(old.end(),f.begin()+1,f.end());
    auto parsed=lp::parse(old,28);
    ck(parsed&&*parsed==*x,"versioned append-only exact float roundtrip");
    auto bad=old;bad[30]="99";ck(!lp::parse(bad,28),"unknown schema fail closed");
    bad=old;bad[29]="unrecognized";ck(!lp::parse(bad,28),"unknown mode fail closed");
    bad=old;bad[31]="nan";ck(!lp::parse(bad,28),"nonfinite control denied");
    bad=old;bad[37]="0";ck(!lp::parse(bad,28),"zero effective seed denied");
    bad=old;bad.pop_back();ck(!lp::parse(bad,28),"truncated extension ignored");
    auto other=lp::capture(type,a,"cue-b");ck(other&&!lp::compatible(*x,*other),"other default layout rejected");
    auto seeded=a;seeded.seed=x->values.seed;
    auto equal=lp::capture(type,seeded,"cue-b");ck(equal&&lp::compatible(*x,*equal),"same explicit layout allowed");
    ck(!lp::apply(a,type,"cue-b",*y),"wrong seed no mutation");
    ck(a.speed==.55f&&a.seed==0,"failed apply preserved source");
    bm::Look f0,f1;f0.liquid=x;f1.liquid=y;
    ck(bm::compatible(f0,f1),"native complete visual look compatible");
    ck(bm::interpolate(f0,f1,0)==f0&&bm::interpolate(f0,f1,1)==f1,"complete exact endpoints");
    auto current=a;auto mid=bm::interpolate(f0,f1,.5);
    ck(mid.liquid&&lp::apply(current,type,"cue-a",*mid.liquid),"middle actual source setting");
    ck(current.seed==0&&current.speed>.55f&&current.speed<.92f&&current.scale>.5f&&current.scale<.88f,"continuous source values and untouched seed");
    ck(lp::apply(current,type,"cue-a",*y)&&current.seed==0&&current.speed==b.speed&&current.scale==b.scale,"actual final source values");
    auto different=b;different.density=.99f;
    auto z=lp::capture(type,different,"cue-a");
    if(type!="ink-flow") {
      ck(z&&!lp::compatible(*x,*z),"density topology crossing rejected");
      ck(!lp::apply(current,type,"cue-a",*z),"no accidental topology change");
    } else ck(z&&lp::compatible(*x,*z),"continuous Ink density allowed");
    f1.liquid=other;ck(!bm::compatible(f0,f1),"complete look rejects incompatible layout");
    std::vector<std::uint8_t> p0,p1,pm;
    const auto mode=static_cast<liquid::Mode>(liquid::modeFor(type));
    ck(liquid::render(mode,x->values,1.5,80,45,p0,true)&&liquid::render(mode,mid.liquid->values,1.5,80,45,pm,true)&&liquid::render(mode,y->values,1.5,80,45,p1,true),"actual native generator frames");
    ck(p0!=pm&&pm!=p1&&p0!=p1,"native picture morph distinct midpoint");
    for(std::size_t i=3;i<pm.size();i+=4)ck(pm[i]==255,"native alpha preserved");
  }
  liquid::PhaseClock clock;clock.tick(0,.3f);double prior=clock.tick(.1,.3f);
  double now=clock.tick(.2,.9f);ck(now>prior&&now-prior<.14,"existing source speed integrates, no clock reset");
  std::cout<<"PASS "<<checksMade<<" typed source-preset schema/identity/actual native pixel and phase checks\n";
}
