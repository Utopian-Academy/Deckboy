// SPDX-License-Identifier: GPL-3.0-or-later
// A program that never answers: started in ffmpeg's place by
// tools/check_stuck_media_tool.py, to show the desk gets on without it.
//
//   deckboy-silent-tool [anything]   -- prints nothing, never exits
#include <chrono>
#include <thread>

int main() {
  for (;;) {
    std::this_thread::sleep_for(std::chrono::hours(1));
  }
}
