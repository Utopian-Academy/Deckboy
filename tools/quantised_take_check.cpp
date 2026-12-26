// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/quantised_take.hpp"
#include <cstdio>
#include <limits>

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
  check(!q.popReady(4.999) && q.pending(),"Before the beat nothing fires");
  std::swap(decks[0].cues[0],decks[0].cues[1]);
  std::swap(decks[0],decks[1]);
  check(resolveQuantisedTarget(decks,first)==std::pair<int,int>{1,1},
        "Cue and playlist moves follow the original stable identities");
  auto fired=q.popReady(5.0);
  check(fired && fired->cueId=="clip-a" && fired->advances &&
        !q.pending() && !q.popReady(6.0),"Exact beat fires once");
  decks[1].cues.erase(decks[1].cues.begin()+1);
  check(!resolveQuantisedTarget(decks,first),"Deleted cue cannot fall back to old row");
  decks.erase(decks.begin()+1);
  check(!resolveQuantisedTarget(decks,first),"Deleted playlist cannot fall back to focused one");
  q.begin(5.0,first);
  q.cancelDeck(first.deckKey);
  check(!q.pending() && !q.popReady(9.0),"STOP cancels the pending beat target");
  q.begin(5.0,first);
  q.append(second);
  q.append(second);
  q.cancelDeck(10);
  fired=q.popReady(5.0);
  check(fired && fired->deckKey==20 && !q.pending(),
        "STOP on one scene playlist leaves only the distinct other target");
  q.begin(5.0,first);
  q.append(second);
  q.clear();
  check(!q.popReady(9.0),"STOP ALL / PANIC cancels the entire queued scene");
  q.begin(5.0,first);
  q.append(second);
  q.begin(6.0,second);
  check(!q.contains(10,"clip-a") && q.contains(20,"clip-c") &&
        !q.popReady(5.0),"New TAKE supersedes stale scene targets and deadline");
  q.begin(5.0,{0,"invalid",false});
  check(!q.pending() && !resolveQuantisedTarget(decks,{20,"",false}),
        "Invalid or absent identity never selects an arbitrary cue");
  q.begin(5.0,first);
  q.append(second);
  fired=q.popReady(5.0);
  check(fired && fired->deckKey==10 && q.pending(),
        "Firing the first scene cue leaves its remaining targets cancellable");
  q.clear();  // Simulates the first target cue synchronously doing STOP ALL.
  check(!q.popReady(5.0) && !q.pending(),
        "STOP ALL during scene dispatch prevents the remaining cue firing");
  q.begin(5.0,first);
  q.append(second);
  fired=q.popReady(5.0);
  q.cancelDeck(second.deckKey);
  check(fired && !q.popReady(5.0),
        "Per-deck STOP during scene dispatch prevents that deck firing");
  q.begin(std::numeric_limits<double>::quiet_NaN(), first);
  check(!q.pending(),"Invalid beat deadline fails closed");
  q.begin(5.0,first);
  check(!q.popReady(std::numeric_limits<double>::quiet_NaN()) && q.pending(),
        "Invalid clock sample cannot fire a scheduled target");
  std::printf("%d failures\n", failures);
  return failures ? 1 : 0;
}
