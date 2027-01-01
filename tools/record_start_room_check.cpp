// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// How many pictures may wait for a recording's encoder while it starts, and
// after (core/record_start_room.hpp). A take is played through the rule with an
// encoder that starts slowly, as measured, and its pictures are counted.
#include <cstdio>

#include "core/frame_buffers.hpp"
#include "core/record_start_room.hpp"

using deckboy::core::RecordStartRoom;

static int failures = 0;
static void check(const char* what, bool ok) {
  std::printf("  %-66s %s\n", what, ok ? "ok" : "FAIL");
  if (!ok) ++failures;
}

// Pictures refused in a take of `seconds`, by an encoder that takes none until
// `slowFor` s and then up to `fast` a second. `fixed`: the old rule, 8 always.
static int refused(double rate, double slowFor, double fast, double seconds, std::size_t bytes, std::size_t budget,
                   bool fixed, std::size_t* most = nullptr) {
  RecordStartRoom room;
  std::size_t queued = 0;
  std::uint64_t taken = 0;
  int lost = 0;
  double credit = 0.0;
  for (int i = 0; i < static_cast<int>(seconds * rate); ++i) {
    if (i / rate >= slowFor) credit += fast / rate;
    while (credit >= 1.0 && queued > 0) { credit -= 1.0; --queued; ++taken; }
    if (queued == 0) credit = 0.0;
    const std::size_t limit = fixed ? RecordStartRoom::kRunning : room.room(taken, queued, bytes, rate, budget);
    if (queued < limit) ++queued; else ++lost;
    if (most) *most = std::max(*most, queued);
  }
  return lost;
}

int main() {
  std::puts("check: a recording's first pictures wait for its encoder");
  const std::size_t gb = std::size_t {1} << 30;
  const std::size_t small = 640 * 360 * 4, hd = 1920 * 1080 * 4, uhd = 3840 * 2160 * 4;
  check("the old rule loses them: 1.5 s to start at 30 fps", refused(30, 1.5, 200, 10, small, gb, true) >= 30);
  check("...and none now", refused(30, 1.5, 200, 10, small, gb, false) == 0);
  check("1080p60, 1.5 s to start: none", refused(60, 1.5, 200, 10, hd, gb, false) == 0);
  check("4K60, a third of a second to start: none", refused(60, 0.33, 120, 10, uhd, gb, false) == 0);
  std::size_t most = 0;
  refused(60, 99, 1, 10, uhd, gb, false, &most);
  check("4K with an encoder that never starts stays within its memory", most * uhd <= gb && most > 8);
  most = 0;
  refused(30, 99, 1, 10, small, gb, false, &most);
  check("a small one stays within three seconds", most == 90);
  // One that runs and then falls behind for good: at most eight, as ever.
  RecordStartRoom room;
  check("starting: more than eight", room.room(0, 0, hd, 60, gb) > 8 && room.starting());
  check("...also when its first pictures went well", room.room(50, 0, hd, 60, gb) > 8 && room.starting());
  check("not started while it is behind", room.room(400, 20, hd, 60, gb) > 8 && room.starting());
  check("started once it has kept up: eight", room.room(401, 1, hd, 60, gb) == 8 && !room.starting());
  check("...and eight from then on, however far behind", room.room(402, 30, hd, 60, gb) == 8);
  check("never fewer than eight", RecordStartRoom::whileStarting(uhd * 8, 60, gb / 4) == 8);
  check("its memory: a sixteenth, between 256 MB and 1 GB",
        RecordStartRoom::budget(2048) == gb / 4 && RecordStartRoom::budget(8192) == gb / 2 &&
          RecordStartRoom::budget(65536) == gb);
  {
    deckboy::core::FrameBuffers pool;
    std::vector<deckboy::core::FrameBuffers::Buffer> held;
    check("buffers: none at first, a worker makes them", !pool.get(1000, 12, 40));
    pool.settle();
    check("...twelve", pool.count() == 12);
    bool apart = true;
    for (int i = 0; i < 40; ++i) {
      auto one = pool.get(1000, 12, 40);
      pool.settle();
      for (auto& other : held) apart = apart && one != other;
      if (one) held.push_back(std::move(one));
    }
    check("a slow start gets as many as it may, no two the same", apart && held.size() == 40 && pool.count() == 40);
    check("...and no more", !pool.get(1000, 12, 40));
    held.clear();
    for (int i = 0; i < 3; ++i) { (void) pool.get(1000, 12, 40); pool.settle(); }
    check("given back once nothing uses them", pool.count() >= 12 && pool.count() <= 13);
    (void) pool.get(2000, 12, 40);
    pool.settle();
    auto other = pool.get(2000, 12, 40);
    check("another size gets its own", other && other->size() == 2000);
    auto again = pool.get(1000, 12, 40);
    pool.settle();
    check("...and the memory stays bounded", pool.count() <= 2 * 13 && (!again || again->size() == 1000));
  }
  std::puts(failures ? "FAILED" : "all ok");
  return failures ? 1 : 0;
}
