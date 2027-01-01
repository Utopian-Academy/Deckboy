// Every picture once, in order (core/record_frame_queue.hpp): an output that
// draws numbered pictures with jitter, a recording that writes them on its own
// clock, and the count of pictures doubled and left out. No card, no window.
//
// The same run is made with only the newest picture kept, which is what a
// recording used to do: if THAT comes out clean the jitter is too tame for
// this check to mean anything, and it fails.
#include "core/record_frame_queue.hpp"

#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

using deckboy::core::EgressCadence;
using deckboy::core::RecordFrameQueue;

struct Count {
  int written = 0, doubled = 0, skipped = 0, backwards = 0;
  int saysDoubled = 0, saysSkipped = 0;   // what the log would say
};

// The output draws at outputHz for `seconds`, each picture late by up to
// jitterMs; one in `stallEvery` (0: none) is late by stallMs, and what it held
// up comes after it at once, as a screen's queued refreshes do.
static Count run(double outputHz, double rate, double seconds, double jitterMs, int stallEvery, double stallMs,
                 bool queued, double contentFps, bool clip = false, int missEvery = 0) {
  std::mt19937 random(4711);
  std::uniform_real_distribution<double> late(0.0, jitterMs);
  RecordFrameQueue<int> queue;
  queue.setRate(rate);
  EgressCadence cadence;
  std::vector<int> file;
  int newest = -1, last = -1;
  double startedMs = -1.0, free = 0.0;
  const int pictures = static_cast<int>(outputHz * seconds);
  for (int i = 0; i < pictures; ++i) {
    const double refresh = 1000.0 + i * 1000.0 / outputHz;
    double now = refresh + late(random);
    if (stallEvery > 0 && i % stallEvery == stallEvery - 1) now = refresh + stallMs;
    now = std::max(now, free);   // one loop: nothing happens before the last thing is done
    free = now + 1.0;
    // `missEvery`: the output is late by a refresh there, and a little later catches up
    // with the clock by leaving one of the clip's pictures out.
    int content = static_cast<int>((refresh - 1000.0) * contentFps / 1000.0 + 1e-6);
    if (missEvery > 0 && i % missEvery >= missEvery - 20 && content > 0) --content;
    if (cadence.take(now, 1000.0 / rate, newest >= 0, queued,
                     clip ? static_cast<std::uint64_t>(content) + 1 : 0)) {
      newest = content;
      queue.push(content);
    }
    if (startedMs < 0.0) {
      if (queued && !queue.ready()) continue;
      startedMs = now;
    }
    const int owed = static_cast<int>((now - startedMs) / 1000.0 * rate) + 1;
    for (int n = 0; static_cast<int>(file.size()) < owed && n < 4; ++n) {
      if (queued) {
        if (auto one = queue.next()) last = *one;
        file.push_back(last);
      } else {
        file.push_back(newest);
      }
    }
  }
  Count count;
  count.written = static_cast<int>(file.size());
  count.saysDoubled = static_cast<int>(queue.repeated() + cadence.shownAgain);
  count.saysSkipped = static_cast<int>(queue.skipped() + cadence.neverShown);
  for (std::size_t i = 1; i < file.size(); ++i) {
    const int step = file[i] - file[i - 1];
    if (step == 0) ++count.doubled;
    if (step > 1) count.skipped += step - 1;
    if (step < 0) ++count.backwards;
  }
  return count;
}

