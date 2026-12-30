// SPDX-License-Identifier: GPL-3.0-or-later
// Independent physical approximation of charge storage in a pickup tube;
// no external noncommercial simulator source, expressions or dependencies.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>
namespace deckboy::effects::pickup {
constexpr int gridLimit=160;
constexpr std::uint32_t magic=0x54554231u;
constexpr std::size_t maxStateBytes=12u*gridLimit*gridLimit+64u;
struct Params {float amount=.7f,lag=.55f,exposure=.5f,bloom=.25f,temperature=.5f;};
struct Clock {std::uint64_t frame=0;double seconds=-1.;bool hold=false;std::uint64_t owner=0;double sourceSeconds=-1.;};
struct Stamp {std::uint32_t kind=magic,w=0,h=0,gw=0,gh=0;std::uint64_t frame=0;double seconds=-1.;std::uint64_t owner=0;double sourceSeconds=-1.;};
static_assert(sizeof(Stamp)<=64);
inline float unit(float v) noexcept{return std::isfinite(v)?std::clamp(v,0.f,1.f):0.f;}
inline std::uint16_t quant(float v) noexcept{return static_cast<std::uint16_t>(std::lround(unit(v)*65535.f));}
inline float dequant(std::uint16_t v) noexcept{return static_cast<float>(v)/65535.f;}
inline std::uint16_t read16(const std::uint8_t* p) noexcept{std::uint16_t v;std::memcpy(&v,p,sizeof v);return v;}
inline void write16(std::uint8_t* p,std::uint16_t v) noexcept{std::memcpy(p,&v,sizeof v);}
inline std::pair<int,int> grid(int w,int h) noexcept{if(w<=0||h<=0)return {0,0};const int longest=std::max(w,h);if(longest<=gridLimit)return {w,h};return {std::max(1,static_cast<int>((static_cast<std::int64_t>(w)*gridLimit+longest/2)/longest)),std::max(1,static_cast<int>((static_cast<std::int64_t>(h)*gridLimit+longest/2)/longest))};}
// Saturating exposure well; brighter previous charge discharges more slowly.
// RGB residence time varies with temperature, not tape chroma processing.
inline float charge(float e,float exposure) noexcept{return unit(e*e*(.55f+1.45f*unit(exposure)));}
inline float tau(float lag,float old,float temperature,int channel,bool rising) noexcept{const float base=.025f+1.10f*unit(lag)*unit(lag),tint=unit(temperature)-.5f;const float slope=channel==0?1.f:channel==1?-.1f:-1.f;const float mult=std::clamp(1.f+1.35f*tint*slope,.32f,1.68f);return rising?std::max(.009f,base*.17f*mult):std::max(.012f,base*(.24f+1.22f*old)*mult);}
inline float drift(float old,float target,float dt,float lag,float temp,int c) noexcept{return unit(target+(old-target)*std::exp(-dt/tau(lag,old,temp,c,target>=old)));}
inline bool owns(const std::vector<std::uint8_t>& s) noexcept{std::uint32_t v=0;if(s.size()>=sizeof v)std::memcpy(&v,s.data(),sizeof v);return v==magic;}
inline void release(std::vector<std::uint8_t>* s) noexcept{if(s&&!s->empty())std::vector<std::uint8_t>().swap(*s);}
// A per-owner/per-stack slot holds packed 16-bit charge and sampled target.
// The lattice has at most 160x160 cells. Held output is strictly read-only.
template<class Rows> inline bool apply(std::vector<std::uint8_t>& pixels,int w,int h,Params p,Clock clock,std::vector<std::uint8_t>* state,Rows&& rows){
 if(!state||w<=0||h<=0||unit(p.amount)<=.0005f||static_cast<std::uint64_t>(w)*static_cast<std::uint64_t>(h)>pixels.size()/4u)return false;
 const auto [gw,gh]=grid(w,h);const auto n=static_cast<std::size_t>(gw)*static_cast<std::size_t>(gh),stripe=n*6u,bytes=sizeof(Stamp)+stripe*2u;
 Stamp stamp{};if(state->size()>=sizeof stamp)std::memcpy(&stamp,state->data(),sizeof stamp);
 const bool timeOK=std::isfinite(clock.seconds)&&clock.seconds>=0.,priorTime=std::isfinite(stamp.seconds)&&stamp.seconds>=0.;
 const double delta=timeOK&&priorTime?clock.seconds-stamp.seconds:static_cast<double>(clock.frame>=stamp.frame?clock.frame-stamp.frame:0u)/30.;
 const bool sourceOK=std::isfinite(clock.sourceSeconds)&&clock.sourceSeconds>=0.,priorSource=std::isfinite(stamp.sourceSeconds)&&stamp.sourceSeconds>=0.;
 const double sd=sourceOK&&priorSource?clock.sourceSeconds-stamp.sourceSeconds:0.;
 const bool sourceJump=sourceOK&&priorSource&&(sd<-.001||sd>std::max(.25,2.*std::max(0.,delta)));
 const bool bad=state->size()!=bytes||stamp.kind!=magic||stamp.owner!=clock.owner||sourceJump||stamp.w!=static_cast<unsigned>(w)||stamp.h!=static_cast<unsigned>(h)||stamp.gw!=static_cast<unsigned>(gw)||stamp.gh!=static_cast<unsigned>(gh)||clock.frame<stamp.frame||delta<0.||delta>.35;
 if(clock.hold&&bad)return false;
 if(bad){state->assign(bytes,0);stamp={magic,static_cast<unsigned>(w),static_cast<unsigned>(h),static_cast<unsigned>(gw),static_cast<unsigned>(gh),clock.frame,clock.seconds,clock.owner,clock.sourceSeconds};}
 auto* charges=state->data()+sizeof stamp;auto* targets=charges+stripe;
 if(!clock.hold&&(bad||delta>1e-6)){
  const float dt=static_cast<float>(std::clamp(delta,0.,.12));
  for(int y=0;y<gh;++y)for(int x=0;x<gw;++x){const int x0=static_cast<int>(static_cast<std::int64_t>(4*x+1)*w/(4*gw)),x1=static_cast<int>(static_cast<std::int64_t>(4*x+3)*w/(4*gw)),y0=static_cast<int>(static_cast<std::int64_t>(4*y+1)*h/(4*gh)),y1=static_cast<int>(static_cast<std::int64_t>(4*y+3)*h/(4*gh));
   const auto pos=[&](int xx,int yy){return pixels.data()+(static_cast<std::size_t>(yy)*static_cast<std::size_t>(w)+static_cast<std::size_t>(xx))*4u;};
   const std::array<const std::uint8_t*,4> taps{pos(x0,y0),pos(x1,y0),pos(x0,y1),pos(x1,y1)};
   for(int c=0;c<3;++c){float sum=0.f,peak=0.f;for(auto* tap:taps){const float e=static_cast<float>(tap[c])*static_cast<float>(tap[3])/(255.f*255.f),q=charge(e,p.exposure);sum+=q;peak=std::max(peak,q);}const float target=.72f*(sum*.25f)+.28f*peak;const auto ix=(static_cast<std::size_t>(y)*static_cast<std::size_t>(gw)+static_cast<std::size_t>(x))*6u+static_cast<std::size_t>(c)*2u;const float old=dequant(read16(charges+ix));write16(charges+ix,quant(bad?target:drift(old,target,dt,p.lag,p.temperature,c)));write16(targets+ix,quant(target));}
  }
  stamp.frame=clock.frame;stamp.seconds=clock.seconds;stamp.owner=clock.owner;stamp.sourceSeconds=clock.sourceSeconds;std::memcpy(state->data(),&stamp,sizeof stamp);
 }
 // Signed correction leaves the full-raster picture's fine detail intact.
 // Four-adjacent-grid beam spread remains local and bounded; no strobe.
 std::array<int,3u*gridLimit*gridLimit> correction{};
 const auto sample=[&](const std::uint8_t* src,int x,int y,int c){x=std::clamp(x,0,gw-1);y=std::clamp(y,0,gh-1);return dequant(read16(src+(static_cast<std::size_t>(y)*static_cast<std::size_t>(gw)+static_cast<std::size_t>(x))*6u+static_cast<std::size_t>(c)*2u));};
 for(int y=0;y<gh;++y)for(int x=0;x<gw;++x)for(int c=0;c<3;++c){const float q=sample(charges,x,y,c),e=sample(targets,x,y,c),lag=std::sqrt(q)-std::sqrt(e);const std::array<float,4> adj{sample(charges,x-1,y,c),sample(charges,x+1,y,c),sample(charges,x,y-1,c),sample(charges,x,y+1,c)};const float edge=.65f*(*std::max_element(adj.begin(),adj.end()))+.35f*(adj[0]+adj[1]+adj[2]+adj[3])*.25f;const float spill=unit((std::max(q,edge)-.58f)/.42f),bloom=unit(p.bloom)*.18f*spill*spill*(1.f-std::sqrt(e));correction[(static_cast<std::size_t>(y)*static_cast<std::size_t>(gw)+static_cast<std::size_t>(x))*3u+static_cast<std::size_t>(c)]=static_cast<int>(std::lround((lag+bloom)*(255.f*256.f)));}
 const int strength=static_cast<int>(std::lround(unit(p.amount)*256.f));const auto step=(static_cast<std::int64_t>(gw)<<24)/w,xMax=static_cast<std::int64_t>(gw-1)<<24;
 const auto at=[&](int i,int j,int c){return correction[(static_cast<std::size_t>(j)*static_cast<std::size_t>(gw)+static_cast<std::size_t>(i))*3u+static_cast<std::size_t>(c)];};const auto roundQ8=[](int v){return v>=0?(v+128)/256:-((-v+128)/256);};
 rows(h,w,[&](int yBegin,int yEnd){std::array<int,3u*gridLimit> row{};for(int y=yBegin;y<yEnd;++y){const auto yq=std::clamp((static_cast<std::int64_t>(2)*y+1)*gh*128/h-128,static_cast<std::int64_t>(0),static_cast<std::int64_t>(gh-1)*256);const int ya=static_cast<int>(yq/256),yb=std::min(ya+1,gh-1),fy=static_cast<int>(yq%256);for(int x=0;x<gw;++x)for(int c=0;c<3;++c){const int a=at(x,ya,c),b=at(x,yb,c);row[static_cast<std::size_t>(x)*3u+static_cast<std::size_t>(c)]=a+roundQ8((b-a)*fy);}auto xp=step/2-(static_cast<std::int64_t>(1)<<23);auto* dst=pixels.data()+static_cast<std::size_t>(y)*static_cast<std::size_t>(w)*4u;for(int x=0;x<w;++x,xp+=step,dst+=4){if(dst[3]==0)continue;const auto q=std::clamp(xp,static_cast<std::int64_t>(0),xMax);const int xa=static_cast<int>(q>>24),xb=std::min(xa+1,gw-1),fx=static_cast<int>((q>>16)&255);const int gain=dst[3]==255?strength:(strength*static_cast<int>(dst[3])+127)/255;const auto* a=row.data()+static_cast<std::size_t>(xa)*3u;const auto* b=row.data()+static_cast<std::size_t>(xb)*3u;for(int c=0;c<3;++c){const int v=a[c]+roundQ8((b[c]-a[c])*fx),d=roundQ8(roundQ8(v*gain));dst[c]=static_cast<std::uint8_t>(std::clamp(static_cast<int>(dst[c])+d,0,255));}}}});
 return true;
}
} // namespace deckboy::effects::pickup
