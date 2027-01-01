// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

#include "platform/draw_watch.hpp"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

#include "core/paths.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <dbghelp.h>
#else
#include <cerrno>
#include <csignal>
#include <ctime>
#include <pthread.h>
#include <unistd.h>
#endif

namespace deckboy::platform {

namespace {

#if defined(_WIN32)

// Time this computer has been awake: a laptop that slept through the night
// has not been drawing one frame all night.
long long awakeMs() {
  ULONGLONG t = 0;
  QueryUnbiasedInterruptTime(&t);
  return static_cast<long long>(t / 10000);
}

long long busyMs(unsigned long long thread) {
  const HANDLE h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, static_cast<DWORD>(thread));
  if (!h) return 0;
  FILETIME made {}, ended {}, kernel {}, user {};
  long long ms = 0;
  if (GetThreadTimes(h, &made, &ended, &kernel, &user)) {
    const auto of = [](const FILETIME& f) {
      return (static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
    };
    ms = static_cast<long long>((of(kernel) + of(user)) / 10000);
  }
  CloseHandle(h);
  return ms;
}

bool beingDebugged() {
  BOOL remote = FALSE;
  CheckRemoteDebuggerPresent(GetCurrentProcess(), &remote);
  return IsDebuggerPresent() || remote;
}

struct Module {
  std::uintptr_t from = 0, to = 0;
  std::string name;
  int kind = 0;   // 1: Direct3D or a graphics driver; 2: the shader compiler
};

// Every module, kept from while all was well: with the main thread stuck, the
// loader's lock may be held for good, and asking it anything would hang here.
std::vector<Module> modulesNow() {
  std::vector<Module> out;
  HMODULE mods[1024];
  DWORD bytes = 0;
  if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &bytes)) return out;
  const std::size_t count = std::min<std::size_t>(bytes / sizeof(HMODULE), 1024);
  for (std::size_t i = 0; i < count; ++i) {
    MODULEINFO info {};
    wchar_t name[128] {};
    if (!K32GetModuleInformation(GetCurrentProcess(), mods[i], &info, sizeof(info)) ||
        !K32GetModuleBaseNameW(GetCurrentProcess(), mods[i], name, 127)) continue;
    Module m;
    m.from = reinterpret_cast<std::uintptr_t>(info.lpBaseOfDll);
    m.to = m.from + info.SizeOfImage;
    for (const wchar_t* c = name; *c; ++c) {
      m.name += *c < 128 ? static_cast<char>(std::tolower(static_cast<int>(*c))) : '?';
    }
    // Microsoft's own, then NVIDIA, AMD, Intel and Qualcomm, each with every
    // name its Direct3D, OpenGL and Vulkan drivers go by.
    for (const char* known : {"d3d11", "d3d12", "d3d10warp", "d3d9", "dxgi", "dxcore", "opengl32", "vulkan-1",
                              "nvwgf2", "nvldumd", "nvgpucomp", "nvoglv", "nvapi", "nvcuda", "nvcuvid", "nvenc",
                              "atidxx", "amdxx", "amdxc", "atio", "amdvlk", "amdihk", "amdgfx", "aticfx",
                              "igd", "igc", "igvk", "ig4", "ig7", "ig8", "ig9", "ig1", "igxe", "qcdx", "qcdxkm"}) {
      if (m.name.rfind(known, 0) == 0) m.kind = 1;
    }
    if (m.name.rfind("d3dcompiler", 0) == 0) m.kind = 2;
    out.push_back(std::move(m));
  }
  return out;
}

