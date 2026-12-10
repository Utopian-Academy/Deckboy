// spoken_countdown_check.cpp -- core/spoken_countdown.hpp without a desk:
// which number is due, the words for a number, and the settings file.

#include "core/spoken_countdown.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* name) {
  std::printf("  %-60s %s\n", name, ok ? "ok" : "FAIL");
  if (!ok) ++failures;
}

}  // namespace

int main() {
  using namespace deckboy::countdown;
  const std::vector<int> nums {30, 10, 5, 4, 3, 2, 1};

  check(due(10.02, 9.99, nums) == 10, "crossing 10 says 10");
  check(!due(10.5, 10.1, nums), "above 10, nothing");
  check(!due(9.99, 9.99, nums), "paused (no change), nothing");
  check(!due(9.5, 9.9, nums), "going back (a seek, a loop), nothing");
  check(!due(12.0, 4.5, nums), "a jump past 10 and 5 says neither");
  check(due(5.4, 4.6, nums) == 5, "a slow frame (0.8 s) across 5 still says 5");
  check(due(1.02, 0.98, nums) == 1, "1 at the end");
  check(!due(1.2, 0.0, nums), "a jump to the end (STOP, a seek) says nothing");
  check(!due(0.0, 0.0, nums), "ended, nothing");

  // The service's loop over ticks: before = nextBefore(before, now).
  auto run = [&](std::vector<double> ticks) {
    std::vector<int> said;
    double before = ticks.front();
    for (std::size_t i = 1; i < ticks.size(); ++i) {
      if (const auto n = due(before, ticks[i], nums)) said.push_back(*n);
      before = nextBefore(before, ticks[i]);
    }
    return said;
  };
  // CI, SPEED 2 on the stand-in sound device: 2 crossed, the clock back a
  // hair, 2 crossed again. Said "5 3 2 2 1"; once is right.
  check(run({2.05, 1.99, 2.02, 1.97, 1.90}) == std::vector<int>({2}),
        "the clock back a hair across 2: 2 said once");
  check(run({3.1, 2.9, 2.95, 2.8, 2.1, 1.98}) == std::vector<int>({3, 2}),
        "a wobble after 3 does not hold back 2");
  check(run({10.1, 9.9, 10.4, 10.05, 9.95}) == std::vector<int>({10, 10}),
        "a seek back of half a second across 10: 10 again");
  check(run({1.5, 30.2, 29.9}) == std::vector<int>({30}),
        "a loop back to the start: the count starts again");

  check(parseNumbers("5, 30 10 x 5 0 1000 2") == std::vector<int>({30, 10, 5, 2}),
        "numbers: sorted, unique, 1-999 only");
  check(parseNumbers("none").empty(), "no numbers: empty");

  check(englishWords(1) == "one" && englishWords(13) == "thirteen" && englishWords(30) == "thirty",
        "words: one, thirteen, thirty");
  check(englishWords(45) == "forty five" && englishWords(120) == "one hundred and twenty" &&
          englishWords(300) == "three hundred",
        "words: forty five, one hundred and twenty, three hundred");

  Settings s;
  s.on = true;
  s.voice = "system:HKEY_LOCAL_MACHINE\\SOFTWARE\\Voice=Zira";
  s.device = "Headphones (USB Audio)";
  s.volume = 35;
  s.pitchHz = 210;
  s.numbers = {20, 3, 2, 1};
  const Settings back = parse(serialize(s));
  check(back.on && back.voice == s.voice && back.device == s.device && back.volume == 35 &&
          back.pitchHz == 210 && back.numbers == s.numbers,
        "settings survive a save (a voice id with '=' in it too)");
  const Settings bad = parse("volume=900\npitch=nan\nsize=9\nnumbers=\r\n");
  check(bad.volume == 100 && bad.pitchHz == 140.0 && bad.size == 1.25 && bad.numbers.empty(),
        "settings: out-of-range values are held in range");
  check(!parse("").on && parse("").numbers == Settings {}.numbers, "no file: off, the default numbers");

  {
    // 0.1 s of silence, 50 ms of breath (a "th", RMS 0.002, under any 0.01
    // floor), 50 ms of voice, 0.2 s of silence; 48 kHz.
    std::vector<float> word(4800, 0.0f);
    for (int i = 0; i < 2400; ++i) word.push_back((i % 2) ? 0.002f : -0.002f);
    word.insert(word.end(), 2400, 0.5f);
    word.insert(word.end(), 9600, 0.0f);
    trimSilence(word, 48000);
    const auto breath = std::count_if(word.begin(), word.end(), [](float v) { return std::fabs(v) == 0.002f; });
    const auto lead = std::find_if(word.begin(), word.end(), [](float v) { return v != 0.0f; }) - word.begin();
    check(breath == 2400, "silence: the quiet start of a word (a breath) is kept whole");
    check(lead >= 480 && lead <= 480 + 240, "silence: 10 ms kept before the word, the rest cut");
    check(word.size() <= static_cast<std::size_t>(lead) + 4800 + 480 + 240, "silence: the tail cut to about 10 ms");
    std::vector<float> quiet(1000, 0.0f);
    trimSilence(quiet, 48000);
    check(quiet.size() == 1000, "all silence is left alone");
  }

  std::printf(failures ? "spoken countdown check: %d FAILED\n" : "spoken countdown check: all pass\n", failures);
  return failures ? 1 : 0;
}
