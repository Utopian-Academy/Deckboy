// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/quantised_take.hpp"
#include <cstdio>

using namespace deckboy::core;
namespace {
struct Cue { std::string id; };
struct Deck { std::uint64_t runtimeKey; std::vector<Cue> cues; int selected = 0; };
int failures = 0;
void check(bool ok, const char* label) {
  std::printf("%-70s %s\n", label, ok ? "ok" : "FAIL");
  if (!ok) ++failures;
}
}  // namespace

int main() {
  const QuantisedTarget first{10,"clip-a",true};
  const QuantisedTarget second{20,"clip-c",false};
  std::vector<Deck> decks{{10,{{"clip-a"},{"clip-b"}}},{20,{{"clip-c"}}}};
  QuantisedTake q;
  q.begin(5.0,first);
  decks[0].selected = 1;
  check(q.contains(10,"clip-a") && !q.contains(10,"clip-b") &&
        resolveQuantisedTarget(decks,first)==std::pair<int,int>{0,0},
        "Inspection while waiting does not retarget the TAKE or queued badge");
  check(q.consume(4.999).empty() && q.pending(),"Before the beat nothing fires");
  std::swap(decks[0].cues[0],decks[0].cues[1]);
  std::swap(decks[0],decks[1]);
  check(resolveQuantisedTarget(decks,first)==std::pair<int,int>{1,1},
        "Cue and playlist moves follow the original stable identities");
  auto fired=q.consume(5.0);
  check(fired.size()==1 && fired[0].cueId=="clip-a" && fired[0].advances &&
        !q.pending() && q.consume(6.0).empty(),"Exact beat fires once");
  decks[1].cues.erase(decks[1].cues.begin()+1);
  check(!resolveQuantisedTarget(decks,first),"Deleted cue cannot fall back to old row");
  decks.erase(decks.begin()+1);
  check(!resolveQuantisedTarget(decks,first),"Deleted playlist cannot fall back to focused one");
  q.begin(5.0,first);
  q.cancelDeck(first.deckKey);
  check(!q.pending() && q.consume(9.0).empty(),"STOP cancels the pending beat target");
  q.begin(5.0,first);
  q.append(second);
  q.append(second);
  q.cancelDeck(10);
  fired=q.consume(5.0);
  check(fired.size()==1 && fired[0].deckKey==20,
        "STOP on one scene playlist leaves only the distinct other target");
  q.begin(5.0,first);
  q.append(second);
  q.clear();
  check(q.consume(9.0).empty(),"STOP ALL / PANIC cancels the entire queued scene");
  q.begin(5.0,first);
  q.append(second);
  q.begin(6.0,second);
  check(!q.contains(10,"clip-a") && q.contains(20,"clip-c") &&
        q.consume(5.0).empty(),"New TAKE supersedes stale scene targets and deadline");
  q.begin(5.0,{0,"invalid",false});
  check(!q.pending() && !resolveQuantisedTarget(decks,{20,"",false}),
        "Invalid or absent identity never selects an arbitrary cue");
  std::printf("%d failures\n", failures);
  return failures ? 1 : 0;
}
