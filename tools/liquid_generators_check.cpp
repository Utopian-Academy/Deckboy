#include "engine/liquid_generators.hpp"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <numeric>
#include <cstdlib>
using namespace deckboy::liquid;
int main(int argc,char** argv){
 const std::string dir=argc>1?argv[1]:".";int checks=0;
 auto check=[&](bool v,const char* msg){++checks;if(!v){std::cerr<<"FAIL "<<msg<<"\n";std::exit(1);}};
 auto fields=[](const std::string& s){std::vector<std::string> v;std::istringstream in(s);std::string bit;while(std::getline(in,bit,'\t'))v.push_back(bit);return v;};
 Settings persisted;persisted.speed=.127f;persisted.scale=.98123f;persisted.density=.333333f;persisted.seed=4294967295u;
 Settings parsed;const auto row=fields(serialize(persisted));
 check(row.size()==8 && parseSettingFields(row,0,parsed) && serialize(parsed)==serialize(persisted),"exact roundtrip");
 for(auto bad:std::array<std::string,6>{"NaN","1.0x","1.1","-0.01","Infinity"," 0.4"}){
  auto f=row;f[2]=bad;Settings before=parsed;check(!parseSettingFields(f,0,parsed)&&serialize(parsed)==serialize(before),"atomic malformed");
 }
 auto bad=row;bad[7]="4294967296";check(!parseSettingFields(bad,0,parsed),"seed overflow");bad=row;bad[0]="2";check(!parseSettingFields(bad,0,parsed),"future version");
 check(forCue(Settings{},"A").seed!=forCue(Settings{},"B").seed,"auto per-cue seed");
 check(forCue(persisted,"A").seed==forCue(persisted,"B").seed,"explicit repeatable seed");
 PhaseClock aClock,bClock;check(aClock.tick(100,.5f)==0&&bClock.tick(200,.5f)==0,"unique phase activation");
 check(std::abs(aClock.tick(100.125,.5f)-.09375)<1e-8&&bClock.phase==0,"per engine state");
 const double held=aClock.tick(100.25,0);check(held==aClock.tick(100.375,0),"speed zero holds live phase");
 check(std::abs(aClock.tick(100.5,1)-held-.1875)<1e-8,"integrated speed stable");
 check(aClock.tick(100.5,1)==aClock.phase,"duplicate clock");
 const double before=aClock.phase;check(aClock.tick(1000,1)-before<=.37500001,"bounded gap");aClock.reset();check(aClock.tick(1001,1)==0,"TAKE reset");
 check(aClock.tick(std::numeric_limits<double>::infinity(),1)==0,"invalid clock");
 Settings s;std::vector<std::uint8_t> a,b,c;double bench[5]{};
 for(int m=0;m<5;++m){
  check(modeFor(ids[m])==m&&known(ids[m]),"stable id");
#if defined(DECKBOY_EXPERIMENTAL_LIQUID_GENERATORS)
  check(enabled(ids[m]),"all-five enabled");
#elif defined(DECKBOY_EXPERIMENTAL_LIQUID_LIGHT)
  check(enabled(ids[m])==(m==2),"pilot only");
#else
  check(!enabled(ids[m]),"default off");
#endif
  check(render(Mode(m),s,0,480,270,a),"render");
  check(render(Mode(m),s,0,480,270,b)&&a==b,"determinism");
  check(render(Mode(m),s,1.5,480,270,c)&&a!=c,"actual movement");
  check(render(Mode(m),s,0,480,270,b)&&a==b,"seek/other-frame deterministic");
  for(std::size_t k=3;k<a.size();k+=4)check(a[k]==255,"opaque");
  auto dump=[&](int at,const auto& p){
   std::ofstream f(dir+"/"+std::string(ids[m])+"-"+std::to_string(at)+".ppm",std::ios::binary);check(bool(f),"proof open");f<<"P6\n480 270\n255\n";for(std::size_t k=0;k<p.size();k+=4)f.write(reinterpret_cast<const char*>(p.data()+k),3);f.flush();check(bool(f),"proof write");
  };dump(0,a);dump(1,c);
  Settings nasty=s;nasty.speed=std::numeric_limits<float>::quiet_NaN();nasty.scale=std::numeric_limits<float>::infinity();nasty.intensity=-17;nasty.density=9;
  check(render(Mode(m),nasty,std::numeric_limits<double>::infinity(),32,18,b),"finite sanitized");
  check(b.size()==32u*18u*4u,"correct shape");
  check(render(Mode(m),s,2.0,80,45,a),"parameter baseline");
  check(render(Mode(m),s,clockSeconds(2.0,s.speed),80,45,b,true)&&a==b,"live integrated phase parity");
  const auto capacity=b.capacity();check(render(Mode(m),s,2.1,80,45,b)&&b.capacity()==capacity,"steady no allocation");
  // Each proposed shared numeric control must actually change the picture.
  for(float Settings::*field:{&Settings::speed,&Settings::scale,&Settings::density,&Settings::turbulence,&Settings::colour,&Settings::intensity}){
    Settings v=s;v.*field=.92f;
    check(render(Mode(m),v,2.0,80,45,b)&&a!=b,"effectual control");
  }
  Settings other=s;other.seed+=139u;check(render(Mode(m),other,2.0,80,45,b)&&a!=b,"effectual seed");
  Settings frozen=s;frozen.speed=0;
  check(render(Mode(m),frozen,0,80,45,a)&&render(Mode(m),frozen,2.0,80,45,b)&&a==b,"speed zero holds");
  check(render(Mode(m),s,4095.99,80,45,a)&&render(Mode(m),s,4096.01,80,45,b),"long show seam");
  unsigned long long delta=0;for(std::size_t k=0;k<a.size();++k)delta+=std::abs(int(a[k])-int(b[k]));
  check(delta<a.size()*20ull,"no clock wrap discontinuity");

  auto start=std::chrono::steady_clock::now();for(int k=0;k<8;++k)check(render(Mode(m),s,k/24.,320,180,b),"bench");
  bench[m]=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/8;
 }
 check(seedFrom("cue-1")!=seedFrom("cue-2")&&seedFrom("cue-1")==seedFrom("cue-1"),"stable seed");
 check(pilotRaster(1920,1080).w==320&&pilotRaster(1920,1080).h==180,"pilot bound");
 check(pilotRaster(1080,1920).w==101&&pilotRaster(1080,1920).h==180,"portrait aspect");
 check(pilotRasterFor(Mode::Ferrofluid,3840,2160).w==256&&pilotRasterFor(Mode::Ferrofluid,3840,2160).h==144,"heavier preview cap");
 check(pilotRasterFor(Mode::InkFlow,1080,1920).w==81&&pilotRasterFor(Mode::InkFlow,1080,1920).h==144,"heavier portrait cap");
 check(!render(Mode::LiquidLight,s,0,481,270,b),"reject raster cap");
 check(!render(Mode(99),s,0,10,10,b),"reject enum");
 check(!render(Mode::LiquidLight,s,0,-1,270,b),"reject invalid dim");
 for(auto r:std::array<Raster,5>{{{1920,1080},{3840,2160},{1080,1920},{10000,1},{1,10000}}}){
  auto v=boundedRaster(r.w,r.h);check(v.w>=1&&v.h>=1&&v.w<=480&&v.h<=270&&v.w*v.h<=129600,"bounded");
 }
 std::cout<<checks<<" checks passed; single-thread 320x180 CPU milliseconds/frame (not physical GPU or app qualification):\n";
 for(int m=0;m<5;++m)std::cout<<ids[m]<<" "<<bench[m]<<"\n";
}
