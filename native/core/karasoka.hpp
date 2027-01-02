// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Karasoka Lumiso: deterministic, two-player edge-capture rules.
// Cards never change orientation. A flipped card retains its printed edges.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <string_view>
#include <vector>

namespace deckboy::karasoka {
struct Card {
  const char* name;
  const char* portrait; // existing lesson portrait, or @pixel/@prof/@deck for teachers
  const char* lesson;   // empty for starters and discoveries
  int secret;           // 1: pocket seal, 2: rakia, 3: win, 4: sealed panels
};
inline constexpr Card cards[] = {
  {"Deckboy", "@deck", "", 0}, {"Dr. Pixel", "@pixel", "", 0},
  {"Prof. Video", "@prof", "", 0}, {"Rat Dad", "@rat", "", 0},
  {"Prism Finch", "@prism", "", 0},
  {"Polly Carton", "POLLY CARTON", "road", 0},
  {"Mr. Salty", "MR. SALTY", "effects", 0},
  {"Caroline Polkadot", "CAROLINE POLKADOT", "datamosh", 0},
  {"Coach Marv", "COACH MARV", "draw", 0},
  {"Agent Hollis", "AGENT HOLLIS", "masks", 0},
  {"Agent Brandt", "AGENT BRANDT", "scopes", 0},
  {"Keeper Rook", "KEEPER ROOK", "warp", 0},
  {"Donna Wheel", "DONNA WHEEL", "go", 0},
  {"June O'Neil", "JUNE O'NEIL", "words", 0},
  {"Wallis", "WALLIS", "timers", 0}, {"Grommet", "GROMMET", "timers", 0},
  {"Turnip Top", "TURNIP TOP", "layers", 0},
  {"Chef Bork", "CHEF BORK", "wrong", 0},
  {"Edda Mod", "EDDA MOD", "presets", 0},
  {"Optimus Primetime", "OPTIMUS PRIMETIME", "transitions", 0},
  {"Deft Funk Silver", "DEFT FUNK (SILVER)", "sound", 0},
  {"Deft Funk Gold", "DEFT FUNK (GOLD)", "sound", 0},
  {"Madame Hex", "MADAME HEX", "tracker", 0},
  {"Mixer", "@frame", "trackermix", 0},
  {"Major Tomasina", "MAJOR TOMASINA", "outside", 0},
  {"Null Pointer", "@frame", "bugswat", 0},
  {"Lt. Haila", "LT. HAILA", "multiview", 0},
  {"Ensign Jinkley", "ENSIGN JINKLEY", "multiview", 0},
  {"Carmine Sandiago", "CARMINE SANDIAGO", "groups", 0},
  {"Hanna Montanya", "HANNA MONTANYA", "outputs", 0},
  {"Max Headspace", "MAX HEADSPACE", "proplayer", 0},
  {"Miss Piggles", "MISS PIGGLES", "styles", 0},
  {"The Countess", "THE COUNTESS", "spoken", 0},
  {"Pocket Wisp", "@frame", "", 1},
  {"Rakia Sprite", "@frame", "", 2},
  {"Signal Keeper", "@frame", "", 3},
  {"Sealed Spectre", "@frame", "", 4},
  {"Plinth Keeper", "@frame", "", 5}, {"Vat Alchemist", "@frame", "", 6},
  {"Nook Reader", "@frame", "", 7}, {"Kiln Moth", "@frame", "", 8},
  {"Deckboy Ascendant", "@deck-final", "", 0},
  {"Baby Neo Deckboy", "@deck-baby", "", 0},
  {"Playboy", "@deck-ghost", "", 0},
};
inline constexpr int cardCount = static_cast<int>(sizeof(cards) / sizeof(cards[0]));
inline constexpr int baseCardCount=cardCount-3;
inline int endTier(int id) { return id>=baseCardCount && id<cardCount ? id-baseCardCount : -1; }
namespace detail {
inline constexpr std::array<std::uint8_t,23> cadenceA{{41,51,52,114,106,116,106,105,107,104,111,115,113,57,53,41,114,106,116,107,104,111,115}};
inline constexpr std::array<std::uint8_t,25> cadenceB{{57,53,41,114,106,116,106,108,104,111,115,119,41,51,52,114,106,116,106,107,111,108,104,111,115}};
template<std::size_t N> inline bool cadenceMatches(std::string_view s,const std::array<std::uint8_t,N>& code) {
  std::size_t n=0;
  for(unsigned char c:s) {
    if(c==' ' || c=='\t' || c=='\r' || c=='\n') continue;
    if(c>='A' && c<='Z') c=static_cast<unsigned char>(c-'A'+'a');
    if(n>=N || (c^0x5au)!=code[n++]) return false;
  }
  return n==N;
}
}
inline int cadenceSignal(std::string_view s) {
  return detail::cadenceMatches(s,detail::cadenceA) ? 1 :
         detail::cadenceMatches(s,detail::cadenceB) ? 2 : 0;
}
// Lesson completion unlocks a rival, not their collectible. A win rolls once;
// the saved attempt counter prevents a restart from rerolling the same win.
inline bool isLessonGuest(int id) {
  return id >= 0 && id < cardCount && cards[id].lesson[0] != '\0';
}
inline int bossLevel(int id, int completedLessons) {
  if (endTier(id)>=0) return 3;
  if (!isLessonGuest(id)) return 0;
  return std::clamp((id-5)/9 + std::max(0,completedLessons-1)/12, 0, 3);
}
inline bool ultraRare(int id) { return id==21 || id==22 || id==32 || endTier(id)>=0; }
inline int dropChance(int level, int id=-1) {
  if(endTier(id)>=0) return std::array<int,3>{{10,5,1}}[std::size_t(endTier(id))];
  constexpr int chance[4]={35,45,55,65};
  constexpr int rare[4]={8,10,12,14};
  const int bounded = level < 0 ? 0 : (level > 3 ? 3 : level);
  return (ultraRare(id) ? rare : chance)[bounded];
}
inline bool cardDrop(int id, int winNumber, int level) {
  if ((!isLessonGuest(id) && endTier(id)<0) || winNumber <= 0) return false;
  std::uint32_t x=std::uint32_t(id+1)*0x9e3779b9u ^ std::uint32_t(winNumber)*0x85ebca6bu;
  x^=x>>16; x*=0x7feb352du; x^=x>>15; x*=0x846ca68bu; x^=x>>16;
  return int(x%100u)<dropChance(level,id);
}

using Edges = std::array<int,4>; // north, east, south, west
// Edge profiles are visible; cards cannot be rotated during a match.
inline int styleIndex(int id) { return int((unsigned(id)*7u+unsigned(id/12))%4u); }
inline Edges edges(int id) {
  static constexpr Edges patterns[] = {
    {5,3,2,2},{2,5,3,2},{2,2,5,3},{3,2,2,5},
    {4,4,2,2},{2,4,4,2},{2,2,4,4},{4,2,2,4},
    {4,2,4,2},{2,4,2,4},{3,3,3,3},{5,1,4,2}
  };
  Edges e=patterns[static_cast<unsigned>(id) % (sizeof(patterns)/sizeof(patterns[0]))];
  // Compensate for unequal utility of the four abilities with visible pips,
  // not hidden modifiers. Each pip stays in the 1..5 range.
  constexpr int extra[4]={1,2,2,0};
  int points=extra[styleIndex(id)];
  while(points-->0) {
    int best=0;
    for(int d=1;d<4;++d) if(e[d]>e[best] && e[d]<5) best=d;
    if(e[best]>=5) best=int(std::min_element(e.begin(),e.end())-e.begin());
    ++e[best];
  }
  // Individually cut edges for cards that otherwise share a role/profile.
  // Totals remain unchanged; all four visible directions still matter.
  switch(id) {
    case 6: return Edges{3,2,5,4};
    case 17: return Edges{2,4,4,3};
    case 20: return Edges{5,4,4,1};
    case 24: return Edges{4,3,3,4};
    case 29: return Edges{1,5,5,3};
    case 30: return Edges{2,1,5,5};
    case 32: return Edges{4,3,5,2};
    case 41: return Edges{1,5,5,3};
    case 42: return Edges{2,3,5,4};
    default: return e;
  }
}
enum class Style : int { Anchor, Spark, Relay, Echo };
inline Style style(int id) { return static_cast<Style>(styleIndex(id)); }
inline const char* styleGlyph(Style s) {
  constexpr const char* glyphs[]={"P","R","B","W"}; return glyphs[static_cast<int>(s)];
}
// Each rival brings their signature and a role-shaped deck from earlier lessons.
// Select for complementary roles and varied edges, without duplicate cards.
inline std::array<int,5> bossDeck(int id) {
  std::array<int,5> deck{{0,1,2,3,4}};
  if(!isLessonGuest(id) && endTier(id)<0) return deck;
  deck[0]=id;
  const int primary=int(style(id));
  const int roles[4]={primary,(primary+1)%4,primary,(primary+3)%4};
  const int limit=endTier(id)>=0 ? baseCardCount : id;
  for(int slot=1;slot<5;++slot) {
    int best=-1, bestValue=-100000;
    for(int candidate=0;candidate<limit;++candidate) {
      if(std::find(deck.begin(),deck.begin()+slot,candidate)!=deck.begin()+slot) continue;
      int value=(int(style(candidate))==roles[slot-1] ? 100 : 0);
      for(int k=0;k<slot;++k) if(edges(candidate)==edges(deck[k])) value-=25;
      value+=int((unsigned(candidate+1)*17u+unsigned(id+1)*13u)%19u);
      if(value>bestValue) { bestValue=value; best=candidate; }
    }
    deck[slot]=best>=0 ? best : slot;
  }
  return deck;
}
// Player-facing names for the four tactical roles.
inline const char* styleName(Style s) {
  constexpr const char* names[]={"Paladin","Rogue","Bard","Witch"};
  return names[static_cast<int>(s)];
}
// All views use the same 3:4 card face, fitted inside their available slot.
// A stable visual/audio signature for each collectible. No random state or
// playback clocks are involved in game rules.
struct CardCue { int root, leap, rhythm, motion; };
inline CardCue cardCue(int id) {
  const unsigned n=unsigned(std::max(0,id));
  return {int(n%12u),int(2u+n/12u),int(n%5u),int(n%4u)};
}
struct CardRect { int x=0, y=0, w=0, h=0; };
inline CardRect fitCardRect(int x,int y,int w,int h) {
  if(w<=0 || h<=0) return {x,y,0,0};
  const int unit=std::min(w/3,h/4);
  const int cw=3*unit, ch=4*unit;
  return {x+(w-cw)/2,y+(h-ch)/2,cw,ch};
}
// Perspective projection of a rigid card, in screen pixels relative to its
// centre. A conservative fit leaves room for the near edge at small tilts.
struct CardPoint { float x, y; };
inline CardPoint projectCard(float w,float h,float u,float v,float ax,float ay) {
  const float x=(u-0.5f)*w, y=(v-0.5f)*h;
  const float yy=y*std::cos(ax), z=y*std::sin(ax);
  const float xx=x*std::cos(ay)+z*std::sin(ay);
  const float zz=-x*std::sin(ay)+z*std::cos(ay);
  const float perspective=(5.0f*h)/(5.0f*h-zz);
  return {w*0.5f+0.94f*xx*perspective,h*0.5f+0.94f*yy*perspective};
}
struct Cell { int card = -1; int owner = 0; bool shield = false; };
struct Move { int slot = -1; int square = -1; };
struct Board {
  std::array<Cell,9> cells {};
  std::array<int,9> placedBy {}; // Public placement history; flips do not change it.
  std::array<std::array<int,5>,2> hands {};
  std::array<std::array<bool,5>,2> used {};
  int turn = 1, moves = 0;
  void start(const std::array<int,5>& deck, const std::array<int,5>& opponent) {
    *this = Board{};
    hands[0] = deck; hands[1] = opponent;
  }
  void start(const std::array<int,5>& deck) { start(deck,deck); }
  bool legal(Move m) const {
    return m.slot >= 0 && m.slot < 5 && m.square >= 0 && m.square < 9 &&
      moves < 9 && !used[turn-1][m.slot] && cells[m.square].owner == 0;
  }
  bool play(Move m) {
    if (!legal(m)) return false;
    const int id = hands[turn-1][m.slot], sq = m.square;
    if (id < 0 || id >= cardCount) return false;
    constexpr int dx[4] = {0,1,0,-1}, dy[4] = {-1,0,1,0};
    bool linked=false;
    // Relays connect across a rank or file, not diagonally.
    for(int q=0;q<9;++q) {
      if(q!=sq && cells[q].owner==turn && (q%3==sq%3 || q/3==sq/3)) linked=true;
    }
    const Style kind=style(id);
    used[turn-1][m.slot] = true;
    cells[sq] = Cell{id,turn,kind==Style::Anchor};
    placedBy[sq]=turn;
    for (int d=0; d<4; ++d) {
      const int x=sq%3+dx[d], y=sq/3+dy[d];
      if (x<0 || x>=3 || y<0 || y>=3) continue;
      Cell& c=cells[y*3+x];
      if (!c.owner || c.owner==turn) continue;
      const int attack=edges(id)[d]+2*int(kind==Style::Relay && linked);
      const int defence=edges(c.card)[(d+2)%4];
      if(attack>defence || (kind==Style::Spark && attack==defence)) {
        if(c.shield) { c.shield=false; if(kind!=Style::Echo) continue; }
        c.owner=turn; c.shield=false;
        if(kind==Style::Echo) cells[sq].shield=true;
      }
    }
    ++moves; turn=3-turn;
    return true;
  }
  int score(int player) const {
    int n=0; for (const auto& c:cells) if (c.owner==player) ++n; return n;
  }
  int search(int depth,int me,int alpha,int beta) const {
    int shields=0;
    for(const auto& c:cells) if(c.shield && c.owner) shields+=c.owner==me?1:-1;
    const int value=(score(me)-score(3-me))*4+shields;
    if (depth<=0 || moves>=9) return value;
    const bool maximize=turn==me;
    int best=maximize?-1000:1000;
    for(int h=0;h<5;++h) for(int s=0;s<9;++s) {
      Board b=*this; if(!b.play({h,s})) continue;
      const int v=b.search(depth-1,me,alpha,beta);
      if(maximize) { best=std::max(best,v); alpha=std::max(alpha,best); }
      else { best=std::min(best,v); beta=std::min(beta,best); }
      if(beta<=alpha) return best;
    }
    return best;
  }
  // Sample plausible unseen cards using only public information and our own hand.
  // Never use the other player's actual unplayed cards for the search.
  Board publicSample(int me, unsigned salt) const {
    Board out=*this;
    const int enemy=2-me;
    std::uint32_t seed=0x9e3779b9u ^ (salt*0x85ebca6bu);
    auto mix=[&](unsigned x) { seed^=x+0x9e3779b9u+(seed<<6)+(seed>>2); };
    for(int id:hands[me-1]) mix(unsigned(id+1));
    std::array<bool,cardCount> seen {};
    for(int q=0;q<9;++q) {
      const Cell& c=cells[q];
      mix(unsigned(c.card+2)); mix(unsigned(c.owner+3*int(c.shield)+7*placedBy[q]));
      if(placedBy[q]==3-me && c.card>=0 && c.card<cardCount) seen[c.card]=true;
    }
    std::vector<int> pool;
    for(int id=0;id<baseCardCount;++id) if(!seen[id]) pool.push_back(id);
    for(int i=int(pool.size())-1;i>0;--i) {
      seed^=seed<<13; seed^=seed>>17; seed^=seed<<5;
      std::swap(pool[i],pool[seed%unsigned(i+1)]);
    }
    int n=0;
    for(int slot=0;slot<5;++slot) {
      if(!used[enemy][slot]) out.hands[enemy][slot]=pool[std::size_t(n++)];
    }
    return out;
  }
  // Levels 0..3 search zero through three replies; stronger bosses sample
  // additional plausible hands rather than peeking at the player's deck.
  Move bestBossMove(int level) const {
    level=std::clamp(level,0,3);
    const int me=turn, samples=level>=2 ? level : 1;
    std::array<Board,3> views;
    for(int n=0;n<samples;++n) views[n]=publicSample(me,unsigned(n+1));
    Move best {}; int bestScore=-1000000;
    for(int h=0;h<5;++h) for(int q=0;q<9;++q) {
      Move m{h,q}; if(!legal(m)) continue;
      int val=0;
      for(int n=0;n<samples;++n) {
        Board next=views[n]; next.play(m);
        val+=next.search(level,me,-1000,1000)*20+next.score(me);
      }
      if(val>bestScore) { bestScore=val; best=m; }
    }
    return best;
  }
  // Stable tie breaks make tests and replays reproducible.
  Move bestMove(bool master=false) const {
    Move best {}; int bestScore=-1000;
    const int me=turn;
    for (int h=0;h<5;++h) for (int s=0;s<9;++s) {
      Move m{h,s}; if (!legal(m)) continue;
      Board next=*this; next.play(m);
      if(master) {
        const int val=next.search(2,me,-1000,1000)*20+next.score(me);
        if(val>bestScore) { bestScore=val; best=m; }
        continue;
      }
      int worst=next.score(me)-next.score(3-me);
      if (next.moves<9) {
        worst=1000;
        for (int h2=0;h2<5;++h2) for (int s2=0;s2<9;++s2) {
          Board reply=next;
          if (reply.play({h2,s2})) worst=std::min(worst,reply.score(me)-reply.score(3-me));
        }
      }
      // Prefer immediate captures when the reply is equally good.
      const int val=worst*20+next.score(me);
      if (val>bestScore) { bestScore=val; best=m; }
    }
    return best;
  }
};
} // namespace deckboy::karasoka