// Where the thread is: the return addresses on its stack. The thread is held
// for the few microseconds the walk takes; nothing here allocates or takes a
// lock while it is.
int stackOf(unsigned long long thread, std::uintptr_t* out, int most) {
#if defined(_M_X64) || defined(__x86_64__)
  const HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE,
                              static_cast<DWORD>(thread));
  if (!h) return 0;
  int n = 0;
  if (SuspendThread(h) != static_cast<DWORD>(-1)) {
    alignas(16) CONTEXT context {};
    context.ContextFlags = CONTEXT_FULL;
    if (GetThreadContext(h, &context)) {
      while (n < most && context.Rip != 0) {
        out[n++] = static_cast<std::uintptr_t>(context.Rip);
        const DWORD64 before = context.Rsp;
        DWORD64 base = 0;
        if (PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(context.Rip, &base, nullptr)) {
          void* handlerData = nullptr;
          DWORD64 frame = 0;
          RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, entry, &context, &handlerData, &frame, nullptr);
        } else {
          DWORD64 back = 0;
          SIZE_T got = 0;
          if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(context.Rsp), &back, sizeof(back),
                                 &got) || got != sizeof(back)) break;
          context.Rip = back;
          context.Rsp += 8;
        }
        if (context.Rsp <= before) break;
      }
    }
    ResumeThread(h);
  }
  CloseHandle(h);
  return n;
#else
  (void)thread; (void)out; (void)most;
  return -1;   // no walker for this processor: the stack has no say
#endif
}

// Names for addresses, from dbghelp: Deckboy's own where its .pdb lies beside
// it, the exported ones of everything else. Loaded once, while all is well.
struct Names {
  decltype(&SymInitializeW) initialize = nullptr;
  decltype(&SymSetOptions) setOptions = nullptr;
  decltype(&SymFromAddr) fromAddr = nullptr;
  decltype(&SymGetLineFromAddr64) lineFromAddr = nullptr;
  bool ready = false;

  void load() {
    const HMODULE lib = LoadLibraryW(L"dbghelp.dll");
    if (!lib) return;
    initialize = reinterpret_cast<decltype(initialize)>(reinterpret_cast<void*>(GetProcAddress(lib, "SymInitializeW")));
    setOptions = reinterpret_cast<decltype(setOptions)>(reinterpret_cast<void*>(GetProcAddress(lib, "SymSetOptions")));
    fromAddr = reinterpret_cast<decltype(fromAddr)>(reinterpret_cast<void*>(GetProcAddress(lib, "SymFromAddr")));
    lineFromAddr = reinterpret_cast<decltype(lineFromAddr)>(reinterpret_cast<void*>(GetProcAddress(lib, "SymGetLineFromAddr64")));
    if (!initialize || !setOptions || !fromAddr) return;
    setOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS | SYMOPT_LOAD_LINES);
    // Its own folder and nothing else: never a symbol server.
    wchar_t self[MAX_PATH] {};
    GetModuleFileNameW(nullptr, self, MAX_PATH - 1);
    if (wchar_t* slash = std::wcsrchr(self, L'\\')) *slash = 0;
    ready = initialize(GetCurrentProcess(), self, TRUE) != 0;
  }
};

std::string describe(const Names& names, const std::vector<Module>& modules, const std::uintptr_t* frames, int count) {
  std::string said;
  for (int i = 0; i < count && i < 40; ++i) {
    std::string one;
    std::uintptr_t offset = frames[i];
    for (const Module& m : modules) {
      if (frames[i] < m.from || frames[i] >= m.to) continue;
      one = m.name;
      offset = frames[i] - m.from;
      break;
    }
    if (one.empty()) one = "?";
    alignas(SYMBOL_INFO) char room[sizeof(SYMBOL_INFO) + 256] {};
    auto* symbol = reinterpret_cast<SYMBOL_INFO*>(room);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = 255;
    DWORD64 past = 0;
    char number[48];
    if (names.ready && names.fromAddr(GetCurrentProcess(), frames[i], &past, symbol) && past < 0x20000) {
      std::snprintf(number, sizeof(number), "+0x%llx", static_cast<unsigned long long>(past));
      one += "!" + std::string(symbol->Name) + number;
      IMAGEHLP_LINE64 line {};
      line.SizeOfStruct = sizeof(line);
      DWORD column = 0;
      if (names.lineFromAddr && names.lineFromAddr(GetCurrentProcess(), frames[i], &column, &line) && line.FileName) {
        const char* file = line.FileName;
        for (const char* c = file; *c; ++c) if (*c == '\\' || *c == '/') file = c + 1;
        one += " (" + std::string(file) + ":" + std::to_string(line.LineNumber) + ")";
      }
    } else {
      std::snprintf(number, sizeof(number), "+0x%llx", static_cast<unsigned long long>(offset));
      one += number;
    }
    said += "\n    " + one;
  }
  return said;
}

