#include "core/loop_region.hpp"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>
using namespace deckboy::core::loop_region;
void expect(bool ok) { if (!ok) { std::cerr << "loop region regression failed\n"; std::exit(1); } }
std::vector<Tick> expand(Plan p) {
  std::vector<Tick> out;
  for (Tick i = 0; i < *p.duration();) {
    auto s = p.spanAt(i);
    expect(s.has_value());
    for (Tick j=0; j<s->count; ++j) out.push_back(s->sourceFirst + j*s->step);
    i += s->count;
  }
  return out;
}
int main() {
  for (Tick n=1;n<10;++n) for (Tick a=0;a<n;++a)
    for (Tick b=a+1;b<=n;++b) for (Tick k=1;k<5;++k) for (bool r:{false,true}) {
      auto p=Plan::make({0,n},Region{{a,b},k},r);
      expect(p.has_value());
      std::vector<Tick> expected;
      if (!r) {
        for(Tick i=0;i<a;++i)expected.push_back(i);
        for(Tick j=0;j<k;++j)for(Tick i=a;i<b;++i)expected.push_back(i);
        for(Tick i=b;i<n;++i)expected.push_back(i);
      } else {
        for(Tick i=n-1;i>=b;--i)expected.push_back(i);
        for(Tick j=0;j<k;++j)for(Tick i=b-1;i>=a;--i)expected.push_back(i);
        for(Tick i=a-1;i>=0;--i)expected.push_back(i);
      }
      expect(expand(*p)==expected);
      expect(!p->spanAt(*p->duration()));
    }
  auto p=*Plan::make({10,18},Region{{12,15},0});
  expect(!p.duration());
  expect(p.spanAt(1000000000000)->sourceFirst == 14);
  expect(p.requestExit(6,9)==Exit::RequiresQueueSplice && !p.duration());
  expect(p.requestExit(6,8)==Exit::Armed && p.duration()==11);
  expect(p.requestExit(7,8)==Exit::AlreadyPlanned);
  expect(!Plan::make({10,18},Region{{9,15},3}));
  expect(!Plan::make({10,18},Region{{12,15},-1}));
  expect(!Plan::make({0,kLimit},Region{{0,2},2}));
  auto old=*Plan::make({10,18},std::nullopt);
  expect(old.duration()==8 && old.requestExit(2,2)==Exit::NoRegion);
  for(double speed:{.25,.73,1.,1.5,4.}) for(Tick i=0;i<10000;++i) {
    Tick t=i*7; auto actual=outputBoundary(t,30000./1001.,48000.,speed);
    expect(actual.has_value());
    expect(std::abs(static_cast<long double>(*actual)-static_cast<long double>(t)*48000./(30000./1001.)/speed)<=.500001L);
  }
  expect(!outputBoundary(1,0,48000,1) && !outputBoundary(1,30,48000,-1));
  std::cout << "loop region: exhaustive forward/reverse plans, exit and boundary checks passed\n";
}