int main() {
  int failed = 0;
  auto check = [&](bool right, const std::string& what, const Count& c) {
    std::printf("%s %s: %d written, %d doubled, %d left out\n", right ? "ok  " : "FAIL", what.c_str(), c.written,
                c.doubled, c.skipped);
    if (!right) ++failed;
  };
  // 60 into 60 with up to 9 ms of jitter.
  const Count newestOnly = run(60.0, 60.0, 60.0, 9.0, 0, 0.0, false, 60.0);
  check(newestOnly.doubled > 20 && newestOnly.skipped > 20, "60 into 60, only the newest kept, goes wrong", newestOnly);
  Count c = run(60.0, 60.0, 60.0, 9.0, 0, 0.0, true, 60.0);
  check(c.doubled == 0 && c.skipped == 0 && c.backwards == 0 && c.written > 3500, "60 into 60, 9 ms of jitter", c);
  // A picture 30 ms late every two seconds, the next ones right behind it.
  c = run(60.0, 60.0, 60.0, 5.0, 120, 30.0, true, 60.0);
  check(c.doubled == 0 && c.skipped == 0 && c.backwards == 0, "60 into 60, one 30 ms late every 2 s", c);
  // Late by more than the cushion: doubled once while the queue grows, and the
  // one too many it then holds may be given back.
  c = run(60.0, 60.0, 60.0, 5.0, 120, 62.0, true, 60.0);
  check(c.doubled <= 2 && c.skipped <= 2 && c.backwards == 0, "60 into 60, one 62 ms late every 2 s", c);
  // Clocks that differ a little: one picture each time they slip past each
  // other, 0.06 a second here, and no more than that.
  c = run(60.0, 60000.0 / 1001.0, 100.0, 5.0, 0, 0.0, true, 60.0);
  check(c.doubled == 0 && c.skipped <= 7 && c.backwards == 0, "60 into 59.94", c);
  c = run(60000.0 / 1001.0, 60.0, 100.0, 5.0, 0, 0.0, true, 60000.0 / 1001.0);
  check(c.doubled <= 7 && c.skipped == 0 && c.backwards == 0, "59.94 into 60", c);
  c = run(50.0, 50.0, 60.0, 9.0, 0, 0.0, true, 50.0);
  check(c.doubled == 0 && c.skipped == 0 && c.backwards == 0, "50 into 50", c);
  // A slower recording of a faster output: every second picture of a clip that
  // runs at the recording's own rate.
  for (const double rate : {30.0, 25.0, 24.0, 50.0}) {
    c = run(60.0, rate, 120.0, 6.0, 0, 0.0, true, rate, true);
    check(c.doubled <= 2 && c.skipped <= 2 && c.backwards == 0,
          "a " + std::to_string(static_cast<int>(rate)) + " fps clip on 60 Hz, recorded at its own rate", c);
  }
  c = run(60.0, 30.0, 120.0, 6.0, 0, 0.0, true, 30.0);
  check(c.doubled <= 2 && c.skipped <= 2 && c.backwards == 0, "a 30 fps picture on 60 Hz that says nothing of itself", c);
  // ...and a clip that is not at the recording's rate is still looked at evenly.
  c = run(60.0, 30.0, 120.0, 6.0, 0, 0.0, true, 60.0, true);
  check(c.doubled == 0 && c.skipped <= c.written + 2, "a clip at twice the rate it says: every second picture", c);
  // An output that is late now and then and catches up: what the log says is what the
  // file has. It said none, and the file had as many as the output.
  for (const double rate : {60.0, 50.0, 30.0, 24.0}) {
    c = run(60.0, rate, 60.0, 3.0, 0, 0.0, true, rate, true, 300);
    check(c.skipped >= 10 && std::abs(c.saysSkipped - c.skipped) <= 1 && std::abs(c.saysDoubled - c.doubled) <= 1,
          "an output that leaves some out, recorded at " + std::to_string(static_cast<int>(rate)) + ": the log says " +
            std::to_string(c.saysDoubled) + " and " + std::to_string(c.saysSkipped), c);
  }
  // A take begins once its pictures come evenly.
  {
    deckboy::core::SteadyStart start;
    std::uint64_t at = 1000;
    for (int i = 0; i < 4; ++i) start.arrived(at += 17, 60.0);
    const bool early = start.steady(60.0);
    start.arrived(at += 60, 60.0);            // the encoder opened
    for (int i = 0; i < 5; ++i) start.arrived(at += 17, 60.0);
    const bool tooSoon = start.steady(60.0);
    for (int i = 0; i < 2; ++i) start.arrived(at += 17, 60.0);
    const bool now = start.steady(60.0);
    deckboy::core::SteadyStart slow;          // 24 on a 60 Hz output: 33 and 50 ms
    for (int i = 0; i < 6; ++i) slow.arrived(at += i % 2 ? 33 : 50, 24.0);
    const bool right = !early && !tooSoon && now && slow.steady(24.0);
    std::printf("%s a take begins once its pictures come evenly\n", right ? "ok  " : "FAIL");
    if (!right) ++failed;
  }
  // Its length is the clock's whatever comes.
  c = run(60.0, 30.0, 60.0, 9.0, 50, 200.0, true, 60.0);
  check(c.written >= 1780 && c.written <= 1804, "30 fps with a 200 ms stall every second keeps its length", c);

  // Nobody writing: a few pictures of memory, no more, and the newest kept.
  RecordFrameQueue<int> idle;
  idle.setRate(60.0);
  for (int i = 0; i < 500; ++i) idle.push(i);
  const bool bounded = idle.waiting() <= 5 && idle.next().value_or(-1) >= 495;
  std::printf("%s nobody writing: %zu waiting\n", bounded ? "ok  " : "FAIL", idle.waiting());
  if (!bounded) ++failed;
  std::printf(failed ? "%d wrong\n" : "every picture once, in order\n", failed);
  return failed ? 1 : 0;
}