#else

long long awakeMs() {
  timespec t {};
#if defined(__APPLE__)
  clock_gettime(CLOCK_UPTIME_RAW, &t);
#else
  clock_gettime(CLOCK_MONOTONIC, &t);   // Linux: stands still while the computer sleeps
#endif
  return static_cast<long long>(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}

bool beingDebugged() { return false; }

#endif

}  // namespace

void DrawWatch::start(Options options, Stuck onStuck) {
  if (thread_.joinable()) return;
  options_ = options;
  onStuck_ = std::move(onStuck);
#if defined(_WIN32)
  mainThread_ = GetCurrentThreadId();
#endif
  stop_.store(false);
  thread_ = std::thread([this] { run(); });
}

void DrawWatch::stop() {
  stop_.store(true);
  if (thread_.joinable()) thread_.join();
}

void DrawWatch::run() {
  constexpr int kTickMs = 100;
  long long last = awakeMs();
  unsigned long long seen = serial_.load(std::memory_order_acquire);
  double stuckMs = 0.0;
  long long sawBusyMs = 0;
  double askAgainAt = 0.0;
#if defined(_WIN32)
  std::vector<Module> modules;
  long long modulesAt = 0;
  static Names& names = *new Names;   // a thread left behind may still be reading it
  names.load();
  unsigned long long beatSeen = beat_.load(std::memory_order_acquire);
  double heldMs = 0.0;
  int heldSaid = 0, heldLeft = 12;
#endif
  while (!stop_.load()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(kTickMs));
    const long long now = awakeMs();
    const long long step = now - last;
    last = now;
    const unsigned long long serial = serial_.load(std::memory_order_acquire);
    const char* const what = what_.load(std::memory_order_relaxed);
    // This thread itself did not run: the process was held (a debugger, a
    // suspended process) or the computer was too busy to say anything about.
    const bool held = step > 1000 || beingDebugged();
#if defined(_WIN32)
    const unsigned long long beat = beat_.load(std::memory_order_acquire);
    if (beat != beatSeen || held) {
      if (heldSaid > 0) std::fprintf(stderr, "loop: it went on after about %.0f ms\n", heldMs);
      beatSeen = beat;
      heldMs = 0.0;
      heldSaid = 0;
    } else {
      heldMs += static_cast<double>(step);
      if (beat != 0 && heldLeft > 0 && heldMs >= (heldSaid == 0 ? 330.0 : heldSaid == 1 ? 1500.0 : 1.0e18)) {
        ++heldSaid;
        --heldLeft;
        std::uintptr_t at[64] {};
        const int count = stackOf(mainThread_, at, 64);
        // On a thread of its own: this one has a hang to watch for, and naming
        // reads files.
        std::thread([modules, held = heldMs, count, frames = std::vector<std::uintptr_t>(at, at + std::max(0, count))] {
          const std::string said = describe(names, modules, frames.data(), count);
          std::fprintf(stderr, "loop: held for %.0f ms so far, in%s\n", held, said.c_str());
        }).detach();
      }
    }
#endif
    if (serial != seen || !what || held) {
      seen = serial;
      stuckMs = 0.0;
      askAgainAt = 0.0;
#if defined(_WIN32)
      sawBusyMs = busyMs(mainThread_);
      // Drivers load with the first device and when a card changes.
      if (now - modulesAt > 5000) {
        modules = modulesNow();
        modulesAt = now;
      }
#endif
      continue;
    }
    if (!options_.restart) continue;
    stuckMs += static_cast<double>(step);
    if (stuckMs < options_.limitMs || stuckMs < askAgainAt) continue;
    std::string stack;
#if defined(_WIN32)
    // Working, not waiting: a shader being built, a picture drawn without a
    // card. It gets longer.
    if (static_cast<double>(busyMs(mainThread_) - sawBusyMs) > stuckMs * 0.5 && stuckMs < options_.limitMs * 3.0) continue;
    std::uintptr_t frames[64] {};
    const int count = stackOf(mainThread_, frames, 64);
    bool driver = false, compiler = false;
    std::string before;
    for (int i = 0; i < count; ++i) {
      for (const Module& m : modules) {
        if (frames[i] < m.from || frames[i] >= m.to) continue;
        driver = driver || m.kind == 1;
        compiler = compiler || m.kind == 2;
        if (m.name != before) stack += (stack.empty() ? "" : " < ") + m.name;
        before = m.name;
        break;
      }
    }
    if (options_.wantDriver && count >= 0 && (!driver || compiler)) {
      askAgainAt = stuckMs + 5000.0;   // held up by something else: look again later
      continue;
    }
#else
    (void)sawBusyMs;
#endif
    onStuck_(what, stuckMs / 1000.0, stack);
    askAgainAt = stuckMs + 60000.0;   // it chose not to: say no more for a while
  }
}

