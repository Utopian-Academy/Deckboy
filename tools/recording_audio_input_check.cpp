// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "core/recording_audio_input.hpp"
#include <iostream>
#include <string>
#include <vector>

int main() {
  using deckboy::core::recording_audio::appendInput;
  using Args = std::vector<std::string>;
  int failures = 0;
  auto check = [&](const char* label, const Args& actual, const Args& expected) {
    if (actual != expected) {
      std::cerr << "FAIL " << label << '\n';
      ++failures;
    } else {
      std::cout << "ok " << label << '\n';
    }
  };
  const Args prefix{"ffmpeg", "-f", "rawvideo", "-i", "video fifo", "-f", "s16le"};
  Args file = prefix;
  appendInput(file, "/tmp/recording sound.fifo", true);
  auto expected = prefix;
  expected.insert(expected.end(), {"-ar", "48000", "-ac", "2", "-probesize", "32",
                                   "-analyzeduration", "1", "-i", "/tmp/recording sound.fifo"});
  check("file PCM FIFO: exact input-local flags and path", file, expected);
  file.insert(file.end(), {"-map", "0:v:0", "-map", "1:a:0"});
  expected.insert(expected.end(), {"-map", "0:v:0", "-map", "1:a:0"});
  check("both streams remain mapped after the input", file, expected);
  Args network = prefix;
  appendInput(network, "/tmp/live sound.fifo", false);
  expected = prefix;
  expected.insert(expected.end(), {"-ar", "48000", "-ac", "2", "-i", "/tmp/live sound.fifo"});
  check("network FIFO unchanged", network, expected);
  Args namedPipe = prefix;
  appendInput(namedPipe, R"(\\.\pipe\DeckboyAudio)", false);
  expected = prefix;
  expected.insert(expected.end(), {"-ar", "48000", "-ac", "2", "-i", R"(\\.\pipe\DeckboyAudio)"});
  check("Windows named pipe unchanged", namedPipe, expected);
  const Args fallbackPrefix{"ffmpeg", "-f", "rawvideo", "-i", "video fifo", "-f", "lavfi"};
  const Args fallbackExpected{"ffmpeg", "-f", "rawvideo", "-i", "video fifo", "-f", "lavfi", "-i", "anullsrc=r=48000:cl=stereo"};
  Args fallback = fallbackPrefix;
  appendInput(fallback, "", true);
  check("file silence fallback ignores bounded probe", fallback, fallbackExpected);
  fallback = fallbackPrefix;
  appendInput(fallback, "", false);
  check("network silence fallback unchanged", fallback, fallbackExpected);
  // These are the actual reconciled production argv forms. The six prior
  // exact-main tests above stay unchanged; release-test already had probe
  // bounds on other real inputs, and must not regress them while merging.
  using deckboy::core::recording_audio::appendReleaseInput;
  for (const bool bounded : {false, true}) {
    Args release = prefix;
    appendReleaseInput(release, "/tmp/rec fifo", bounded);
    expected = prefix;
    expected.insert(expected.end(), {"-probesize", "32", "-analyzeduration",
      bounded ? "1" : "0", "-ar", "48000", "-ac", "2", "-i", "/tmp/rec fifo"});
    check(bounded ? "release POSIX FILE actually uses nonzero analysis" : "release Windows/network baseline exact", release, expected);
    Args sil = fallbackPrefix;
    appendReleaseInput(sil, "", bounded);
    check("release lavfi exact", sil, fallbackExpected);
  }
  return failures == 0 ? 0 : 1;
}
