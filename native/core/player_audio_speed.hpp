// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <string>

namespace deckboy::core {
// Shared by the subprocess and in-process audio paths. Each tape stage
// returns to the device rate, keeping asetrate's integer rate well away
// from zero even at 0.0001x. No SDL frequency ratio below its supported floor.
inline std::string playerAudioSpeedFilter(double speed, bool tape, int rate) {
  speed = std::clamp(speed, 0.0001, 10.0);
  std::string chain = "anull";
  if (tape) {
    chain += ",aresample=" + std::to_string(rate);
    while (speed < 0.1 - 1e-9) {
      chain += ",asetrate=" + std::to_string(rate / 10) + ",aresample=" + std::to_string(rate);
      speed *= 10.0;
    }
    chain += ",asetrate=" + std::to_string(static_cast<int>(std::lround(rate * speed)))
           + ",aresample=" + std::to_string(rate);
  } else {
    while (speed < 0.5) { chain += ",atempo=0.5"; speed *= 2.0; }
    while (speed > 2.0) { chain += ",atempo=2.0"; speed /= 2.0; }
    chain += ",atempo=" + std::to_string(speed);
  }
  return chain;
}
}
