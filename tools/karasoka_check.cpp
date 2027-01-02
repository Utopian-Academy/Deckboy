#include <chrono>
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
  check(cadenceSignal("unrelated")==0,"unrelated expression stays silent");
  auto decode=[](const auto& bytes) { std::string s; for(auto b:bytes) s+=char(b^0x5a); return s; };
  check(cadenceSignal(decode(detail::cadenceA))==1 && cadenceSignal(decode(detail::cadenceB))==2,"signals distinct");
  for(int t=0;t<3;++t) {
    const int id=baseCardCount+t;
    check(endTier(id)==t && bossLevel(id,0)==3,"end opponent tier");
    check(dropChance(3,id)>0 && dropChance(3,id)<15,"end drop remains rare");
    auto d=bossDeck(id); check(std::count(d.begin(),d.end(),id)==1,"end deck");
  }
  for (int id=5;id<33;++id) {
    check(isLessonGuest(id),"every lesson guest is a boss");
    auto d=bossDeck(id);
    check(std::count(d.begin(),d.end(),id)==1,"boss in own deck");
    check(std::set<int>(d.begin(),d.end()).size()==5,"boss deck has distinct cards");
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
  // Exercise each printed role through the actual capture path.
  auto findRole=[](Style role,int direction,int value) {
    for(int i=0;i<cardCount;++i)
      if(style(i)==role && edges(i)[direction]==value) return i;
    return -1;
  };
  auto findEdge=[](int direction,int value) {
    for(int i=0;i<cardCount;++i) if(edges(i)[direction]==value) return i;
    return -1;
  };
  {
    int spark=findRole(Style::Spark,0,3), target=findEdge(2,3);
    check(spark>=0 && target>=0,"spark fixture");
    Board g; g.start(deck); g.hands[0][0]=spark; g.cells[1]=Cell{target,2};
    check(g.play({0,4}) && g.cells[1].owner==1,"spark takes ties");
  }
  {
    int anchor=findRole(Style::Anchor,0,2), attacker=findEdge(2,5);
    check(anchor>=0 && attacker>=0,"anchor fixture");
    Board g; g.start(deck); g.hands[0][0]=anchor; g.hands[1][0]=attacker;
    check(g.play({0,4}) && g.cells[4].shield,"anchor enters shielded");
    check(g.play({0,1}) && g.cells[4].owner==1 && !g.cells[4].shield,"shield absorbs once");
  }
  {
    int relay=findRole(Style::Relay,0,2), target=findEdge(2,2);
    check(relay>=0 && target>=0,"relay fixture");
    Board g; g.start(deck); g.hands[0][0]=relay;
    g.cells[1]=Cell{target,2}; g.cells[3]=Cell{0,1};
    check(g.play({0,4}) && g.cells[1].owner==1,"linked relay gains attack");
  }
  {
    int echo=findRole(Style::Echo,0,5), target=findEdge(2,2);
    check(echo>=0 && target>=0,"echo fixture");
    Board g; g.start(deck); g.hands[0][0]=echo; g.cells[1]=Cell{target,2};
    check(g.play({0,4}) && g.cells[1].owner==1 && g.cells[4].shield,"echo shields after capture");
  }
  {
    Board a; a.start(deck,bossDeck(9)); a.play({0,4});
    Board alternate=a; alternate.hands[0]={{13,14,15,16,17}}; // hidden player hand
    auto x=a.bestBossMove(2), y=alternate.bestBossMove(2);
    check(x.slot==y.slot && x.square==y.square,"boss never peeks at hidden cards");
  }
  {
    Board timing; timing.start(deck,bossDeck(9)); timing.play({0,4});
    auto start=std::chrono::steady_clock::now();
    auto move=timing.bestBossMove(3);
    auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
    check(timing.legal(move),"master search legal");
    std::printf("master search: %lld ms\n",static_cast<long long>(ms));
  }
  std::mt19937 rng(4319);
  std::array<int,4> wins{}, played{};
  for(int a=0;a<4;++a) for(int c=0;c<4;++c) if(a!=c) {
    for(int round=0;round<8;++round) {
      auto makeDeck=[&](int role) {
        std::vector<int> pool;
        for(int i=0;i<cardCount;++i) if(int(style(i))==role) pool.push_back(i);
        std::shuffle(pool.begin(),pool.end(),rng);
        std::array<int,5> out{}; std::copy_n(pool.begin(),5,out.begin()); return out;
      };
      Board g; g.start(makeDeck(a),makeDeck(c));
      while(g.moves<9) check(g.play(g.bestBossMove(1)),"role match legal");
      ++played[a]; ++played[c];
      ++wins[g.score(1)>g.score(2)?a:c];
    }
  }
  for(int i=0;i<4;++i) {
    check(wins[i]>0 && wins[i]<played[i],"each role wins and loses in sampled matchups");
    std::printf("role %s: %d/%d sampled wins\n",styleGlyph(static_cast<Style>(i)),wins[i],played[i]);
  }
  // Compare four focused and two mixed builds with alternating initiative.
  constexpr int builds[6][4]={{5,0,0,0},{0,5,0,0},{0,0,5,0},{0,0,0,5},{2,1,1,1},{1,1,2,1}};
  std::array<int,6> won{}, total{};
  auto build=[&](int kind) {
    std::array<int,5> d{}; int n=0;
    for(int role=0;role<4;++role) {
      std::vector<int> pool;
      for(int i=0;i<baseCardCount;++i) if(int(style(i))==role) pool.push_back(i);
      std::shuffle(pool.begin(),pool.end(),rng);
      for(int j=0;j<builds[kind][role];++j) d[n++]=pool[j];
    }
    return d;
  };
  for(int a=0;a<6;++a) for(int c=a+1;c<6;++c) for(int n=0;n<12;++n) {
    auto da=build(a), dc=build(c);
    for(int swap=0;swap<2;++swap) {
      Board match; match.start(swap?dc:da,swap?da:dc);
      while(match.moves<9) check(match.play(match.bestBossMove(1)),"build matchup legal");
      bool first=match.score(1)>match.score(2);
      ++won[(first!=bool(swap))?a:c]; ++total[a]; ++total[c];
    }
  }
  for(int i=0;i<6;++i) {
    check(won[i]*4>total[i] && won[i]*4<total[i]*3,"build has viable matchups");
    std::printf("build %d: %d/%d paired wins\n",i,won[i],total[i]);
  }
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
