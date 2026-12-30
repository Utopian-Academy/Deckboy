// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026
// Separate game-owned room geometry. No Deckboy Project or output routing.
#pragma once
#include "arena.hpp"
#include <charconv>
#include <cstdint>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace deckboy::pixellandia {
using Corners=std::array<Vec,4>; // TL,TR,BR,BL in normalized projector UV
constexpr Corners identityCorners{{{0,0},{1,0},{1,1},{0,1}}};
struct Projection {
 std::array<double,9> m{1,0,0,0,1,0,0,0,1},inv=m;
 Corners corners=identityCorners;
 static std::optional<Projection> make(Corners q) {
   // Reject out-of-bounds, folds, reversed winding, collapsed and near-edge-on surfaces.
   for(auto v:q){if(!finite(v)||v.x<0||v.x>1||v.y<0||v.y>1){return std::nullopt;}}
   double area=0.;
   for(size_t i=0;i<4;++i){
     const Vec a=q[i],b=q[(i+1)%4],c=q[(i+2)%4];area+=cross(a,b);
     if(distance2(a,b)<.035*.035||cross(b-a,c-b)<=.003){return std::nullopt;}
   }
   if(area<.10){return std::nullopt;}
   const Vec d1=q[1]-q[2],d2=q[3]-q[2],d3=q[0]-q[1]+q[2]-q[3];
   double g=0.,h=0.;
   if(std::abs(d3.x)+std::abs(d3.y)>1e-12){
     const double det=cross(d1,d2);if(std::abs(det)<.003){return std::nullopt;}
     g=cross(d3,d2)/det;h=cross(d1,d3)/det;
   }
   // A homography may still have a pole or extreme singularity inside a quad.
   // Its denominator is affine: checking all four corners bounds the whole domain.
   for(double z:{1.,1.+g,1.+h,1.+g+h}){if(!std::isfinite(z)||z<.10||z>10.){return std::nullopt;}}
   Projection p;p.corners=q;
   p.m={q[1].x-q[0].x+g*q[1].x,q[3].x-q[0].x+h*q[3].x,q[0].x,
        q[1].y-q[0].y+g*q[1].y,q[3].y-q[0].y+h*q[3].y,q[0].y,g,h,1.};
   const auto& a=p.m;
   p.inv={a[4]*a[8]-a[5]*a[7],a[2]*a[7]-a[1]*a[8],a[1]*a[5]-a[2]*a[4],
          a[5]*a[6]-a[3]*a[8],a[0]*a[8]-a[2]*a[6],a[2]*a[3]-a[0]*a[5],
          a[3]*a[7]-a[4]*a[6],a[1]*a[6]-a[0]*a[7],a[0]*a[4]-a[1]*a[3]};
   const double det=a[0]*p.inv[0]+a[1]*p.inv[3]+a[2]*p.inv[6];
   if(!std::isfinite(det)||std::abs(det)<.00001){return std::nullopt;}
   for(double& v:p.inv){v/=det;if(!std::isfinite(v)){return std::nullopt;}}
   return p;
 }
 static std::optional<Vec> apply(const std::array<double,9>& a,Vec v) {
   const double z=a[6]*v.x+a[7]*v.y+a[8];
   if(!finite(v)||!std::isfinite(z)||std::abs(z)<1e-9){return std::nullopt;}
   Vec w{(a[0]*v.x+a[1]*v.y+a[2])/z,(a[3]*v.x+a[4]*v.y+a[5])/z};
   return finite(w)?std::optional<Vec>{w}:std::nullopt;
 }
 std::optional<Vec> forward(Vec arena) const {
   return apply(m,{arena.x/width,arena.y/height});
 }
 std::optional<Vec> reverse(Vec uv) const {
   const auto v=apply(inv,uv);
   if(!v){return std::nullopt;}
   return Vec{v->x*width,v->y*height};
 }
};
struct Room {
 std::vector<Polygon> walls;
 Corners corners=identityCorners;
 static Room from(const Arena& a,const Projection& p){return {a.walls,p.corners};}
};
// Canonical integer millionths, no floating lexical ambiguity, <= one projected
// subpixel at practical canvas sizes, stable byte-for-byte save/load. Parse
// bounded total text, counts and coordinate tokens before any state is changed.
constexpr int mapUnits=1000000;
constexpr size_t maxRoomBytes=65536;
inline int quantize(double v){return static_cast<int>(std::llround(v*mapUnits));}
inline std::optional<Room> canonicalRoom(const Room& room) {
 if(room.walls.size()>maxPolygons||!Projection::make(room.corners)){return std::nullopt;}
 Room r;
 for(size_t i=0;i<4;++i){
    r.corners[i]={double(quantize(room.corners[i].x))/mapUnits,double(quantize(room.corners[i].y))/mapUnits};
 }
 if(!Projection::make(r.corners)){return std::nullopt;}
 Arena a;a.walls.clear();
 for(const auto& q:room.walls){
   if(!validPolygon(q)){return std::nullopt;}
   Polygon poly;poly.reserve(q.size());
   for(auto v:q){poly.push_back({double(quantize(v.x/width))*width/mapUnits,double(quantize(v.y/height))*height/mapUnits});}
   // floorY / height quantization may round a point at the floor just above it.
   for(auto& v:poly){if(v.y>floorY&&v.y-floorY<height/mapUnits){v.y=floorY;}}
   if(!a.addPolygon(poly)){return std::nullopt;}
   r.walls.push_back(std::move(poly));
 }
 a.reset();if(!a.hasSignal){return std::nullopt;}
 return r;
}
inline std::optional<std::string> encodeRoom(const Room& room) {
 const auto r=canonicalRoom(room);if(!r){return std::nullopt;}
 std::ostringstream o;o.imbue(std::locale::classic());
 o<<"PIXELLANDIA 1\nPIN";
 for(auto v:r->corners){o<<' '<<quantize(v.x)<<' '<<quantize(v.y);}
 o<<"\nWALLS "<<r->walls.size()<<'\n';
 for(const auto& q:r->walls){
   o<<"POLY "<<q.size();for(auto v:q){o<<' '<<quantize(v.x/width)<<' '<<quantize(v.y/height);}
   o<<'\n';
 }
 o<<"END\n";return o.str();
}
inline std::optional<Room> decodeRoom(std::string_view bytes) {
 if(bytes.empty()||bytes.size()>maxRoomBytes){return std::nullopt;}
 std::istringstream in{std::string(bytes)};in.imbue(std::locale::classic());
 auto word=[&](std::string_view want){std::string s;return bool(in>>s)&&s==want;};
 auto integer=[&](int min,int max,int& value){
   std::string s;if(!(in>>s)||s.size()>10){return false;}
   const auto [end,err]=std::from_chars(s.data(),s.data()+s.size(),value);
   return err==std::errc{}&&end==s.data()+s.size()&&value>=min&&value<=max;
 };
 if(!word("PIXELLANDIA")||!word("1")||!word("PIN")){return std::nullopt;}
 Room r;
 for(auto& v:r.corners){int x,y;if(!integer(0,mapUnits,x)||!integer(0,mapUnits,y)){return std::nullopt;}
   v={double(x)/mapUnits,double(y)/mapUnits};}
 int count;if(!word("WALLS")||!integer(0,int(maxPolygons),count)){return std::nullopt;}
 for(int i=0;i<count;++i){
   int n;if(!word("POLY")||!integer(3,int(maxVertices),n)){return std::nullopt;}
   Polygon poly;poly.reserve(size_t(n));
   for(int j=0;j<n;++j){int x,y;if(!integer(0,mapUnits,x)||!integer(0,quantize(floorY/height),y)){return std::nullopt;}
     poly.push_back({double(x)*width/mapUnits,std::min(floorY,double(y)*height/mapUnits)});}
   r.walls.push_back(std::move(poly));
 }
 if(!word("END")){return std::nullopt;}
 std::string trailing;if(in>>trailing){return std::nullopt;}
 return canonicalRoom(r);
}
// All accepted changes are committed together; on failure the caller keeps
// its current map, pin and round exactly, avoiding half-applied calibration.
inline bool applyRoom(const Room& room,Arena& target,Projection& projection) {
 const auto r=canonicalRoom(room);if(!r){return false;}
 const auto pr=Projection::make(r->corners);if(!pr){return false;}
 Arena fresh;fresh.walls=r->walls;fresh.reset();
 target=std::move(fresh);projection=*pr;return true;
}
} // namespace deckboy::pixellandia
