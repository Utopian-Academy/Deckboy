// Who uses the processor while Deckboy records: every thread of Deckboy, ffmpeg
// and the compositor over a window, and where Deckboy's main thread was.
// Diagnostic only. who.exe <wait ms after Deckboy appears> <window ms>
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
typedef LONG(NTAPI* NtQIT)(HANDLE, int, PVOID, ULONG, PULONG);
typedef HRESULT(WINAPI* GTD)(HANDLE, PWSTR*);
struct T { DWORD pid, tid; std::string proc; double ms = 0; int prio = 0; ULONG64 start = 0; std::string name; };
static std::map<DWORD, std::string> procs() { std::map<DWORD, std::string> m; HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); PROCESSENTRY32 p{sizeof p};
  for (BOOL ok = Process32First(s, &p); ok; ok = Process32Next(s, &p)) m[p.th32ProcessID] = p.szExeFile; CloseHandle(s); return m; }
static std::map<DWORD, T> threads() {
  static auto q = (NtQIT) (void*) GetProcAddress(GetModuleHandleA("ntdll"), "NtQueryInformationThread"); static auto d = (GTD) (void*) GetProcAddress(GetModuleHandleA("kernel32"), "GetThreadDescription");
  auto pm = procs(); std::map<DWORD, T> out; HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 t{sizeof t};
  for (BOOL ok = Thread32First(s, &t); ok; ok = Thread32Next(s, &t)) { HANDLE h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, t.th32ThreadID); if (!h) continue;
    FILETIME c, e, k, u; T x; x.pid = t.th32OwnerProcessID; x.tid = t.th32ThreadID; x.proc = pm[x.pid];
    if (GetThreadTimes(h, &c, &e, &k, &u)) { auto v = [](FILETIME f) { return double((ULONGLONG(f.dwHighDateTime) << 32) | f.dwLowDateTime) / 1e4; }; x.ms = v(k) + v(u); }
    x.prio = t.tpBasePri; PVOID a = nullptr; if (q) q(h, 9, &a, sizeof a, nullptr); x.start = (ULONG64) a;
    PWSTR w = nullptr; if (d && SUCCEEDED(d(h, &w)) && w) { char b[80]{}; WideCharToMultiByte(CP_UTF8, 0, w, -1, b, 79, 0, 0); x.name = b; LocalFree(w); }
    CloseHandle(h); out[x.tid] = x; }
  CloseHandle(s); return out; }
