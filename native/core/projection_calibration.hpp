// SPDX-License-Identifier: GPL-3.0-or-later
// Independent structured-light calibration prototype; no upstream implementation used.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>
namespace deckboy::projection {
constexpr unsigned maxCameraPixels=1920*1080, maxProjectorSide=8192;
struct Point { double x=0,y=0; };
inline bool finite(Point p){return std::isfinite(p.x)&&std::isfinite(p.y);}
inline unsigned bits(unsigned n){unsigned b=0; for(--n;n;n>>=1)++b;return b;}
inline unsigned gray(unsigned n){return n^(n>>1);}
inline unsigned binary(unsigned n){for(unsigned m=n>>1;m;m>>=1)n^=m;return n;}
struct Shape { unsigned w=0,h=0; };
inline bool cameraOk(Shape s){return s.w>=2&&s.h>=2&&uint64_t(s.w)*s.h<=maxCameraPixels;}
inline bool projectorOk(Shape s){return s.w>=2&&s.h>=2&&s.w<=maxProjectorSide&&s.h<=maxProjectorSide;}
inline unsigned count(Shape p){return projectorOk(p)?2+2*(bits(p.w)+bits(p.h)):0;}
inline std::uint8_t pattern(Shape p,unsigned k,unsigned x,unsigned y){
 if(k>=count(p)||x>=p.w||y>=p.h)return 0;
 if(k<2)return k?255:0;
 unsigned q=(k-2)/2, b=bits(p.w);
 bool on=q<b?((gray(x)>>(b-1-q))&1u):((gray(y)>>(bits(p.h)-1-(q-b)))&1u);
 return (on!=bool(k&1u))?255:0;
}
struct Stamp { uint64_t session=0, sequence=0, captureTick=0, presentedTick=0; };
struct Sample { uint16_t x=0,y=0; uint8_t confidence=0; };
struct Map { Shape camera,projector; uint64_t session=0; std::vector<Sample> pixels; };
class Decoder {
 Shape c_,p_; uint64_t id_=0,lastTick_=0,lastPresent_=0,settle_=0; unsigned next_=0,min_=0; bool failed_=false;
 std::vector<uint8_t> black_,first_,confidence_;
 std::vector<Sample> storage_;
public:
 Decoder(Shape c,Shape p,uint64_t id,uint64_t settle,unsigned minContrast=25):c_(c),p_(p),id_(id),settle_(settle),min_(minContrast){
  if(!cameraOk(c)||!projectorOk(p)||!id||minContrast<1||minContrast>255){failed_=true;return;}
  const size_t n=size_t(c.w)*c.h;black_.resize(n);first_.resize(n);confidence_.resize(n);storage_.resize(n);
 }
 bool push(Stamp s,std::span<const uint8_t> lum){
  if(failed_||next_>=count(p_)||s.session!=id_||s.sequence!=next_||s.captureTick<=lastTick_||s.presentedTick<=lastPresent_||
     s.captureTick<s.presentedTick||s.captureTick-s.presentedTick<settle_||lum.size()!=storage_.size()){
   failed_=true;return false;
  }
  lastTick_=s.captureTick; lastPresent_=s.presentedTick;
  if(next_==0)std::copy(lum.begin(),lum.end(),black_.begin());
  else if(next_==1){
   for(size_t i=0;i<lum.size();++i){int d=int(lum[i])-black_[i];confidence_[i]=d>=int(min_)?uint8_t(d):0;black_[i]=confidence_[i];}
  }else if(!(next_&1u))std::copy(lum.begin(),lum.end(),first_.begin());
  else{
   const unsigned q=(next_-2)/2, xb=bits(p_.w);
   for(size_t i=0;i<lum.size();++i){
    int delta=int(first_[i])-lum[i]; unsigned mag=unsigned(std::abs(delta));
    // Relative black/white baseline suppresses ambient-only and weak, mixed stripes.
    if(mag<min_||mag*2u<black_[i])confidence_[i]=0;
    else confidence_[i]=std::min(confidence_[i],uint8_t(mag));
    auto& a=storage_[i]; if(q<xb)a.x=uint16_t((a.x<<1)|(delta>0));
    else a.y=uint16_t((a.y<<1)|(delta>0));
   }
  }
  ++next_;return true;
 }
 std::optional<Map> finish(){
  if(failed_||next_!=count(p_))return {};
  for(size_t i=0;i<storage_.size();++i){
   auto& s=storage_[i];s.x=uint16_t(binary(s.x));s.y=uint16_t(binary(s.y));
   s.confidence=s.x<p_.w&&s.y<p_.h?confidence_[i]:0;
  }
  failed_=true;return Map{c_,p_,id_,std::move(storage_)};
 }
};
inline Point lerp(Point a,Point b,double t){return {a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t};}
inline Point bilerp(const std::array<Point,4>& a,double u,double v){return lerp(lerp(a[0],a[1],u),lerp(a[3],a[2],u),v);}
inline double signedArea(Point a,Point b,Point c){return (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);}
inline bool validMap(const Map& m){return m.session&&cameraOk(m.camera)&&projectorOk(m.projector)&&m.pixels.size()==size_t(m.camera.w)*m.camera.h;}
inline std::optional<Point> lookup(const Map& m,Point c,unsigned minConf=25){
 if(!validMap(m)||!finite(c)||c.x<0||c.y<0||c.x>m.camera.w-1||c.y>m.camera.h-1)return {};
 unsigned x=std::min(unsigned(c.x),m.camera.w-2),y=std::min(unsigned(c.y),m.camera.h-2);
 std::array<Point,4> q{};unsigned dx[4]={0,1,1,0},dy[4]={0,0,1,1};
 for(unsigned k=0;k<4;k++){
  auto s=m.pixels[size_t(y+dy[k])*m.camera.w+x+dx[k]];
  if(s.confidence<minConf||s.x>=m.projector.w||s.y>=m.projector.h)return {};
  q[k]={double(s.x),double(s.y)};
 }
 // Do not interpolate across decoded discontinuities, including occlusions.
 for(unsigned i=0;i<4;i++)if(std::hypot(q[i].x-q[(i+1)%4].x,q[i].y-q[(i+1)%4].y)>12)return {};
 return bilerp(q,c.x-x,c.y-y);
}
struct WarpProposal { uint64_t session=0;Shape raster;unsigned cols=0,rows=0;std::array<Point,4> cornerOffsets{};std::vector<Point> gridOffsets; };
inline std::optional<WarpProposal> grid(const Map& m,const std::array<Point,4>& cameraQuad,unsigned cols,unsigned rows){
 if(!validMap(m)||cols<2||cols>9||rows<2||rows>9)return {};
 for(unsigned i=0;i<4;i++)if(!finite(cameraQuad[i])||signedArea(cameraQuad[i],cameraQuad[(i+1)%4],cameraQuad[(i+2)%4])<=0)return {};
 std::vector<Point> pts;pts.reserve(cols*rows);
 for(unsigned y=0;y<rows;y++)for(unsigned x=0;x<cols;x++){
  auto v=lookup(m,bilerp(cameraQuad,double(x)/(cols-1),double(y)/(rows-1)));
  if(!v)return {};
  // Decoder coordinates are pixel centres; geometry is in raster edge coordinates.
  pts.push_back({v->x+.5,v->y+.5});
 }
 for(unsigned y=0;y+1<rows;y++)for(unsigned x=0;x+1<cols;x++){
  Point a=pts[y*cols+x],b=pts[y*cols+x+1],c=pts[(y+1)*cols+x+1],d=pts[(y+1)*cols+x];
  if(signedArea(a,b,c)<=1||signedArea(a,c,d)<=1||signedArea(b,c,d)<=1||signedArea(d,a,b)<=1)return {};
 }
 std::array<Point,4> corners={pts[0],pts[cols-1],pts.back(),pts[(rows-1)*cols]};
 std::array<Point,4> base={Point{0,0},Point{double(m.projector.w),0},Point{double(m.projector.w),double(m.projector.h)},Point{0,double(m.projector.h)}};
 WarpProposal out{m.session,m.projector,cols,rows,{},{}};
 for(unsigned k=0;k<4;k++)out.cornerOffsets[k]={corners[k].x-base[k].x,corners[k].y-base[k].y};
 for(unsigned y=0;y<rows;y++)for(unsigned x=0;x<cols;x++){
  auto b=bilerp(corners,double(x)/(cols-1),double(y)/(rows-1)); auto p=pts[y*cols+x];out.gridOffsets.push_back({p.x-b.x,p.y-b.y});
 }
 return out;
}
// Seeded operator camera-space polygon; output conservative occupancy, NOT segmentation or hole filling.
inline std::optional<std::vector<uint8_t>> objectMask(const Map& m,std::span<const Point> polygon){
 if(!validMap(m)||polygon.size()<3||polygon.size()>128||uint64_t(m.projector.w)*m.projector.h>maxCameraPixels)return {};
 for(Point p:polygon)if(!finite(p)||p.x<0||p.y<0||p.x>=m.camera.w||p.y>=m.camera.h)return {};
 std::vector<uint8_t> mask(size_t(m.projector.w)*m.projector.h);
 // Scan each polygon's intersections with a camera row. No per-pixel*polygon workload.
 std::vector<double> crossings;crossings.reserve(polygon.size());
 for(unsigned y=0;y<m.camera.h;y++){
  crossings.clear();
  for(size_t i=0,j=polygon.size()-1;i<polygon.size();j=i++){
   auto a=polygon[i],b=polygon[j];
   if((a.y>y)!=(b.y>y))crossings.push_back(a.x+(y-a.y)*(b.x-a.x)/(b.y-a.y));
  }
  std::sort(crossings.begin(),crossings.end());
  size_t j=0;
  for(unsigned x=0;x<m.camera.w;x++){
   while(j<crossings.size()&&x>=crossings[j])++j;
   auto s=m.pixels[size_t(y)*m.camera.w+x];
   if(s.confidence&&s.x<m.projector.w&&s.y<m.projector.h)mask[size_t(s.y)*m.projector.w+s.x]|=j&1u?1u:2u;
  }
 }
 for(auto& a:mask)a=a==1?255:0; // ambiguous inside/outside correspondence stays unlit
 return mask;
}
// Relative displacement only, against explicitly captured registered reference plane.
inline std::optional<double> disparityResidual(const Map& reference,const Map& scene,unsigned x,unsigned y){
 if(!validMap(reference)||!validMap(scene)||reference.session==scene.session||reference.camera.w!=scene.camera.w||reference.camera.h!=scene.camera.h||
 reference.projector.w!=scene.projector.w||reference.projector.h!=scene.projector.h||x>=scene.camera.w||y>=scene.camera.h)return {};
 auto a=reference.pixels[size_t(y)*scene.camera.w+x],b=scene.pixels[size_t(y)*scene.camera.w+x];
 if(!a.confidence||!b.confidence)return {};
 return double(a.x)-b.x; // projector-pixel differential, never metres
}
// A band in relative disparity, not metric depth. No extrapolation or unknown illumination.
inline std::optional<std::vector<uint8_t>> disparityBand(const Map& reference,const Map& scene,double lo,double hi){
 if(!validMap(reference)||!validMap(scene)||reference.session==scene.session||reference.camera.w!=scene.camera.w||
 reference.camera.h!=scene.camera.h||reference.projector.w!=scene.projector.w||reference.projector.h!=scene.projector.h||
 uint64_t(scene.projector.w)*scene.projector.h>maxCameraPixels||!std::isfinite(lo)||!std::isfinite(hi)||lo>hi)return {};
 std::vector<uint8_t> out(size_t(scene.projector.w)*scene.projector.h);
 for(unsigned y=0;y<scene.camera.h;y++)for(unsigned x=0;x<scene.camera.w;x++){
  auto b=scene.pixels[size_t(y)*scene.camera.w+x];
  if(!b.confidence||b.x>=scene.projector.w||b.y>=scene.projector.h)continue;
  auto d=disparityResidual(reference,scene,x,y);
  out[size_t(b.y)*scene.projector.w+b.x]|=(d&&*d>=lo&&*d<=hi)?1u:2u;
 }
 for(auto& a:out)a=a==1?255:0;
 return out;
}
}
