// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// How many pictures may wait for a recording's encoder (core/record_room.hpp),
// and the memory they wait in (core/frame_buffers.hpp). A take is played against
// an encoder that stands still now and then, and the pictures it refuses counted.
#include <cstdio>
#include <vector>

#include "core/frame_buffers.hpp"
#include "core/record_room.hpp"

namespace room = deckboy::core::record_room;

static int failures = 0;
static void check(const char* what, bool ok) {
  std::printf("  %-66s %s\n", what, ok ? "ok" : "FAIL");
  if (!ok) ++failures;
}

// Pictures refused in a take of ten seconds with room for `limit`, by an encoder
// that takes `fast` a second but stands still from each of `stalls`, for `length` s.
static int refused(double rate, double fast, const std::vector<double>& stalls, double length, std::size_t limit,
                   std::size_t* most = nullptr) {
  std::size_t queued = 0;
  int lost = 0;
  double credit = 0.0;
  for (int i = 0; i < static_cast<int>(10 * rate); ++i) {
    bool still = false;
    for (double at : stalls) still = still || (i / rate >= at && i / rate < at + length);
    if (!still) credit += fast / rate;
    while (credit >= 1.0 && queued > 0) { credit -= 1.0; --queued; }
    if (queued == 0) credit = 0.0;
    if (queued < limit) ++queued; else ++lost;
    if (most) *most = std::max(*most, queued);
  }
  return lost;
}

int main() {
  std::puts("check: a recording's pictures wait for its encoder");
  const std::size_t gb = std::size_t {1} << 30;
  const std::size_t small = 640 * 360 * 4, hd = 1920 * 1080 * 4, uhd = 3840 * 2160 * 4;
  check("eight lost them: still for 1.5 s at the start, 30 fps", refused(30, 200, {0.3}, 1.5, 8) >= 30);
  check("...and none are now", refused(30, 200, {0.3}, 1.5, room::pictures(small, 30, gb)) == 0);
  check("still three times in a take: none", refused(30, 200, {0.3, 4.0, 7.5}, 1.5, room::pictures(small, 30, gb)) == 0);
  check("1080p60, 1.5 s twice: none", refused(60, 200, {0.3, 6.0}, 1.5, room::pictures(hd, 60, gb)) == 0);
  check("4K60, a third of a second twice: none", refused(60, 120, {0.3, 6.0}, 0.33, room::pictures(uhd, 60, gb)) == 0);
  std::size_t most = 0;
  check("one that cannot keep up at all still says so", refused(30, 15, {}, 0, room::pictures(small, 30, gb), &most) > 50);
  check("...three seconds behind, no more", most == 90);
  check("4K stays within its memory", room::pictures(uhd, 60, gb) * uhd <= gb && room::pictures(uhd, 60, gb) > 8);
  check("never fewer than eight", room::pictures(uhd * 8, 60, gb / 4) == 8);
  check("its memory: a sixteenth, between 256 MB and 1 GB",
        room::budget(2048) == gb / 4 && room::budget(8192) == gb / 2 && room::budget(65536) == gb);
  {
    // An encoder beside a processor that draws: it takes `slow` a second in line with
    // it and `fast` ahead of it.
    const auto play = [](double slow, double fast, double seconds, double* ahead) {
      room::EncoderFirst first;
      std::size_t queued = 0, peak = 0;
      double credit = 0.0, in = 0.0;
      bool now = false;
      for (int i = 0; i < static_cast<int>(seconds * 30); ++i) {
        credit += (now ? fast : slow) / 30;
        while (credit >= 1.0 && queued > 0) { credit -= 1.0; --queued; }
        if (queued == 0) credit = 0.0;
        if (queued < 90) ++queued;
        peak = std::max(peak, queued);
        now = first.update(queued, 30, i / 30.0);
        in += now ? 1.0 / 30 : 0.0;
      }
      if (ahead) *ahead = in / seconds;
      return peak;
    };
    double ahead = 0.0;
    check("an encoder the drawing starves goes first, and is never far behind", play(3, 90, 30, &ahead) <= 6);
    check("...and only as long as it takes", ahead > 0.05 && ahead < 0.6);
    check("one that keeps up in line stays in line", play(60, 90, 30, &ahead) <= 3 && ahead == 0.0);
    play(3, 15, 60, &ahead);
    check("one that never can does not take the show with it", ahead < 0.35);
  }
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
