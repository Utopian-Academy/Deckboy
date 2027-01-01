// Watches one thread of a running program from outside: every 15 ms its stack,
// and every stretch where it stays inside SDL's event pump for 60 ms or more is
// printed with what it was doing there. Diagnostic only.
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
static DWORD mainThread(DWORD pid) {
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 t{sizeof t}; DWORD best = 0; ULONGLONG when = ~0ull;
  for (BOOL ok = Thread32First(s, &t); ok; ok = Thread32Next(s, &t)) if (t.th32OwnerProcessID == pid) {
    HANDLE h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, t.th32ThreadID); FILETIME c, e, k, u;
    if (h && GetThreadTimes(h, &c, &e, &k, &u)) { ULONGLONG v = (ULONGLONG(c.dwHighDateTime) << 32) | c.dwLowDateTime; if (v < when) { when = v; best = t.th32ThreadID; } }
    if (h) CloseHandle(h);
  }
  CloseHandle(s); return best;
}
static DWORD findPid(const char* name) {
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); PROCESSENTRY32 p{sizeof p}; DWORD id = 0;
  for (BOOL ok = Process32First(s, &p); ok; ok = Process32Next(s, &p)) if (!_stricmp(p.szExeFile, name)) id = p.th32ProcessID;
  CloseHandle(s); return id;
}
int main(int argc, char** argv) {
  const int seconds = argc > 1 ? atoi(argv[1]) : 20;
  DWORD pid = 0; for (int i = 0; i < 300 && !(pid = findPid("Deckboy.exe")); ++i) Sleep(100);
  if (!pid) { puts("spy: no Deckboy"); return 1; }
  HANDLE p = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid); DWORD tid = mainThread(pid);
  HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, tid);
  Sleep(3000);
  SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_EXACT_SYMBOLS * 0);
  if (!SymInitialize(p, nullptr, TRUE)) { printf("spy: SymInitialize %lu\n", GetLastError()); return 1; }
  auto name = [&](DWORD64 a) { char b[sizeof(SYMBOL_INFO) + 256]{}; auto* s = (SYMBOL_INFO*) b; s->SizeOfStruct = sizeof(SYMBOL_INFO); s->MaxNameLen = 255; DWORD64 d = 0;
    IMAGEHLP_MODULE64 m{}; m.SizeOfStruct = sizeof m; std::string r = SymGetModuleInfo64(p, a, &m) ? m.ModuleName : "?";
    if (SymFromAddr(p, a, &d, s)) { char t[40]; snprintf(t, sizeof t, "+%llx", d); r += std::string("!") + s->Name + t; } else { char t[40]; snprintf(t, sizeof t, "+%llx", a - m.BaseOfImage); r += t; } return r; };
  struct S { double at; std::vector<DWORD64> f; };
  std::vector<S> run; LARGE_INTEGER fr, t0, t; QueryPerformanceFrequency(&fr); QueryPerformanceCounter(&t0);
  std::map<DWORD64, std::string> names; timeBeginPeriod(1);
  auto nm = [&](DWORD64 a) -> const std::string& { auto& s = names[a]; if (s.empty()) s = name(a); return s; };
  int samples = 0, inPump = 0; bool was = false;
  for (;;) {
    QueryPerformanceCounter(&t); double at = double(t.QuadPart - t0.QuadPart) / fr.QuadPart; if (at > seconds) break;
    CONTEXT c{}; c.ContextFlags = CONTEXT_FULL; S s{at, {}};
    if (SuspendThread(th) == (DWORD) -1) break;
    if (GetThreadContext(th, &c)) { STACKFRAME64 f{}; f.AddrPC = {c.Rip, 0, AddrModeFlat}; f.AddrFrame = {c.Rbp, 0, AddrModeFlat}; f.AddrStack = {c.Rsp, 0, AddrModeFlat};
      for (int i = 0; i < 40 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, p, th, &f, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && f.AddrPC.Offset; ++i) s.f.push_back(f.AddrPC.Offset); }
    ResumeThread(th); ++samples;
    bool pump = false; for (DWORD64 a : s.f) { const auto& n = nm(a); if (n.find("SDL_PollEvent") != std::string::npos || n.find("SDL_PumpEvents") != std::string::npos || n.find("SDL_WaitEvent") != std::string::npos) pump = true; }
    if (pump) { ++inPump; run.push_back(std::move(s)); }
    if ((!pump || at > seconds - 0.05) && !run.empty()) {
      const double ms = (at - run.front().at) * 1000;
      if (ms > 60) { printf("spy: %.2f s, %.0f ms in the event pump, %zu samples\n", run.front().at, ms, run.size());
        std::map<std::string, int> by; for (auto& x : run) { std::string k; int i = 0; for (DWORD64 a : x.f) { if (i++ > 18) break; k += "\n      " + nm(a); } by[k]++; }
        int shown = 0; for (auto& [k, n] : by) if (n >= 2 || by.size() < 4) { if (shown++ > 5) break; printf("   %d times:%s\n", n, k.c_str()); } fflush(stdout); }
      run.clear(); }
    Sleep(12);
  }
  printf("spy: %d samples, %d in the event pump\n", samples, inPump); return 0;
}
