// SPDX-License-Identifier: GPL-3.0-or-later
#define PIXELLANDIA_SESSION_GATE_TEST
#include "session_gate.hpp"
#include <iostream>
#include <string>
int main(int argc, char** argv) {
  if (argc != 3) return 3;
  namespace p = deckboy::pixellandia;
  const std::string which(argv[1]);
  if (which != "desk" && which != "game") return 3;
  p::SessionGate gate;
  const auto mode = which=="desk" ? p::SessionMode::desk : p::SessionMode::game;
  // Explicit full integration fixture uses the same production lock. Default
  // unit fixture uses a unique temporary lock and cannot touch a live session.
  const auto result = std::string(argv[2])=="--production-path"
    ? gate.acquire(mode) : gate.acquireForTest(mode, std::filesystem::path(argv[2]));
  if (result != p::GateResult::acquired) {
    std::cout << (result == p::GateResult::busy ? "BUSY" : "ERROR") << std::endl;
    return result == p::GateResult::busy ? 2 : 3;
  }
  std::cout << "READY" << std::endl;
  std::string line;
  std::getline(std::cin,line); // lifetime owned while parent holds stdin open
  return 0;
}
