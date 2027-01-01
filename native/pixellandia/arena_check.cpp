// SPDX-License-Identifier: GPL-3.0-or-later
#include "arena.hpp"
#include <cstdlib>
#include <iostream>
using namespace deckboy::pixellandia;
static void require(bool yes,const char* what){if(!yes){std::cerr<<"FAIL "<<what<<'\n';std::exit(1);}}
int main(){
 Arena a;require(a.walls.size()==5,"default mapping");
 require(!a.addPolygon({{1,1},{2,2},{1,2},{2,1}}),"reject self crossing");
 require(!a.addPolygon({{1,1},{2,1},{1.5,1.2},{2,2},{1,2}}),"reject concave");
 require(!a.addPolygon({{1,1},{2,1},{2,1}}),"reject collapsed");
 require(!a.addPolygon({{1,1},{2,1},{NAN,2}}),"reject NaN");
 require(!a.addPolygon({{1,1},{17,1},{2,2}}),"reject off-canvas");
 require(!a.addPolygon({{1,8},{2,8},{2,8.7},{1,8.7}}),"reserve spawn");
 require(a.addPolygon({{7,2},{9,2},{8,3}}),"triangle");
 require(a.replacePolygon(5,{{7,2},{9,2},{9,2.5},{7,2.5}}),"vertex edit");
 require(!a.replacePolygon(5,{{7,2},{9,2},{7,2}}),"invalid edit leaves map");
 require(a.walls[5].size()==4&&a.removePolygon(5),"undo/map removal");
 require(intersectsBox({{7,2},{9,2},{8,3}}, {8,2.5}),"triangle collision");
 require(!intersectsBox({{7,2},{9,2},{8,3}}, {7.1,2.8},.04,.04),"triangle not AABB filled");
 a.advance({Input{0,true},Input{}});require(a.players[0].velocity.y<0,"jump");
 for(int i=0;i<200;++i){a.advance({});}
 require(a.players[0].grounded&&std::abs(a.players[0].pos.y-a.spawns[0].y)<.01,"gravity land");
 a.players[0].pos={4.2,5.8};a.players[0].velocity={};
 for(int i=0;i<160;++i){a.advance({});}
 require(std::abs(a.players[0].pos.y-(6.7-halfH))<.015&&a.players[0].grounded,"land on mapped shelf");
 a.players[0].pos={2.0,6.85};a.players[0].velocity={3,0};
 for(int i=0;i<20;++i){a.move(a.players[0],.08,false);}
 require(a.players[0].pos.x<=2.5-halfW+.001,"side collision no tunnel");
 a.reset();
 a.players[0].pos=Arena::gates[0];a.advance({});
 require(distance2(a.players[0].pos,Arena::gates[1])<.01&&a.players[0].gateCooldown>0,"paired gates");
 a.advance({});require(a.players[0].pos.x>14.,"gate cooldown no ping pong");
 a.reset();a.tick=599;a.players[0].pos={8,8};a.advance({});
 require(distance2(a.players[0].pos,a.spawns[0])<.01&&a.players[0].immunity>0,"pulse hazard");
 a.reset();a.players[0].pos=a.signal;a.players[1].pos=a.signal;a.advance({});
 require(a.players[0].score==0&&a.players[1].score==0,"tie fair");
 a.players[1].pos=a.spawns[1];
 for(int i=0;i<3;++i){a.players[0].pos=a.signal;a.players[0].velocity={};a.advance({});}
 require(a.winner==0&&a.players[0].score==3,"signal win");
 unsigned stopped=a.tick;a.advance({});require(a.tick==stopped,"winner frozen");
 a.reset();require(a.winner==-1&&a.players[0].score==0&&a.tick==0,"round reset");
 a.tick=7199;a.advance({});require(a.winner==2,"time draw");
 a.reset();
 // The default physical room must be beatable without teleporting fixture
 // positions. Both shelf tiers and first signal reachable by normal input.
 Arena route;
 for(int i=0;i<130;++i){route.advance({Input{i<105?1.:0.,i==0},Input{}});}
 require(route.players[0].grounded&&std::abs(route.players[0].pos.y-(6.7-halfH))<.015,"reachable first shelf from spawn");
 for(int i=0;i<130;++i){route.advance({Input{i<80?1.:0.,i==0},Input{}});}
 require(route.players[0].score==1&&route.players[0].grounded&&std::abs(route.players[0].pos.y-(5.2-halfH))<.015,"reachable signal on second tier");
 Arena b;
 for(int i=0;i<1400;++i){std::array<Input,2> in{{{i%200<100?1.:-1.,i%200==0},{i%300<150?-1.:1.,i%300==0}}};a.advance(in);b.advance(in);
  for(size_t j=0;j<2;++j){require(!a.blocked(a.players[j].pos),"nonpenetration long run");require(distance2(a.players[j].pos,b.players[j].pos)==0.&&a.players[j].score==b.players[j].score,"deterministic replay");}}
 std::cout<<"PASS convex polygon validation/edit, two-player fixed-step movement/jump/solid shelves/sides, paired gates, fair signal contest, pulse reset, round reset, reachable real default route, 1400-step deterministic replay\n";
}
