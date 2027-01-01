// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "projection_calibration.hpp"
namespace deckboy::projection {
// Explicit diagram-space rectangles inside two simulated foreground objects.
// They are operator-selected seeds, not detections or measured scene geometry.
struct Region { unsigned left,top,right,bottom; };
inline constexpr Region seed(unsigned n){return n%2?Region{228,76,302,143}:Region{82,71,153,139};}
inline constexpr bool inside(Region r,unsigned x,unsigned y){return x>=r.left&&x<r.right&&y>=r.top&&y<r.bottom;}
inline int simulatedDisparity(unsigned x,unsigned y){
 if(inside({65,55,170,155},x,y))return 6;
 if(inside({210,60,322,160},x,y))return 12;
 return 0;
}
struct MaskProposal {
 uint64_t referenceSession=0,sceneSession=0;
 unsigned region=0;
 // Native output-wide mask operates BEFORE projector warp. Path stores inverse
 // normalized source coordinates, not raw projector pixels.
 std::vector<Point> sourcePath,projectorPath;
};
inline std::array<Point,4> gridCell(const WarpProposal& p,unsigned x,unsigned y){
 std::array<Point,4> corners={Point{0,0},Point{double(p.raster.w),0},
     Point{double(p.raster.w),double(p.raster.h)},Point{0,double(p.raster.h)}};
 for(unsigned k=0;k<4;k++){corners[k].x+=p.cornerOffsets[k].x;corners[k].y+=p.cornerOffsets[k].y;}
 std::array<Point,4> q;const unsigned dx[]={0,1,1,0},dy[]={0,0,1,1};
 for(unsigned k=0;k<4;k++){
  unsigned i=x+dx[k],j=y+dy[k];auto a=bilerp(corners,double(i)/(p.cols-1),double(j)/(p.rows-1));
  auto d=p.gridOffsets[size_t(j)*p.cols+i];q[k]={a.x+d.x,a.y+d.y};
 }
 return q;
}
inline bool validProposal(const WarpProposal& p){
 if(!p.session||!projectorOk(p.raster)||p.cols<2||p.cols>9||p.rows<2||p.rows>9||
    p.gridOffsets.size()!=size_t(p.cols)*p.rows)return false;
 for(auto v:p.cornerOffsets)if(!finite(v)||std::abs(v.x)>p.raster.w||std::abs(v.y)>p.raster.h)return false;
 for(auto v:p.gridOffsets)if(!finite(v)||std::abs(v.x)>p.raster.w||std::abs(v.y)>p.raster.h)return false;
 return true;
}
inline std::optional<Point> warpPoint(const WarpProposal& p,Point uv){
 if(!validProposal(p)||!finite(uv)||uv.x<0||uv.y<0||uv.x>1||uv.y>1)return {};
 double gx=uv.x*(p.cols-1),gy=uv.y*(p.rows-1);
 unsigned x=std::min(unsigned(gx),p.cols-2),y=std::min(unsigned(gy),p.rows-2);
 return bilerp(gridCell(p,x,y),gx-x,gy-y);
}
// Newton solve per convex bilinear cell, bounded 64 cells * 12 steps;
// independently verify round-trip. Not a general lens calibration.
inline std::optional<Point> inverseWarp(const WarpProposal& p,Point target){
 if(!validProposal(p)||!finite(target))return {};
 std::optional<Point> found;
 for(unsigned y=0;y+1<p.rows;y++)for(unsigned x=0;x+1<p.cols;x++){
  auto a=gridCell(p,x,y);
  if(signedArea(a[0],a[1],a[2])<=1||signedArea(a[0],a[2],a[3])<=1||
     signedArea(a[1],a[2],a[3])<=1||signedArea(a[3],a[0],a[1])<=1)return {};
  double u=.5,v=.5;
  for(unsigned k=0;k<12;k++){
   auto q=bilerp(a,u,v);
   Point du{(a[1].x-a[0].x)*(1-v)+(a[2].x-a[3].x)*v,
            (a[1].y-a[0].y)*(1-v)+(a[2].y-a[3].y)*v};
   Point dv{(a[3].x-a[0].x)*(1-u)+(a[2].x-a[1].x)*u,
            (a[3].y-a[0].y)*(1-u)+(a[2].y-a[1].y)*u};
   double det=du.x*dv.y-du.y*dv.x;
   if(!std::isfinite(det)||std::abs(det)<1e-8)break;
   double ex=q.x-target.x,ey=q.y-target.y;
   u-=(ex*dv.y-ey*dv.x)/det;v-=(du.x*ey-du.y*ex)/det;
   if(!std::isfinite(u)||!std::isfinite(v)||std::abs(u)>4||std::abs(v)>4)break;
  }
  if(u<-.000001||u>1.000001||v<-.000001||v>1.000001||!std::isfinite(u)||!std::isfinite(v))continue;
  Point uv{(x+std::clamp(u,0.,1.))/(p.cols-1),(y+std::clamp(v,0.,1.))/(p.rows-1)};
  auto q=warpPoint(p,uv);
  if(!q||std::hypot(q->x-target.x,q->y-target.y)>.02)continue;
  if(found&&std::hypot(found->x-uv.x,found->y-uv.y)>.000001)return {}; // overlapping/folded mapping
  found=uv;
 }
 return found;
}
inline std::optional<MaskProposal> sceneMaskProposal(const Map& reference,const Map& scene,
  const WarpProposal& p,unsigned region){
 if(!validMap(reference)||!validMap(scene)||reference.session==scene.session||
   p.session!=reference.session||scene.camera.w!=reference.camera.w||scene.camera.h!=reference.camera.h||
   scene.projector.w!=p.raster.w||scene.projector.h!=p.raster.h||region>1)return {};
 const auto r=seed(region);
 // 32 boundary samples, safely inside the known seeded simulated object. Reject
 // an invalid or mixed disparity interior, not just four good corner points.
 const int expected=region?12:6;
 for(unsigned y=r.top;y<=r.bottom;y++)for(unsigned x=r.left;x<=r.right;x++){
  auto d=disparityResidual(reference,scene,x,y);
  if(!d||std::abs(*d+expected)>.01)return {};
 }
 const std::array<Point,4> q={Point{double(r.left),double(r.top)},Point{double(r.right),double(r.top)},
    Point{double(r.right),double(r.bottom)},Point{double(r.left),double(r.bottom)}};
 MaskProposal out{reference.session,scene.session,region,{},{}};
 for(unsigned side=0;side<4;side++)for(unsigned k=0;k<8;k++){
  auto camera=lerp(q[side],q[(side+1)%4],double(k)/8);
  auto projected=lookup(scene,camera);
  if(!projected)return {};
  projected->x+=.5;projected->y+=.5;
  auto uv=inverseWarp(p,*projected);
  if(!uv)return {};
  out.sourcePath.push_back(*uv);out.projectorPath.push_back(*projected);
 }
 // Reject self-crossing mapped boundaries and near-zero area.
 double area=0;const size_t n=out.sourcePath.size();
 for(size_t i=0;i<n;i++){
  auto a=out.sourcePath[i],b=out.sourcePath[(i+1)%n];area+=a.x*b.y-a.y*b.x;
  for(size_t j=i+2;j<n;j++){
   if(i==0&&j==n-1)continue;
   auto c=out.sourcePath[j],d=out.sourcePath[(j+1)%n];
   if(signedArea(a,b,c)*signedArea(a,b,d)<0&&signedArea(c,d,a)*signedArea(c,d,b)<0)return {};
  }
 }
 if(area<.0001)return {};
 return out;
}
constexpr unsigned previewW=96,previewH=54;
using Preview=std::array<uint8_t,previewW*previewH>;
// Conservative low-resolution projector-space *preview*, not an output mask.
// Points of conflicting membership or unknown depth remain dark.
inline Preview depthPreview(const Map& reference,const Map& scene,int disparity){
 Preview out{};
 if(!validMap(reference)||!validMap(scene)||reference.session==scene.session||
    reference.camera.w!=scene.camera.w||reference.camera.h!=scene.camera.h||
    reference.projector.w!=scene.projector.w||reference.projector.h!=scene.projector.h)return out;
 for(unsigned y=0;y<scene.camera.h;y++)for(unsigned x=0;x<scene.camera.w;x++){
  auto a=reference.pixels[size_t(y)*scene.camera.w+x],b=scene.pixels[size_t(y)*scene.camera.w+x];
  if(!b.confidence||b.x>=scene.projector.w||b.y>=scene.projector.h)continue;
  const unsigned px=unsigned(uint64_t(b.x)*previewW/scene.projector.w),py=unsigned(uint64_t(b.y)*previewH/scene.projector.h);
  out[size_t(py)*previewW+px]|=(a.confidence&&a.x<reference.projector.w&&a.y<reference.projector.h&&int(a.x)-int(b.x)==disparity)?1u:2u;
 }
 for(auto& x:out)x=x==1?255:0;
 return out;
}
}
