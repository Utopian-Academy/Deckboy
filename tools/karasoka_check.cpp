#include <chrono>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/karasoka.hpp"
#include "core/karasoka_audio.hpp"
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
  for(float ax:{-0.08f,0.0f,0.08f}) for(float ay:{-0.11f,0.0f,0.11f})
    for(int x=0;x<=8;++x) for(int y=0;y<=8;++y) {
      const auto p=projectCard(192,256,float(x)/8,float(y)/8,ax,ay);
      check(p.x>=0 && p.x<=192 && p.y>=0 && p.y<=256,"projected face stays in slot");
    }
  for(int w=0;w<=400;w+=3) for(int h=0;h<=400;h+=5) {
    const auto r=fitCardRect(13,17,w,h);
    check(r.w*4==r.h*3,"card face stays 3:4");
    check(r.x>=13 && r.y>=17 && r.x+r.w<=13+w && r.y+r.h<=17+h,
          "card face stays inside its slot");
    const auto again=fitCardRect(r.x,r.y,r.w,r.h);
    check(again.x==r.x && again.y==r.y && again.w==r.w && again.h==r.h,
          "card fitting is idempotent");
  }
  auto title=titleJingle(), winJingle=titleJingle(true);
  check(!title.empty() && !winJingle.empty() && title.size()!=winJingle.size(),"distinct jingle variants");
  auto checkAudio=[](const std::vector<deckboy::dmg::Note>& notes) {
    auto pcm=deckboy::dmg::render(notes,0.075f,48000);
    check(!pcm.empty() && pcm.size()<160000,"short UI audio");
    bool audible=false;
    std::uint64_t hash=1469598103934665603ull;
    for(auto sample:pcm) {
      audible|=sample!=0; check(std::abs(int(sample))<32767,"UI audio does not clip");
      hash=(hash^std::uint16_t(sample))*1099511628211ull;
    }
    check(audible,"UI audio is audible");
    return hash;
  };
  checkAudio(title); checkAudio(winJingle);
  std::set<int> cues;
  std::set<std::uint64_t> waveforms;
  for(int i=0;i<cardCount;++i) {
    auto c=cardCue(i);
    check(c.root>=0 && c.root<12 && c.motion>=0 && c.motion<4,"card cue range");
    check(cues.insert(c.root*100+c.leap).second,"unique card sound signature");
    check(waveforms.insert(checkAudio(cardSound(i,true,false))).second,"unique rendered card motif");
    const auto hit=cardMotionAt(i,25,true,false), done=cardMotionAt(i,2000,true,false);
    check(hit.flash>0 && done.flash==0,"card motion follows and settles after its notes");
    const bool creature=i==21 || i==32 || i==41 || i==42;
    check(hasCreatureCall(i)==creature,"only the selected rare cards call");
    if(creature) {
      const auto breath=cardMotionAt(i,creatureAt(i,true)+60,true,false);
      check(breath.flash>0,"creature call has matching motion");
    }
  }
  std::set<std::pair<int,Edges>> profiles;
  for(int i=0;i<cardCount;++i)
    check(profiles.insert({styleIndex(i),edges(i)}).second,"unique role and printed edge profile");
  std::set<std::string> names;
  for(int i=0;i<cardCount;++i) {
    check(names.insert(cards[i].name).second,"unique card names");
    int total=0;
    for(int e:edges(i)) { check(e>=1 && e<=5,"edge range"); total+=e; }
    constexpr int extra[4]={1,2,2,0};
    check(total==12+extra[styleIndex(i)],"visible class-adjusted edge budget");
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
  int high=-1,low=-1;
  for(int i=0;i<cardCount;++i) for(int j=0;j<cardCount;++j)
    if(edges(i)[0]>edges(j)[2]) { high=i; low=j; }
  check(high>=0,"capture fixture");
  b.cells[1]=Cell{low,2}; b.hands[0][0]=high;
  check(b.play({0,4}),"place");
  check(b.cells[1].owner==1,"strong edge captures");
  check(!b.play({0,4}),"occupied square rejected");
  b.start(deck); b.cells[2]=Cell{1,2};
  check(b.play({0,3}),"place on left edge");
  check(b.cells[2].owner==2,"no wrap at row boundary");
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
  // Find fixtures from the printed pips rather than assuming fixed card IDs.
  auto pairFor=[](Style role,auto predicate) {
    for(int i=0;i<cardCount;++i) if(style(i)==role)
      for(int j=0;j<cardCount;++j) if(i!=j && predicate(edges(i)[0],edges(j)[2]))
        return std::array<int,2>{{i,j}};
    return std::array<int,2>{{-1,-1}};
  };
  {
    auto p=pairFor(Style::Spark,[](int a,int d){return a==d;});
    check(p[0]>=0,"rogue fixture");
    Board g; g.start(deck); g.hands[0][0]=p[0]; g.cells[1]=Cell{p[1],2};
    check(g.play({0,4}) && g.cells[1].owner==1,"rogue takes ties");
  }
  {
    auto p=pairFor(Style::Anchor,[](int a,int d){return a<d;});
    check(p[0]>=0,"paladin fixture");
    Board g; g.start(deck); g.hands[0][0]=p[0]; g.hands[1][0]=p[1];
    check(g.play({0,4}) && g.cells[4].shield,"paladin enters shielded");
    // The attacker is above the paladin, so its south pip faces the north pip.
    check(g.play({0,1}) && g.cells[4].owner==1 && !g.cells[4].shield,"shield absorbs once");
  }
  {
    auto p=pairFor(Style::Relay,[](int a,int d){return a<=d && a+2>d;});
    check(p[0]>=0,"bard fixture");
    Board g; g.start(deck); g.hands[0][0]=p[0];
    g.cells[1]=Cell{p[1],2}; g.cells[3]=Cell{0,1};
    check(g.play({0,4}) && g.cells[1].owner==1,"linked bard gains attack");
  }
  {
    auto p=pairFor(Style::Echo,[](int a,int d){return a>d;});
    check(p[0]>=0,"witch fixture");
    Board g; g.start(deck); g.hands[0][0]=p[0]; g.cells[1]=Cell{p[1],2,true};
    check(g.play({0,4}) && g.cells[1].owner==1 && g.cells[4].shield,"witch pierces and shields");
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
  for(int a=0;a<6;++a) for(int c=a+1;c<6;++c) for(int n=0;n<100;++n) {
    auto da=build(a), dc=build(c);
    for(int swap=0;swap<2;++swap) {
      Board match; match.start(swap?dc:da,swap?da:dc);
      while(match.moves<9) check(match.play(match.bestBossMove(1)),"build matchup legal");
      bool first=match.score(1)>match.score(2);
      ++won[(first!=bool(swap))?a:c]; ++total[a]; ++total[c];
    }
  }
  for(int i=0;i<6;++i) {
    check(won[i]*100>total[i]*35 && won[i]*100<total[i]*65,"build has viable matchups");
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
