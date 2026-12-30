// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/incident_trail.hpp"
#include <cstdio>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>
using namespace deckboy::incident;
static int tests = 0, failures = 0;
static void check(bool value, const char* label) {
  ++tests;
  if (!value) { ++failures; std::printf("FAIL %s\n", label); }
}
// A typed numeric event has fixed trivial storage. Capture is noexcept;
// a bounded array, not a mutex, heap queue, raw command or file writer.
static_assert(std::is_trivially_copyable_v<Event>);
static_assert(noexcept(std::declval<Trail<>&>().record(0, Kind::Mark)));
static_assert(sizeof(Trail<>) < 256 * 1024);
int main() {
  Trail<4> trail;
  check(!trail.enabled() && trail.status().size == 0, "default off and no recorded data");
  trail.record(1, Kind::TakeAccepted, 1, 2);
  check(trail.status().size == 0, "off ignores actual events");
  check(trail.start(2) && !trail.start(3), "idempotent start, does not double log");
  check(trail.status().size == 1 && trail.status().oldest == 1, "enable marker in RAM");
  check(!trail.clear(), "no clear during capture");
  trail.record(4, Kind::TakeAccepted, 1, 2);
  trail.record(5, Kind::OutputMissed, 3, 2);
  trail.record(6, Kind::DecodeStall, 1, 2, 1);
  trail.record(7, Kind::OutputHealth, 3, 2, 4);
  const auto live = trail.status();
  check(live.size == 4 && live.overwritten == 1 && live.oldest == 2 && live.newest == 5,
        "ring bounded and overwrite accurately reported");
  std::vector<Event> events;
  check(trail.readAfter(0, 2, [&](Event e) { events.push_back(e); }) == 2,
        "bounded page from oldest retained");
  check(events.size() == 2 && events[0].sequence == 2 && events[0].kind == Kind::TakeAccepted &&
        events[0].a == 1 && events[0].b == 2 && events[1].kind == Kind::OutputMissed &&
        events[1].monotonicMs == 5 && events[1].a == 3 && events[1].b == 2,
        "ordered typed events with only numeric data");
  events.clear();
  check(trail.readAfter(3, 64, [&](Event e) { events.push_back(e); }) == 2 &&
        events[0].kind == Kind::DecodeStall && events[0].c == 1 &&
        events[1].kind == Kind::OutputHealth, "next page not duplicated");
  check(trail.readAfter(5, 64, [](auto) {}) == 0, "past newest is empty");
  check(trail.freeze(8) && !trail.freeze(9) && !trail.enabled(), "freeze idempotent");
  check(trail.status().newest == 6 && trail.status().overwritten == 2, "freeze marker retained");
  trail.record(10, Kind::Mark);
  check(trail.status().newest == 6, "frozen trail ignores events");
  check(trail.start(11) && trail.status().newest == 7 && trail.status().size == 4,
        "resume keeps preceding data");
  check(trail.freeze(12) && trail.clear() && trail.status().size == 0 && trail.status().overwritten == 0,
        "clear only frozen, removes retained records");
  check(trail.start(13) && trail.status().oldest == 9, "sequence stays monotonic after clear");
  check(trail.readAfter(0, 0, [](auto) {}) == 0, "zero-limit returns empty");
  // Flood cannot allocate, grow or permanently consume the old pages.
  Trail<> stress;
  stress.start(0);
  for (int i = 1; i <= 100000; ++i)
    stress.record(static_cast<std::uint64_t>(i), Kind::OutputMissed, 1, i);
  const auto status = stress.status();
  check(status.size == 4096 && status.overwritten == 100001 - 4096 &&
        status.newest == 100001 && status.oldest == 100001 - 4096 + 1, "100k events bounded");
  std::uint64_t seq = status.oldest - 1;
  const auto count = stress.readAfter(seq, 999999, [&](Event e) {
    check(e.sequence == ++seq, "paged sequence contiguous after wrap");
  });
  check(count == 64, "read capped even for extreme limit");
  for (const bool socket : {false, true})
    for (const bool peer : {false, true})
      for (const bool phone : {false, true})
        for (const int depth : {0, 1, 2, 12})
          check(directLocal(socket, peer, phone, depth) == (socket && !peer && !phone && depth == 1),
                "direct loopback capability, not delayed/nested/network/phone");
  std::uint64_t n = 0;
  check(parseUnsigned("0", n) && n == 0, "zero after cursor");
  check(parseUnsigned("18446744073709551615", n) && n == std::numeric_limits<std::uint64_t>::max(),
        "max sequence accepted");
  for (const auto* s : {"", "-1", "+1", "1.5", "2x", " 1", "18446744073709551616"})
    check(!parseUnsigned(s, n), "malformed cursor refused");
  std::printf("%d/%d incident trail checks passed\n", tests-failures, tests);
  return failures ? 1 : 0;
}
