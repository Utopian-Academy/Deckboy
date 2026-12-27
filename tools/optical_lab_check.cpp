// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/optical_lab.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>
using namespace deckboy::optical;
void check(bool ok,const char* what) { if (!ok) { std::cerr<<"FAIL "<<what<<"\n"; std::exit(1); } }
std::uint64_t hash(Settings s,double t,int w=96,int h=54) {
  Moment m(s,t); std::uint64_t n=14695981039346656037ull;
  for(int y=0;y<h;++y)for(int x=0;x<w;++x)for(auto c:m.pixel(x,y,w,h)) n=(n^c)*1099511628211ull;
  return n;
}
int main() {
  check(film(0,540)<1e-12 && film(270,540)>0.999999,"film extrema");
  check(interference(0,540)>0.999999 && interference(270,540)<1e-12,"fringe extrema");
  check(polarizer(0,540,pi/4,pi/2)<1e-12 && polarizer(270,540,pi/4,pi/2)>0.999999,"crossed polarizers");
  check(polarizer(0,540,pi/4,0)>0.999999,"parallel polarizers");
  Settings s;
  for(int mode=0;mode<3;++mode) {
    s.mode=mode;s.motion=0;
    auto initial=hash(s,1.25);
    check(initial==hash(s,13.25),"closed loop");
    check(initial!=hash(s,4.25),"motion");
    auto changed=s;changed.seed=9;
    check(initial!=hash(changed,1.25),"seed");
    changed=s;changed.motion=1;
    check(initial==hash(changed,10.75),"reverse seek");
    changed.motion=2;
    check(hash(changed,1.25)==hash(changed,10.75),"ping-pong symmetry");
    changed=s;changed.brightness=0;
    check(Moment(changed,1).pixel(1,1,10,10)==std::array<std::uint8_t,4>{0,0,0,255},"opaque black");
    check(initial==hash(s,1.25),"order independent");
    const auto start=std::chrono::steady_clock::now();
    const auto result=hash(s,1.25,480,270);
    std::cout<<"mode "<<mode<<": hash "<<result<<", serial 480x270 "<<std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()<<" ms\n";
  }
  auto raster=boundedRaster(3840,2160);
  check(raster.first==480 && raster.second==270,"bounded 4k landscape");
  raster=boundedRaster(2160,3840);
  check(raster.first==270 && raster.second==480,"bounded 4k portrait");
  s.period=std::numeric_limits<double>::quiet_NaN();
  check(normalized(s).period==12,"nonfinite project value");
  std::cout<<"Optical Laboratory reference checks passed\n";
}