#if defined(_WIN32)

bool startAgain(const std::vector<std::string>& args) {
  wchar_t self[32768] {};
  const DWORD n = GetModuleFileNameW(nullptr, self, 32767);
  if (n == 0 || n >= 32767) return false;
  std::wstring line = L"\"" + std::wstring(self, n) + L"\"";
  for (const std::string& arg : args) {
    const int wide = MultiByteToWideChar(CP_UTF8, 0, arg.data(), static_cast<int>(arg.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(std::max(0, wide)), L'\0');
    if (wide > 0) MultiByteToWideChar(CP_UTF8, 0, arg.data(), static_cast<int>(arg.size()), w.data(), wide);
    line += L" \"" + w + L"\"";
  }
  STARTUPINFOW start {};
  start.cb = sizeof(start);
  PROCESS_INFORMATION made {};
  // Out of any job of this one's, where that is allowed, so that ending this
  // process does not end the new one.
  if (!CreateProcessW(self, line.data(), nullptr, nullptr, FALSE, CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &start, &made) &&
      !CreateProcessW(self, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &start, &made)) {
    return false;
  }
  // A window the new one opens may come to the front, as this one's were.
  AllowSetForegroundWindow(made.dwProcessId);
  CloseHandle(made.hThread);
  CloseHandle(made.hProcess);
  return true;
}

void endNow(int code) {
  TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
  for (;;) Sleep(1000);
}

long long thisProcess() { return static_cast<long long>(GetCurrentProcessId()); }

bool waitForProcess(long long pid, int milliseconds) {
  const HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
  if (!h) return true;
  const DWORD got = WaitForSingleObject(h, static_cast<DWORD>(std::max(0, milliseconds)));
  CloseHandle(h);
  return got == WAIT_OBJECT_0;
}

#else

bool startAgain(const std::vector<std::string>& args) {
  const std::string self = deckboy::core::Paths::executablePath().string();
  if (self.empty()) return false;
  std::vector<std::string> kept {self};
  kept.insert(kept.end(), args.begin(), args.end());
  std::vector<char*> argv;
  for (std::string& a : kept) argv.push_back(a.data());
  argv.push_back(nullptr);
  const pid_t child = fork();
  if (child < 0) return false;
  if (child == 0) {
    // Only calls that are safe after a fork from one thread of many.
    setsid();
    for (int fd = 3; fd < 4096; ++fd) close(fd);
    execv(argv[0], argv.data());
    _exit(127);
  }
  return true;
}

void endNow(int code) {
  _exit(code);
}

long long thisProcess() { return static_cast<long long>(getpid()); }

bool waitForProcess(long long pid, int milliseconds) {
  for (int waited = 0; waited <= milliseconds; waited += 50) {
    if (kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH) return true;
    usleep(50000);
  }
  return false;
}

#endif

}  // namespace deckboy::platform
