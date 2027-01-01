// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026
// Opt-in standalone game experiment; no Project, Cue or live output state.
#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace deckboy::pixellandia {
constexpr double width=16., height=9., floorY=8.7, step=1./120.;
constexpr double halfW=.24, halfH=.34;
constexpr size_t maxPolygons=32, maxVertices=12;
struct Vec { double x=0,y=0; };
inline Vec operator+(Vec a,Vec b){return {a.x+b.x,a.y+b.y};}
inline Vec operator-(Vec a,Vec b){return {a.x-b.x,a.y-b.y};}
inline Vec operator*(Vec a,double k){return {a.x*k,a.y*k};}
inline double dot(Vec a,Vec b){return a.x*b.x+a.y*b.y;}
inline double cross(Vec a,Vec b){return a.x*b.y-a.y*b.x;}
inline double distance2(Vec a,Vec b){const auto d=a-b;return dot(d,d);}
inline bool finite(Vec p){return std::isfinite(p.x)&&std::isfinite(p.y);}
using Polygon=std::vector<Vec>;

inline bool validPolygon(const Polygon& q) {
 if(q.size()<3||q.size()>maxVertices){return false;}
 for(auto p:q){if(!finite(p)||p.x<0||p.x>width||p.y<0||p.y>floorY){return false;}}
 // Strict convexity, either winding; every other vertex on same side of each edge.
 // This also rejects bow ties, doubled vertices, concavity and degenerate edges.
 double area=0;
 for(size_t i=0;i<q.size();++i){area+=cross(q[i],q[(i+1)%q.size()]);}
 if(std::abs(area)<.005){return false;}
 const double sign=area>0?1.:-1.;
 for(size_t i=0;i<q.size();++i){
   const Vec a=q[i], edge=q[(i+1)%q.size()]-a;
   if(dot(edge,edge)<.0001){return false;}
   for(size_t j=0;j<q.size();++j){
     if(j==i||j==(i+1)%q.size()){continue;}
     if(sign*cross(edge,q[j]-a)<=1e-8){return false;}
   }
 }
 return true;
}
inline bool intersectsBox(const Polygon& q, Vec center,double hx=halfW,double hy=halfH) {
 auto separated=[&](Vec axis){
   double lo=dot(q[0],axis),hi=lo;
   for(auto v:q){const double d=dot(v,axis);lo=std::min(lo,d);hi=std::max(hi,d);}
   const double middle=dot(center,axis);
   const double radius=std::abs(axis.x)*hx+std::abs(axis.y)*hy;
   // Contact without penetration is not an overlap.
   return middle+radius<=lo+1e-9||middle-radius>=hi-1e-9;
 };
 if(separated({1,0})||separated({0,1})){return false;}
 for(size_t i=0;i<q.size();++i){
   const Vec e=q[(i+1)%q.size()]-q[i];
   if(separated({-e.y,e.x})){return false;}
 }
 return true;
}
struct Player { Vec pos, velocity; unsigned score=0, immunity=0, gateCooldown=0; bool grounded=false; };
struct Input { double axis=0; bool jump=false; };
struct Arena {
 std::vector<Polygon> walls;
 std::array<Player,2> players{};
 std::array<Vec,2> spawns{};
 Vec signal{};
 unsigned tick=0, signalIndex=0;
 int winner=-1; // -1 playing; 0/1 player; 2 draw.
 bool hasSignal=false;
 static constexpr std::array<Vec,2> gates{{{.8,4.9},{15.2,4.9}}};

