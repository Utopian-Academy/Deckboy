// SPDX-License-Identifier: GPL-3.0-or-later
#include "room.hpp"
#include <cstdlib>
#include <iostream>
using namespace deckboy::pixellandia;
static void require(bool yes,const char* what){if(!yes){std::cerr<<"FAIL "<<what<<'\n';std::exit(1);}}
int main(){
 Projection id;
 require(distance2(id.forward({8,4.5}).value(),{.5,.5})<1e-16,"identity projector defaults");
 const Corners corners{{{.10,.14},{.91,.04},{.83,.91},{.04,.79}}};
 const auto pin=Projection::make(corners);require(bool(pin),"valid asymmetric perspective");
 std::array<Vec,4> src{{{0,0},{width,0},{width,height},{0,height}}};
 for(size_t i=0;i<4;++i){require(distance2(pin->forward(src[i]).value(),corners[i])<1e-16,"exact pin corner");}
 for(int y=0;y<=20;++y){for(int x=0;x<=20;++x){
    Vec v{width*x/20.,height*y/20.};require(distance2(pin->reverse(pin->forward(v).value()).value(),v)<1e-18,"441 point forward inverse");}}
 const Vec mid=pin->forward({width*.5,height*.5}).value();
 const Vec bilinear=(corners[0]+corners[1]+corners[2]+corners[3])*.25;
 require(distance2(mid,bilinear)>.00001,"true projective rather than bilinear");
 const Vec a=pin->forward({1,2}).value(),b=pin->forward({15,2}).value(),c=pin->forward({8,2}).value();
 require(std::abs(cross(b-a,c-a))<1e-12,"projective straight lines");
 require(!Projection::make({{{0,0},{1,1},{1,0},{0,1}}}),"folded pin");
 require(!Projection::make({{{0,0},{1,0},{1,0},{0,1}}}),"degenerate pin");
 require(!Projection::make({{{0,0},{.01,0},{.01,1},{0,1}}}),"near-degenerate pin");
 require(!Projection::make({{{1,0},{0,0},{0,1},{1,1}}}),"mirrored winding");
 require(!Projection::make({{{0,0},{NAN,0},{1,1},{0,1}}}),"NaN pin");
 Arena arena;Room room=Room::from(arena,*pin);
 room.walls.push_back({{7.1,2.12},{8.93,2.18},{8.1,3.25}});
 const auto bytes=encodeRoom(room);require(bool(bytes),"encode map");
 const auto parsed=decodeRoom(*bytes);require(bool(parsed),"decode canonical map");
 require(encodeRoom(*parsed).value()==*bytes,"byte stable save/load");
 for(size_t i=0;i<bytes->size()-1;++i){require(!decodeRoom(bytes->substr(0,i)),"reject incomplete prefix");}
 require(!decodeRoom(*bytes+"garbage"),"trailing token");
 require(!decodeRoom(std::string(maxRoomBytes+1,'a')),"oversized");
 require(!decodeRoom("PIXELLANDIA 1 PIN 0 0 1000000 0 1000000 1000000 0 1000000 WALLS 33 END"),"oversized polygons");
 require(!decodeRoom("PIXELLANDIA 1 PIN 0 0 1000000 0 1000000 1000000 0 1000000 WALLS 1 POLY 13 END"),"oversized vertices");
 require(!decodeRoom("PIXELLANDIA 1 PIN 0 0 1000001 0 1000000 1000000 0 1000000 WALLS 0 END"),"out of canvas");
 require(!decodeRoom("PIXELLANDIA 1 PIN 0 0 1000000 0 1000000 1000000 0 1000000 WALLS 1 POLY 4 100000 100000 200000 200000 100000 200000 200000 100000 END"),"self intersecting wall");
 require(!decodeRoom("PIXELLANDIA 1 PIN 0 0 0 0 1000000 1000000 0 1000000 WALLS 0 END"),"degenerate pin file");
 require(!decodeRoom("PIXELLANDIA 1 PIN 0 0 1e6 0 1000000 1000000 0 1000000 WALLS 0 END"),"non canonical numeric");
 // The persistent codec also refuses a layout with every signal candidate
 // blocked, even when both fixed spawn pads remain open.
 Room noSignal;noSignal.walls={
   {{0,0},{width,0},{width,7.7},{0,7.7}},
   {{1.66,7.8},{2.2,7.8},{2.2,8.45},{1.66,8.45}},
   {{7.6,7.8},{8.4,7.8},{8.4,8.45},{7.6,8.45}},
   {{13.8,7.8},{14.34,7.8},{14.34,8.45},{13.8,8.45}}
 };
 require(!encodeRoom(noSignal),"reject map with every signal location blocked");
 Arena target;Projection projection;target.advance({});unsigned tick=target.tick;
 Room bad=room;bad.corners[1]=bad.corners[0];
 require(!applyRoom(bad,target,projection)&&target.tick==tick&&target.walls.size()==5,"bad room leaves existing state exactly");
 require(applyRoom(*parsed,target,projection)&&target.tick==0&&target.walls.size()==6,"atomic new layout/pin");
 require(encodeRoom(Room::from(target,projection)).value()==*bytes,"applied room exact canonical bytes");
 std::cout<<"PASS room persistence canonical bytes, bounded parser/prefix rejection, convex geometry, atomic apply, 441 forward/inverse projector samples, straight lines and degenerate pin rejection\n";
}