int main(int argc, char** argv) {
  const int wait = argc > 1 ? atoi(argv[1]) : 6000, window = argc > 2 ? atoi(argv[2]) : 8000;
  DWORD pid = 0; for (int i = 0; i < 400 && !pid; ++i) { for (auto& [id, n] : procs()) if (!_stricmp(n.c_str(), "Deckboy.exe")) pid = id; if (!pid) Sleep(50); }
  if (!pid) { puts("who: no Deckboy"); return 1; }
  HANDLE p = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid); Sleep(wait);
  DWORD main = 0; { ULONGLONG best = ~0ull; for (auto& [id, x] : threads()) if (x.pid == pid) { HANDLE h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, id); FILETIME c, e, k, u; if (h && GetThreadTimes(h, &c, &e, &k, &u)) { ULONGLONG v = (ULONGLONG(c.dwHighDateTime) << 32) | c.dwLowDateTime; if (v < best) { best = v; main = id; } } if (h) CloseHandle(h); } }
  SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES); SymInitialize(p, nullptr, TRUE);
  HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, main); auto a = threads(); LARGE_INTEGER fr, t0, t; QueryPerformanceFrequency(&fr); QueryPerformanceCounter(&t0); timeBeginPeriod(1);
  struct S { double at; std::vector<DWORD64> f; }; std::vector<S> all;
  for (;;) { QueryPerformanceCounter(&t); S s{double(t.QuadPart - t0.QuadPart) * 1000 / fr.QuadPart, {}}; if (s.at > window) break;
    CONTEXT c{}; c.ContextFlags = CONTEXT_FULL; if (SuspendThread(th) == (DWORD) -1) break;
    if (GetThreadContext(th, &c)) { STACKFRAME64 f{}; f.AddrPC.Offset = c.Rip; f.AddrPC.Mode = AddrModeFlat; f.AddrFrame.Offset = c.Rbp; f.AddrFrame.Mode = AddrModeFlat; f.AddrStack.Offset = c.Rsp; f.AddrStack.Mode = AddrModeFlat;
      for (int i = 0; i < 48 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, p, th, &f, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && f.AddrPC.Offset; ++i) s.f.push_back(f.AddrPC.Offset); }
    ResumeThread(th); all.push_back(std::move(s)); Sleep(8); }
  auto b = threads(); auto pm = procs(); const double span = all.empty() ? 1 : all.back().at;
  std::map<DWORD64, std::string> names; auto nm = [&](DWORD64 x) -> const std::string& { auto& r = names[x]; if (!r.empty()) return r; char buf[sizeof(SYMBOL_INFO) + 256]{}; auto* y = (SYMBOL_INFO*) buf; y->SizeOfStruct = sizeof(SYMBOL_INFO); y->MaxNameLen = 255; DWORD64 d = 0; IMAGEHLP_MODULE64 m{}; m.SizeOfStruct = sizeof m; r = SymGetModuleInfo64(p, x, &m) ? m.ModuleName : "?"; char q[40]; if (SymFromAddr(p, x, &d, y)) { snprintf(q, sizeof q, "+%llx", d); r += std::string("!") + y->Name + q; } else { snprintf(q, sizeof q, "+%llx", x - m.BaseOfImage); r += q; } return r; };
  std::map<std::string, double> by; double sum = 0; std::vector<std::pair<double, T>> v;
  for (auto& [id, x] : b) { double d = x.ms - (a.count(id) ? a[id].ms : 0); if (d < 0) continue; by[x.proc] += d; sum += d; v.push_back({d, x}); }
  printf("who: %.0f ms watched, %.2f processors busy\n", span, sum / span); std::vector<std::pair<double, std::string>> o; for (auto& [n, d] : by) o.push_back({d, n}); std::sort(o.rbegin(), o.rend());
  for (int i = 0; i < 7 && i < (int) o.size(); ++i) printf("who:  %-24s %5.2f processors\n", o[i].second.c_str(), o[i].first / span);
  std::sort(v.begin(), v.end(), [](auto& l, auto& r) { return l.first > r.first; });
  for (int i = 0; i < 26 && i < (int) v.size(); ++i) { auto& x = v[i].second; printf("who:  %5.1f%% %-14s prio %2d %s %s%s\n", v[i].first * 100 / span, x.proc.c_str(), x.prio, x.pid == pid ? nm(x.start).c_str() : "", x.name.c_str(), x.tid == main ? " MAIN" : ""); }
  auto line = [&](const S& s, int depth) { std::string k; int i = 0; for (auto x : s.f) { if (i++ >= depth) break; k += "\n       " + nm(x); } return k; };
  // where the main thread was: the innermost frame inside Deckboy.exe, and the leaf
  std::map<std::string, int> where; for (auto& s : all) { std::string k = s.f.empty() ? "?" : nm(s.f[0]); k = k.substr(0, k.find('+')); int n = 0; for (auto x : s.f) { const auto& y = nm(x); if (y.rfind("Deckboy!", 0) == 0 || y.rfind("Deckboy+", 0) == 0) { k += " < " + y; if (++n == 4) break; } } where[k]++; }
  std::vector<std::pair<int, std::string>> w; for (auto& [k, n] : where) w.push_back({n, k}); std::sort(w.rbegin(), w.rend()); printf("who: main thread, %zu samples\n", all.size());
  for (int i = 0; i < 24 && i < (int) w.size(); ++i) printf("who:  %4.1f%% %s\n", w[i].first * 100.0 / all.size(), w[i].second.c_str());
  // and every stretch of 90 ms or more in the event pump
  for (size_t i = 0; i < all.size();) { auto pump = [&](const S& s) { for (auto x : s.f) { const auto& y = nm(x); if (y.find("SDL_PollEvent") != std::string::npos || y.find("SDL_PumpEvents") != std::string::npos || y.find("processEvents") != std::string::npos) return true; } return false; };
    if (!pump(all[i])) { ++i; continue; } size_t j = i; while (j + 1 < all.size() && pump(all[j + 1])) ++j; double ms = (j + 1 < all.size() ? all[j + 1].at : all[j].at) - all[i].at;
    if (ms > 90) { printf("who: pump %.0f ms at %.0f\n", ms, all[i].at); std::map<std::string, int> m; for (size_t k = i; k <= j; ++k) m[line(all[k], 22)]++; int n = 0; std::vector<std::pair<int, std::string>> r; for (auto& [k, c] : m) r.push_back({c, k}); std::sort(r.rbegin(), r.rend()); for (auto& [c, k] : r) { if (n++ > 2) break; printf("   %d of %zu:%s\n", c, j - i + 1, k.c_str()); } }
    i = j + 1; }
  return 0;
}
