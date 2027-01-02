// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/karasoka.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <set>
#include <string>
using namespace deckboy::karasoka;
static int count=0;
static void check(bool ok,const char* msg) {
  ++count;
  if(!ok) { std::fprintf(stderr,"Karasoka FAIL: %s\n",msg); std::exit(1); }
}
int main() {
  std::set<std::string> names;
  for(int i=0;i<cardCount;++i) {
    check(names.insert(cards[i].name).second,"unique card names");
    int total=0;
    for(int e:edges(i)) { check(e>=1 && e<=5,"edge range"); total+=e; }
    check(total==12,"equal strength budget");
  }
  check(!isLessonGuest(0) && !isLessonGuest(cardCount-1),"starters and secrets are not lesson bosses");
  for (int id=5;id<33;++id) {
    check(isLessonGuest(id),"every lesson guest is a boss");
    auto d=bossDeck(id);
    check(std::count(d.begin(),d.end(),id)==1,"boss in own deck");
    for(int level=0;level<4;++level) {
      check(dropChance(level)>0 && dropChance(level)<100,"drop always a chance");
      check(cardDrop(id,17,level)==cardDrop(id,17,level),"drop reproducible");
    }
  }
  for(int id:{21,22,32}) for(int level=0;level<4;++level) {
    check(ultraRare(id) && dropChance(level,id)<15,"ultra rare drop rate");
    int drops=0;
    for(int win=1;win<=10000;++win) drops+=cardDrop(id,win,level);
    check(std::abs(drops-100*dropChance(level,id))<180,"rare drop distribution");
  }
  check(bossLevel(5,1)<bossLevel(32,1),"later guests are harder");
  check(bossLevel(5,24)>bossLevel(5,1),"difficulty scales with lesson progress");
  check(!cardDrop(5,0,0),"no roll without a win");
  const std::array<int,5> deck{{0,1,2,3,4}};
  Board b; b.start(deck);
  check(!b.play({-1,0}) && !b.play({0,9}),"invalid move rejected");
  b.cells[1]=Cell{1,2}; // its south edge is 3; card 0 north is 5
  check(b.play({0,4}),"place");
  check(b.cells[1].owner==1,"strong edge captures");
  check(!b.play({0,4}),"occupied square rejected");
  b.start(deck); b.cells[2]=Cell{1,2};
  check(b.play({0,3}),"place on left edge");
  check(b.cells[2].owner==2,"no wrap at row boundary");
  b.start(deck); b.cells[1]=Cell{2,2};
  check(b.play({0,4}),"equal setup");
  check(b.cells[1].owner==2,"equal edge holds");
  for(int level=0;level<4;++level) {
    Board boss; boss.start(deck,bossDeck(8));
    for(int t=0;t<9;++t) {
      Move m;
      if(boss.turn==2) m=boss.bestBossMove(level);
      else for(int h=0;h<5 && m.slot<0;++h) for(int q=0;q<9;++q)
        if(boss.legal({h,q})) { m={h,q}; break; }
      check(boss.legal(m) && boss.play(m),"boss legal at each level");
    }
  }
  std::mt19937 rng(4319);
  for(int game=0;game<3000;++game) {
    std::array<int,5> d{};
    for(int i=0;i<5;++i) d[i]=(game+i*7)%cardCount;
    Board g; g.start(d);
    for(int turn=0;turn<9;++turn) {
      Move m;
      if(game<60 && g.turn==2) {
        m=g.bestMove(game%2==0);
        check(g.legal(m),"AI legal");
        Move again=g.bestMove(game%2==0);
        check(m.slot==again.slot && m.square==again.square,"deterministic AI");
      } else {
        do { m={static_cast<int>(rng()%5),static_cast<int>(rng()%9)}; } while(!g.legal(m));
      }
      check(g.play(m),"legal move accepted");
      check(g.score(1)+g.score(2)==turn+1,"score conservation");
      check(!g.play(m),"cannot replay");
    }
    check(g.moves==9 && !g.legal({0,0}),"finished board");
  }
  std::printf("Karasoka: %d checks passed\n",count);
}
