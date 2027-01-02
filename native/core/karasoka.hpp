// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Karasoka Lumiso: deterministic, two-player edge-capture rules.
// Cards never change orientation. A flipped card retains its printed edges.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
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
  {"Frame", "@frame", "", 0},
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
};
inline constexpr int cardCount = static_cast<int>(sizeof(cards) / sizeof(cards[0]));
// Lesson completion unlocks a rival, not their collectible. A win rolls once;
// the saved attempt counter prevents a restart from rerolling the same win.
inline bool isLessonGuest(int id) {
  return id >= 0 && id < cardCount && cards[id].lesson[0] != '\0';
}
inline int bossLevel(int id, int completedLessons) {
  if (!isLessonGuest(id)) return 0;
  return std::clamp((id-5)/9 + std::max(0,completedLessons-1)/12, 0, 3);
}
inline bool ultraRare(int id) { return id==21 || id==22 || id==32; }
inline int dropChance(int level, int id=-1) {
  constexpr int chance[4]={35,45,55,65};
  constexpr int rare[4]={8,10,12,14};
  return (ultraRare(id) ? rare : chance)[std::clamp(level,0,3)];
}
inline bool cardDrop(int id, int winNumber, int level) {
  if (!isLessonGuest(id) || winNumber <= 0) return false;
  std::uint32_t x=std::uint32_t(id+1)*0x9e3779b9u ^ std::uint32_t(winNumber)*0x85ebca6bu;
  x^=x>>16; x*=0x7feb352du; x^=x>>15; x*=0x846ca68bu; x^=x>>16;
  return int(x%100u)<dropChance(level,id);
}
inline std::array<int,5> bossDeck(int id) {
  std::array<int,5> d{{0,1,2,3,4}};
  if (isLessonGuest(id)) d[std::size_t(id%5)]=id;
  return d;
}

using Edges = std::array<int,4>; // north, east, south, west
// Equal total strength; rotation is intentional and visible on the card.
inline Edges edges(int id) {
  static constexpr Edges patterns[] = {
    {5,3,2,2},{2,5,3,2},{2,2,5,3},{3,2,2,5},
    {4,4,2,2},{2,4,4,2},{2,2,4,4},{4,2,2,4},
    {4,2,4,2},{2,4,2,4},{3,3,3,3},{5,1,4,2}
  };
  return patterns[static_cast<unsigned>(id) % (sizeof(patterns)/sizeof(patterns[0]))];
}
struct Cell { int card = -1; int owner = 0; };
struct Move { int slot = -1; int square = -1; };
struct Board {
  std::array<Cell,9> cells {};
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
    used[turn-1][m.slot] = true;
    cells[sq] = Cell{id,turn};
    constexpr int dx[4] = {0,1,0,-1}, dy[4] = {-1,0,1,0};
    for (int d=0; d<4; ++d) {
      const int x=sq%3+dx[d], y=sq/3+dy[d];
      if (x<0 || x>=3 || y<0 || y>=3) continue;
      Cell& c=cells[y*3+x];
      if (c.owner && c.owner != turn && edges(id)[d] > edges(c.card)[(d+2)%4]) c.owner=turn;
    }
    ++moves; turn=3-turn;
    return true;
  }
  int score(int player) const {
    int n=0; for (const auto& c:cells) if (c.owner==player) ++n; return n;
  }
  int search(int depth,int me,int alpha,int beta) const {
    const int value=score(me)-score(3-me);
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
  // Levels 0..3 search zero through three replies. Printed edges never change.
  Move bestBossMove(int level) const {
    level=std::clamp(level,0,3);
    Move best {}; int bestScore=-1000;
    const int me=turn;
    for (int h=0;h<5;++h) for (int s=0;s<9;++s) {
      Move m{h,s}; if (!legal(m)) continue;
      Board next=*this; next.play(m);
      const int val=next.search(level,me,-1000,1000)*20+next.score(me);
      if (val>bestScore) { bestScore=val; best=m; }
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
