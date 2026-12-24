// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
//
// A child must not inherit another child's pipe.
//
// One thread keeps starting long-lived children (this program, told to sleep)
// while another runs short captured commands (this program, told to print a
// line) and reads each to the end. If a sleeper is started while a short
// command's pipe is open, and inherits it, the short command exits but its
// reader never sees end-of-file until the sleeper does: the read stalls for
// the sleeper's whole life. That is how live captions' helper, which lives all
// session, once left Deckboy waiting forever on an ffmpeg query.
//
// Exit 0 when every short command was read within 1.5 s; 1 otherwise.
//
// THE TWO FAILURES ARE FAR APART ON PURPOSE. A stolen pipe holds a read for
// the sleeper's whole life (3 s); a clean read takes tens of milliseconds,
// and a busy CI runner has stretched one to 709 ms (2026-11-13, Windows) --
// which the old 600 ms limit called a stolen pipe when the sleepers lived
// only 1.5 s. Half the stolen time, twice the slowest clean one.

#include "core/paths.hpp"
#include "core/subprocess.hpp"

#ifdef __linux__
#include <sched.h>
#endif
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "--sleep") == 0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(3000));
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "--close-and-sleep") == 0) {
    // EOF on the captured pipe must not disarm the timeout while the helper
    // itself is still alive.
    std::fclose(stdout);
    std::fclose(stderr);
    std::this_thread::sleep_for(std::chrono::milliseconds(3000));
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "--inherited-pipe") == 0) {
    // A converter may start its own helper with the captured stdout/stderr.
    // Even if the converter is stopped, the helper can hold the pipe open.
    ChildProcess helper;
    SpawnOptions inherited;
    inherited.stdoutMode = StdioMode::Inherit;
    inherited.stderrMode = StdioMode::Inherit;
    if (!spawnProcess(helper, {deckboy::core::Paths::executablePath().string(), "--sleep"}, inherited)) return 1;
    helper.release();
    std::this_thread::sleep_for(std::chrono::milliseconds(3000));
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "--echo") == 0) {
    std::puts("echo");
    return 0;
  }
  const std::string self = deckboy::core::Paths::executablePath().string();

  std::atomic<bool> done {false};
  std::thread sleepers([&] {
    // Enough slots that a sleeper is never killed early to make room: a
    // stolen pipe is then held for the sleeper's whole 3 s (400 x 8 ms).
    std::vector<ChildProcess> live(400);
    std::size_t next = 0;
    SpawnOptions quiet;
    quiet.stdinMode = StdioMode::Null;
    quiet.stdoutMode = StdioMode::Null;
    quiet.stderrMode = StdioMode::Null;
    while (!done.load()) {
      spawnProcess(live[next], {self, "--sleep"}, quiet);   // stops the one it replaces
      next = (next + 1) % live.size();
      std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    for (auto& child : live) child.stop();
  });

  int slow = 0;
  const int runs = 60;
  for (int i = 0; i < runs; ++i) {
    const auto start = std::chrono::steady_clock::now();
    const ProcessCapture got = runCaptured({self, "--echo"});
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    // A clean run takes tens of milliseconds; a stolen pipe holds it until
    // the sleeper that took it exits.
    if (ms > 1500.0 || got.output.find("echo") == std::string::npos) {
      ++slow;
      std::printf("run %d: %.0f ms -- a sleeper held its pipe\n", i, ms);
    }
  }
  done.store(true);
  sleepers.join();
  std::printf("spawn-race: %d of %d captured reads stalled\n", slow, runs);

  // Both the timeout and cancel must remain live after EOF. A quiet window
  // is not a finished process: the child deliberately closes stdout/stderr
  // immediately and stays alive for three seconds.
  const auto timedStart = std::chrono::steady_clock::now();
  const ProcessCapture timed = runCaptured({self, "--close-and-sleep"}, 250);
  const double timedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - timedStart).count();
  const bool timeoutOk = timed.timedOut && !timed.ok() && timedMs < 1500.0;
  std::printf("closed pipe, timeout: %.0f ms (%s)\n", timedMs, timeoutOk ? "ok" : "FAIL");

  std::atomic<bool> cancel {false};
  std::thread cancelSoon([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    cancel.store(true);
  });
  const auto cancelStart = std::chrono::steady_clock::now();
  const ProcessCapture cancelled = runCaptured({self, "--close-and-sleep"}, 0, &cancel);
  const double cancelMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cancelStart).count();
  cancelSoon.join();
  const bool cancelOk = cancelled.timedOut && !cancelled.ok() && cancelMs < 1500.0;
  std::printf("closed pipe, cancel: %.0f ms (%s)\n", cancelMs, cancelOk ? "ok" : "FAIL");
  const auto inheritedStart = std::chrono::steady_clock::now();
  const ProcessCapture inherited = runCaptured({self, "--inherited-pipe"}, 250);
  const double inheritedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - inheritedStart).count();
  const bool inheritedOk = inherited.timedOut && !inherited.ok() && inheritedMs < 1500.0;
  std::printf("inherited pipe, timeout: %.0f ms (%s)\n", inheritedMs, inheritedOk ? "ok" : "FAIL");

  // An encoder keeps to half of the processors while a deck plays, and has all
  // of them again after.
  bool roomOk = true;
#if defined(_WIN32) || defined(__linux__)
  {
    ChildProcess child;
    roomOk = spawnPipeProcess(child, {self, "--close-and-sleep"});
    const auto processors = [&child]() {
#ifdef _WIN32
      DWORD_PTR its = 0, all = 0;
      if (!GetProcessAffinityMask(child.hProcess, &its, &all)) return 0;
      int count = 0;
      for (; its != 0; its &= its - 1) ++count;
      return count;
#else
      cpu_set_t its;
      return sched_getaffinity(child.pid, sizeof(its), &its) == 0 ? CPU_COUNT(&its) : 0;
#endif
    };
    const int whole = processors();
    child.makeRoom(true);
    const int half = processors();
    child.makeRoom(false);
    const int again = processors();
    roomOk = roomOk && whole > 0 && half == whole - whole / 2 && again == whole;
    std::printf("room for the show: %d processors, %d while a deck plays, then %d (%s)\n", whole, half, again, roomOk ? "ok" : "FAIL");
    child.stop();
  }
#endif
  return slow || !timeoutOk || !cancelOk || !inheritedOk || !roomOk ? 1 : 0;
}
