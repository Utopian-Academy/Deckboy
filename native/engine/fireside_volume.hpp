// SPDX-License-Identifier: MIT
// Experimental Fireside volume, not the shipping lightweight hearth.
// Inspired by RSMPS gas/sim.ts, render.ts and node-run.ts at
// 06db7beb39cfdf6ba681ab3812fd95abf3711032 (Copyright 2026 RSMPS contributors).
// See THIRD_PARTY_RSMPS_MIT.txt. Fixed native grid and cache format are new;
// no WebGPU/browser runtime or shaders copied wholesale.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <vector>

namespace deckboy::experimental::fireside {
inline constexpr unsigned nx=24, ny=40, nz=16, rate=24, frames=144, warm=96, seam=16;
inline constexpr unsigned cells=nx*ny*nz;
inline constexpr std::size_t frameBytes=std::size_t(cells)*2, cacheBytes=frameBytes*frames;
inline constexpr std::uint32_t revision=1;
inline constexpr float dmax=4.f,tmax=2.f,dt=1.f/rate;
static_assert(warm>seam && frames>seam*2 && cacheBytes<=8u*1024u*1024u);
inline float sat(float x){return std::isfinite(x)?std::clamp(x,0.f,1.f):0.f;}
inline float mix(float a,float b,float t){return a+(b-a)*t;}
inline float smooth(float x){x=sat(x);return x*x*(3.f-2.f*x);}
struct V {float x=0,y=0,z=0;};
inline V operator+(V a,V b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline V operator*(V a,float f){return {a.x*f,a.y*f,a.z*f};}
struct Cell {float smoke=0,heat=0,fuel=0;V v{};};
inline Cell mixCell(const Cell& a,const Cell& b,float t){return {mix(a.smoke,b.smoke,t),mix(a.heat,b.heat,t),mix(a.fuel,b.fuel,t),{mix(a.v.x,b.v.x,t),mix(a.v.y,b.v.y,t),mix(a.v.z,b.v.z,t)}};}
inline std::size_t ix(int x,int y,int z){return (std::size_t(z)*ny+std::size_t(y))*nx+std::size_t(x);}
inline bool inside(int x,int y,int z){return x>=0&&x<int(nx)&&y>0&&y<int(ny)&&z>=0&&z<int(nz);}
inline std::uint32_t scramble(std::uint32_t a){a^=a>>16;a*=0x7feb352du;a^=a>>15;a*=0x846ca68bu;a^=a>>16;return a;}
inline float noise(std::uint32_t seed,unsigned x,unsigned y,unsigned z,unsigned tick){
 return float(scramble(seed^((x+1)*0x9e3779b9u)^((y+1)*0x85ebca6bu)^((z+1)*0xc2b2ae35u)^(tick*0x27d4eb2du))>>8)*(1.f/16777216.f);
}
// All state is allocated once in the preflight generator, never on a playback/render tick.
class Solver {
 using Grid=std::array<Cell,cells>;
 Grid state_{},reaction_{},adv_{};
 std::array<float,cells> div_{},p_{},pn_{};
 std::uint32_t seed_; unsigned tick_=0;
 static Cell get(const Grid& g,int x,int y,int z){return inside(x,y,z)?g[ix(x,y,z)]:Cell{};}
 static Cell sample(const Grid& g,float x,float y,float z) {
  const int bx=static_cast<int>(std::floor(x)),by=static_cast<int>(std::floor(y)),bz=static_cast<int>(std::floor(z));
  const float fx=x-float(bx),fy=y-float(by),fz=z-float(bz);
  const Cell a=mixCell(mixCell(get(g,bx,by,bz),get(g,bx+1,by,bz),fx),mixCell(get(g,bx,by+1,bz),get(g,bx+1,by+1,bz),fx),fy);
  const Cell b=mixCell(mixCell(get(g,bx,by,bz+1),get(g,bx+1,by,bz+1),fx),mixCell(get(g,bx,by+1,bz+1),get(g,bx+1,by+1,bz+1),fx),fy);
  return mixCell(a,b,fz);
 }
 static V clampV(V v){return {std::clamp(v.x,-12.f,12.f),std::clamp(v.y,-8.f,28.f),std::clamp(v.z,-12.f,12.f)};}
 float source(int x,int y,int z) const {
  const float tm=float(tick_)*dt,px=(float(x)+.5f)/nx-.5f,pz=(float(z)+.5f)/nz-.5f;
  float w=0;
  for(int i=0;i<3;++i){
   const float phase=6.2831853f*noise(seed_,unsigned(i),0,0,0);
   const float cx=.19f*float(i-1)+.035f*std::sin(tm*2.4f+phase);
   const float cz=.09f*float((i%2)*2-1)+.05f*std::cos(tm*1.8f+phase);
   const float dx=(px-cx)/.11f, dz=(pz-cz)/.18f,dy=(float(y)-2.2f)/1.7f;
   const float flick=.75f+.25f*std::sin(tm*(3.1f+.45f*float(i))+phase);
   w+=flick*std::exp(-(dx*dx+dy*dy+dz*dz));
  }
  return sat(w);
 }
 float pressure(int x,int y,int z,float center) const {
  if(y<=0)return center; // no normal flow through the hearth floor
  return inside(x,y,z)?p_[ix(x,y,z)]:0.f; // open sides/top
 }
public:
 explicit Solver(std::uint32_t seed):seed_(seed){}
 void step(){
  // Reaction/heat, smoke, buoyancy, source ellipsoids and cheap deterministic
  // stirring. Unlike the reference RSMPS solver this uses bounded simple
  // semi-Lagrangian advection and six Jacobi pressure iterations.
  for(int z=0;z<int(nz);++z)for(int y=0;y<int(ny);++y)for(int x=0;x<int(nx);++x){
   const auto k=ix(x,y,z); if(!inside(x,y,z)){reaction_[k]={};continue;}
   Cell c=state_[k];const float w=y<9?source(x,y,z):0.f;
   c.fuel=std::min(2.f,c.fuel+4.f*w*dt);
   c.heat=std::max(c.heat,1.16f*w);
   c.smoke=std::min(dmax,c.smoke+.34f*w*dt);
   const float burn=std::min(c.fuel,c.fuel*.185f);
   c.fuel=std::max(0.f,(c.fuel-burn)*.986f);
   c.heat=std::min(tmax,(c.heat+burn*4.4f)*.934f);
   c.smoke=std::min(dmax,(c.smoke+burn*.82f)*.977f);
   const float a=float(tick_)*.11f, yy=float(y)*.42f,zz=float(z)*.62f,xx=float(x)*.47f;
   c.v.x=(c.v.x+dt*(5.f*std::sin(a+yy+zz)-3.f*std::cos(xx*.3f+zz)))*.984f;
   c.v.z=(c.v.z+dt*(4.5f*std::cos(a*.8f+yy-xx)+2.f*std::sin(zz+xx)))*.984f;
   c.v.y=(c.v.y+dt*(22.f*c.heat-2.0f*c.smoke+18.f*w))*.984f;
   c.v=clampV(c.v);reaction_[k]=c;
  }
  for(int z=0;z<int(nz);++z)for(int y=0;y<int(ny);++y)for(int x=0;x<int(nx);++x){
   const auto k=ix(x,y,z);if(!inside(x,y,z)){adv_[k]={};continue;}
   const auto v=reaction_[k].v;adv_[k].v=sample(reaction_,float(x)-dt*v.x,float(y)-dt*v.y,float(z)-dt*v.z).v;
  }
  for(int z=0;z<int(nz);++z)for(int y=0;y<int(ny);++y)for(int x=0;x<int(nx);++x){
   const auto k=ix(x,y,z);p_[k]=pn_[k]=0.f;
   div_[k]=inside(x,y,z)?.5f*(get(adv_,x+1,y,z).v.x-get(adv_,x-1,y,z).v.x+get(adv_,x,y+1,z).v.y-get(adv_,x,y-1,z).v.y+get(adv_,x,y,z+1).v.z-get(adv_,x,y,z-1).v.z):0.f;
  }
  for(int iter=0;iter<6;++iter){
   for(int z=0;z<int(nz);++z)for(int y=0;y<int(ny);++y)for(int x=0;x<int(nx);++x){
    const auto k=ix(x,y,z);if(!inside(x,y,z)){pn_[k]=0;continue;}
    const float c=p_[k];
    pn_[k]=(pressure(x+1,y,z,c)+pressure(x-1,y,z,c)+pressure(x,y+1,z,c)+pressure(x,y-1,z,c)+pressure(x,y,z+1,c)+pressure(x,y,z-1,c)-div_[k])/6.f;
   }
   p_.swap(pn_);
  }
  for(int z=0;z<int(nz);++z)for(int y=0;y<int(ny);++y)for(int x=0;x<int(nx);++x){
   const auto k=ix(x,y,z);if(!inside(x,y,z)){state_[k]={};continue;}
   const float c=p_[k];V v=adv_[k].v;
   v.x-=.5f*(pressure(x+1,y,z,c)-pressure(x-1,y,z,c));
   v.y-=.5f*(pressure(x,y+1,z,c)-pressure(x,y-1,z,c));
   v.z-=.5f*(pressure(x,y,z+1,c)-pressure(x,y,z-1,c));
   v=clampV(v);if(y==1)v.y=std::max(0.f,v.y);
   Cell q=sample(reaction_,float(x)-dt*v.x,float(y)-dt*v.y,float(z)-dt*v.z);
   q.v=v;q.smoke=std::clamp(q.smoke,0.f,dmax);q.heat=std::clamp(q.heat,0.f,tmax);q.fuel=std::clamp(q.fuel,0.f,2.f);
   state_[k]=q;
  }
  // Limited reverse advection (MacCormack-style), as inspired by the RSMPS
  // scalar pass. Correct only against the original local 8-cell extrema;
  // no negative smoke/fuel or runaway temperature near sharp tongues.
  for(int z=0;z<int(nz);++z)for(int y=0;y<int(ny);++y)for(int x=0;x<int(nx);++x){
   const auto k=ix(x,y,z);if(!inside(x,y,z)){adv_[k]={};continue;}
   Cell q=state_[k];const V v=q.v;const auto forward=sample(state_,float(x)+dt*v.x,float(y)+dt*v.y,float(z)+dt*v.z);
   const auto original=reaction_[k];
   const int bx=int(std::floor(float(x)-dt*v.x)),by=int(std::floor(float(y)-dt*v.y)),bz=int(std::floor(float(z)-dt*v.z));
   float dlo=dmax,dhi=0,tlo=tmax,thi=0,flo=2.f,fhi=0;
   for(int dz=0;dz<2;++dz)for(int dy=0;dy<2;++dy)for(int dx=0;dx<2;++dx){
    const auto n=get(reaction_,bx+dx,by+dy,bz+dz);
    dlo=std::min(dlo,n.smoke);dhi=std::max(dhi,n.smoke);
    tlo=std::min(tlo,n.heat);thi=std::max(thi,n.heat);
    flo=std::min(flo,n.fuel);fhi=std::max(fhi,n.fuel);
   }
   q.smoke=std::clamp(q.smoke+.5f*(original.smoke-forward.smoke),dlo,dhi);
   q.heat=std::clamp(q.heat+.5f*(original.heat-forward.heat),tlo,thi);
   q.fuel=std::clamp(q.fuel+.5f*(original.fuel-forward.fuel),flo,fhi);
   adv_[k]=q;
  }
  state_.swap(adv_);
  ++tick_;
 }
 bool finite() const {
  for(const auto& c:state_)if(!std::isfinite(c.heat)||!std::isfinite(c.smoke)||!std::isfinite(c.fuel)||!std::isfinite(c.v.x)||!std::isfinite(c.v.y)||!std::isfinite(c.v.z)||c.heat<0||c.heat>tmax||c.smoke<0||c.smoke>dmax)return false;
  return true;
 }
 void pack(std::span<std::uint8_t,frameBytes> out) const{
  for(std::size_t i=0;i<cells;++i){out[2*i]=static_cast<std::uint8_t>(std::lround(sat(state_[i].smoke/dmax)*255.f));out[2*i+1]=static_cast<std::uint8_t>(std::lround(sat(state_[i].heat/tmax)*255.f));}
 }
};
inline std::uint64_t checksum(std::span<const std::uint8_t> b){std::uint64_t h=0xcbf29ce484222325ull;for(auto v:b){h^=v;h*=0x100000001b3ull;}return h;}
struct FrameSelection {unsigned a=0,b=1;float blend=0;};
struct FieldPair {const std::uint8_t* a=nullptr;const std::uint8_t* b=nullptr;float blend=0;};
class Cache {
 std::uint32_t seed_=0;std::uint64_t contentId_=0;std::vector<std::uint8_t> bytes_;
public:
 bool build(std::uint32_t seed){
  // CPU reference/preflight only. Playback gets an immutable, complete
  // packed loop. No expensive catch-up, seeking or state changes on render.
  auto solver=std::make_unique<Solver>(seed);
  std::vector<std::uint8_t> history(std::size_t(seam)*frameBytes),packed(cacheBytes);
  for(unsigned i=0;i<warm;++i){
   solver->step();if(i>=warm-seam)solver->pack(std::span<std::uint8_t,frameBytes>(history.data()+std::size_t(i-(warm-seam))*frameBytes,frameBytes));
  }
  for(unsigned f=0;f<frames;++f){
   solver->step();if(!solver->finite())return false;
   auto dst=std::span<std::uint8_t,frameBytes>(packed.data()+std::size_t(f)*frameBytes,frameBytes);solver->pack(dst);
   if(f>=frames-seam){
    unsigned n=f-(frames-seam);const float w=smooth(float(n+1)/seam);const auto* old=history.data()+std::size_t(n)*frameBytes;
    for(std::size_t k=0;k<frameBytes;++k)dst[k]=static_cast<std::uint8_t>(std::lround(mix(float(dst[k]),float(old[k]),w)));
   }
  }
  seed_=seed;contentId_=checksum(packed);bytes_.swap(packed);return true;
 }
 bool valid()const{return bytes_.size()==cacheBytes;}
 std::uint32_t seed()const{return seed_;}
 std::uint64_t contentId()const{return contentId_;}
 std::span<const std::uint8_t> bytes()const{return bytes_;}
 bool adopt(std::uint32_t seed,std::span<const std::uint8_t> data){if(data.size()!=cacheBytes)return false;bytes_.assign(data.begin(),data.end());seed_=seed;contentId_=checksum(bytes_);return true;}
 static FrameSelection selection(double t) noexcept{
  if(!std::isfinite(t)||t<0)t=0;
  const double k=std::fmod(t,double(frames)/rate)*rate;
  unsigned i=static_cast<unsigned>(k);if(i>=frames)i=0;
  return {i,(i+1)%frames,static_cast<float>(k-std::floor(k))};
 }
 FieldPair field(double t) const noexcept{
  if(!valid())return {};
  const auto f=selection(t);
  return {bytes_.data()+std::size_t(f.a)*frameBytes,bytes_.data()+std::size_t(f.b)*frameBytes,f.blend};
 }
};
// Backend-neutral upload contract; no device calls and no heap allocation.
// One instance per renderer/resource generation. Adjacent timeline frames
// retain one texture and swap its binding; repeated preview/program requests
// produce zero uploads. Pin the immutable Cache until submission/fence.
struct UploadPlan {
 bool valid=false;
 std::array<unsigned,2> resident{};
 std::array<bool,2> upload{};
 unsigned bindA=0,bindB=1;
 float blend=0;
 std::uint64_t generation=0,content=0,ticket=0;
 std::uint32_t seed=0;
};
class GpuResidency {
 bool valid_=false;
 std::uint64_t generation_=0,content_=0,ticket_=0;
 std::uint32_t seed_=0;
 std::array<unsigned,2> resident_{};
public:
 void invalidate() noexcept {valid_=false;++ticket_;}
 UploadPlan plan(const Cache& cache,double t,std::uint64_t generation)const noexcept{
  UploadPlan p;if(!cache.valid())return p;
  const auto f=Cache::selection(t);p.valid=true;p.blend=f.blend;p.generation=generation;p.content=cache.contentId();p.seed=cache.seed();p.ticket=ticket_;
  if(!valid_||generation_!=generation||content_!=p.content||seed_!=p.seed){
   p.resident={f.a,f.b};p.upload={true,true};return p;
  }
  p.resident=resident_;
  int a=-1,b=-1;
  for(int n=0;n<2;++n){if(resident_[std::size_t(n)]==f.a)a=n;if(resident_[std::size_t(n)]==f.b)b=n;}
  if(a<0&&b<0){p.resident={f.a,f.b};p.upload={true,true};return p;}
  if(a<0){a=1-b;p.resident[std::size_t(a)]=f.a;p.upload[std::size_t(a)]=true;}
  if(b<0){b=1-a;p.resident[std::size_t(b)]=f.b;p.upload[std::size_t(b)]=true;}
  p.bindA=unsigned(a);p.bindB=unsigned(b);return p;
 }
 // Only commit after both necessary uploads have been accepted by the native
 // backend. On any failure/resource loss invalidate: no partially valid pair.
 void commit(const UploadPlan& p,bool success) noexcept{
  if(!p.valid||!success||p.ticket!=ticket_){invalidate();return;}
  valid_=true;generation_=p.generation;content_=p.content;seed_=p.seed;resident_=p.resident;++ticket_;
 }
};
// Exact fixed-format preflight cache. A caller reads/writes outside the
// renderer and publishes only a validated complete immutable cache.
inline void put32(std::vector<std::uint8_t>& b,std::uint32_t x){for(unsigned i=0;i<4;++i)b.push_back(static_cast<std::uint8_t>(x>>(i*8)));}
inline void put64(std::vector<std::uint8_t>& b,std::uint64_t x){for(unsigned i=0;i<8;++i)b.push_back(static_cast<std::uint8_t>(x>>(i*8)));}
inline std::uint32_t get32(std::span<const std::uint8_t> b,std::size_t n){std::uint32_t v=0;for(unsigned i=0;i<4;++i)v|=std::uint32_t(b[n+i])<<(i*8);return v;}
inline std::uint64_t get64(std::span<const std::uint8_t> b,std::size_t n){std::uint64_t v=0;for(unsigned i=0;i<8;++i)v|=std::uint64_t(b[n+i])<<(i*8);return v;}
inline constexpr std::size_t headerBytes=44;
inline std::vector<std::uint8_t> encode(const Cache& c){
 if(!c.valid())return {};
 std::vector<std::uint8_t> out;out.reserve(headerBytes+cacheBytes);
 for(char ch:std::array<char,4>{'D','B','F','V'})out.push_back(static_cast<std::uint8_t>(ch));
 for(auto x:{revision,nx,ny,nz,rate,frames,c.seed()})put32(out,x);
 put32(out,static_cast<std::uint32_t>(cacheBytes));put64(out,checksum(c.bytes()));
 out.insert(out.end(),c.bytes().begin(),c.bytes().end());return out;
}
inline bool decode(Cache& c,std::span<const std::uint8_t> b,std::uint32_t expectedSeed){
 if(b.size()!=headerBytes+cacheBytes||b[0]!='D'||b[1]!='B'||b[2]!='F'||b[3]!='V')return false;
 if(get32(b,4)!=revision||get32(b,8)!=nx||get32(b,12)!=ny||get32(b,16)!=nz||get32(b,20)!=rate||get32(b,24)!=frames||get32(b,28)!=expectedSeed||get32(b,32)!=cacheBytes)return false;
 const auto data=b.subspan(headerBytes);if(checksum(data)!=get64(b,36))return false;
 return c.adopt(expectedSeed,data);
}
struct Sample {float density=0,temp=0;};
inline Sample mixS(Sample a,Sample b,float t){return {mix(a.density,b.density,t),mix(a.temp,b.temp,t)};}
inline Sample samplePacked(const std::uint8_t* a,float u,float v,float w){
 // The hardware texture sampler uses this exact linear normalized-coordinate
 // convention: texel centres at (i+.5)/dim, clamped to edges.
 if(!a)return {};
 float x=sat(u)*nx-.5f,y=sat(v)*ny-.5f,z=sat(w)*nz-.5f;
 int bx=int(std::floor(x)),by=int(std::floor(y)),bz=int(std::floor(z));
 const float fx=x-float(bx),fy=y-float(by),fz=z-float(bz);
 auto at=[&](int i,int j,int k){const auto q=2*ix(std::clamp(i,0,int(nx)-1),std::clamp(j,0,int(ny)-1),std::clamp(k,0,int(nz)-1));return Sample{a[q]/255.f,a[q+1]/255.f};};
 return mixS(mixS(mixS(at(bx,by,bz),at(bx+1,by,bz),fx),mixS(at(bx,by+1,bz),at(bx+1,by+1,bz),fx),fy),mixS(mixS(at(bx,by,bz+1),at(bx+1,by,bz+1),fx),mixS(at(bx,by+1,bz+1),at(bx+1,by+1,bz+1),fx),fy),fz);
}
inline V colour(float t){
 // Ember → orange → pale yellow. The raymarch uses continuous density and
 // emission, then the host places the low-res image inside its original arch.
 const V a{.32f,.045f,.025f},b{1.f,.22f,.045f},c{1.f,.72f,.17f},e{1.f,.94f,.66f};
 if(t<.28f)return a*(1-t/.28f)+b*(t/.28f);
 if(t<.68f)return b*(1-(t-.28f)/.40f)+c*((t-.28f)/.40f);
 return c*(1-sat((t-.68f)/.32f))+e*sat((t-.68f)/.32f);
}
struct Rgba {float r=0,g=0,b=0,a=0;};
inline Rgba ray(FieldPair p,float u,float v,float intensity){
 if(!p.a||!p.b)return {};
 p.blend=sat(p.blend);
 constexpr int steps=24;
 Rgba out{};float trans=1.f;intensity=std::isfinite(intensity)?std::clamp(intensity,.2f,2.f):1.f;
 const float heatGain=std::sqrt(intensity);
 for(int k=0;k<steps;++k){
  const float z=(float(k)+.5f)/steps;
  const auto c=mixS(samplePacked(p.a,u,v,z),samplePacked(p.b,u,v,z),p.blend);
  const float t=sat(c.temp*heatGain),d=sat(c.density*intensity);
  // Beer-Lambert extinction and separate thermal emission. Integrate radiance
  // even in thin hot gas; merely multiplying a hot palette by smoke opacity
  // made a barely visible smudge. RGB is radiance, alpha is extinction.
  const float hot=sat((t-.07f)/.93f);
  const float sigma=d*4.2f+t*.4f;
  const float opacity=1-std::exp(-sigma/steps);
  const float integral=sigma>1e-5f?opacity/sigma:1.f/steps;
  const V source=colour(t)*(7.f*std::pow(hot,1.45f))+V{.08f,.045f,.035f}*(d*3.5f);
  const float weight=trans*integral;
  out.r+=source.x*weight;out.g+=source.y*weight;out.b+=source.z*weight;trans*=1-opacity;
 }
 out.r=1-std::exp(-1.35f*out.r);out.g=1-std::exp(-1.35f*out.g);out.b=1-std::exp(-1.35f*out.b);
 out.a=1-trans;return out;
}
// Hard bound independent of source raster, aspect ratio or output size.
// A coarse field already contains only 24x40x16 cells. Sample a fixed
// projected lattice and bilinearly reconstruct it inside the hearth.
struct RayGrid {
 static constexpr unsigned width=32,height=48,count=width*height;
 std::array<Rgba,count> samples{};
 void render(FieldPair p,float intensity) noexcept {
  for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x)
   samples[y*width+x]=ray(p,float(x)/float(width-1),float(y)/float(height-1),intensity);
 }
 Rgba at(float u,float v)const noexcept {
  const float x=sat(u)*float(width-1),y=sat(v)*float(height-1);
  const auto x0=static_cast<unsigned>(x),y0=static_cast<unsigned>(y);
  const auto x1=std::min(x0+1,width-1),y1=std::min(y0+1,height-1);
  const auto blend=[](Rgba a,Rgba b,float k){return Rgba{mix(a.r,b.r,k),mix(a.g,b.g,k),mix(a.b,b.b,k),mix(a.a,b.a,k)};};
  return blend(blend(samples[y0*width+x0],samples[y0*width+x1],x-float(x0)),
               blend(samples[y1*width+x0],samples[y1*width+x1],x-float(x0)),y-float(y0));
 }
};
inline std::uint8_t byte(float x){return static_cast<std::uint8_t>(std::lround(sat(x)*255.f));}
} // namespace deckboy::experimental::fireside