 bool blocked(Vec p,double hx=halfW,double hy=halfH) const {
   if(!finite(p)||p.x-hx<0||p.x+hx>width||p.y-hy<0||p.y+hy>floorY){return true;}
   for(const auto& q:walls){if(intersectsBox(q,p,hx,hy)){return true;}}
   return false;
 }
 bool addPolygon(Polygon q) {
   if(walls.size()>=maxPolygons||!validPolygon(q)){return false;}
   // Reserve viable starting positions; otherwise an edit could trap either player.
   for(Vec p:spawns){if(intersectsBox(q,p)){return false;}}
   walls.emplace_back(std::move(q));return true;
 }
 bool replacePolygon(size_t i,Polygon q) {
   if(i>=walls.size()||!validPolygon(q)){return false;}
   for(Vec p:spawns){if(intersectsBox(q,p)){return false;}}
   walls[i]=std::move(q);return true;
 }
 bool removePolygon(size_t i){if(i>=walls.size()){return false;}walls.erase(walls.begin()+static_cast<std::ptrdiff_t>(i));return true;}
 void defaults() {
   walls.clear();spawns={Vec{1.4,floorY-halfH},Vec{14.6,floorY-halfH}};
   addPolygon({{2.5,6.7},{6.,6.7},{6.,7.0},{2.5,7.0}});
   addPolygon({{10.,6.7},{13.5,6.7},{13.5,7.0},{10.,7.0}});
   addPolygon({{5.9,5.2},{10.1,5.2},{10.1,5.5},{5.9,5.5}});
   addPolygon({{1.6,3.8},{4.7,3.8},{4.7,4.1},{1.6,4.1}});
   addPolygon({{11.3,3.8},{14.4,3.8},{14.4,4.1},{11.3,4.1}});
   reset();
 }
 Arena(){defaults();}
 void reset() {
   tick=0;signalIndex=0; winner=-1;hasSignal=false;
   for(size_t i=0;i<2;++i){players[i]={};players[i].pos=spawns[i];players[i].grounded=true;}
   nextSignal();
 }
 bool gateEnabled(size_t i) const {return !blocked(gates[i],halfW+.08,halfH+.08);}
 bool pulseActive() const {return tick%720>=600;}
 void nextSignal() {
   // Always choose a free pickup point; no random external state, reproducible rounds.
   constexpr std::array<Vec,10> locations{{{8,4.8},{4.2,6.25},{11.8,6.25},{3.1,3.35},{12.9,3.35},
     {8,8.1},{1.9,8.1},{14.1,8.1},{6.2,6.0},{9.8,6.0}}};
   hasSignal=false;
   // Fixed-size pass to bound processing even if room geometry covers every location.
   for(size_t k=0;k<locations.size();++k){
      const size_t i=(signalIndex+k)%locations.size();const Vec candidate=locations[i];
      if(!blocked(candidate,.23,.23)){
        signal=candidate;signalIndex=static_cast<unsigned>((i+1)%locations.size());hasSignal=true;return;
      }
   }
 }
 bool move(Player& p,double dx,bool vertical) const {
   // Fixed step speeds are capped; additionally substep <=0.05 wall units.
   const int parts=std::max(1,int(std::ceil(std::abs(dx)/.05)));
   const double delta=dx/parts;
   for(int k=0;k<parts;++k){
     const Vec start=p.pos;
     const Vec target=start+(vertical?Vec{0,delta}:Vec{delta,0});
     if(!blocked(target)){p.pos=target;continue;}
     // Find last nonpenetrating point instead of allowing tunnelling or clipping.
     double lo=0.,hi=1.;
     for(int i=0;i<15;++i){const double mid=(lo+hi)*.5;const Vec trial=start+(target-start)*mid;
       if(blocked(trial)){hi=mid;}else{lo=mid;}}
     p.pos=start+(target-start)*lo;return false;
   }
   return true;
 }
 void updatePlayer(size_t i, Input in) {
   Player& p=players[i];
   if(p.immunity){--p.immunity;}if(p.gateCooldown){--p.gateCooldown;}
   const double axis=std::isfinite(in.axis)?std::clamp(in.axis,-1.,1.):0.;
   const double wanted=axis*4.9;
   p.velocity.x+=std::clamp(wanted-p.velocity.x,-30.*step,30.*step);
   if(in.jump&&p.grounded){p.velocity.y=-10.8;p.grounded=false;}
   p.velocity.y=std::min(p.velocity.y+22.*step,12.);
   if(!move(p,p.velocity.x*step,false)){p.velocity.x=0;}
   p.grounded=false;
   if(!move(p,p.velocity.y*step,true)){p.grounded=p.velocity.y>0.;p.velocity.y=0.;}
   // Ground contact probe prevents a one-tick grounding flicker at rest.
   if(p.velocity.y>=0.&&blocked(p.pos+Vec{0,.003})){p.grounded=true;}
   if(p.gateCooldown==0&&gateEnabled(0)&&gateEnabled(1)){
     for(size_t g=0;g<2;++g){if(distance2(p.pos,gates[g])<.33*.33){
       p.pos=gates[1-g];p.velocity={};p.gateCooldown=90;p.grounded=false;break;}}
   }
   if(pulseActive()&&p.immunity==0&&std::abs(p.pos.x-width/2)<.18+halfW){
     p.pos=spawns[i];p.velocity={};p.grounded=true;p.immunity=120;p.gateCooldown=0;
   }
 }
 void advance(std::array<Input,2> in) {
   if(winner>=0){return;}
   ++tick;
   for(size_t i=0;i<2;++i){updatePlayer(i,in[i]);}
   if(hasSignal){
     const double d0=distance2(players[0].pos,signal),d1=distance2(players[1].pos,signal);
     if(std::min(d0,d1)<.48*.48 && std::abs(d0-d1)>1e-9){
       const size_t claim=d0<d1?0:1;
       if(++players[claim].score>=3){winner=static_cast<int>(claim);hasSignal=false;}
       else{nextSignal();}
     }
   }
   if(winner<0&&tick>=120*60){winner=players[0].score==players[1].score?2:players[0].score>players[1].score?0:1;}
 }
};
} // namespace deckboy::pixellandia
