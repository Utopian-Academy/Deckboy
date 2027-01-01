// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/filament_gpu_plan.hpp"
#include "engine/liquid_gpu_runtime.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <memory>
#include <random>
using namespace deckboy::liquid;
namespace g=deckboy::liquid::gpu;
namespace f=g::filament;
static unsigned long long checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::cerr<<"failed "<<__LINE__<<": " #x <<'\n';return 1;}}while(0)
// Exact source geometry compared with independent direct CPU filament loop.
int main(){
 std::mt19937 rnd(20261229);
 std::uniform_real_distribution<float> norm(0,1);
 auto plan=std::make_unique<f::Plan>(),other=std::make_unique<f::Plan>();
 std::vector<std::uint8_t> cpu;
 std::vector<std::uint32_t> accum;
 std::vector<unsigned> seen;
 double totalMae=0,maxMae=0;
 for(int z=0;z<80;++z){
   Settings s{};s.seed=rnd();s.speed=norm(rnd);s.scale=norm(rnd);s.density=z==0?1.f:norm(rnd);s.turbulence=norm(rnd);s.colour=norm(rnd);s.intensity=norm(rnd);
   double t=z==79?1e8:double(z)*.293-12;
   int w=320,h=180;
   CHECK(f::make(s,t,w,h,*plan,true));CHECK(f::valid(*plan));CHECK(f::make(s,t,w,h,*other,true));
   CHECK(plan->u.count==other->u.count);
   CHECK(!std::memcmp(plan->geometry.segments.data(),other->geometry.segments.data(),plan->u.count*sizeof(g::Segment)));
   const Moment m(Mode::FilamentTrails,s,t,true);const int count=64+int(m.p.density*80);
   CHECK(plan->u.count==unsigned(count*32));
   CHECK(render(Mode::FilamentTrails,s,t,w,h,cpu,true));
   accum.assign(std::size_t(w)*h*3,0);seen.assign(plan->u.count,0);
   // Mirror dispatch grid: exactly one invocation per segment, no tail OOB.
   for(unsigned y=0;y<(plan->u.count+63)/64*8;++y)for(unsigned x=0;x<8;++x){
     unsigned index=y*8+x;if(index>=plan->u.count)continue;
     ++seen[index];const auto& seg=plan->geometry.segments[index];
     int i=index/32,j=31-int(index%32);
     auto point=[&](double time){
       float a=hash(m.p.seed+std::uint32_t(i)*17u)*2*pi;
       float b=hash(m.p.seed+std::uint32_t(i)*17u+1u)*2*pi;
       float r=(.19f+.72f*hash(m.p.seed+std::uint32_t(i)*17u+2u))*(.75f+.5f*m.p.scale);
       float q=time*(.42f+.13f*std::sin(a));
       return std::array<float,2>{.5f+(.49f*r)*std::sin(q+a)+.09f*std::sin(2.3f*q+b),.5f+(.49f*r)*std::cos(q*1.08f+b)+.08f*std::cos(2.1f*q+a)};
     };
     float lag=float(j)*(.040f+.025f*m.p.turbulence);
     auto a=point(m.t-lag),b=point(m.t-lag-.04f);
     CHECK(seg.endpoints.x==a[0]&&seg.endpoints.y==a[1]&&seg.endpoints.z==b[0]&&seg.endpoints.w==b[1]);
     RGB c=spectral(float(i)/float(count)+.05f*m.t,m.hue);
     float alpha=(.23f+.65f*m.p.intensity)*std::pow(1.f-float(j)/32,1.32f);
     CHECK(seg.colourAlpha.x==c.r&&seg.colourAlpha.y==c.g&&seg.colourAlpha.z==c.b&&seg.colourAlpha.w==alpha);
     float x0=a[0]*w,y0=a[1]*h,x1=b[0]*w,y1=b[1]*h;
     int n=std::clamp(int(std::ceil(std::max(std::abs(x0-x1),std::abs(y0-y1)))),1,8);
     auto add=[&](int px,int py,float weight){
       if(px<0||py<0||px>=w||py>=h)return;
       std::size_t at=(std::size_t(py)*w+px)*3;
       float colours[3]={c.r,c.g,c.b};
       for(int channel=0;channel<3;++channel)accum[at+channel]+=std::uint32_t(std::clamp(colours[channel]*alpha*weight,0.f,1.f)*4096.f+.5f);
     };
     for(int k=0;k<=n;++k){
       float q=float(k)/n,px=x0+(x1-x0)*q,py=y0+(y1-y0)*q;
       int ix=int(std::floor(px)),iy=int(std::floor(py));float dx=px-ix,dy=py-iy;
       add(ix-1,iy,.12f);add(ix+2,iy,.12f);add(ix,iy-1,.10f);add(ix,iy+2,.10f);
       add(ix,iy,(1-dx)*(1-dy));add(ix+1,iy,dx*(1-dy));add(ix,iy+1,(1-dx)*dy);add(ix+1,iy+1,dx*dy);
     }
   }
   CHECK(std::all_of(seen.begin(),seen.end(),[](unsigned x){return x==1;}));
   unsigned long long diff=0;
   for(std::size_t i=0;i<std::size_t(w)*h;++i){
     CHECK(cpu[i*4+3]==255);
     const float bg[3]={4.f,3.f,9.f};
     for(int c=0;c<3;++c){int v=std::min(255,int(std::lround(bg[c]+float(accum[i*3+c])*255.f/4096.f)));diff+=std::abs(v-int(cpu[i*4+c]));}
   }
   const double mae=double(diff)/(std::size_t(w)*h*3);totalMae+=mae;maxMae=std::max(maxMae,mae);CHECK(mae<2.5);
 }
 CHECK(!f::make(Settings{},0,961,540,*plan,true));CHECK(!f::make(Settings{},0,960,541,*plan,true));
 CHECK(f::make(Settings{},0,960,540,*plan,true));plan->u.count=f::maxSegments+1;CHECK(!f::valid(*plan));
 CHECK(f::make(Settings{},0,960,540,*plan,true));plan->geometry.segments[0].endpoints.x=INFINITY;CHECK(!f::valid(*plan));
 CHECK(f::make(Settings{},0,960,540,*plan,true));plan->geometry.segments[0].colourAlpha.w=1.1f;CHECK(!f::valid(*plan));
 // Existing shared pool: nonblocking two leases regardless of source mode.
 g::Pool pool;auto a=pool.claim(0,960,540,0x8000000000000001ull);CHECK(a.decision==g::Decision::Dispatch);pool.submitted(a.index,0x8000000000000001ull);
 CHECK(pool.claim(0,960,540,0x8000000000000001ull).decision==g::Decision::Cached);
 CHECK(pool.claim(0,1920,1080,2).decision==g::Decision::Refuse);
 auto b=pool.claim(1,1920,1080,3);CHECK(b.decision==g::Decision::Dispatch);pool.submitted(b.index,3);
 pool.retire(0);CHECK(pool.claim(2,960,540,4).decision==g::Decision::Refuse);pool.completed(a.index);
 CHECK(pool.claim(2,960,540,4).decision==g::Decision::Dispatch);
 std::cout<<checks<<" assertions; 80 deterministic geometry + CPU/atomic-oracle frames; RGB mean byte error "<<totalMae/80<<", worst-frame mean "<<maxMae<<"\n";
 std::cout<<"Nominal renderer max: 2 slots, additional fixed buffers "<<g::kSourceSlots*(f::segmentBytes*2+f::accumBytes+3*sizeof(f::Uniform))<<" B incl SDL upload (excludes driver allocations)\n";
}
